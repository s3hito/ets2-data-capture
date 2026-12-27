#include "capture_writers.h"

#include <algorithm>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

static_assert(sizeof(BMHead) == 54, "BMHead must remain the packed 54-byte legacy header");
static_assert(sizeof(DEPTHHead) == 28, "DEPTHHead must remain the packed 28-byte legacy header");
static_assert(sizeof(RealDepthData) == 8, "RealDepthData must remain 4 packed half channels");

namespace ets2dc_capture {

namespace {

CaptureResult MakeOk()
{
	return CaptureResult{ CaptureErrorCode::Ok, std::string() };
}

CaptureResult MakeError(CaptureErrorCode code, const std::string& message)
{
	return CaptureResult{ code, message };
}

std::string LowerAscii(const std::string& value)
{
	std::string out = value;
	for (char& c : out) {
		if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	}
	return out;
}

bool IsColorResourceFormat(PixelFormat format)
{
	return format == PixelFormat::R8G8B8A8_UNORM || format == PixelFormat::B8G8R8A8_UNORM
		|| format == PixelFormat::R8G8B8A8_TYPELESS || format == PixelFormat::B8G8R8A8_TYPELESS;
}

bool IsColorViewFormat(PixelFormat format)
{
	return format == PixelFormat::R8G8B8A8_UNORM || format == PixelFormat::B8G8R8A8_UNORM;
}

CaptureResult ValidateColorFormats(PixelFormat resource, PixelFormat view)
{
	if (!IsColorResourceFormat(resource)) {
		return MakeError(CaptureErrorCode::UnsupportedResourceFormat,
			std::string("unsupported color resource format: ") + pixelFormatName(resource));
	}
	if (!IsColorViewFormat(view)) {
		return MakeError(CaptureErrorCode::UnsupportedViewFormat,
			std::string("unsupported color view format: ") + pixelFormatName(view));
	}
	const bool compatible =
		(view == PixelFormat::R8G8B8A8_UNORM
			&& (resource == PixelFormat::R8G8B8A8_UNORM || resource == PixelFormat::R8G8B8A8_TYPELESS))
		|| (view == PixelFormat::B8G8R8A8_UNORM
			&& (resource == PixelFormat::B8G8R8A8_UNORM || resource == PixelFormat::B8G8R8A8_TYPELESS));
	if (!compatible) {
		return MakeError(CaptureErrorCode::FormatMismatch,
			"color resource/view formats are incompatible: resource=" + std::string(pixelFormatName(resource))
			+ " view=" + std::string(pixelFormatName(view)));
	}
	return MakeOk();
}

CaptureResult ValidateDpFormats(PixelFormat resource, PixelFormat view)
{
	const bool resourceOk = resource == PixelFormat::D24_UNORM_S8_UINT || resource == PixelFormat::R24G8_TYPELESS;
	if (!resourceOk) {
		return MakeError(CaptureErrorCode::UnsupportedResourceFormat,
			std::string("unsupported DP resource format: ") + pixelFormatName(resource));
	}
	if (view != PixelFormat::D24_UNORM_S8_UINT) {
		return MakeError(CaptureErrorCode::UnsupportedViewFormat,
			std::string("unsupported DP view format: ") + pixelFormatName(view) + " (expected D24_UNORM_S8_UINT)");
	}
	return MakeOk();
}

CaptureResult ValidateDrFormats(PixelFormat resource, PixelFormat view)
{
	if (resource != PixelFormat::R16G16B16A16_FLOAT) {
		return MakeError(CaptureErrorCode::UnsupportedResourceFormat,
			std::string("unsupported DR resource format: ") + pixelFormatName(resource));
	}
	if (view != PixelFormat::R16G16B16A16_FLOAT) {
		return MakeError(CaptureErrorCode::UnsupportedViewFormat,
			std::string("unsupported DR view format: ") + pixelFormatName(view) + " (expected R16G16B16A16_FLOAT)");
	}
	return MakeOk();
}

CaptureResult ValidateCommonBoundary(
	uint32_t width, uint32_t height, size_t row_pitch, size_t byte_length,
	uint32_t sample_count, ViewDimension viewDimension, uint32_t mipLevel,
	uint32_t arraySlice, uint32_t arraySize, uint32_t subresource, const uint8_t* data,
	size_t activeRowBytes, uint64_t requestedPayloadBytes)
{
	if (data == nullptr) {
		return MakeError(CaptureErrorCode::InvalidData, "source byte pointer is null");
	}
	if (width == 0 || height == 0) {
		return MakeError(CaptureErrorCode::ZeroDimensions, "source dimensions must be non-zero");
	}
	if (sample_count != 1) {
		return MakeError(CaptureErrorCode::MultisampleUnsupported,
			"multisampled source is unsupported (sample_count=" + std::to_string(sample_count) + ")");
	}
	if (viewDimension != ViewDimension::Texture2D) {
		return MakeError(CaptureErrorCode::UnsupportedViewDimension,
			std::string("unsupported view dimension: ") + viewDimensionName(viewDimension)
			+ " (only single-slice Texture2D views are supported)");
	}
	if (mipLevel != 0) {
		return MakeError(CaptureErrorCode::UnsupportedSubresource,
			"view mip level is unsupported (mip_level=" + std::to_string(mipLevel) + ")");
	}
	if (arraySlice != 0) {
		return MakeError(CaptureErrorCode::UnsupportedSubresource,
			"view array slice is unsupported (array_slice=" + std::to_string(arraySlice) + ")");
	}
	if (arraySize != 1) {
		return MakeError(CaptureErrorCode::UnsupportedSubresource,
			"view array size is unsupported (array_size=" + std::to_string(arraySize) + ")");
	}
	if (subresource != 0) {
		return MakeError(CaptureErrorCode::UnsupportedSubresource,
			"only subresource 0 is supported (got " + std::to_string(subresource) + ")");
	}
	if (width > static_cast<uint32_t>(INT32_MAX) || height > static_cast<uint32_t>(INT32_MAX)) {
		return MakeError(CaptureErrorCode::HeaderOverflow, "source dimensions do not fit signed 32-bit header fields");
	}
	if (row_pitch < activeRowBytes) {
		return MakeError(CaptureErrorCode::PitchTooSmall,
			"row pitch is smaller than active row bytes (" + std::to_string(row_pitch) + " < "
			+ std::to_string(activeRowBytes) + ")");
	}
	(void)requestedPayloadBytes;
	// Compute required active span with overflow checking before accessing memory.
	const uint64_t rowsMinusOne = static_cast<uint64_t>(height - 1u);
	if (row_pitch != 0 && rowsMinusOne > std::numeric_limits<uint64_t>::max() / static_cast<uint64_t>(row_pitch)) {
		return MakeError(CaptureErrorCode::DimensionOverflow, "row span arithmetic overflow");
	}
	const uint64_t prefix = rowsMinusOne * static_cast<uint64_t>(row_pitch);
	if (prefix > std::numeric_limits<uint64_t>::max() - static_cast<uint64_t>(activeRowBytes)) {
		return MakeError(CaptureErrorCode::DimensionOverflow, "active span arithmetic overflow");
	}
	const uint64_t required = prefix + static_cast<uint64_t>(activeRowBytes);
	if (static_cast<uint64_t>(byte_length) < required) {
		return MakeError(CaptureErrorCode::TruncatedSpan,
			"source byte span is truncated: length=" + std::to_string(byte_length)
			+ " required=" + std::to_string(required));
	}
	return MakeOk();
}

CaptureResult ValidateBmpGeometry(uint32_t width, uint32_t height, size_t& rowStride, uint64_t& payloadBytes)
{
	const uint64_t active = static_cast<uint64_t>(width) * 3u;
	if (active > std::numeric_limits<uint64_t>::max() - 3u) {
		return MakeError(CaptureErrorCode::HeaderOverflow, "BMP row size overflow");
	}
	const uint64_t stride = (active + 3u) & ~static_cast<uint64_t>(3u);
	if (stride > static_cast<uint64_t>(SIZE_MAX) || stride > static_cast<uint64_t>(INT32_MAX)) {
		return MakeError(CaptureErrorCode::HeaderOverflow, "BMP row stride does not fit legacy header fields");
	}
	if (static_cast<uint64_t>(height) > static_cast<uint64_t>(INT32_MAX) / stride) {
		return MakeError(CaptureErrorCode::HeaderOverflow, "BMP payload size does not fit legacy header fields");
	}
	payloadBytes = stride * static_cast<uint64_t>(height);
	if (payloadBytes + 54u > static_cast<uint64_t>(INT32_MAX)) {
		return MakeError(CaptureErrorCode::HeaderOverflow, "BMP file size does not fit legacy header fields");
	}
	rowStride = static_cast<size_t>(stride);
	return MakeOk();
}

CaptureResult ValidateDepthGeometry(uint32_t width, uint32_t height, uint64_t bytesPerPixel, uint64_t& payloadBytes)
{
	const uint64_t active = static_cast<uint64_t>(width) * bytesPerPixel;
	if (static_cast<uint64_t>(height) > static_cast<uint64_t>(INT32_MAX) / active) {
		return MakeError(CaptureErrorCode::HeaderOverflow, "depth payload size does not fit legacy header fields");
	}
	payloadBytes = active * static_cast<uint64_t>(height);
	if (payloadBytes + 28u > static_cast<uint64_t>(INT32_MAX)) {
		return MakeError(CaptureErrorCode::HeaderOverflow, "depth file size does not fit legacy header fields");
	}
	return MakeOk();
}

void FillMetadata(StreamMetadata& metadata, const char* stream, const std::string& sourceType,
	PixelFormat resourceFormat, PixelFormat viewFormat, uint32_t width, uint32_t height,
	size_t inputPitch, SourceOrientation orientation)
{
	metadata.stream = stream;
	metadata.source_type = sourceType;
	metadata.resource_format = pixelFormatName(resourceFormat);
	metadata.view_format = pixelFormatName(viewFormat);
	metadata.width = width;
	metadata.height = height;
	metadata.input_pitch = inputPitch;
	metadata.input_orientation = orientationName(orientation);
	if (orientation == SourceOrientation::BottomUp) {
		metadata.applied_transform = "reverse-rows";
		metadata.output_origin = "top-left";
		metadata.validation_status = "verified";
		metadata.orientation_confirmation = "configured";
	}
	else if (orientation == SourceOrientation::TopDown) {
		metadata.applied_transform = "none";
		metadata.output_origin = "top-left";
		metadata.validation_status = "verified";
		metadata.orientation_confirmation = "configured";
	}
	else {
		metadata.applied_transform = "none";
		metadata.output_origin = "unknown";
		metadata.validation_status = "unverified";
		metadata.orientation_confirmation = "unverified";
	}
}

uint32_t SourceRowForOutput(const StreamMetadata& metadata, uint32_t outputRow)
{
	return metadata.applied_transform == "reverse-rows" ? (metadata.height - 1u - outputRow) : outputRow;
}

bool HalfBitsFinite(uint16_t bits)
{
	return ((bits >> 10) & 0x1Fu) != 0x1Fu;
}

float HalfBitsToFloat(uint16_t bits)
{
	const uint32_t sign = (bits >> 15) & 1u;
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

CaptureResult OpenOutput(const std::string& path, FILE*& fp)
{
	errno_t openErr = fopen_s(&fp, path.c_str(), "wb");
	if (openErr != 0 || fp == nullptr) {
		return MakeError(CaptureErrorCode::IoOpenFailed,
			"cannot open output file '" + path + "' (error " + std::to_string(openErr != 0 ? openErr : -1) + ")");
	}
	return MakeOk();
}

CaptureResult WriteAll(FILE* fp, const void* data, size_t bytes, const std::string& path)
{
	if (bytes == 0) return MakeOk();
	const size_t written = std::fwrite(data, 1, bytes, fp);
	if (written != bytes) {
		return MakeError(CaptureErrorCode::IoWriteFailed,
			"short write to '" + path + "' (" + std::to_string(written) + "/" + std::to_string(bytes) + " bytes)");
	}
	return MakeOk();
}

CaptureResult CloseOutput(FILE* fp, const std::string& path)
{
	if (std::fclose(fp) != 0) {
		return MakeError(CaptureErrorCode::IoWriteFailed, "failed to close output file '" + path + "'");
	}
	return MakeOk();
}

void RemovePartialOutput(const std::string& path)
{
	std::remove(path.c_str());
}

} // namespace

const char* captureErrorName(CaptureErrorCode code)
{
	switch (code) {
	case CaptureErrorCode::Ok: return "ok";
	case CaptureErrorCode::InvalidData: return "invalid_data";
	case CaptureErrorCode::ZeroDimensions: return "zero_dimensions";
	case CaptureErrorCode::DimensionOverflow: return "dimension_overflow";
	case CaptureErrorCode::HeaderOverflow: return "header_overflow";
	case CaptureErrorCode::PitchTooSmall: return "pitch_too_small";
	case CaptureErrorCode::TruncatedSpan: return "truncated_span";
	case CaptureErrorCode::UnsupportedResourceFormat: return "unsupported_resource_format";
	case CaptureErrorCode::UnsupportedViewFormat: return "unsupported_view_format";
	case CaptureErrorCode::UnsupportedViewDimension: return "unsupported_view_dimension";
	case CaptureErrorCode::FormatMismatch: return "format_mismatch";
	case CaptureErrorCode::MultisampleUnsupported: return "multisample_unsupported";
	case CaptureErrorCode::UnsupportedSubresource: return "unsupported_subresource";
	case CaptureErrorCode::NoFiniteSamples: return "no_finite_samples";
	case CaptureErrorCode::IoOpenFailed: return "io_open_failed";
	case CaptureErrorCode::IoWriteFailed: return "io_write_failed";
	case CaptureErrorCode::MetadataWriteFailed: return "metadata_write_failed";
	case CaptureErrorCode::MetadataReadFailed: return "metadata_read_failed";
	case CaptureErrorCode::ExplicitImportProfileRequired: return "explicit_import_profile_required";
	case CaptureErrorCode::InvalidImportProfile: return "invalid_import_profile";
	case CaptureErrorCode::ImportProfileMismatch: return "import_profile_mismatch";
	case CaptureErrorCode::DuplicateSnapshotId: return "duplicate_snapshot_id";
	case CaptureErrorCode::SnapshotNotInSidecar: return "snapshot_not_in_sidecar";
	case CaptureErrorCode::StreamNotInSidecar: return "stream_not_in_sidecar";
	case CaptureErrorCode::InvalidSidecar: return "invalid_sidecar";
	}
	return "unknown";
}

const char* orientationName(SourceOrientation orientation)
{
	switch (orientation) {
	case SourceOrientation::TopDown: return "top-down";
	case SourceOrientation::BottomUp: return "bottom-up";
	case SourceOrientation::Unknown: return "unknown";
	}
	return "unknown";
}

const char* viewDimensionName(ViewDimension dimension)
{
	switch (dimension) {
	case ViewDimension::Texture2D: return "Texture2D";
	case ViewDimension::Texture2DArray: return "Texture2DArray";
	case ViewDimension::Texture2DMS: return "Texture2DMS";
	case ViewDimension::Texture2DMSArray: return "Texture2DMSArray";
	case ViewDimension::Other: return "Other";
	}
	return "Other";
}

const char* pixelFormatName(PixelFormat format)
{
	switch (format) {
	case PixelFormat::Unknown: return "UNKNOWN";
	case PixelFormat::R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
	case PixelFormat::B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
	case PixelFormat::R8G8B8A8_TYPELESS: return "R8G8B8A8_TYPELESS";
	case PixelFormat::B8G8R8A8_TYPELESS: return "B8G8R8A8_TYPELESS";
	case PixelFormat::D24_UNORM_S8_UINT: return "D24_UNORM_S8_UINT";
	case PixelFormat::R24G8_TYPELESS: return "R24G8_TYPELESS";
	case PixelFormat::R16G16B16A16_FLOAT: return "R16G16B16A16_FLOAT";
	}
	return "UNKNOWN";
}

bool parseSourceOrientation(const std::string& value, SourceOrientation& out)
{
	const std::string normalized = LowerAscii(value);
	if (normalized == "top-down") {
		out = SourceOrientation::TopDown;
		return true;
	}
	if (normalized == "bottom-up") {
		out = SourceOrientation::BottomUp;
		return true;
	}
	if (normalized == "unknown") {
		out = SourceOrientation::Unknown;
		return true;
	}
	return false;
}

CaptureResult analyzeColorInput(const ColorInput& input, ColorOutputInfo& info)
{
	info = ColorOutputInfo();
	if (input.width == 0 || input.height == 0) {
		return MakeError(CaptureErrorCode::ZeroDimensions, "source dimensions must be non-zero");
	}
	CaptureResult format = ValidateColorFormats(input.resource_format, input.view_format);
	if (!format.ok()) return format;

	const uint64_t activeRowBytes64 = static_cast<uint64_t>(input.width) * 4u;
	if (activeRowBytes64 > static_cast<uint64_t>(SIZE_MAX)) {
		return MakeError(CaptureErrorCode::DimensionOverflow, "color row size overflow");
	}
	size_t rowStride = 0;
	uint64_t payloadBytes = 0;
	CaptureResult geometry = ValidateBmpGeometry(input.width, input.height, rowStride, payloadBytes);
	if (!geometry.ok()) return geometry;

	CaptureResult boundary = ValidateCommonBoundary(input.width, input.height, input.row_pitch,
		input.byte_length, input.sample_count, input.view_dimension, input.mip_level,
		input.array_slice, input.array_size, input.subresource, input.data,
		static_cast<size_t>(activeRowBytes64), payloadBytes);
	if (!boundary.ok()) return boundary;

	FillMetadata(info.metadata, "color",
		input.view_format == PixelFormat::B8G8R8A8_UNORM ? "B8G8R8A8_UNORM" : "R8G8B8A8_UNORM",
		input.resource_format, input.view_format, input.width, input.height,
		input.row_pitch, input.orientation);
	info.row_stride = rowStride;
	info.payload_bytes = payloadBytes;
	return MakeOk();
}

CaptureResult analyzeDepthDpInput(const DepthInput& input, DepthOutputInfo& info)
{
	info = DepthOutputInfo();
	if (input.width == 0 || input.height == 0) {
		return MakeError(CaptureErrorCode::ZeroDimensions, "source dimensions must be non-zero");
	}
	CaptureResult format = ValidateDpFormats(input.resource_format, input.view_format);
	if (!format.ok()) return format;

	const uint64_t activeRowBytes64 = static_cast<uint64_t>(input.width) * 4u;
	if (activeRowBytes64 > static_cast<uint64_t>(SIZE_MAX)) {
		return MakeError(CaptureErrorCode::DimensionOverflow, "DP row size overflow");
	}
	uint64_t payloadBytes = 0;
	CaptureResult geometry = ValidateDepthGeometry(input.width, input.height, 3u, payloadBytes);
	if (!geometry.ok()) return geometry;

	CaptureResult boundary = ValidateCommonBoundary(input.width, input.height, input.row_pitch,
		input.byte_length, input.sample_count, input.view_dimension, input.mip_level,
		input.array_slice, input.array_size, input.subresource, input.data,
		static_cast<size_t>(activeRowBytes64), payloadBytes);
	if (!boundary.ok()) return boundary;

	FillMetadata(info.metadata, "depth", "DP", input.resource_format, input.view_format,
		input.width, input.height, input.row_pitch, input.orientation);
	info.payload_bytes = payloadBytes;

	bool any = false;
	float minValue = 0.0f;
	float maxValue = 0.0f;
	for (uint32_t y = 0; y < input.height; ++y) {
		const uint32_t sourceRow = SourceRowForOutput(info.metadata, y);
		const uint8_t* row = input.data + static_cast<size_t>(sourceRow) * input.row_pitch;
		for (uint32_t x = 0; x < input.width; ++x) {
			const uint8_t* px = row + static_cast<size_t>(x) * 4u;
			const uint32_t code = static_cast<uint32_t>(px[0]) | (static_cast<uint32_t>(px[1]) << 8)
				| (static_cast<uint32_t>(px[2]) << 16);
			const float value = static_cast<float>(code) / 16777215.0f;
			if (!any) {
				minValue = maxValue = value;
				any = true;
			}
			else {
				if (value < minValue) minValue = value;
				if (value > maxValue) maxValue = value;
			}
		}
	}
	info.stats.min_value = minValue;
	info.stats.max_value = maxValue;
	info.stats.finite_samples = static_cast<uint64_t>(input.width) * input.height;
	info.stats.invalid_samples = 0;
	info.stats.no_finite_samples = false;
	return MakeOk();
}

CaptureResult analyzeDepthDrInput(const DepthInput& input, DepthOutputInfo& info)
{
	info = DepthOutputInfo();
	if (input.width == 0 || input.height == 0) {
		return MakeError(CaptureErrorCode::ZeroDimensions, "source dimensions must be non-zero");
	}
	CaptureResult format = ValidateDrFormats(input.resource_format, input.view_format);
	if (!format.ok()) return format;

	const uint64_t activeRowBytes64 = static_cast<uint64_t>(input.width) * 8u;
	if (activeRowBytes64 > static_cast<uint64_t>(SIZE_MAX)) {
		return MakeError(CaptureErrorCode::DimensionOverflow, "DR row size overflow");
	}
	uint64_t payloadBytes = 0;
	CaptureResult geometry = ValidateDepthGeometry(input.width, input.height, 2u, payloadBytes);
	if (!geometry.ok()) return geometry;

	CaptureResult boundary = ValidateCommonBoundary(input.width, input.height, input.row_pitch,
		input.byte_length, input.sample_count, input.view_dimension, input.mip_level,
		input.array_slice, input.array_size, input.subresource, input.data,
		static_cast<size_t>(activeRowBytes64), payloadBytes);
	if (!boundary.ok()) return boundary;

	FillMetadata(info.metadata, "depth", "DR", input.resource_format, input.view_format,
		input.width, input.height, input.row_pitch, input.orientation);
	info.payload_bytes = payloadBytes;

	bool anyFinite = false;
	float minValue = 0.0f;
	float maxValue = 0.0f;
	uint64_t finiteCount = 0;
	uint64_t invalidCount = 0;
	for (uint32_t y = 0; y < input.height; ++y) {
		const uint32_t sourceRow = SourceRowForOutput(info.metadata, y);
		const uint8_t* row = input.data + static_cast<size_t>(sourceRow) * input.row_pitch;
		for (uint32_t x = 0; x < input.width; ++x) {
			const uint8_t* px = row + static_cast<size_t>(x) * 8u;
			const uint16_t zBits = static_cast<uint16_t>(px[4] | (static_cast<uint16_t>(px[5]) << 8));
			if (!HalfBitsFinite(zBits)) {
				invalidCount++;
				continue;
			}
			const float value = HalfBitsToFloat(zBits);
			finiteCount++;
			if (!anyFinite) {
				minValue = maxValue = value;
				anyFinite = true;
			}
			else {
				if (value < minValue) minValue = value;
				if (value > maxValue) maxValue = value;
			}
		}
	}
	info.stats.finite_samples = finiteCount;
	info.stats.invalid_samples = invalidCount;
	info.stats.no_finite_samples = (finiteCount == 0);
	if (finiteCount == 0) {
		info.stats.min_value = 0.0;
		info.stats.max_value = 0.0;
		return MakeError(CaptureErrorCode::NoFiniteSamples,
			"DR source has no finite z samples; refusing to emit validated depth output");
	}
	info.stats.min_value = minValue;
	info.stats.max_value = maxValue;
	return MakeOk();
}

CaptureResult writeColorBmp(const std::string& baseName, const ColorInput& input, ColorOutputInfo* outInfo)
{
	ColorOutputInfo info;
	CaptureResult analysis = analyzeColorInput(input, info);
	if (!analysis.ok()) return analysis;

	const std::string path = baseName + ".bmp";
	FILE* fp = nullptr;
	CaptureResult open = OpenOutput(path, fp);
	if (!open.ok()) return open;

	BMHead header(static_cast<int>(info.metadata.width), static_cast<int>(info.metadata.height));
	CaptureResult write = WriteAll(fp, &header, sizeof(header), path);
	if (write.ok()) {
		const size_t activeRowBytes = static_cast<size_t>(info.metadata.width) * 3u;
		std::vector<uint8_t> rowBytes(activeRowBytes + (info.row_stride - activeRowBytes), 0);
		for (uint32_t y = 0; y < info.metadata.height && write.ok(); ++y) {
			const uint32_t sourceRow = SourceRowForOutput(info.metadata, y);
			const uint8_t* srcRow = input.data + static_cast<size_t>(sourceRow) * input.row_pitch;
			std::fill(rowBytes.begin(), rowBytes.end(), 0);
			if (input.view_format == PixelFormat::B8G8R8A8_UNORM) {
				for (uint32_t x = 0; x < info.metadata.width; ++x) {
					const uint8_t* src = srcRow + static_cast<size_t>(x) * 4u;
					uint8_t* dst = rowBytes.data() + static_cast<size_t>(x) * 3u;
					dst[0] = src[0];
					dst[1] = src[1];
					dst[2] = src[2];
				}
			}
			else {
				for (uint32_t x = 0; x < info.metadata.width; ++x) {
					const uint8_t* src = srcRow + static_cast<size_t>(x) * 4u;
					uint8_t* dst = rowBytes.data() + static_cast<size_t>(x) * 3u;
					dst[0] = src[2];
					dst[1] = src[1];
					dst[2] = src[0];
				}
			}
			write = WriteAll(fp, rowBytes.data(), rowBytes.size(), path);
		}
	}
	CaptureResult close = CloseOutput(fp, path);
	if (!write.ok()) {
		RemovePartialOutput(path);
		return write;
	}
	if (!close.ok()) {
		RemovePartialOutput(path);
		return close;
	}
	if (outInfo != nullptr) *outInfo = info;
	return MakeOk();
}

CaptureResult writeDepthDp(const std::string& baseName, const DepthInput& input, DepthOutputInfo* outInfo)
{
	DepthOutputInfo info;
	CaptureResult analysis = analyzeDepthDpInput(input, info);
	if (!analysis.ok()) return analysis;

	const std::string path = baseName + ".depth.raw";
	FILE* fp = nullptr;
	CaptureResult open = OpenOutput(path, fp);
	if (!open.ok()) return open;

	DEPTHHead header(static_cast<int>(info.metadata.width), static_cast<int>(info.metadata.height), false);
	header.min_val = static_cast<float>(info.stats.min_value);
	header.max_val = static_cast<float>(info.stats.max_value);
	CaptureResult write = WriteAll(fp, &header, sizeof(header), path);
	if (write.ok()) {
		const size_t rowBytes = static_cast<size_t>(info.metadata.width) * 3u;
		std::vector<uint8_t> rowBytesBuffer(rowBytes, 0);
		for (uint32_t y = 0; y < info.metadata.height && write.ok(); ++y) {
			const uint32_t sourceRow = SourceRowForOutput(info.metadata, y);
			const uint8_t* srcRow = input.data + static_cast<size_t>(sourceRow) * input.row_pitch;
			for (uint32_t x = 0; x < info.metadata.width; ++x) {
				const uint8_t* src = srcRow + static_cast<size_t>(x) * 4u;
				uint8_t* dst = rowBytesBuffer.data() + static_cast<size_t>(x) * 3u;
				dst[0] = src[0];
				dst[1] = src[1];
				dst[2] = src[2];
			}
			write = WriteAll(fp, rowBytesBuffer.data(), rowBytesBuffer.size(), path);
		}
	}
	CaptureResult close = CloseOutput(fp, path);
	if (!write.ok()) {
		RemovePartialOutput(path);
		return write;
	}
	if (!close.ok()) {
		RemovePartialOutput(path);
		return close;
	}
	if (outInfo != nullptr) *outInfo = info;
	return MakeOk();
}

CaptureResult writeDepthDr(const std::string& baseName, const DepthInput& input, DepthOutputInfo* outInfo)
{
	DepthOutputInfo info;
	CaptureResult analysis = analyzeDepthDrInput(input, info);
	if (outInfo != nullptr) *outInfo = info;
	if (!analysis.ok()) return analysis;

	const std::string path = baseName + ".depth.raw";
	FILE* fp = nullptr;
	CaptureResult open = OpenOutput(path, fp);
	if (!open.ok()) return open;

	DEPTHHead header(static_cast<int>(info.metadata.width), static_cast<int>(info.metadata.height), true);
	header.min_val = static_cast<float>(info.stats.min_value);
	header.max_val = static_cast<float>(info.stats.max_value);
	CaptureResult write = WriteAll(fp, &header, sizeof(header), path);
	if (write.ok()) {
		const size_t rowBytes = static_cast<size_t>(info.metadata.width) * 2u;
		std::vector<uint8_t> rowBytesBuffer(rowBytes, 0);
		for (uint32_t y = 0; y < info.metadata.height && write.ok(); ++y) {
			const uint32_t sourceRow = SourceRowForOutput(info.metadata, y);
			const uint8_t* srcRow = input.data + static_cast<size_t>(sourceRow) * input.row_pitch;
			for (uint32_t x = 0; x < info.metadata.width; ++x) {
				const uint8_t* src = srcRow + static_cast<size_t>(x) * 8u;
				uint8_t* dst = rowBytesBuffer.data() + static_cast<size_t>(x) * 2u;
				dst[0] = src[4];
				dst[1] = src[5];
			}
			write = WriteAll(fp, rowBytesBuffer.data(), rowBytesBuffer.size(), path);
		}
	}
	CaptureResult close = CloseOutput(fp, path);
	if (!write.ok()) {
		RemovePartialOutput(path);
		return write;
	}
	if (!close.ok()) {
		RemovePartialOutput(path);
		return close;
	}
	return MakeOk();
}

} // namespace ets2dc_capture
