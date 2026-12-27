#include "TextureBuffer.h"
#include "dx11_view_layout.h"
#include "session_metadata.h"
#include "independent_reader.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

// TextureBuffer.cpp references this utility on failure; the integration test
// links the adapter without the full plugin/utils module.
namespace ets2dc_utils {
const wchar_t* GetErrorDesc(HRESULT) { return L"d3d11-error"; }
}

namespace fs = std::filesystem;
using namespace ets2dc_capture;
using independent_reader::BmpInfo;
using independent_reader::DepthInfo;

namespace {

constexpr int kWidth = 4;
constexpr int kHeight = 3;

struct TestFailure : std::runtime_error {
    using std::runtime_error::runtime_error;
};
struct SkipTest {
    std::string reason;
};

#define CHECK_MSG(cond, msg) \
    do { \
        if (!(cond)) { \
            std::ostringstream os; \
            os << msg << " [condition: " #cond "]"; \
            throw TestFailure(os.str()); \
        } \
    } while (0)

struct Rgba { uint8_t r, g, b, a; };
struct DrHalfs { uint16_t x, y, z, a; };

Rgba rgbaPixel(int row, int col)
{
    Rgba p;
    p.r = static_cast<uint8_t>((col * 13 + row * 41 + 0x11) & 0xFF);
    p.g = static_cast<uint8_t>((col * 29 + row * 67 + 0x22) & 0xFF);
    p.b = static_cast<uint8_t>((col * 47 + row * 83 + 0x33) & 0xFF);
    p.a = static_cast<uint8_t>((col * 5 + row * 17 + 0x44) & 0xFF);
    return p;
}

uint32_t dpTexel(int row, int col)
{
    static const uint32_t kDepth[3][4] = {
        { 0x00000000u, 0x12000001u, 0x34001234u, 0xAB123456u },
        { 0xCD00FFFFu, 0x5500FFFFu, 0x1200FFFFu, 0xEE000002u },
        { 0x12ABCDEFu, 0x77000010u, 0x33001000u, 0xE1000000u },
    };
    uint32_t stencil = static_cast<uint32_t>((0x11 + row * 0x31 + col * 0x07) & 0xFF);
    return (stencil << 24) | (kDepth[row][col] & 0xFFFFFFu);
}

DrHalfs drPixel(int row, int col)
{
    static const uint16_t kZ[4] = { 0x0000, 0x3400, 0x3800, 0x3C00 };
    return { 0x7BFF, 0xFBFF, kZ[(row * kWidth + col) % 4], 0x1234 };
}

int SourceRow(int outputRow, SourceOrientation orientation)
{
    return orientation == SourceOrientation::BottomUp ? (kHeight - 1 - outputRow) : outputRow;
}

struct DeviceFixture {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;

    DeviceFixture()
    {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0,
            D3D11_SDK_VERSION, &device, &level, &context);
        if (FAILED(hr) || device == nullptr || context == nullptr) {
            throw SkipTest{ "D3D11 WARP device unavailable (hr=" + std::to_string(static_cast<long>(hr)) + ")" };
        }
    }
    ~DeviceFixture()
    {
        if (context) context->Release();
        if (device) device->Release();
    }
    DeviceFixture(const DeviceFixture&) = delete;
    DeviceFixture& operator=(const DeviceFixture&) = delete;
};

ID3D11Texture2D* createSourceTexture(DeviceFixture& gpu, const D3D11_TEXTURE2D_DESC& baseDesc,
    const void* bytes, UINT pitch)
{
    D3D11_TEXTURE2D_DESC desc = baseDesc;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.CPUAccessFlags = 0;
    desc.MiscFlags = 0;
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.SampleDesc.Count = 1;
    desc.SampleDesc.Quality = 0;
    ID3D11Texture2D* texture = nullptr;
    HRESULT hr = gpu.device->CreateTexture2D(&desc, nullptr, &texture);
    CHECK_MSG(SUCCEEDED(hr) && texture != nullptr, "create source texture failed: " << static_cast<long>(hr));
    gpu.context->UpdateSubresource(texture, 0, nullptr, bytes, pitch, 0);
    return texture;
}

std::string tempRoot()
{
    static const fs::path root = fs::temp_directory_path() /
        ("ets2dc-adapter-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(root);
    return root.u8string();
}

void expectOk(const CaptureResult& r, const std::string& what)
{
    CHECK_MSG(r.ok(), what << ": " << captureErrorName(r.code) << " - " << r.message);
}

void checkBytesEqual(const std::vector<uint8_t>& actual, const std::vector<uint8_t>& expected, const std::string& label)
{
    CHECK_MSG(actual.size() == expected.size(), label << ": size " << actual.size() << " != " << expected.size());
    for (size_t i = 0; i < actual.size(); ++i) {
        if (actual[i] != expected[i]) {
            throw TestFailure(label + ": mismatch at " + std::to_string(i));
        }
    }
}

// Injected staging operations for deterministic failure path coverage.
HRESULT FailCreateStaging(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, ID3D11Texture2D** out)
{
    if (out) *out = nullptr;
    return E_OUTOFMEMORY;
}
HRESULT CreateNullStaging(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, ID3D11Texture2D** out)
{
    if (out) *out = nullptr;
    return S_OK;
}
void NoCopyStaging(ID3D11DeviceContext*, ID3D11Texture2D*, ID3D11Texture2D*) {}
HRESULT FailMapStaging(ID3D11DeviceContext*, ID3D11Texture2D*, D3D11_MAPPED_SUBRESOURCE*)
{
    return E_FAIL;
}

struct Runner {
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    std::vector<std::string> failures;

    template <typename Fn>
    void run(const std::string& name, Fn fn)
    {
        try {
            fn();
            ++passed;
            std::cout << "[PASS]  " << name << "\n";
        }
        catch (const SkipTest& s) {
            ++skipped;
            std::cout << "[SKIP]  " << name << " — " << s.reason << "\n";
        }
        catch (const std::exception& e) {
            ++failed;
            failures.push_back(name + ": " + e.what());
            std::cout << "[FAIL]  " << name << " — " << e.what() << "\n";
        }
    }
};

} // namespace

int main()
{
    std::cout << std::unitbuf;
    Runner runner;
    const std::string root = tempRoot();

    runner.run("adapter.staging_create_failure_invalidates_buffer", [&] {
        DeviceFixture gpu;
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = kWidth;
        desc.Height = kHeight;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<uint8_t> seed(static_cast<size_t>(desc.Width) * desc.Height * 4u, 0);
        ID3D11Texture2D* source = createSourceTexture(gpu, desc, seed.data(), desc.Width * 4u);
        CapturedView view;
        view.format = DXGI_FORMAT_R8G8B8A8_UNORM;
        view.dimension = ViewDimension::Texture2D;
        TextureBufferStagingOps ops;
        ops.createTexture = &FailCreateStaging;
        TextureBuffer buffer(gpu.device, gpu.context, source, TextureBuffer::Type::Color,
            view, SourceOrientation::TopDown, &ops);
        CHECK_MSG(buffer.type == TextureBuffer::Type::Invalid && !buffer.valid, "staging create failure must invalidate buffer");
        StreamMetadata meta;
        CHECK_MSG(!buffer.analyze(meta).ok(), "invalid buffer analyze must fail");
        CHECK_MSG(!buffer.save((fs::path(root) / "staging_fail").u8string().c_str()).ok(), "invalid buffer save must fail");
        source->Release();
    });

    runner.run("adapter.mapping_failure_invalidates_buffer", [&] {
        DeviceFixture gpu;
        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = kWidth;
        desc.Height = kHeight;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<uint8_t> seed(static_cast<size_t>(desc.Width) * desc.Height * 4u, 0);
        ID3D11Texture2D* source = createSourceTexture(gpu, desc, seed.data(), desc.Width * 4u);
        CapturedView view;
        view.format = DXGI_FORMAT_R8G8B8A8_UNORM;
        view.dimension = ViewDimension::Texture2D;
        TextureBufferStagingOps ops;
        ops.createTexture = &CreateNullStaging;
        ops.copyResource = &NoCopyStaging;
        ops.map = &FailMapStaging;
        TextureBuffer buffer(gpu.device, gpu.context, source, TextureBuffer::Type::Color,
            view, SourceOrientation::TopDown, &ops);
        CHECK_MSG(buffer.type == TextureBuffer::Type::Invalid && !buffer.valid, "mapping failure must invalidate buffer");
        StreamMetadata meta;
        CHECK_MSG(!buffer.analyze(meta).ok(), "map-failed buffer analyze must fail");
        CHECK_MSG(!buffer.save((fs::path(root) / "mapping_fail").u8string().c_str()).ok(), "map-failed buffer save must fail");
        source->Release();
    });

    runner.run("adapter.warp_color_dp_worker_filesystem_sidecar", [&] {
        DeviceFixture gpu;
        const int width = kWidth;
        const int height = kHeight;
        const SourceOrientation colorOrientation = SourceOrientation::TopDown;
        const SourceOrientation depthOrientation = SourceOrientation::BottomUp;

        std::vector<uint8_t> colorBytes(static_cast<size_t>(width) * height * 4u);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                Rgba p = rgbaPixel(y, x);
                size_t off = (static_cast<size_t>(y) * width + x) * 4u;
                colorBytes[off + 0] = p.r;
                colorBytes[off + 1] = p.g;
                colorBytes[off + 2] = p.b;
                colorBytes[off + 3] = p.a;
            }
        }
        std::vector<uint8_t> dpBytes(static_cast<size_t>(width) * height * 4u);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                uint32_t texel = dpTexel(y, x);
                size_t off = (static_cast<size_t>(y) * width + x) * 4u;
                dpBytes[off + 0] = static_cast<uint8_t>(texel & 0xFF);
                dpBytes[off + 1] = static_cast<uint8_t>((texel >> 8) & 0xFF);
                dpBytes[off + 2] = static_cast<uint8_t>((texel >> 16) & 0xFF);
                dpBytes[off + 3] = static_cast<uint8_t>((texel >> 24) & 0xFF);
            }
        }

        D3D11_TEXTURE2D_DESC colorDesc = {};
        colorDesc.Width = width;
        colorDesc.Height = height;
        colorDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        colorDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ID3D11Texture2D* colorSource = createSourceTexture(gpu, colorDesc, colorBytes.data(), width * 4u);

        D3D11_TEXTURE2D_DESC dpDesc = {};
        dpDesc.Width = width;
        dpDesc.Height = height;
        dpDesc.Format = DXGI_FORMAT_R24G8_TYPELESS;
        dpDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        ID3D11Texture2D* dpSource = createSourceTexture(gpu, dpDesc, dpBytes.data(), width * 4u);

        D3D11_RENDER_TARGET_VIEW_DESC rtv = {};
        rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rtv.Texture2D.MipSlice = 0;
        D3D11_TEXTURE2D_DESC colorResourceDesc = colorDesc;
        colorResourceDesc.MipLevels = 1;
        colorResourceDesc.ArraySize = 1;
        colorResourceDesc.SampleDesc.Count = 1;
        CapturedView colorView = DescribeRenderTargetView(rtv, colorResourceDesc);

        D3D11_DEPTH_STENCIL_VIEW_DESC dsv = {};
        dsv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        dsv.Texture2D.MipSlice = 0;
        D3D11_TEXTURE2D_DESC dpResourceDesc = dpDesc;
        dpResourceDesc.MipLevels = 1;
        dpResourceDesc.ArraySize = 1;
        dpResourceDesc.SampleDesc.Count = 1;
        CapturedView dpView = DescribeDepthStencilView(dsv, dpResourceDesc);

        TextureBuffer colorBuffer(gpu.device, gpu.context, colorSource, TextureBuffer::Type::Color,
            colorView, colorOrientation);
        TextureBuffer depthBuffer(gpu.device, gpu.context, dpSource, TextureBuffer::Type::DepthBuffer,
            dpView, depthOrientation);
        CHECK_MSG(colorBuffer.valid && colorBuffer.type == TextureBuffer::Type::Color, "color TextureBuffer valid");
        CHECK_MSG(depthBuffer.valid && depthBuffer.type == TextureBuffer::Type::DepthBuffer, "DP TextureBuffer valid");

        StreamMetadata colorMeta;
        StreamMetadata depthMeta;
        DepthStats depthStats;
        expectOk(colorBuffer.analyze(colorMeta, nullptr), "analyze color buffer");
        expectOk(depthBuffer.analyze(depthMeta, &depthStats), "analyze DP buffer");
        CHECK_MSG(colorMeta.input_orientation == "top-down" && colorMeta.orientation_confirmation == "configured",
            "configured color orientation metadata");
        CHECK_MSG(depthMeta.input_orientation == "bottom-up" && depthMeta.applied_transform == "reverse-rows",
            "DP bottom-up transform metadata");
        CHECK_MSG(depthMeta.orientation_confirmation == "configured", "configured DP orientation not live-confirmed");

        fs::path sessionDir = fs::path(root) / "adapter_capture";
        fs::create_directories(sessionDir);
        SessionSidecar sidecar;
        SnapshotSaveHooks hooks;
        hooks.saveColor = [&](const std::string& base) { return colorBuffer.save(base.c_str()); };
        hooks.saveDepth = [&](const std::string& base) { return depthBuffer.save(base.c_str()); };
        SnapshotWriteReport report;
        const std::string base = (sessionDir / "capture-0000000001").u8string();
        expectOk(writeSnapshotOutputs(sidecar, sessionDir.u8string(), base, "capture-0000000001",
            &colorMeta, &depthMeta, &depthStats, hooks, report), "worker snapshot publish");
        CHECK_MSG(report.sidecarPrepared && report.colorWritten && report.depthWritten && !report.failed,
            "worker report success");

        BmpInfo bmp;
        DepthInfo depth;
        std::string error;
        CHECK_MSG(independent_reader::readBmp((sessionDir / "capture-0000000001.bmp").u8string(), bmp, error), error);
        CHECK_MSG(bmp.width == width && bmp.signed_height == -height && bmp.bits_per_pixel == 24, "adapter BMP header");
        CHECK_MSG(bmp.declared_image_size == 12u * kHeight && bmp.actual_payload_size() == 12u * kHeight, "adapter BMP padding/size");
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                uint8_t bgr[3] = {};
                CHECK_MSG(independent_reader::bmpDisplayPixelBgr(bmp, x, y, bgr), "adapter BMP decode");
                Rgba expected = rgbaPixel(SourceRow(y, colorOrientation), x);
                CHECK_MSG(bgr[0] == expected.b && bgr[1] == expected.g && bgr[2] == expected.r,
                    "adapter BMP channel/corner mismatch");
            }
        }
        CHECK_MSG(independent_reader::readDepth((sessionDir / "capture-0000000001.depth.raw").u8string(), depth, error), error);
        CHECK_MSG(depth.magic[0] == 'D' && depth.magic[1] == 'P' && depth.width == width && depth.height == height, "adapter DP header");
        CHECK_MSG(depth.depth_bits == 24 && depth.payload_offset == 28, "adapter DP fields");
        CHECK_MSG(depth.actual_payload_size() == 3u * width * height, "adapter DP length");
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                uint32_t code = 0;
                CHECK_MSG(independent_reader::depthDpCode(depth, y, x, code), "adapter DP decode");
                uint32_t expected = dpTexel(SourceRow(y, depthOrientation), x) & 0xFFFFFFu;
                CHECK_MSG(code == expected, "adapter DP orientation/code mismatch at " << x << "," << y);
            }
        }

        SidecarDocument doc;
        expectOk(loadSessionSidecar(sidecar.path(), doc), "load adapter sidecar");
        CHECK_MSG(doc.schema_version == kSessionSidecarSchemaVersion && doc.profiles.size() == 1 && doc.snapshots.size() == 1,
            "adapter sidecar schema/counts");
        CHECK_MSG(doc.profiles[0].streams.has_color && doc.profiles[0].streams.has_depth, "adapter sidecar streams");
        CHECK_MSG(doc.snapshots[0].name == "capture-0000000001" && doc.snapshots[0].profile_id == 0, "adapter sidecar mapping");
        CHECK_MSG(doc.profiles[0].streams.color.orientation_confirmation == "configured"
            && doc.profiles[0].streams.depth.orientation_confirmation == "configured", "sidecar configured orientation");
        ImportDecision decision;
        expectOk(resolveImportProfile(sidecar.path(), "capture-0000000001", "depth", "DP", "", decision),
            "resolve marked adapter output");
        CHECK_MSG(!decision.apply_reverse_rows && decision.transform == "none", "marked adapter output not double-flipped");

        colorSource->Release();
        dpSource->Release();
    });

    runner.run("adapter.warp_dr_worker_output", [&] {
        DeviceFixture gpu;
        std::vector<uint8_t> drBytes(static_cast<size_t>(kWidth) * kHeight * 8u);
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                DrHalfs p = drPixel(y, x);
                uint16_t values[4] = { p.x, p.y, p.z, p.a };
                size_t off = (static_cast<size_t>(y) * kWidth + x) * 8u;
                for (int i = 0; i < 4; ++i) {
                    drBytes[off + static_cast<size_t>(i) * 2u] = static_cast<uint8_t>(values[i] & 0xFF);
                    drBytes[off + static_cast<size_t>(i) * 2u + 1] = static_cast<uint8_t>((values[i] >> 8) & 0xFF);
                }
            }
        }
        D3D11_TEXTURE2D_DESC drDesc = {};
        drDesc.Width = kWidth;
        drDesc.Height = kHeight;
        drDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        drDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        ID3D11Texture2D* drSource = createSourceTexture(gpu, drDesc, drBytes.data(), kWidth * 8u);
        D3D11_RENDER_TARGET_VIEW_DESC rtv = {};
        rtv.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rtv.Texture2D.MipSlice = 0;
        D3D11_TEXTURE2D_DESC resourceDesc = drDesc;
        resourceDesc.MipLevels = 1;
        resourceDesc.ArraySize = 1;
        resourceDesc.SampleDesc.Count = 1;
        CapturedView view = DescribeRenderTargetView(rtv, resourceDesc);
        TextureBuffer drBuffer(gpu.device, gpu.context, drSource, TextureBuffer::Type::RealDepthTexture,
            view, SourceOrientation::TopDown);
        CHECK_MSG(drBuffer.valid && drBuffer.type == TextureBuffer::Type::RealDepthTexture, "DR TextureBuffer valid");
        StreamMetadata meta;
        DepthStats stats;
        expectOk(drBuffer.analyze(meta, &stats), "analyze DR buffer");
        fs::path sessionDir = fs::path(root) / "adapter_dr";
        fs::create_directories(sessionDir);
        SessionSidecar sidecar;
        SnapshotSaveHooks hooks;
        hooks.saveDepth = [&](const std::string& base) { return drBuffer.save(base.c_str()); };
        SnapshotWriteReport report;
        const std::string base = (sessionDir / "capture-0000000001").u8string();
        expectOk(writeSnapshotOutputs(sidecar, sessionDir.u8string(), base, "capture-0000000001",
            nullptr, &meta, &stats, hooks, report), "DR worker publish");
        CHECK_MSG(report.depthWritten && !report.failed, "DR report");
        DepthInfo depth;
        std::string error;
        CHECK_MSG(independent_reader::readDepth((sessionDir / "capture-0000000001.depth.raw").u8string(), depth, error), error);
        CHECK_MSG(depth.magic[0] == 'D' && depth.magic[1] == 'R' && depth.depth_bits == 16, "DR header");
        CHECK_MSG(depth.min_val == 0.0f && depth.max_val == 1.0f, "DR finite extrema");
        CHECK_MSG(depth.actual_payload_size() == 2u * kWidth * kHeight, "DR payload size");
        CHECK_MSG(stats.finite_samples == 12 && stats.invalid_samples == 0, "DR stats");
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                uint16_t bits = 0;
                CHECK_MSG(independent_reader::depthDrHalfBits(depth, y, x, bits), "DR decode");
                CHECK_MSG(bits == drPixel(y, x).z, "DR z bits preserved");
            }
        }
        drSource->Release();
    });

    std::cout << "\nSummary: passed=" << runner.passed
              << " skipped=" << runner.skipped
              << " failed=" << runner.failed << "\n";
    if (runner.failed != 0) {
        for (const auto& failure : runner.failures) std::cout << "FAILURE: " << failure << "\n";
        return 1;
    }
    std::error_code ec;
    fs::remove_all(root, ec);
    return 0;
}
