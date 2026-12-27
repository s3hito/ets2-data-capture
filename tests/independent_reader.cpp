#include "independent_reader.h"

#include <cstring>
#include <fstream>

namespace independent_reader {
namespace {

bool readWholeFile(const std::string& path, std::vector<uint8_t>& bytes, std::string& error)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        error = "cannot open " + path;
        return false;
    }
    std::streamoff size = stream.tellg();
    if (size < 0) {
        error = "cannot determine size of " + path;
        return false;
    }
    stream.seekg(0, std::ios::beg);
    bytes.resize(static_cast<size_t>(size));
    if (size > 0) {
        stream.read(reinterpret_cast<char*>(bytes.data()), size);
        if (!stream) {
            error = "short read from " + path;
            return false;
        }
    }
    return true;
}

uint16_t readU16(const std::vector<uint8_t>& bytes, size_t offset)
{
    return static_cast<uint16_t>(bytes[offset] | (static_cast<uint16_t>(bytes[offset + 1]) << 8));
}

uint32_t readU32(const std::vector<uint8_t>& bytes, size_t offset)
{
    return static_cast<uint32_t>(bytes[offset])
        | (static_cast<uint32_t>(bytes[offset + 1]) << 8)
        | (static_cast<uint32_t>(bytes[offset + 2]) << 16)
        | (static_cast<uint32_t>(bytes[offset + 3]) << 24);
}

int32_t readI32(const std::vector<uint8_t>& bytes, size_t offset)
{
    return static_cast<int32_t>(readU32(bytes, offset));
}

float readF32(const std::vector<uint8_t>& bytes, size_t offset)
{
    uint32_t bits = readU32(bytes, offset);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace

bool readBmp(const std::string& path, BmpInfo& out, std::string& error)
{
    out = BmpInfo();
    std::vector<uint8_t> bytes;
    if (!readWholeFile(path, bytes, error)) {
        return false;
    }
    if (bytes.size() < 54) {
        error = "BMP shorter than 54-byte header: " + path;
        return false;
    }

    out.magic = readU16(bytes, 0);
    out.declared_file_size = readU32(bytes, 2);
    out.reserved = readU32(bytes, 6);
    out.pixel_offset = readU32(bytes, 10);
    out.info_header_size = readU32(bytes, 14);
    out.width = readI32(bytes, 18);
    out.signed_height = readI32(bytes, 22);
    out.planes = readU16(bytes, 26);
    out.bits_per_pixel = readU16(bytes, 28);
    out.compression = readU32(bytes, 30);
    out.declared_image_size = readU32(bytes, 34);
    out.x_pixels_per_meter = readI32(bytes, 38);
    out.y_pixels_per_meter = readI32(bytes, 42);
    out.colors_used = readU32(bytes, 46);
    out.important_colors = readU32(bytes, 50);
    out.actual_file_size = static_cast<uint32_t>(bytes.size());

    if (out.pixel_offset <= bytes.size()) {
        out.payload.assign(bytes.begin() + out.pixel_offset, bytes.end());
    }
    else {
        out.payload.clear();
    }
    return true;
}

bool readDepth(const std::string& path, DepthInfo& out, std::string& error)
{
    out = DepthInfo();
    std::vector<uint8_t> bytes;
    if (!readWholeFile(path, bytes, error)) {
        return false;
    }
    if (bytes.size() < 28) {
        error = "depth file shorter than 28-byte header: " + path;
        return false;
    }

    out.magic[0] = static_cast<char>(bytes[0]);
    out.magic[1] = static_cast<char>(bytes[1]);
    out.declared_file_size = readU32(bytes, 2);
    out.width = readI32(bytes, 6);
    out.height = readI32(bytes, 10);
    out.min_val = readF32(bytes, 14);
    out.max_val = readF32(bytes, 18);
    out.depth_bits = readU16(bytes, 22);
    out.payload_offset = readI32(bytes, 24);
    out.actual_file_size = static_cast<uint32_t>(bytes.size());

    if (out.payload_offset >= 0 && static_cast<size_t>(out.payload_offset) <= bytes.size()) {
        out.payload.assign(bytes.begin() + out.payload_offset, bytes.end());
    }
    else {
        out.payload.clear();
    }
    return true;
}

uint32_t bmpStandardRowStride(const BmpInfo& bmp)
{
    if (bmp.width <= 0 || bmp.bits_per_pixel == 0) {
        return 0;
    }
    uint32_t rowBytes = static_cast<uint32_t>(bmp.width) * (bmp.bits_per_pixel / 8u);
    return (rowBytes + 3u) & ~3u;
}

bool bmpDisplayPixelBgr(const BmpInfo& bmp, int x, int y, uint8_t outBgr[3])
{
    if (bmp.width <= 0 || bmp.signed_height == 0 || bmp.bits_per_pixel != 24 || bmp.compression != 0) {
        return false;
    }
    int height = bmp.signed_height < 0 ? -bmp.signed_height : bmp.signed_height;
    if (x < 0 || y < 0 || x >= bmp.width || y >= height) {
        return false;
    }
    int storedRow = bmp.signed_height < 0 ? y : (height - 1 - y);
    uint32_t stride = bmpStandardRowStride(bmp);
    size_t offset = static_cast<size_t>(storedRow) * stride + static_cast<size_t>(x) * 3u;
    if (offset + 3u > bmp.payload.size()) {
        return false;
    }
    outBgr[0] = bmp.payload[offset + 0];
    outBgr[1] = bmp.payload[offset + 1];
    outBgr[2] = bmp.payload[offset + 2];
    return true;
}

bool depthDpCode(const DepthInfo& depth, int row, int col, uint32_t& outCode)
{
    if (depth.width <= 0 || depth.height <= 0 || row < 0 || col < 0 || row >= depth.height || col >= depth.width) {
        return false;
    }
    size_t offset = (static_cast<size_t>(row) * depth.width + col) * 3u;
    if (offset + 3u > depth.payload.size()) {
        return false;
    }
    outCode = static_cast<uint32_t>(depth.payload[offset])
        | (static_cast<uint32_t>(depth.payload[offset + 1]) << 8)
        | (static_cast<uint32_t>(depth.payload[offset + 2]) << 16);
    return true;
}

bool depthDrHalfBits(const DepthInfo& depth, int row, int col, uint16_t& outBits)
{
    if (depth.width <= 0 || depth.height <= 0 || row < 0 || col < 0 || row >= depth.height || col >= depth.width) {
        return false;
    }
    size_t offset = (static_cast<size_t>(row) * depth.width + col) * 2u;
    if (offset + 2u > depth.payload.size()) {
        return false;
    }
    outBits = static_cast<uint16_t>(depth.payload[offset] | (static_cast<uint16_t>(depth.payload[offset + 1]) << 8));
    return true;
}

float halfBitsToFloat(uint16_t bits)
{
    uint32_t sign = (bits >> 15) & 1u;
    uint32_t exponent = (bits >> 10) & 0x1Fu;
    uint32_t mantissa = bits & 0x3FFu;
    uint32_t result = 0;

    if (exponent == 0) {
        if (mantissa == 0) {
            result = sign << 31;
        }
        else {
            exponent = 127 - 14;
            while ((mantissa & 0x400u) == 0) {
                mantissa <<= 1;
                exponent--;
            }
            mantissa &= 0x3FFu;
            result = (sign << 31) | (exponent << 23) | (mantissa << 13);
        }
    }
    else if (exponent == 0x1F) {
        result = (sign << 31) | 0x7F800000u | (mantissa << 13);
    }
    else {
        result = (sign << 31) | ((exponent + (127 - 15)) << 23) | (mantissa << 13);
    }

    float value = 0.0f;
    std::memcpy(&value, &result, sizeof(value));
    return value;
}

} // namespace independent_reader
