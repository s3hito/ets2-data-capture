#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace independent_reader {

// Independent legacy readers: every field is decoded from explicit little-endian
// byte offsets. No production header, struct or row helper is included here.
struct BmpInfo {
    uint16_t magic = 0;
    uint32_t declared_file_size = 0;
    uint32_t reserved = 0;
    uint32_t pixel_offset = 0;
    uint32_t info_header_size = 0;
    int32_t width = 0;
    int32_t signed_height = 0;
    uint16_t planes = 0;
    uint16_t bits_per_pixel = 0;
    uint32_t compression = 0;
    uint32_t declared_image_size = 0;
    uint32_t x_pixels_per_meter = 0;
    uint32_t y_pixels_per_meter = 0;
    uint32_t colors_used = 0;
    uint32_t important_colors = 0;
    uint32_t actual_file_size = 0;
    std::vector<uint8_t> payload;

    uint32_t actual_payload_size() const { return static_cast<uint32_t>(payload.size()); }
};

struct DepthInfo {
    char magic[2] = { 0, 0 };
    uint32_t declared_file_size = 0;
    int32_t width = 0;
    int32_t height = 0;
    float min_val = 0.0f;
    float max_val = 0.0f;
    uint16_t depth_bits = 0;
    int32_t payload_offset = 0;
    uint32_t actual_file_size = 0;
    std::vector<uint8_t> payload;

    uint32_t actual_payload_size() const { return static_cast<uint32_t>(payload.size()); }
};

bool readBmp(const std::string& path, BmpInfo& out, std::string& error);
bool readDepth(const std::string& path, DepthInfo& out, std::string& error);

uint32_t bmpStandardRowStride(const BmpInfo& bmp);
bool bmpDisplayPixelBgr(const BmpInfo& bmp, int x, int y, uint8_t outBgr[3]);

bool depthDpCode(const DepthInfo& depth, int row, int col, uint32_t& outCode);
bool depthDrHalfBits(const DepthInfo& depth, int row, int col, uint16_t& outBits);

float halfBitsToFloat(uint16_t bits);

} // namespace independent_reader
