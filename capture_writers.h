#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include "half.hpp"

#pragma pack(2)
/// <summary>
/// Screenshot header
/// This BMP head comes from
/// https://github.com/philkr/gamehook
/// </summary>
struct BMHead {
	char magic[2] = { 'B', 'M' };
	int size;
	int _reserved = 0;
	int offset = 0x36;
	int hsize = 40;
	int width, height;
	short planes = 1;
	short depth = 24;
	int compression = 0;
	int img_size = 0;
	int rx = 0x03C3,
		ry = 0x03C3;
	int ncol = 0,
		nimpcol = 0;
	BMHead(int W, int H) :width(W), height(-H) {
		int stride = (3 * W + 3) & ~3;
		img_size = stride * H;
		size = img_size + sizeof(BMHead);
	}
};

/// <summary>
/// Depth file Header
/// </summary>
struct DEPTHHead {
	char magic[2] = { 'D', 'P' };
	int size;
	int width;
	int height;
	float min_val;
	float max_val;
	short depth;
	int offset = 28;

	DEPTHHead(int W, int H, bool real_depth) : width(W), height(H), min_val(1.0f), max_val(0.0f)
	{
		int data_size = width * height * (real_depth ? 2 : 3);
		size = data_size + sizeof(DEPTHHead);
		depth = (real_depth ? 16 : 24);
		magic[1] = (real_depth ? 'R' : 'P');
	}
};

struct RealDepthData
{
	half_float::half x;
	half_float::half y;
	half_float::half z;
	half_float::half a;
};
#pragma pack()

namespace ets2dc_capture {

constexpr const char* kWriterRevision = "ets2dc-capture-writer/1.0";
constexpr const char* kSessionSidecarFileName = "writer-session.json";
constexpr const char* kSessionSidecarSchema = "ets2dc.writer-session";
constexpr int kSessionSidecarSchemaVersion = 2;

enum class SourceOrientation {
	TopDown,
	BottomUp,
	Unknown
};

enum class ViewDimension {
	Texture2D,
	Texture2DArray,
	Texture2DMS,
	Texture2DMSArray,
	Other
};

enum class PixelFormat {
	Unknown,
	R8G8B8A8_UNORM,
	B8G8R8A8_UNORM,
	R8G8B8A8_TYPELESS,
	B8G8R8A8_TYPELESS,
	D24_UNORM_S8_UINT,
	R24G8_TYPELESS,
	R16G16B16A16_FLOAT
};

enum class CaptureErrorCode {
	Ok = 0,
	InvalidData,
	ZeroDimensions,
	DimensionOverflow,
	HeaderOverflow,
	PitchTooSmall,
	TruncatedSpan,
	UnsupportedResourceFormat,
	UnsupportedViewFormat,
	UnsupportedViewDimension,
	FormatMismatch,
	MultisampleUnsupported,
	UnsupportedSubresource,
	NoFiniteSamples,
	IoOpenFailed,
	IoWriteFailed,
	MetadataWriteFailed,
	MetadataReadFailed,
	ExplicitImportProfileRequired,
	InvalidImportProfile,
	ImportProfileMismatch,
	DuplicateSnapshotId,
	SnapshotNotInSidecar,
	StreamNotInSidecar,
	InvalidSidecar
};

struct CaptureResult {
	CaptureErrorCode code = CaptureErrorCode::Ok;
	std::string message;

	bool ok() const { return code == CaptureErrorCode::Ok; }
	explicit operator bool() const { return ok(); }
};

struct StreamMetadata {
	std::string stream; // "color" or "depth"
	std::string source_type; // concrete source type: RGBA8/BGRA8 format or DP/DR
	std::string resource_format;
	std::string view_format;
	uint32_t width = 0;
	uint32_t height = 0;
	size_t input_pitch = 0;
	std::string input_orientation; // top-down, bottom-up, unknown
	std::string applied_transform; // none, reverse-rows
	std::string output_origin; // top-left, unknown
	std::string validation_status; // verified (codec/layout checks only), unverified
	std::string orientation_confirmation; // configured, unverified (live confirmation pending M3)

	bool sameProfile(const StreamMetadata& other) const
	{
		return stream == other.stream && source_type == other.source_type
			&& resource_format == other.resource_format && view_format == other.view_format
			&& width == other.width && height == other.height && input_pitch == other.input_pitch
			&& input_orientation == other.input_orientation && applied_transform == other.applied_transform
			&& output_origin == other.output_origin && validation_status == other.validation_status
			&& orientation_confirmation == other.orientation_confirmation;
	}
};

struct ColorInput {
	const uint8_t* data = nullptr;
	size_t byte_length = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	size_t row_pitch = 0;
	PixelFormat resource_format = PixelFormat::Unknown;
	PixelFormat view_format = PixelFormat::Unknown;
	ViewDimension view_dimension = ViewDimension::Texture2D;
	uint32_t mip_level = 0;
	uint32_t array_slice = 0;
	uint32_t array_size = 1;
	uint32_t subresource = 0;
	uint32_t sample_count = 1;
	SourceOrientation orientation = SourceOrientation::Unknown;
};

struct DepthInput {
	const uint8_t* data = nullptr;
	size_t byte_length = 0;
	uint32_t width = 0;
	uint32_t height = 0;
	size_t row_pitch = 0;
	PixelFormat resource_format = PixelFormat::Unknown;
	PixelFormat view_format = PixelFormat::Unknown;
	ViewDimension view_dimension = ViewDimension::Texture2D;
	uint32_t mip_level = 0;
	uint32_t array_slice = 0;
	uint32_t array_size = 1;
	uint32_t subresource = 0;
	uint32_t sample_count = 1;
	SourceOrientation orientation = SourceOrientation::Unknown;
};

struct ColorOutputInfo {
	StreamMetadata metadata;
	size_t row_stride = 0;
	uint64_t payload_bytes = 0;
};

struct DepthStats {
	double min_value = 0.0;
	double max_value = 0.0;
	uint64_t finite_samples = 0;
	uint64_t invalid_samples = 0;
	bool no_finite_samples = false;
};

struct DepthOutputInfo {
	StreamMetadata metadata;
	DepthStats stats;
	uint64_t payload_bytes = 0;
};

const char* captureErrorName(CaptureErrorCode code);
const char* orientationName(SourceOrientation orientation);
const char* viewDimensionName(ViewDimension dimension);
const char* pixelFormatName(PixelFormat format);
bool parseSourceOrientation(const std::string& value, SourceOrientation& out);

CaptureResult analyzeColorInput(const ColorInput& input, ColorOutputInfo& info);
CaptureResult analyzeDepthDpInput(const DepthInput& input, DepthOutputInfo& info);
CaptureResult analyzeDepthDrInput(const DepthInput& input, DepthOutputInfo& info);

CaptureResult writeColorBmp(const std::string& baseName, const ColorInput& input, ColorOutputInfo* outInfo = nullptr);
CaptureResult writeDepthDp(const std::string& baseName, const DepthInput& input, DepthOutputInfo* outInfo = nullptr);
CaptureResult writeDepthDr(const std::string& baseName, const DepthInput& input, DepthOutputInfo* outInfo = nullptr);

} // namespace ets2dc_capture
