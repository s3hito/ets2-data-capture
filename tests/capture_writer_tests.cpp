#include "capture_writers.h"
#include "dx11_view_layout.h"
#include "session_metadata.h"
#include "independent_reader.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using independent_reader::BmpInfo;
using independent_reader::DepthInfo;
using namespace ets2dc_capture;

namespace {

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

fs::path gTempRoot;
fs::path gGoldenDir;
std::string gSession12Dir;

struct Runner {
    int passed = 0;
    int failed = 0;
    int skipped = 0;
    std::vector<std::string> failures;

    template <typename Fn>
    void run(const std::string& name, Fn fn) {
        try {
            fn();
            ++passed;
            std::cout << "[PASS]  " << name << "\n";
        }
        catch (const SkipTest& skip) {
            ++skipped;
            std::cout << "[SKIP]  " << name << " — " << skip.reason << "\n";
        }
        catch (const std::exception& e) {
            ++failed;
            failures.push_back(name + ": " + e.what());
            std::cout << "[FAIL]  " << name << " — " << e.what() << "\n";
        }
    }
};

struct Rgba {
    uint8_t r, g, b, a;
};

Rgba rgbaPixel(int width, int row, int col)
{
    static const Rgba kColorW3[3][3] = {
        { { 0x11, 0x22, 0x33, 0x44 }, { 0x55, 0x66, 0x77, 0x88 }, { 0x99, 0xAA, 0xBB, 0xCC } },
        { { 0x12, 0x34, 0x56, 0x78 }, { 0x21, 0x43, 0x65, 0x87 }, { 0x0F, 0x1E, 0x2D, 0x3C } },
        { { 0xF0, 0xE1, 0xD2, 0xC3 }, { 0xB4, 0xA5, 0x96, 0x87 }, { 0x78, 0x69, 0x5A, 0x4B } },
    };
    if (width == 3) {
        return kColorW3[row][col];
    }
    Rgba p;
    p.r = static_cast<uint8_t>((col * 13 + row * 41 + 0x11) & 0xFF);
    p.g = static_cast<uint8_t>((col * 29 + row * 67 + 0x22) & 0xFF);
    p.b = static_cast<uint8_t>((col * 47 + row * 83 + 0x33) & 0xFF);
    p.a = static_cast<uint8_t>((col * 5 + row * 17 + 0x44) & 0xFF);
    return p;
}

uint32_t dpTexel(int width, int row, int col)
{
    int last = width - 1;
    if (row == 0 && col == 0) return 0x00000000u;
    if (row == 0 && col == last) return 0xAB123456u;
    if (row == 1 && col == width / 2) return 0x55FFFFFFu;
    if (row == 2 && col == 0) return 0x12ABCDEFu;
    if (row == 2 && col == last) return 0xE1000000u;
    uint32_t stencil = static_cast<uint32_t>((0x11 + row * 0x31 + col * 0x07) & 0xFF);
    uint32_t depth = static_cast<uint32_t>((col * 7919 + row * 104729 + 0x0F0F0F) & 0xFFFFFF);
    return (stencil << 24) | depth;
}

struct DrHalfs {
    uint16_t x, y, z, a;
};

DrHalfs drPixel(int width, int row, int col)
{
    static const uint16_t kZCycle[4] = { 0x0000, 0x3400, 0x3800, 0x3C00 };
    int index = (row * width + col) % 4;
    return { 0x7BFF, 0xFBFF, kZCycle[index], 0x1234 };
}

int SourceRowForOutput(int height, SourceOrientation orientation, int outputRow)
{
    return orientation == SourceOrientation::BottomUp ? (height - 1 - outputRow) : outputRow;
}

struct MappedColor {
    int width;
    int height;
    size_t pitch;
    std::vector<uint8_t> bytes;
};

MappedColor makeColorMapped(int width, int height, size_t pitch, PixelFormat format, uint8_t sentinel = 0xE7)
{
    if (pitch == 0) pitch = static_cast<size_t>(width) * 4u;
    MappedColor mapped{ width, height, pitch, std::vector<uint8_t>(pitch * height, sentinel) };
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            Rgba p = rgbaPixel(width, row, col);
            size_t off = static_cast<size_t>(row) * pitch + static_cast<size_t>(col) * 4u;
            if (format == PixelFormat::B8G8R8A8_UNORM) {
                mapped.bytes[off + 0] = p.b;
                mapped.bytes[off + 1] = p.g;
                mapped.bytes[off + 2] = p.r;
            }
            else {
                mapped.bytes[off + 0] = p.r;
                mapped.bytes[off + 1] = p.g;
                mapped.bytes[off + 2] = p.b;
            }
            mapped.bytes[off + 3] = p.a;
        }
    }
    return mapped;
}

struct MappedDp {
    int width;
    int height;
    size_t pitch;
    std::vector<uint8_t> bytes;
};

MappedDp makeDpMapped(int width, int height, size_t pitch, uint8_t sentinel = 0xE7)
{
    if (pitch == 0) pitch = static_cast<size_t>(width) * 4u;
    MappedDp mapped{ width, height, pitch, std::vector<uint8_t>(pitch * height, sentinel) };
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            uint32_t texel = dpTexel(width, row, col);
            size_t off = static_cast<size_t>(row) * pitch + static_cast<size_t>(col) * 4u;
            mapped.bytes[off + 0] = static_cast<uint8_t>(texel & 0xFF);
            mapped.bytes[off + 1] = static_cast<uint8_t>((texel >> 8) & 0xFF);
            mapped.bytes[off + 2] = static_cast<uint8_t>((texel >> 16) & 0xFF);
            mapped.bytes[off + 3] = static_cast<uint8_t>((texel >> 24) & 0xFF);
        }
    }
    return mapped;
}

struct MappedDr {
    int width;
    int height;
    size_t pitch;
    std::vector<uint8_t> bytes;
};

std::vector<uint16_t> standardZPattern(int width, int height)
{
    std::vector<uint16_t> z;
    z.reserve(static_cast<size_t>(width) * height);
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            z.push_back(drPixel(width, row, col).z);
        }
    }
    return z;
}

MappedDr makeDrMapped(int width, int height, size_t pitch, const std::vector<uint16_t>& zPattern, uint8_t sentinel = 0xEE)
{
    if (pitch == 0) pitch = static_cast<size_t>(width) * 8u;
    MappedDr mapped{ width, height, pitch, std::vector<uint8_t>(pitch * height, sentinel) };
    for (int row = 0; row < height; ++row) {
        for (int col = 0; col < width; ++col) {
            uint16_t z = zPattern[static_cast<size_t>(row * width + col) % zPattern.size()];
            uint16_t values[4] = { 0x7BFF, 0xFBFF, z, 0x1234 };
            size_t off = static_cast<size_t>(row) * pitch + static_cast<size_t>(col) * 8u;
            for (int i = 0; i < 4; ++i) {
                mapped.bytes[off + static_cast<size_t>(i) * 2u] = static_cast<uint8_t>(values[i] & 0xFF);
                mapped.bytes[off + static_cast<size_t>(i) * 2u + 1] = static_cast<uint8_t>((values[i] >> 8) & 0xFF);
            }
        }
    }
    return mapped;
}

ColorInput makeColorInput(const MappedColor& m, PixelFormat format, SourceOrientation orientation,
    PixelFormat resourceFormat = PixelFormat::Unknown, PixelFormat viewFormat = PixelFormat::Unknown)
{
    ColorInput input;
    input.data = m.bytes.data();
    input.byte_length = m.bytes.size();
    input.width = static_cast<uint32_t>(m.width);
    input.height = static_cast<uint32_t>(m.height);
    input.row_pitch = m.pitch;
    input.resource_format = resourceFormat == PixelFormat::Unknown ? format : resourceFormat;
    input.view_format = viewFormat == PixelFormat::Unknown ? format : viewFormat;
    input.subresource = 0;
    input.sample_count = 1;
    input.orientation = orientation;
    return input;
}

DepthInput makeDpInput(const MappedDp& m, SourceOrientation orientation,
    PixelFormat resourceFormat = PixelFormat::D24_UNORM_S8_UINT)
{
    DepthInput input;
    input.data = m.bytes.data();
    input.byte_length = m.bytes.size();
    input.width = static_cast<uint32_t>(m.width);
    input.height = static_cast<uint32_t>(m.height);
    input.row_pitch = m.pitch;
    input.resource_format = resourceFormat;
    input.view_format = PixelFormat::D24_UNORM_S8_UINT;
    input.subresource = 0;
    input.sample_count = 1;
    input.orientation = orientation;
    return input;
}

DepthInput makeDrInput(const MappedDr& m, SourceOrientation orientation)
{
    DepthInput input;
    input.data = m.bytes.data();
    input.byte_length = m.bytes.size();
    input.width = static_cast<uint32_t>(m.width);
    input.height = static_cast<uint32_t>(m.height);
    input.row_pitch = m.pitch;
    input.resource_format = PixelFormat::R16G16B16A16_FLOAT;
    input.view_format = PixelFormat::R16G16B16A16_FLOAT;
    input.subresource = 0;
    input.sample_count = 1;
    input.orientation = orientation;
    return input;
}

std::vector<uint8_t> readFile(const fs::path& path)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    CHECK_MSG(stream.good(), "cannot open file " << path.string());
    std::streamoff size = stream.tellg();
    CHECK_MSG(size >= 0, "cannot size file " << path.string());
    stream.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    if (size > 0) {
        stream.read(reinterpret_cast<char*>(bytes.data()), size);
        CHECK_MSG(stream.good(), "short read from " << path.string());
    }
    return bytes;
}

void checkBytesEqual(const std::vector<uint8_t>& actual, const std::vector<uint8_t>& expected, const std::string& label)
{
    if (actual.size() != expected.size()) {
        std::ostringstream os;
        os << label << ": size mismatch actual=" << actual.size() << " expected=" << expected.size();
        throw TestFailure(os.str());
    }
    for (size_t i = 0; i < actual.size(); ++i) {
        if (actual[i] != expected[i]) {
            std::ostringstream os;
            os << label << ": mismatch at byte " << i << " actual=0x" << std::hex << std::setw(2) << std::setfill('0')
               << static_cast<int>(actual[i]) << " expected=0x" << static_cast<int>(expected[i]);
            throw TestFailure(os.str());
        }
    }
}

fs::path caseDir(const std::string& name)
{
    fs::path dir = gTempRoot / name;
    fs::create_directories(dir);
    return dir;
}

std::string baseName(const fs::path& dir, const std::string& stem = "sample")
{
    return (dir / stem).string();
}

void expectOk(const CaptureResult& result, const std::string& context)
{
    CHECK_MSG(result.ok(), context << ": " << captureErrorName(result.code) << " - " << result.message);
}

void expectError(const CaptureResult& result, CaptureErrorCode code, const std::string& context)
{
    CHECK_MSG(!result.ok(), context << ": expected error " << captureErrorName(code) << " but succeeded");
    CHECK_MSG(result.code == code, context << ": expected " << captureErrorName(code) << " got "
        << captureErrorName(result.code) << " - " << result.message);
    CHECK_MSG(!result.message.empty(), context << ": error message must not be empty");
}

void checkMetadata(const StreamMetadata& m, const std::string& stream, const std::string& sourceType,
    PixelFormat resourceFormat, PixelFormat viewFormat, int width, int height, size_t pitch,
    SourceOrientation orientation)
{
    CHECK_MSG(m.stream == stream, "metadata stream mismatch");
    CHECK_MSG(m.source_type == sourceType, "metadata source_type mismatch: " << m.source_type);
    CHECK_MSG(m.resource_format == pixelFormatName(resourceFormat), "metadata resource_format mismatch");
    CHECK_MSG(m.view_format == pixelFormatName(viewFormat), "metadata view_format mismatch");
    CHECK_MSG(m.width == static_cast<uint32_t>(width) && m.height == static_cast<uint32_t>(height), "metadata dimensions mismatch");
    CHECK_MSG(m.input_pitch == pitch, "metadata input_pitch mismatch");
    CHECK_MSG(m.input_orientation == orientationName(orientation), "metadata input_orientation mismatch");
    if (orientation == SourceOrientation::BottomUp) {
        CHECK_MSG(m.applied_transform == "reverse-rows", "bottom-up must record reverse-rows");
        CHECK_MSG(m.output_origin == "top-left", "bottom-up output origin must be top-left");
        CHECK_MSG(m.validation_status == "verified", "known orientation must be codec-verified");
        CHECK_MSG(m.orientation_confirmation == "configured", "known orientation is configured, not live-confirmed");
    }
    else if (orientation == SourceOrientation::TopDown) {
        CHECK_MSG(m.applied_transform == "none", "top-down must record no transform");
        CHECK_MSG(m.output_origin == "top-left", "top-down output origin must be top-left");
        CHECK_MSG(m.validation_status == "verified", "known orientation must be codec-verified");
        CHECK_MSG(m.orientation_confirmation == "configured", "known orientation is configured, not live-confirmed");
    }
    else {
        CHECK_MSG(m.applied_transform == "none", "unknown orientation must not apply a flip");
        CHECK_MSG(m.output_origin == "unknown", "unknown orientation must not acquire top-left origin");
        CHECK_MSG(m.validation_status == "unverified", "unknown orientation must stay unverified");
        CHECK_MSG(m.orientation_confirmation == "unverified", "unknown orientation must stay unverified");
    }
}

std::vector<uint8_t> expectedBmpPayload(int width, int height, SourceOrientation orientation)
{
    const size_t stride = (static_cast<size_t>(width) * 3u + 3u) & ~static_cast<size_t>(3u);
    std::vector<uint8_t> out(stride * static_cast<size_t>(height), 0);
    for (int y = 0; y < height; ++y) {
        const int sourceRow = SourceRowForOutput(height, orientation, y);
        for (int col = 0; col < width; ++col) {
            Rgba p = rgbaPixel(width, sourceRow, col);
            size_t off = static_cast<size_t>(y) * stride + static_cast<size_t>(col) * 3u;
            out[off + 0] = p.b;
            out[off + 1] = p.g;
            out[off + 2] = p.r;
        }
    }
    return out;
}

std::vector<uint8_t> expectedDpPayload(int width, int height, SourceOrientation orientation)
{
    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(width) * height * 3u);
    for (int y = 0; y < height; ++y) {
        const int sourceRow = SourceRowForOutput(height, orientation, y);
        for (int col = 0; col < width; ++col) {
            uint32_t code = dpTexel(width, sourceRow, col) & 0xFFFFFFu;
            out.push_back(static_cast<uint8_t>(code & 0xFF));
            out.push_back(static_cast<uint8_t>((code >> 8) & 0xFF));
            out.push_back(static_cast<uint8_t>((code >> 16) & 0xFF));
        }
    }
    return out;
}

std::vector<uint8_t> expectedDrPayload(int width, int height, SourceOrientation orientation, const std::vector<uint16_t>& zPattern)
{
    std::vector<uint8_t> out;
    out.reserve(static_cast<size_t>(width) * height * 2u);
    for (int y = 0; y < height; ++y) {
        const int sourceRow = SourceRowForOutput(height, orientation, y);
        for (int col = 0; col < width; ++col) {
            uint16_t z = zPattern[static_cast<size_t>(sourceRow * width + col) % zPattern.size()];
            out.push_back(static_cast<uint8_t>(z & 0xFF));
            out.push_back(static_cast<uint8_t>((z >> 8) & 0xFF));
        }
    }
    return out;
}

bool testHalfFinite(uint16_t bits)
{
    return ((bits >> 10) & 0x1Fu) != 0x1Fu;
}

DepthStats expectedDrStats(const std::vector<uint16_t>& zPattern)
{
    DepthStats stats;
    bool anyFinite = false;
    float minV = 0.0f, maxV = 0.0f;
    for (uint16_t z : zPattern) {
        if (!testHalfFinite(z)) {
            stats.invalid_samples++;
            continue;
        }
        const float v = independent_reader::halfBitsToFloat(z);
        stats.finite_samples++;
        if (!anyFinite) {
            minV = maxV = v;
            anyFinite = true;
        }
        else {
            if (v < minV) minV = v;
            if (v > maxV) maxV = v;
        }
    }
    stats.no_finite_samples = !anyFinite;
    stats.min_value = anyFinite ? static_cast<double>(minV) : 0.0;
    stats.max_value = anyFinite ? static_cast<double>(maxV) : 0.0;
    return stats;
}

void checkClose(double actual, double expected, const std::string& label)
{
    CHECK_MSG(std::fabs(actual - expected) < 1e-5, label << ": actual=" << actual << " expected=" << expected);
}

std::string session12Directory()
{
    if (!gSession12Dir.empty()) return gSession12Dir;
    const char* env = std::getenv("ETS2DC_SESSION12_DIR");
    if (env && *env) return env;
    const char* profile = std::getenv("USERPROFILE");
    if (!profile || !*profile) return {};
    return (fs::path(profile) / "Documents" / "ETS2DataCapture" / "data" / "20261227-000012").string();
}

struct Session12Pair {
    BmpInfo bmp;
    DepthInfo depth;
};

Session12Pair loadSession12Frame2()
{
    std::string dir = session12Directory();
    if (dir.empty()) throw SkipTest{ "session 12 directory unknown" };
    fs::path bmpPath = fs::path(dir) / "capture-0000000002.bmp";
    fs::path depthPath = fs::path(dir) / "capture-0000000002.depth.raw";
    if (!fs::exists(bmpPath) || !fs::exists(depthPath)) {
        throw SkipTest{ "optional session 12 frame 2 fixture not found at " + dir };
    }
    Session12Pair pair;
    std::string error;
    CHECK_MSG(independent_reader::readBmp(bmpPath.string(), pair.bmp, error), error);
    CHECK_MSG(independent_reader::readDepth(depthPath.string(), pair.depth, error), error);
    return pair;
}

struct AlignmentMetrics {
    long long locations = 0;
    long long hits = 0;
    double percent = 0.0;
};

AlignmentMetrics edgeOverlap(const Session12Pair& pair, bool reverseDepthRows)
{
    const BmpInfo& bmp = pair.bmp;
    const DepthInfo& depth = pair.depth;
    CHECK_MSG(bmp.magic == 0x4D42, "session 12 BMP magic is not BM");
    CHECK_MSG(bmp.width == depth.width, "session 12 width mismatch");
    int bmpHeight = bmp.signed_height < 0 ? -bmp.signed_height : bmp.signed_height;
    CHECK_MSG(bmpHeight == depth.height, "session 12 height mismatch");
    CHECK_MSG(depth.magic[0] == 'D' && depth.magic[1] == 'P', "session 12 depth fixture expected DP magic");

    AlignmentMetrics metrics;
    for (int y = 0; y < depth.height; ++y) {
        int depthRow = reverseDepthRows ? (depth.height - 1 - y) : y;
        for (int x = 0; x + 2 < depth.width; ++x) {
            uint32_t d0 = 0, d1 = 0;
            CHECK_MSG(independent_reader::depthDpCode(depth, depthRow, x, d0), "DP decode failed");
            CHECK_MSG(independent_reader::depthDpCode(depth, depthRow, x + 2, d1), "DP decode failed");
            long long delta = static_cast<long long>(d1) - static_cast<long long>(d0);
            if (delta < 0) delta = -delta;
            if (delta > 3000) {
                ++metrics.locations;
                uint8_t c0[3] = { 0, 0, 0 };
                uint8_t c1[3] = { 0, 0, 0 };
                CHECK_MSG(independent_reader::bmpDisplayPixelBgr(bmp, x, y, c0), "BMP decode failed");
                CHECK_MSG(independent_reader::bmpDisplayPixelBgr(bmp, x + 2, y, c1), "BMP decode failed");
                double i0 = (static_cast<double>(c0[0]) + c0[1] + c0[2]) / 3.0;
                double i1 = (static_cast<double>(c1[0]) + c1[1] + c1[2]) / 3.0;
                if (std::fabs(i0 - i1) > 25.0) ++metrics.hits;
            }
        }
    }
    CHECK_MSG(metrics.locations > 0, "no depth edges above 3000 counts in session 12 fixture");
    metrics.percent = 100.0 * static_cast<double>(metrics.hits) / static_cast<double>(metrics.locations);
    return metrics;
}

} // namespace

int main(int argc, char** argv)
{
    std::cout << std::unitbuf;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--golden-dir" && i + 1 < argc) gGoldenDir = argv[++i];
        else if (arg == "--session12-dir" && i + 1 < argc) gSession12Dir = argv[++i];
        else {
            std::cerr << "Unknown argument: " << arg << "\n";
            return 2;
        }
    }
    if (gGoldenDir.empty()) gGoldenDir = fs::path("tests") / "fixtures" / "legacy";
    const std::string stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    gTempRoot = fs::temp_directory_path() / ("ets2dc-m1-tests-" + stamp);
    fs::create_directories(gTempRoot);

    Runner runner;

    // --- Legacy reader fixtures (historical malformed files remain readable/observable). ---
    runner.run("legacy_reader.all_goldens_dimensions_and_magic", [&] {
        for (int width : { 3, 4, 1919 }) {
            std::string w = std::to_string(width);
            BmpInfo bmp;
            DepthInfo dp, dr;
            std::string error;
            CHECK_MSG(independent_reader::readBmp((gGoldenDir / ("bmp_w" + w + "_tight.bmp")).string(), bmp, error), error);
            CHECK_MSG(bmp.magic == 0x4D42 && bmp.width == width && bmp.signed_height == -3, "legacy BMP dimensions/magic");
            CHECK_MSG(independent_reader::readDepth((gGoldenDir / ("dp_w" + w + "_tight.depth.raw")).string(), dp, error), error);
            CHECK_MSG(dp.magic[0] == 'D' && dp.magic[1] == 'P' && dp.width == width && dp.height == 3 && dp.depth_bits == 24, "legacy DP header");
            CHECK_MSG(independent_reader::readDepth((gGoldenDir / ("dr_w" + w + "_tight.depth.raw")).string(), dr, error), error);
            CHECK_MSG(dr.magic[0] == 'D' && dr.magic[1] == 'R' && dr.width == width && dr.height == 3 && dr.depth_bits == 16, "legacy DR header");
        }
    });

    runner.run("legacy_reader.bmp_w4_declared_vs_actual", [&] {
        BmpInfo bmp;
        std::string error;
        CHECK_MSG(independent_reader::readBmp((gGoldenDir / "bmp_w4_tight.bmp").string(), bmp, error), error);
        CHECK_MSG(bmp.declared_image_size == 48 && bmp.actual_payload_size() == 36, "legacy w4 declared/actual payload");
        CHECK_MSG(bmp.declared_file_size == 102 && bmp.actual_file_size == 90, "legacy w4 declared/actual file size");
    });

    runner.run("legacy_reader.dp_dr_headers_explicit_offsets", [&] {
        DepthInfo dp, dr;
        std::string error;
        CHECK_MSG(independent_reader::readDepth((gGoldenDir / "dp_w3_tight.depth.raw").string(), dp, error), error);
        CHECK_MSG(dp.declared_file_size == 55 && dp.actual_file_size == 55 && dp.actual_payload_size() == 27, "legacy DP sizes");
        CHECK_MSG(dp.min_val == 0.0f && dp.max_val == 1.0f && dp.payload_offset == 28, "legacy DP header");
        CHECK_MSG(independent_reader::readDepth((gGoldenDir / "dr_w3_tight.depth.raw").string(), dr, error), error);
        CHECK_MSG(dr.declared_file_size == 46 && dr.actual_file_size == 46 && dr.actual_payload_size() == 18, "legacy DR sizes");
        CHECK_MSG(dr.min_val == 0.0f && dr.max_val == 1.0f && dr.payload_offset == 28, "legacy DR header");
    });

    // --- Color/BMP writer: widths, pitches, formats, orientations. ---
    for (int width : { 3, 4, 1919 }) {
        for (PixelFormat format : { PixelFormat::R8G8B8A8_UNORM, PixelFormat::B8G8R8A8_UNORM }) {
            for (SourceOrientation orientation : { SourceOrientation::TopDown, SourceOrientation::BottomUp }) {
                std::string name = "color.bmp_w" + std::to_string(width) + "_"
                    + (format == PixelFormat::R8G8B8A8_UNORM ? "rgba8_" : "bgra8_")
                    + orientationName(orientation);
                runner.run(name, [&] {
                    fs::path dir = caseDir(name);
                    for (int padded = 0; padded < 2; ++padded) {
                        size_t pitch = static_cast<size_t>(width) * 4u + (padded ? 16u : 0u);
                        MappedColor mapped = makeColorMapped(width, kHeight, pitch, format);
                        ColorInput input = makeColorInput(mapped, format, orientation);
                        ColorOutputInfo info;
                        std::string stem = padded ? "padded" : "tight";
                        CaptureResult result = writeColorBmp(baseName(dir, stem), input, &info);
                        expectOk(result, "writeColorBmp");
                        BmpInfo bmp;
                        std::string error;
                        CHECK_MSG(independent_reader::readBmp((dir / (stem + ".bmp")).string(), bmp, error), error);
                        const uint32_t stride = (static_cast<uint32_t>(width) * 3u + 3u) & ~3u;
                        const uint32_t payloadBytes = stride * static_cast<uint32_t>(kHeight);
                        CHECK_MSG(bmp.magic == 0x4D42 && bmp.pixel_offset == 54, "BMP magic/offset");
                        CHECK_MSG(bmp.width == width && bmp.signed_height == -kHeight, "BMP dimensions/negative height");
                        CHECK_MSG(bmp.planes == 1 && bmp.bits_per_pixel == 24 && bmp.compression == 0, "BMP layout");
                        CHECK_MSG(bmp.declared_image_size == payloadBytes, "BMP img_size must match padded payload");
                        CHECK_MSG(bmp.declared_file_size == 54u + payloadBytes, "BMP size must be 54 + padded payload");
                        CHECK_MSG(bmp.actual_file_size == 54u + payloadBytes && bmp.actual_payload_size() == payloadBytes, "BMP actual size");
                        checkBytesEqual(bmp.payload, expectedBmpPayload(width, kHeight, orientation), "BMP BGR padded payload");
                        // Explicit corner/middle pixel checks via standard display-order decode.
                        const int checkCols[3] = { 0, width / 2, width - 1 };
                        for (int y : { 0, 1, kHeight - 1 }) {
                            for (int col : checkCols) {
                                uint8_t bgr[3] = { 0, 0, 0 };
                                CHECK_MSG(independent_reader::bmpDisplayPixelBgr(bmp, col, y, bgr), "BMP display decode");
                                const int sourceRow = SourceRowForOutput(kHeight, orientation, y);
                                Rgba expected = rgbaPixel(width, sourceRow, col);
                                CHECK_MSG(bgr[0] == expected.b && bgr[1] == expected.g && bgr[2] == expected.r,
                                    "BMP corner/channel mismatch at (" << col << "," << y << ")");
                            }
                        }
                        checkMetadata(info.metadata, "color",
                            format == PixelFormat::B8G8R8A8_UNORM ? "B8G8R8A8_UNORM" : "R8G8B8A8_UNORM",
                            format, format, width, kHeight, pitch, orientation);
                        CHECK_MSG(info.row_stride == stride, "color metadata row_stride");
                        CHECK_MSG(info.payload_bytes == payloadBytes, "color metadata payload_bytes");
                    }
                });
            }
        }
    }

    runner.run("color.typeless_resource_supported", [&] {
        fs::path dir = caseDir("color_typeless");
        MappedColor mapped = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorInput input = makeColorInput(mapped, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown,
            PixelFormat::R8G8B8A8_TYPELESS, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo info;
        expectOk(writeColorBmp(baseName(dir), input, &info), "typeless color resource");
        CHECK_MSG(info.metadata.source_type == "R8G8B8A8_UNORM" && info.metadata.resource_format == "R8G8B8A8_TYPELESS"
            && info.metadata.view_format == "R8G8B8A8_UNORM", "typeless color metadata");
    });

    // --- DP writer: widths, pitches, orientations, D24 validation. ---
    for (int width : { 3, 4, 1919 }) {
        for (SourceOrientation orientation : { SourceOrientation::TopDown, SourceOrientation::BottomUp }) {
            std::string name = "depth.dp_w" + std::to_string(width) + "_" + orientationName(orientation);
            runner.run(name, [&] {
                fs::path dir = caseDir(name);
                for (int padded = 0; padded < 2; ++padded) {
                    size_t pitch = static_cast<size_t>(width) * 4u + (padded ? 16u : 0u);
                    MappedDp mapped = makeDpMapped(width, kHeight, pitch);
                    DepthInput input = makeDpInput(mapped, orientation);
                    DepthOutputInfo info;
                    std::string stem = padded ? "padded" : "tight";
                    expectOk(writeDepthDp(baseName(dir, stem), input, &info), "writeDepthDp");
                    DepthInfo depth;
                    std::string error;
                    CHECK_MSG(independent_reader::readDepth((dir / (stem + ".depth.raw")).string(), depth, error), error);
                    const uint32_t payloadBytes = static_cast<uint32_t>(width * kHeight * 3);
                    CHECK_MSG(depth.magic[0] == 'D' && depth.magic[1] == 'P', "DP magic");
                    CHECK_MSG(depth.width == width && depth.height == kHeight, "DP dimensions");
                    CHECK_MSG(depth.depth_bits == 24 && depth.payload_offset == 28, "DP header fields");
                    CHECK_MSG(depth.declared_file_size == 28u + payloadBytes && depth.actual_file_size == 28u + payloadBytes, "DP file size");
                    CHECK_MSG(depth.actual_payload_size() == payloadBytes, "DP payload size");
                    CHECK_MSG(depth.min_val == 0.0f && depth.max_val == 1.0f, "DP normalized extrema");
                    checkBytesEqual(depth.payload, expectedDpPayload(width, kHeight, orientation), "DP payload");
                    for (int y : { 0, 1, kHeight - 1 }) {
                        for (int col : { 0, width / 2, width - 1 }) {
                            uint32_t code = 0;
                            CHECK_MSG(independent_reader::depthDpCode(depth, y, col, code), "DP decode");
                            const int sourceRow = SourceRowForOutput(kHeight, orientation, y);
                            CHECK_MSG(code == (dpTexel(width, sourceRow, col) & 0xFFFFFFu),
                                "DP code/row mismatch at (" << col << "," << y << ")");
                        }
                    }
                    checkMetadata(info.metadata, "depth", "DP", PixelFormat::D24_UNORM_S8_UINT,
                        PixelFormat::D24_UNORM_S8_UINT, width, kHeight, pitch, orientation);
                    CHECK_MSG(info.stats.finite_samples == static_cast<uint64_t>(width) * kHeight && info.stats.invalid_samples == 0,
                        "DP sample counts");
                    CHECK_MSG(!info.stats.no_finite_samples, "DP has finite samples");
                    checkClose(info.stats.min_value, 0.0, "DP stats min");
                    checkClose(info.stats.max_value, 1.0, "DP stats max");
                    CHECK_MSG(info.payload_bytes == payloadBytes, "DP metadata payload_bytes");
                }
            });
        }
    }

    runner.run("depth.dp_typeless_resource_supported", [&] {
        fs::path dir = caseDir("dp_typeless");
        MappedDp mapped = makeDpMapped(4, kHeight, 0);
        DepthInput input = makeDpInput(mapped, SourceOrientation::TopDown, PixelFormat::R24G8_TYPELESS);
        DepthOutputInfo info;
        expectOk(writeDepthDp(baseName(dir), input, &info), "typeless DP resource");
        CHECK_MSG(info.metadata.source_type == "DP" && info.metadata.resource_format == "R24G8_TYPELESS"
            && info.metadata.view_format == "D24_UNORM_S8_UINT", "typeless DP metadata");
    });

    // --- DR writer: widths, pitches, orientations, finite extrema. ---
    for (int width : { 3, 4, 1919 }) {
        for (SourceOrientation orientation : { SourceOrientation::TopDown, SourceOrientation::BottomUp }) {
            std::string name = "depth.dr_w" + std::to_string(width) + "_" + orientationName(orientation);
            runner.run(name, [&] {
                fs::path dir = caseDir(name);
                const std::vector<uint16_t> zPattern = standardZPattern(width, kHeight);
                const DepthStats expectedStats = expectedDrStats(zPattern);
                for (int padded = 0; padded < 2; ++padded) {
                    size_t pitch = static_cast<size_t>(width) * 8u + (padded ? 16u : 0u);
                    MappedDr mapped = makeDrMapped(width, kHeight, pitch, zPattern);
                    DepthInput input = makeDrInput(mapped, orientation);
                    DepthOutputInfo info;
                    std::string stem = padded ? "padded" : "tight";
                    expectOk(writeDepthDr(baseName(dir, stem), input, &info), "writeDepthDr");
                    DepthInfo depth;
                    std::string error;
                    CHECK_MSG(independent_reader::readDepth((dir / (stem + ".depth.raw")).string(), depth, error), error);
                    const uint32_t payloadBytes = static_cast<uint32_t>(width * kHeight * 2);
                    CHECK_MSG(depth.magic[0] == 'D' && depth.magic[1] == 'R', "DR magic");
                    CHECK_MSG(depth.width == width && depth.height == kHeight, "DR dimensions");
                    CHECK_MSG(depth.depth_bits == 16 && depth.payload_offset == 28, "DR header fields");
                    CHECK_MSG(depth.declared_file_size == 28u + payloadBytes && depth.actual_file_size == 28u + payloadBytes, "DR file size");
                    CHECK_MSG(depth.actual_payload_size() == payloadBytes, "DR payload size");
                    checkBytesEqual(depth.payload, expectedDrPayload(width, kHeight, orientation, zPattern), "DR payload");
                    for (int y : { 0, 1, kHeight - 1 }) {
                        for (int col : { 0, width / 2, width - 1 }) {
                            uint16_t bits = 0;
                            CHECK_MSG(independent_reader::depthDrHalfBits(depth, y, col, bits), "DR decode");
                            const int sourceRow = SourceRowForOutput(kHeight, orientation, y);
                            const uint16_t expectedZ = zPattern[static_cast<size_t>(sourceRow * width + col) % zPattern.size()];
                            CHECK_MSG(bits == expectedZ, "DR z bit mismatch at (" << col << "," << y << ")");
                            CHECK_MSG(bits != 0x7BFF && bits != 0xFBFF && bits != 0x1234, "DR neighbor channel leaked");
                        }
                    }
                    checkClose(depth.min_val, expectedStats.min_value, "DR header min");
                    checkClose(depth.max_val, expectedStats.max_value, "DR header max");
                    checkMetadata(info.metadata, "depth", "DR", PixelFormat::R16G16B16A16_FLOAT,
                        PixelFormat::R16G16B16A16_FLOAT, width, kHeight, pitch, orientation);
                    CHECK_MSG(info.stats.finite_samples == expectedStats.finite_samples
                        && info.stats.invalid_samples == expectedStats.invalid_samples
                        && info.stats.no_finite_samples == expectedStats.no_finite_samples, "DR stats counts");
                    checkClose(info.stats.min_value, expectedStats.min_value, "DR stats min");
                    checkClose(info.stats.max_value, expectedStats.max_value, "DR stats max");
                    CHECK_MSG(info.payload_bytes == payloadBytes, "DR metadata payload_bytes");
                }
            });
        }
    }

    auto runDrSpecial = [&](const std::string& name, const std::vector<uint16_t>& zCycle,
        double expectedMin, double expectedMax, uint64_t expectedFinite, uint64_t expectedInvalid) {
        runner.run(name, [&] {
            fs::path dir = caseDir(name);
            const int width = 3;
            std::vector<uint16_t> zPattern;
            zPattern.reserve(static_cast<size_t>(width) * kHeight);
            for (int i = 0; i < width * kHeight; ++i) zPattern.push_back(zCycle[i % zCycle.size()]);
            MappedDr mapped = makeDrMapped(width, kHeight, 0, zPattern);
            DepthInput input = makeDrInput(mapped, SourceOrientation::TopDown);
            DepthOutputInfo info;
            expectOk(writeDepthDr(baseName(dir), input, &info), "writeDepthDr special");
            DepthInfo depth;
            std::string error;
            CHECK_MSG(independent_reader::readDepth((dir / "sample.depth.raw").string(), depth, error), error);
            checkClose(depth.min_val, expectedMin, "DR special header min");
            checkClose(depth.max_val, expectedMax, "DR special header max");
            checkClose(info.stats.min_value, expectedMin, "DR special stats min");
            checkClose(info.stats.max_value, expectedMax, "DR special stats max");
            CHECK_MSG(info.stats.finite_samples == expectedFinite && info.stats.invalid_samples == expectedInvalid,
                "DR special finite/invalid counts");
            CHECK_MSG(!info.stats.no_finite_samples, "DR special has finite samples");
            checkBytesEqual(depth.payload, expectedDrPayload(width, kHeight, SourceOrientation::TopDown, zPattern), "DR special payload");
        });
    };

    runDrSpecial("depth.dr_extrema_above_one", { 0x4000, 0x4200, 0x4400 }, 2.0, 4.0, 9, 0);
    runDrSpecial("depth.dr_extrema_below_zero", { 0xBC00, 0xC000, 0xC200 }, -3.0, -1.0, 9, 0);
    runDrSpecial("depth.dr_extrema_constant", { 0x3800 }, 0.5, 0.5, 9, 0);
    runDrSpecial("depth.dr_mixed_nan_infinity",
        { 0xC000, 0x7E00, 0x7C00, 0x4200, 0xFC00, 0x3800, 0xBC00, 0x7E00, 0x7C00 },
        -2.0, 3.0, 4, 5);

    runner.run("depth.dr_no_finite_samples_rejected", [&] {
        fs::path dir = caseDir("dr_no_finite");
        std::vector<uint16_t> zPattern = { 0x7E00, 0x7C00, 0xFC00 };
        MappedDr mapped = makeDrMapped(3, kHeight, 0, zPattern);
        DepthInput input = makeDrInput(mapped, SourceOrientation::TopDown);
        DepthOutputInfo info;
        CaptureResult result = writeDepthDr(baseName(dir), input, &info);
        expectError(result, CaptureErrorCode::NoFiniteSamples, "all NaN/Inf DR");
        CHECK_MSG(!fs::exists(dir / "sample.depth.raw"), "no DR file should be emitted for no-finite-samples");
        CHECK_MSG(info.stats.no_finite_samples, "metadata must flag no_finite_samples");
        CHECK_MSG(info.stats.finite_samples == 0 && info.stats.invalid_samples == 9, "no finite DR stats counts");
        CHECK_MSG(info.metadata.source_type == "DR", "no finite DR metadata source_type");
    });

    // --- Unknown orientation stays unverified and never silently gains top-left. ---
    for (const std::string& kind : { "color", "dp", "dr" }) {
        runner.run("orientation.unknown_unverified_" + kind, [&] {
            fs::path dir = caseDir("unknown_" + kind);
            StreamMetadata metadata;
            if (kind == "color") {
                MappedColor mapped = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
                ColorInput input = makeColorInput(mapped, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::Unknown);
                ColorOutputInfo info;
                expectOk(writeColorBmp(baseName(dir), input, &info), "write unknown color");
                metadata = info.metadata;
                BmpInfo bmp;
                std::string error;
                CHECK_MSG(independent_reader::readBmp((dir / "sample.bmp").string(), bmp, error), error);
                checkBytesEqual(bmp.payload, expectedBmpPayload(4, kHeight, SourceOrientation::Unknown), "unknown BMP natural rows");
            }
            else if (kind == "dp") {
                MappedDp mapped = makeDpMapped(4, kHeight, 0);
                DepthInput input = makeDpInput(mapped, SourceOrientation::Unknown);
                DepthOutputInfo info;
                expectOk(writeDepthDp(baseName(dir), input, &info), "write unknown dp");
                metadata = info.metadata;
                DepthInfo depth;
                std::string error;
                CHECK_MSG(independent_reader::readDepth((dir / "sample.depth.raw").string(), depth, error), error);
                checkBytesEqual(depth.payload, expectedDpPayload(4, kHeight, SourceOrientation::Unknown), "unknown DP natural rows");
            }
            else {
                std::vector<uint16_t> zPattern = standardZPattern(4, kHeight);
                MappedDr mapped = makeDrMapped(4, kHeight, 0, zPattern);
                DepthInput input = makeDrInput(mapped, SourceOrientation::Unknown);
                DepthOutputInfo info;
                expectOk(writeDepthDr(baseName(dir), input, &info), "write unknown dr");
                metadata = info.metadata;
                DepthInfo depth;
                std::string error;
                CHECK_MSG(independent_reader::readDepth((dir / "sample.depth.raw").string(), depth, error), error);
                checkBytesEqual(depth.payload, expectedDrPayload(4, kHeight, SourceOrientation::Unknown, zPattern), "unknown DR natural rows");
            }
            CHECK_MSG(metadata.input_orientation == "unknown", "unknown orientation name");
            CHECK_MSG(metadata.applied_transform == "none", "unknown orientation transform must be none");
            CHECK_MSG(metadata.output_origin == "unknown", "unknown orientation origin must not be top-left");
            CHECK_MSG(metadata.validation_status == "unverified", "unknown orientation must be unverified");
            CHECK_MSG(metadata.orientation_confirmation == "unverified", "unknown orientation confirmation must be unverified");
        });
    }

    // --- Boundary / format / I-O errors. ---
    runner.run("boundary.null_pointer", [&] {
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorInput ci = makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown);
        ci.data = nullptr;
        ColorOutputInfo ciOut;
        expectError(analyzeColorInput(ci, ciOut), CaptureErrorCode::InvalidData, "null color");
        MappedDp md = makeDpMapped(4, kHeight, 0);
        DepthInput di = makeDpInput(md, SourceOrientation::TopDown);
        di.data = nullptr;
        DepthOutputInfo doOut;
        expectError(analyzeDepthDpInput(di, doOut), CaptureErrorCode::InvalidData, "null DP");
        MappedDr mr = makeDrMapped(4, kHeight, 0, standardZPattern(4, kHeight));
        DepthInput dri = makeDrInput(mr, SourceOrientation::TopDown);
        dri.data = nullptr;
        expectError(analyzeDepthDrInput(dri, doOut), CaptureErrorCode::InvalidData, "null DR");
    });

    runner.run("boundary.zero_dimensions_and_short_pitch_and_truncation", [&] {
        fs::path dir = caseDir("boundary_geometry");
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorInput ci = makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown);
        ColorOutputInfo cout;
        ColorInput bad = ci; bad.width = 0;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::ZeroDimensions, "color width 0");
        bad = ci; bad.height = 0;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::ZeroDimensions, "color height 0");
        bad = ci; bad.row_pitch = static_cast<size_t>(ci.width * 4u) - 1u;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::PitchTooSmall, "color short pitch");
        bad = ci; bad.byte_length = mc.bytes.size() - 1u;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::TruncatedSpan, "color truncated final row");
        CHECK_MSG(fs::exists(dir) && fs::is_empty(dir), "validation errors must not create output files");

        MappedDp md = makeDpMapped(4, kHeight, 0);
        DepthInput di = makeDpInput(md, SourceOrientation::TopDown);
        DepthOutputInfo dout;
        DepthInput badD = di; badD.row_pitch = static_cast<size_t>(di.width * 4u) - 1u;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::PitchTooSmall, "DP short pitch");
        badD = di; badD.byte_length = md.bytes.size() - 1u;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::TruncatedSpan, "DP truncated final row");
        MappedDr mr = makeDrMapped(4, kHeight, 0, standardZPattern(4, kHeight));
        DepthInput dri = makeDrInput(mr, SourceOrientation::TopDown);
        DepthInput badDr = dri; badDr.row_pitch = static_cast<size_t>(dri.width * 8u) - 1u;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::PitchTooSmall, "DR short pitch");
        badDr = dri; badDr.byte_length = mr.bytes.size() - 1u;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::TruncatedSpan, "DR truncated final row");
    });

    runner.run("view_layout.rtv_dsv_descriptor_mapping", [&] {
        D3D11_TEXTURE2D_DESC resource = {};
        resource.Width = 4;
        resource.Height = 3;
        resource.MipLevels = 3;
        resource.ArraySize = 2;
        resource.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;

        D3D11_RENDER_TARGET_VIEW_DESC rtv = {};
        rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        rtv.Texture2D.MipSlice = 0;
        CapturedView v = DescribeRenderTargetView(rtv, resource);
        CHECK_MSG(v.format == DXGI_FORMAT_R8G8B8A8_UNORM && v.dimension == ViewDimension::Texture2D
            && v.mip_level == 0 && v.array_slice == 0 && v.array_size == 1 && v.subresource == 0,
            "RTV Texture2D mip0 mapping");

        rtv.Texture2D.MipSlice = 1;
        v = DescribeRenderTargetView(rtv, resource);
        CHECK_MSG(v.mip_level == 1 && v.subresource == 1, "RTV Texture2D mip1 subresource");

        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
        rtv.Texture2DArray.MipSlice = 1;
        rtv.Texture2DArray.FirstArraySlice = 1;
        rtv.Texture2DArray.ArraySize = 2;
        v = DescribeRenderTargetView(rtv, resource);
        CHECK_MSG(v.dimension == ViewDimension::Texture2DArray && v.mip_level == 1
            && v.array_slice == 1 && v.array_size == 2 && v.subresource == 4,
            "RTV Texture2DArray mapping");

        rtv.Format = DXGI_FORMAT_UNKNOWN;
        v = DescribeRenderTargetView(rtv, resource);
        CHECK_MSG(v.format == DXGI_FORMAT_R8G8B8A8_TYPELESS, "RTV format fallback");

        rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMS;
        v = DescribeRenderTargetView(rtv, resource);
        CHECK_MSG(v.dimension == ViewDimension::Texture2DMS && v.subresource == 0, "RTV MSAA mapping");

        rtv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY;
        rtv.Texture2DMSArray.FirstArraySlice = 1;
        rtv.Texture2DMSArray.ArraySize = 2;
        v = DescribeRenderTargetView(rtv, resource);
        CHECK_MSG(v.dimension == ViewDimension::Texture2DMSArray && v.array_slice == 1 && v.array_size == 2,
            "RTV MSAA array mapping");

        D3D11_DEPTH_STENCIL_VIEW_DESC dsv = {};
        dsv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        dsv.Texture2D.MipSlice = 0;
        v = DescribeDepthStencilView(dsv, resource);
        CHECK_MSG(v.format == DXGI_FORMAT_D24_UNORM_S8_UINT && v.dimension == ViewDimension::Texture2D
            && v.mip_level == 0 && v.array_slice == 0 && v.array_size == 1 && v.subresource == 0,
            "DSV Texture2D mapping");

        dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
        dsv.Texture2DArray.MipSlice = 2;
        dsv.Texture2DArray.FirstArraySlice = 1;
        dsv.Texture2DArray.ArraySize = 1;
        v = DescribeDepthStencilView(dsv, resource);
        CHECK_MSG(v.dimension == ViewDimension::Texture2DArray && v.mip_level == 2
            && v.array_slice == 1 && v.array_size == 1 && v.subresource == 5,
            "DSV Texture2DArray mapping");

        dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY;
        dsv.Texture2DMSArray.FirstArraySlice = 1;
        dsv.Texture2DMSArray.ArraySize = 2;
        v = DescribeDepthStencilView(dsv, resource);
        CHECK_MSG(v.dimension == ViewDimension::Texture2DMSArray && v.array_slice == 1 && v.array_size == 2,
            "DSV MSAA array mapping");
    });

    runner.run("boundary.unsupported_view_configurations", [&] {
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorInput ci = makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown);
        ColorOutputInfo cout;
        ColorInput bad = ci; bad.view_dimension = ViewDimension::Texture2DArray;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedViewDimension, "color array view");
        bad = ci; bad.view_dimension = ViewDimension::Texture2DMS;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedViewDimension, "color MSAA view");
        bad = ci; bad.view_dimension = ViewDimension::Other;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedViewDimension, "color other view");
        bad = ci; bad.mip_level = 1;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedSubresource, "color mip > 0");
        bad = ci; bad.array_slice = 1;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedSubresource, "color array slice > 0");
        bad = ci; bad.array_size = 2;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedSubresource, "color array size > 1");

        MappedDp md = makeDpMapped(4, kHeight, 0);
        DepthInput di = makeDpInput(md, SourceOrientation::TopDown);
        DepthOutputInfo dout;
        DepthInput badD = di; badD.view_dimension = ViewDimension::Texture2DArray;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::UnsupportedViewDimension, "DP array view");
        badD = di; badD.mip_level = 1;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::UnsupportedSubresource, "DP mip > 0");
        badD = di; badD.array_slice = 1;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::UnsupportedSubresource, "DP array slice > 0");
        badD = di; badD.array_size = 2;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::UnsupportedSubresource, "DP array size > 1");

        MappedDr mr = makeDrMapped(4, kHeight, 0, standardZPattern(4, kHeight));
        DepthInput dri = makeDrInput(mr, SourceOrientation::TopDown);
        DepthInput badDr = dri; badDr.view_dimension = ViewDimension::Texture2DArray;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::UnsupportedViewDimension, "DR array view");
        badDr = dri; badDr.mip_level = 1;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::UnsupportedSubresource, "DR mip > 0");
        badDr = dri; badDr.array_slice = 1;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::UnsupportedSubresource, "DR array slice > 0");
        badDr = dri; badDr.array_size = 2;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::UnsupportedSubresource, "DR array size > 1");
    });

    runner.run("boundary.multisample_subresource_and_formats", [&] {
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorInput ci = makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown);
        ColorOutputInfo cout;
        ColorInput bad = ci; bad.sample_count = 2;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::MultisampleUnsupported, "MSAA color");
        bad = ci; bad.subresource = 1;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedSubresource, "subresource color");
        bad = ci; bad.resource_format = PixelFormat::R16G16B16A16_FLOAT;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedResourceFormat, "unsupported color resource");
        bad = ci; bad.view_format = PixelFormat::R8G8B8A8_TYPELESS;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::UnsupportedViewFormat, "unsupported color view");
        bad = ci; bad.view_format = PixelFormat::B8G8R8A8_UNORM;
        expectError(analyzeColorInput(bad, cout), CaptureErrorCode::FormatMismatch, "color resource/view mismatch");

        MappedDp md = makeDpMapped(4, kHeight, 0);
        DepthInput di = makeDpInput(md, SourceOrientation::TopDown);
        DepthOutputInfo dout;
        DepthInput badD = di; badD.sample_count = 4;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::MultisampleUnsupported, "MSAA DP");
        badD = di; badD.subresource = 2;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::UnsupportedSubresource, "subresource DP");
        badD = di; badD.resource_format = PixelFormat::R16G16B16A16_FLOAT;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::UnsupportedResourceFormat, "unsupported DP resource");
        badD = di; badD.view_format = PixelFormat::R24G8_TYPELESS;
        expectError(analyzeDepthDpInput(badD, dout), CaptureErrorCode::UnsupportedViewFormat, "unsupported DP view");

        MappedDr mr = makeDrMapped(4, kHeight, 0, standardZPattern(4, kHeight));
        DepthInput dri = makeDrInput(mr, SourceOrientation::TopDown);
        DepthInput badDr = dri; badDr.sample_count = 2;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::MultisampleUnsupported, "MSAA DR");
        badDr = dri; badDr.subresource = 1;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::UnsupportedSubresource, "subresource DR");
        badDr = dri; badDr.resource_format = PixelFormat::D24_UNORM_S8_UINT;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::UnsupportedResourceFormat, "unsupported DR resource");
        badDr = dri; badDr.view_format = PixelFormat::D24_UNORM_S8_UINT;
        expectError(analyzeDepthDrInput(badDr, dout), CaptureErrorCode::UnsupportedViewFormat, "unsupported DR view");
    });

    runner.run("boundary.header_overflow_and_io_errors", [&] {
        uint8_t dummy[16] = {};
        ColorInput ci;
        ci.data = dummy; ci.byte_length = 16; ci.width = 0x7FFFFFFFu; ci.height = 2;
        ci.row_pitch = static_cast<size_t>(ci.width) * 4u;
        ci.resource_format = PixelFormat::R8G8B8A8_UNORM; ci.view_format = PixelFormat::R8G8B8A8_UNORM;
        ci.orientation = SourceOrientation::TopDown;
        ColorOutputInfo cout;
        expectError(analyzeColorInput(ci, cout), CaptureErrorCode::HeaderOverflow, "BMP header overflow");

        DepthInput di = makeDpInput(makeDpMapped(4, kHeight, 0), SourceOrientation::TopDown);
        di.width = 0x7FFFFFFFu; di.height = 2; di.row_pitch = static_cast<size_t>(di.width) * 4u;
        di.byte_length = 16; di.data = dummy;
        DepthOutputInfo dout;
        expectError(analyzeDepthDpInput(di, dout), CaptureErrorCode::HeaderOverflow, "DP header overflow");

        DepthInput dri = makeDrInput(makeDrMapped(4, kHeight, 0, standardZPattern(4, kHeight)), SourceOrientation::TopDown);
        dri.width = 0x7FFFFFFFu; dri.height = 2; dri.row_pitch = static_cast<size_t>(dri.width) * 8u;
        dri.byte_length = 16; dri.data = dummy;
        expectError(analyzeDepthDrInput(dri, dout), CaptureErrorCode::HeaderOverflow, "DR header overflow");

        fs::path missingDir = gTempRoot / "does_not_exist" / "out";
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        expectError(writeColorBmp(missingDir.string(), makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown)),
            CaptureErrorCode::IoOpenFailed, "BMP open failure");
        MappedDp md = makeDpMapped(4, kHeight, 0);
        expectError(writeDepthDp(missingDir.string(), makeDpInput(md, SourceOrientation::TopDown)),
            CaptureErrorCode::IoOpenFailed, "DP open failure");
        MappedDr mr = makeDrMapped(4, kHeight, 0, standardZPattern(4, kHeight));
        expectError(writeDepthDr(missingDir.string(), makeDrInput(mr, SourceOrientation::TopDown)),
            CaptureErrorCode::IoOpenFailed, "DR open failure");
        CHECK_MSG(!fs::exists(missingDir), "failed I/O must not create files");
    });

    // --- Session sidecar metadata. ---
    runner.run("sidecar.schema_profiles_and_snapshots", [&] {
        fs::path dir = caseDir("sidecar_basic");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "sidecar reset");
        MappedColor mc = makeColorMapped(3, kHeight, 16, PixelFormat::B8G8R8A8_UNORM);
        ColorOutputInfo ci;
        expectOk(analyzeColorInput(makeColorInput(mc, PixelFormat::B8G8R8A8_UNORM, SourceOrientation::TopDown), ci), "analyze color");
        MappedDp md = makeDpMapped(3, kHeight, 28);
        DepthOutputInfo di;
        expectOk(analyzeDepthDpInput(makeDpInput(md, SourceOrientation::BottomUp), di), "analyze DP");
        expectOk(sidecar.prepareSnapshot("capture-0000000001", &ci.metadata, &di.metadata, &di.stats,
            "capture-0000000001.bmp", "capture-0000000001.depth.raw"), "sidecar prepare");
        CHECK_MSG(fs::exists(sidecar.path()), "sidecar file must be written");

        SidecarDocument doc;
        expectOk(loadSessionSidecar(sidecar.path(), doc), "load sidecar");
        CHECK_MSG(doc.schema == kSessionSidecarSchema && doc.schema_version == kSessionSidecarSchemaVersion, "sidecar schema/version");
        CHECK_MSG(doc.writer_revision == kWriterRevision, "sidecar writer revision");
        CHECK_MSG(doc.profiles.size() == 1 && doc.snapshots.size() == 1, "sidecar profile/snapshot count");
        const SidecarProfile& p = doc.profiles[0];
        CHECK_MSG(p.id == 0 && p.streams.has_color && p.streams.has_depth, "profile streams presence");
        checkMetadata(p.streams.color, "color", "B8G8R8A8_UNORM", PixelFormat::B8G8R8A8_UNORM,
            PixelFormat::B8G8R8A8_UNORM, 3, kHeight, 16, SourceOrientation::TopDown);
        checkMetadata(p.streams.depth, "depth", "DP", PixelFormat::D24_UNORM_S8_UINT,
            PixelFormat::D24_UNORM_S8_UINT, 3, kHeight, 28, SourceOrientation::BottomUp);
        const SidecarSnapshot& s = doc.snapshots[0];
        CHECK_MSG(s.name == "capture-0000000001" && s.profile_id == 0, "snapshot mapping");
        CHECK_MSG(s.color_file == "capture-0000000001.bmp" && s.depth_file == "capture-0000000001.depth.raw", "snapshot files");
        CHECK_MSG(s.has_depth_stats && !s.depth_stats.no_finite_samples
            && s.depth_stats.finite_samples == 9 && s.depth_stats.invalid_samples == 0, "snapshot depth stats");
        checkClose(s.depth_stats.min_value, 0.0, "sidecar stats min");
        checkClose(s.depth_stats.max_value, 1.0, "sidecar stats max");
    });

    runner.run("sidecar.source_change_creates_new_profile", [&] {
        fs::path dir = caseDir("sidecar_source_change");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "sidecar reset");
        MappedColor m3 = makeColorMapped(3, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        MappedColor m4 = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo c3, c4;
        expectOk(analyzeColorInput(makeColorInput(m3, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), c3), "analyze3");
        expectOk(analyzeColorInput(makeColorInput(m4, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), c4), "analyze4");
        expectOk(sidecar.prepareSnapshot("snap1", &c3.metadata, nullptr, nullptr, "snap1.bmp", ""), "snap1");
        expectOk(sidecar.prepareSnapshot("snap2", &c4.metadata, nullptr, nullptr, "snap2.bmp", ""), "snap2");
        expectOk(sidecar.prepareSnapshot("snap3", &c4.metadata, nullptr, nullptr, "snap3.bmp", ""), "snap3");

        SidecarDocument doc;
        expectOk(loadSessionSidecar(sidecar.path(), doc), "load sidecar");
        CHECK_MSG(doc.profiles.size() == 2, "source change must add a profile record");
        CHECK_MSG(doc.profiles[0].id == 0 && doc.profiles[0].streams.color.width == 3, "first profile keeps stale-free width 3");
        CHECK_MSG(doc.profiles[1].id == 1 && doc.profiles[1].streams.color.width == 4, "second profile records width 4");
        CHECK_MSG(doc.snapshots.size() == 3, "all snapshots recorded");
        CHECK_MSG(doc.snapshots[0].profile_id == 0 && doc.snapshots[1].profile_id == 1 && doc.snapshots[2].profile_id == 1,
            "snapshots map to matching profile ids");
    });

    runner.run("sidecar.source_type_change_dp_to_dr_creates_new_profile", [&] {
        fs::path dir = caseDir("sidecar_dp_dr");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "sidecar reset");
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo ci;
        expectOk(analyzeColorInput(makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), ci), "color");
        MappedDp md = makeDpMapped(4, kHeight, 0);
        DepthOutputInfo dp;
        expectOk(analyzeDepthDpInput(makeDpInput(md, SourceOrientation::BottomUp), dp), "dp");
        MappedDr mr = makeDrMapped(4, kHeight, 0, standardZPattern(4, kHeight));
        DepthOutputInfo dr;
        expectOk(analyzeDepthDrInput(makeDrInput(mr, SourceOrientation::Unknown), dr), "dr");
        expectOk(sidecar.prepareSnapshot("snap-dp", &ci.metadata, &dp.metadata, &dp.stats, "snap-dp.bmp", "snap-dp.depth.raw"), "snap dp");
        expectOk(sidecar.prepareSnapshot("snap-dr", &ci.metadata, &dr.metadata, &dr.stats, "snap-dr.bmp", "snap-dr.depth.raw"), "snap dr");
        SidecarDocument doc;
        expectOk(loadSessionSidecar(sidecar.path(), doc), "load sidecar");
        CHECK_MSG(doc.profiles.size() == 2, "DP->DR must start new profile");
        CHECK_MSG(doc.profiles[0].streams.depth.source_type == "DP" && doc.profiles[0].streams.depth.applied_transform == "reverse-rows",
            "DP profile metadata");
        CHECK_MSG(doc.profiles[1].streams.depth.source_type == "DR" && doc.profiles[1].streams.depth.validation_status == "unverified",
            "DR profile metadata must not inherit DP orientation");
        CHECK_MSG(doc.snapshots[0].profile_id == 0 && doc.snapshots[1].profile_id == 1, "DP/DR snapshot profile ids");
    });

    runner.run("sidecar.metadata_write_failure_rolls_back", [&] {
        fs::path dir = caseDir("sidecar_fail");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "sidecar reset");
        fs::create_directories(dir / kSessionSidecarFileName); // make sidecar path a directory to force open failure
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo ci;
        expectOk(analyzeColorInput(makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), ci), "color");
        CaptureResult result = sidecar.prepareSnapshot("snap", &ci.metadata, nullptr, nullptr, "snap.bmp", "");
        expectError(result, CaptureErrorCode::MetadataWriteFailed, "sidecar write failure");
        CHECK_MSG(sidecar.profiles().empty() && sidecar.snapshots().empty(), "failed metadata write must not commit in-memory records");
    });

    runner.run("sidecar.reopen_preserves_existing_metadata", [&] {
        fs::path dir = caseDir("sidecar_reopen");
        MappedColor m3 = makeColorMapped(3, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        MappedColor m4 = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo c3, c4;
        expectOk(analyzeColorInput(makeColorInput(m3, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), c3), "analyze3");
        expectOk(analyzeColorInput(makeColorInput(m4, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), c4), "analyze4");
        {
            SessionSidecar first;
            expectOk(first.reset(dir.u8string()), "first reset");
            expectOk(first.prepareSnapshot("snap1", &c3.metadata, nullptr, nullptr, "snap1.bmp", ""), "first snap");
        }
        // Simulate a process restart / revisiting the same session directory.
        SessionSidecar second;
        expectOk(second.reset(dir.u8string()), "reopen existing sidecar");
        CHECK_MSG(second.profiles().size() == 1 && second.snapshots().size() == 1, "existing metadata loaded on reopen");
        expectOk(second.prepareSnapshot("snap2", &c4.metadata, nullptr, nullptr, "snap2.bmp", ""), "append after reopen");
        expectError(second.prepareSnapshot("snap1", &c4.metadata, nullptr, nullptr, "dup.bmp", ""),
            CaptureErrorCode::DuplicateSnapshotId, "duplicate after reopen");
        SidecarDocument doc;
        expectOk(loadSessionSidecar(second.path(), doc), "load reopened sidecar");
        CHECK_MSG(doc.profiles.size() == 2 && doc.snapshots.size() == 2, "reopen preserved old + appended new records");
        CHECK_MSG(doc.snapshots[0].name == "snap1" && doc.snapshots[0].profile_id == 0, "old snapshot preserved");
        CHECK_MSG(doc.snapshots[1].name == "snap2" && doc.snapshots[1].profile_id == 1, "new snapshot mapped to new profile");
    });

    runner.run("sidecar.revisit_refuses_invalid_or_incompatible_metadata", [&] {
        fs::path malformedDir = caseDir("sidecar_malformed");
        fs::path malformedPath = malformedDir / kSessionSidecarFileName;
        {
            std::ofstream out(malformedPath, std::ios::binary);
            out << "{ not valid sidecar json";
        }
        const std::vector<uint8_t> beforeMalformed = readFile(malformedPath);
        SessionSidecar malformedSidecar;
        CaptureResult badReset = malformedSidecar.reset(malformedDir.u8string());
        CHECK_MSG(!badReset.ok() && badReset.code == CaptureErrorCode::InvalidSidecar,
            "malformed existing sidecar must be refused");
        checkBytesEqual(readFile(malformedPath), beforeMalformed, "malformed sidecar untouched");

        fs::path oldSchemaDir = caseDir("sidecar_old_schema");
        fs::path oldSchemaPath = oldSchemaDir / kSessionSidecarFileName;
        {
            std::ofstream out(oldSchemaPath, std::ios::binary);
            out << "{\"schema\":\"ets2dc.writer-session\",\"schema_version\":1,\"writer_revision\":\"ets2dc-capture-writer/1.0\",\"profiles\":[],\"snapshots\":[]}\n";
        }
        const std::vector<uint8_t> beforeOld = readFile(oldSchemaPath);
        SessionSidecar oldSchemaSidecar;
        CaptureResult oldReset = oldSchemaSidecar.reset(oldSchemaDir.u8string());
        CHECK_MSG(!oldReset.ok() && oldReset.code == CaptureErrorCode::InvalidSidecar,
            "old schema sidecar must be refused");
        checkBytesEqual(readFile(oldSchemaPath), beforeOld, "old schema sidecar untouched");

        fs::path dirPath = caseDir("sidecar_path_is_dir");
        fs::create_directories(dirPath / kSessionSidecarFileName);
        SessionSidecar dirSidecar;
        CaptureResult dirReset = dirSidecar.reset(dirPath.u8string());
        CHECK_MSG(!dirReset.ok() && dirReset.code == CaptureErrorCode::MetadataReadFailed,
            "non-file sidecar path must be refused");
        CHECK_MSG(fs::is_directory(dirPath / kSessionSidecarFileName), "directory path left intact");
    });

    runner.run("sidecar.duplicate_snapshot_id_rejected_across_profile_changes", [&] {
        fs::path dir = caseDir("sidecar_duplicate");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "reset");
        MappedColor m3 = makeColorMapped(3, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        MappedColor m4 = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo c3, c4;
        expectOk(analyzeColorInput(makeColorInput(m3, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), c3), "analyze3");
        expectOk(analyzeColorInput(makeColorInput(m4, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), c4), "analyze4");
        expectOk(sidecar.prepareSnapshot("capture-0000000001", &c3.metadata, nullptr, nullptr,
            "capture-0000000001.bmp", ""), "first snapshot");
        const std::vector<uint8_t> before = readFile(sidecar.path());
        expectError(sidecar.prepareSnapshot("capture-0000000001", &c4.metadata, nullptr, nullptr,
            "capture-0000000001.bmp", ""), CaptureErrorCode::DuplicateSnapshotId,
            "duplicate id with changed profile must be rejected");
        checkBytesEqual(readFile(sidecar.path()), before, "duplicate rejection leaves sidecar unchanged");
        SidecarDocument doc;
        expectOk(loadSessionSidecar(sidecar.path(), doc), "load after duplicate rejection");
        CHECK_MSG(doc.profiles.size() == 1 && doc.snapshots.size() == 1 && doc.snapshots[0].profile_id == 0,
            "no stale profile/snapshot added on duplicate rejection");
        expectOk(sidecar.prepareSnapshot("capture-0000000002", &c4.metadata, nullptr, nullptr,
            "capture-0000000002.bmp", ""), "second unique snapshot");
        expectError(sidecar.prepareSnapshot("capture-0000000001", &c4.metadata, nullptr, nullptr,
            "capture-0000000001.bmp", ""), CaptureErrorCode::DuplicateSnapshotId,
            "duplicate across profiles remains rejected");
        expectOk(loadSessionSidecar(sidecar.path(), doc), "load final sidecar");
        CHECK_MSG(doc.profiles.size() == 2 && doc.snapshots.size() == 2, "unique snapshot opened new profile");
        CHECK_MSG(doc.snapshots[0].profile_id == 0 && doc.profiles[0].streams.color.width == 3,
            "original snapshot still maps to original profile");
        CHECK_MSG(doc.snapshots[1].profile_id == 1 && doc.profiles[1].streams.color.width == 4,
            "new snapshot maps to new profile");
    });

    runner.run("sidecar.many_snapshots_linear_append", [&] {
        fs::path dir = caseDir("sidecar_many");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "reset");
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo ci;
        expectOk(analyzeColorInput(makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), ci), "color");
        constexpr int kSnapshots = 300;
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < kSnapshots; ++i) {
            std::string name = "capture-" + std::to_string(i + 1);
            expectOk(sidecar.prepareSnapshot(name, &ci.metadata, nullptr, nullptr, name + ".bmp", ""), "many snapshot");
        }
        const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        std::cout << "        sidecar " << kSnapshots << " same-profile snapshots: " << elapsedMs << " ms\n";
        CHECK_MSG(elapsedMs < 10000, "300 incremental snapshots exceeded 10s guard: " << elapsedMs << " ms");
        SidecarDocument doc;
        expectOk(loadSessionSidecar(sidecar.path(), doc), "load many sidecar");
        CHECK_MSG(doc.profiles.size() == 1 && doc.snapshots.size() == static_cast<size_t>(kSnapshots),
            "many-snapshot sidecar record counts");
        SessionSidecar reopened;
        expectOk(reopened.reset(dir.u8string()), "reopen many sidecar");
        expectOk(reopened.prepareSnapshot("capture-0000000301", &ci.metadata, nullptr, nullptr,
            "capture-0000000301.bmp", ""), "append 301 after reopen");
        expectOk(loadSessionSidecar(reopened.path(), doc), "reload many sidecar");
        CHECK_MSG(doc.snapshots.size() == static_cast<size_t>(kSnapshots + 1), "append after reopen count");
    });

    runner.run("snapshot.writer_failure_propagation", [&] {
        fs::path dir = caseDir("snapshot_propagation");
        SessionSidecar sidecar;
        MappedColor mc = makeColorMapped(4, kHeight, 0, PixelFormat::R8G8B8A8_UNORM);
        ColorOutputInfo ci;
        expectOk(analyzeColorInput(makeColorInput(mc, PixelFormat::R8G8B8A8_UNORM, SourceOrientation::TopDown), ci), "color");
        MappedDp md = makeDpMapped(4, kHeight, 0);
        DepthOutputInfo di;
        expectOk(analyzeDepthDpInput(makeDpInput(md, SourceOrientation::BottomUp), di), "depth");

        int colorCalls = 0;
        int depthCalls = 0;
        SnapshotSaveHooks okHooks;
        okHooks.saveColor = [&](const std::string&) { colorCalls++; return CaptureResult{}; };
        okHooks.saveDepth = [&](const std::string&) { depthCalls++; return CaptureResult{}; };
        SnapshotWriteReport report;
        CaptureResult result = writeSnapshotOutputs(sidecar, dir.u8string(), baseName(dir, "ok"), "ok",
            &ci.metadata, &di.metadata, &di.stats, okHooks, report);
        expectOk(result, "writeSnapshotOutputs success");
        CHECK_MSG(report.sidecarPrepared && report.colorWritten && report.depthWritten && !report.failed,
            "success report flags");
        CHECK_MSG(colorCalls == 1 && depthCalls == 1, "success hooks called once each");

        SnapshotSaveHooks colorFail;
        colorFail.saveColor = [&](const std::string&) {
            return CaptureResult{ CaptureErrorCode::IoWriteFailed, "simulated color write failure" };
        };
        colorFail.saveDepth = [&](const std::string&) { depthCalls++; return CaptureResult{}; };
        report = SnapshotWriteReport();
        result = writeSnapshotOutputs(sidecar, dir.u8string(), baseName(dir, "colorfail"), "colorfail",
            &ci.metadata, &di.metadata, &di.stats, colorFail, report);
        expectError(result, CaptureErrorCode::IoWriteFailed, "color failure propagated");
        CHECK_MSG(report.failed && report.sidecarPrepared && !report.colorWritten && report.depthWritten,
            "color failure report flags");
        CHECK_MSG(report.failedStages == "color" && report.failedMessage.find("simulated color") != std::string::npos,
            "color failure stage/message");

        SnapshotSaveHooks depthFail;
        depthFail.saveColor = [&](const std::string&) { return CaptureResult{}; };
        depthFail.saveDepth = [&](const std::string&) {
            return CaptureResult{ CaptureErrorCode::IoOpenFailed, "simulated depth open failure" };
        };
        report = SnapshotWriteReport();
        result = writeSnapshotOutputs(sidecar, dir.u8string(), baseName(dir, "depthfail"), "depthfail",
            &ci.metadata, &di.metadata, &di.stats, depthFail, report);
        expectError(result, CaptureErrorCode::IoOpenFailed, "depth failure propagated");
        CHECK_MSG(report.failed && report.colorWritten && !report.depthWritten && report.failedStages == "depth",
            "depth failure report flags/stage");

        fs::path failDir = caseDir("snapshot_sidecar_fail");
        SessionSidecar badSidecar;
        expectOk(badSidecar.reset(failDir.u8string()), "reset sidecar fail dir");
        fs::create_directories(failDir / kSessionSidecarFileName);
        int sidecarFailCalls = 0;
        SnapshotSaveHooks countingHooks;
        countingHooks.saveColor = [&](const std::string&) { sidecarFailCalls++; return CaptureResult{}; };
        countingHooks.saveDepth = [&](const std::string&) { sidecarFailCalls++; return CaptureResult{}; };
        report = SnapshotWriteReport();
        result = writeSnapshotOutputs(badSidecar, failDir.u8string(), baseName(failDir), "snap",
            &ci.metadata, &di.metadata, &di.stats, countingHooks, report);
        expectError(result, CaptureErrorCode::MetadataWriteFailed, "sidecar failure propagated");
        CHECK_MSG(report.failed && !report.sidecarPrepared && report.failedStages == "sidecar"
            && sidecarFailCalls == 0, "sidecar failure must skip writer hooks");
    });

    // --- Marked output / unmarked import profiles. ---
    runner.run("import.marked_output_no_second_flip", [&] {
        fs::path dir = caseDir("import_marked");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "sidecar reset");
        MappedDp md = makeDpMapped(4, kHeight, 32);
        DepthInput input = makeDpInput(md, SourceOrientation::BottomUp);
        DepthOutputInfo info;
        expectOk(analyzeDepthDpInput(input, info), "analyze marked DP");
        expectOk(sidecar.prepareSnapshot("capture-0000000001", nullptr, &info.metadata, &info.stats,
            "", "capture-0000000001.depth.raw"), "prepare marked sidecar");
        expectOk(writeDepthDp(baseName(dir, "capture-0000000001"), input), "write marked DP");

        DepthInfo depth;
        std::string error;
        CHECK_MSG(independent_reader::readDepth((dir / "capture-0000000001.depth.raw").string(), depth, error), error);
        checkBytesEqual(depth.payload, expectedDpPayload(4, kHeight, SourceOrientation::BottomUp), "marked DP already corrected once");

        ImportDecision decision;
        expectOk(resolveImportProfile(sidecar.path(), "capture-0000000001", "depth", "DP", "", decision), "resolve marked import");
        CHECK_MSG(!decision.apply_reverse_rows && decision.transform == "none", "marked output must not be flipped again");
        CHECK_MSG(decision.validation_status == "verified" && decision.profile == "marked-sidecar", "marked decision metadata");
        // Simulate reader handling decision: no second flip, bytes stay as written.
        checkBytesEqual(depth.payload, expectedDpPayload(4, kHeight, SourceOrientation::BottomUp), "second read leaves marked payload unchanged");
    });

    runner.run("import.unmarked_requires_explicit_profile", [&] {
        fs::path missingSidecar = gTempRoot / "unmarked_dir" / kSessionSidecarFileName;
        fs::create_directories(missingSidecar.parent_path());
        ImportDecision decision;
        expectError(resolveImportProfile(missingSidecar.string(), "snap", "depth", "DP", "", decision),
            CaptureErrorCode::ExplicitImportProfileRequired, "unmarked without profile");
        expectOk(resolveImportProfile(missingSidecar.string(), "snap", "depth", "DP", "legacy-inverted-dp", decision),
            "unmarked DP with explicit profile");
        CHECK_MSG(decision.apply_reverse_rows && decision.transform == "reverse-rows" && decision.profile == "legacy-inverted-dp",
            "legacy inverted DP decision");
        expectOk(resolveImportProfile(missingSidecar.string(), "snap", "color", "R8G8B8A8_UNORM", "legacy-upright", decision),
            "unmarked color upright");
        CHECK_MSG(!decision.apply_reverse_rows && decision.transform == "none", "legacy upright decision");
        expectError(resolveImportProfile(missingSidecar.string(), "snap", "depth", "DP", "bogus-profile", decision),
            CaptureErrorCode::InvalidImportProfile, "unknown explicit profile");
        expectError(resolveImportProfile(missingSidecar.string(), "snap", "depth", "DR", "legacy-inverted-dp", decision),
            CaptureErrorCode::ImportProfileMismatch, "DP profile must not apply to DR");
        expectError(resolveImportProfile(missingSidecar.string(), "snap", "color", "R8G8B8A8_UNORM", "legacy-inverted-dp", decision),
            CaptureErrorCode::ImportProfileMismatch, "DP profile must not apply to color");
    });

    runner.run("import.sidecar_errors_and_stream_checks", [&] {
        fs::path dir = caseDir("import_errors");
        SessionSidecar sidecar;
        expectOk(sidecar.reset(dir.u8string()), "sidecar reset");
        MappedDp md = makeDpMapped(4, kHeight, 0);
        DepthOutputInfo di;
        expectOk(analyzeDepthDpInput(makeDpInput(md, SourceOrientation::BottomUp), di), "analyze DP");
        expectOk(sidecar.prepareSnapshot("known-snap", nullptr, &di.metadata, &di.stats, "", "known-snap.depth.raw"), "prepare");
        ImportDecision decision;
        expectError(resolveImportProfile(sidecar.path(), "unknown-snap", "depth", "DP", "", decision),
            CaptureErrorCode::SnapshotNotInSidecar, "missing snapshot in sidecar");
        expectError(resolveImportProfile(sidecar.path(), "known-snap", "color", "R8G8B8A8_UNORM", "", decision),
            CaptureErrorCode::StreamNotInSidecar, "stream absent from sidecar profile");
        expectError(resolveImportProfile(sidecar.path(), "known-snap", "depth", "DR", "", decision),
            CaptureErrorCode::ImportProfileMismatch, "marked source_type mismatch");

        fs::path badPath = dir / "bad.json";
        {
            std::ofstream out(badPath);
            out << "{ not valid json";
        }
        SidecarDocument doc;
        expectError(loadSessionSidecar(badPath.string(), doc), CaptureErrorCode::InvalidSidecar, "malformed sidecar JSON");
        expectError(loadSessionSidecar((dir / "missing.json").string(), doc), CaptureErrorCode::MetadataReadFailed, "missing sidecar file");
    });

    runner.run("orientation.parse_values", [&] {
        SourceOrientation o = SourceOrientation::Unknown;
        CHECK_MSG(parseSourceOrientation("top-down", o) && o == SourceOrientation::TopDown, "parse top-down");
        CHECK_MSG(parseSourceOrientation("TOP-DOWN", o) && o == SourceOrientation::TopDown, "parse case-insensitive top-down");
        CHECK_MSG(parseSourceOrientation("bottom-up", o) && o == SourceOrientation::BottomUp, "parse bottom-up");
        CHECK_MSG(parseSourceOrientation("unknown", o) && o == SourceOrientation::Unknown, "parse unknown");
        CHECK_MSG(!parseSourceOrientation("sideways", o), "reject invalid orientation value");
    });

    // --- Read-only historical session 12 comparison and unmarked import requirement. ---
    runner.run("integration.session12_frame2_orientation", [&] {
        Session12Pair pair = loadSession12Frame2();
        AlignmentMetrics stored = edgeOverlap(pair, false);
        AlignmentMetrics reversed = edgeOverlap(pair, true);
        std::cout << std::fixed << std::setprecision(4)
                  << "        session 12 frame 2 edge overlap: stored=" << stored.percent
                  << "% reversed=" << reversed.percent << "%\n";
        CHECK_MSG(reversed.percent > stored.percent + 50.0, "reversed DP rows should improve alignment over stored rows");
        CHECK_MSG(std::fabs(stored.percent - 6.7327) < 0.1, "stored alignment drift: " << stored.percent);
        CHECK_MSG(std::fabs(reversed.percent - 73.1202) < 0.1, "reversed alignment drift: " << reversed.percent);
    });

    runner.run("integration.session12_unmarked_requires_explicit_profile", [&] {
        std::string dir = session12Directory();
        if (dir.empty()) throw SkipTest{ "session 12 directory unknown" };
        fs::path sidecarPath = fs::path(dir) / kSessionSidecarFileName;
        if (!fs::exists(fs::path(dir) / "capture-0000000002.bmp") || !fs::exists(fs::path(dir) / "capture-0000000002.depth.raw")) {
            throw SkipTest{ "optional session 12 frame 2 fixture not found at " + dir };
        }
        if (fs::exists(sidecarPath)) {
            throw SkipTest{ "session 12 fixture is marked; unmarked import assertion not applicable" };
        }
        ImportDecision decision;
        expectError(resolveImportProfile(sidecarPath.string(), "capture-0000000002", "depth", "DP", "", decision),
            CaptureErrorCode::ExplicitImportProfileRequired, "session 12 unmarked DP without profile");
        expectOk(resolveImportProfile(sidecarPath.string(), "capture-0000000002", "depth", "DP", "legacy-inverted-dp", decision),
            "session 12 explicit inverted DP profile");
        CHECK_MSG(decision.apply_reverse_rows, "session 12 explicit profile must reverse rows");
    });

    std::cout << "\nSummary: passed=" << runner.passed
              << " skipped=" << runner.skipped
              << " failed=" << runner.failed << "\n";
    if (runner.failed != 0) {
        for (const std::string& failure : runner.failures) {
            std::cout << "FAILURE: " << failure << "\n";
        }
        return 1;
    }
    std::error_code cleanupError;
    fs::remove_all(gTempRoot, cleanupError);
    return 0;
}
