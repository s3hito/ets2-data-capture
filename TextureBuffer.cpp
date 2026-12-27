#include "TextureBuffer.h"

#include <limits>

namespace {

ets2dc_capture::PixelFormat ToPixelFormat(DXGI_FORMAT format)
{
	switch (format) {
	case DXGI_FORMAT_R8G8B8A8_UNORM: return ets2dc_capture::PixelFormat::R8G8B8A8_UNORM;
	case DXGI_FORMAT_B8G8R8A8_UNORM: return ets2dc_capture::PixelFormat::B8G8R8A8_UNORM;
	case DXGI_FORMAT_R8G8B8A8_TYPELESS: return ets2dc_capture::PixelFormat::R8G8B8A8_TYPELESS;
	case DXGI_FORMAT_B8G8R8A8_TYPELESS: return ets2dc_capture::PixelFormat::B8G8R8A8_TYPELESS;
	case DXGI_FORMAT_D24_UNORM_S8_UINT: return ets2dc_capture::PixelFormat::D24_UNORM_S8_UINT;
	case DXGI_FORMAT_R24G8_TYPELESS: return ets2dc_capture::PixelFormat::R24G8_TYPELESS;
	case DXGI_FORMAT_R16G16B16A16_FLOAT: return ets2dc_capture::PixelFormat::R16G16B16A16_FLOAT;
	default: return ets2dc_capture::PixelFormat::Unknown;
	}
}

} // namespace

TextureBuffer::TextureBuffer(ID3D11Device* pDevice, ID3D11DeviceContext* pDeviceContext, ID3D11Texture2D* origTexture,
	Type textureType, const ets2dc_capture::CapturedView& view, ets2dc_capture::SourceOrientation orientation,
	const TextureBufferStagingOps* stagingOps)
	: texture(nullptr), valid(false), type(textureType), view(view), orientation(orientation)
{
	assert(origTexture != nullptr);

	origTexture->GetDesc(&desc);

	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	desc.MiscFlags = 0;

	HRESULT hr;
	if (stagingOps != nullptr && stagingOps->createTexture != nullptr) {
		hr = stagingOps->createTexture(pDevice, &desc, &texture);
	}
	else {
		hr = pDevice->CreateTexture2D(&desc, nullptr, &texture);
	}

	if (FAILED(hr))
	{
		PLOGE << "Error creating staging texture: " << ets2dc_utils::GetErrorDesc(hr);
		type = Type::Invalid;
		valid = false;
		if (texture != nullptr) {
			texture->Release();
			texture = nullptr;
		}
		return;
	}

	if (stagingOps != nullptr && stagingOps->copyResource != nullptr) {
		stagingOps->copyResource(pDeviceContext, texture, origTexture);
	}
	else {
		pDeviceContext->CopyResource(texture, origTexture);
	}

	if (stagingOps != nullptr && stagingOps->map != nullptr) {
		hr = stagingOps->map(pDeviceContext, texture, &mappedRes);
	}
	else {
		hr = pDeviceContext->Map(texture, 0, D3D11_MAP_READ, 0, &mappedRes);
	}

	if (FAILED(hr))
	{
		PLOGE << "Error mapping staging texture" << ets2dc_utils::GetErrorDesc(hr);
		type = Type::Invalid;
		valid = false;
		if (texture != nullptr) {
			texture->Release();
			texture = nullptr;
		}
		return;
	}

	valid = true;
}

TextureBuffer::~TextureBuffer()
{
	if (texture != nullptr)
	{
		texture->Release();
	}
}

size_t TextureBuffer::mappedSpanLength() const
{
	if (mappedRes.pData == nullptr || desc.Height == 0) {
		return 0;
	}
	const size_t pitch = static_cast<size_t>(mappedRes.RowPitch);
	const size_t height = static_cast<size_t>(desc.Height);
	if (pitch != 0 && height > std::numeric_limits<size_t>::max() / pitch) {
		return 0;
	}
	return pitch * height;
}

ets2dc_capture::CaptureResult TextureBuffer::buildInput(ets2dc_capture::ColorInput* color,
	ets2dc_capture::DepthInput* depth) const
{
	if (!valid) {
		return { ets2dc_capture::CaptureErrorCode::InvalidData, "TextureBuffer is not valid" };
	}
	if (type == Type::Invalid) {
		return { ets2dc_capture::CaptureErrorCode::InvalidData, "TextureBuffer has invalid texture type" };
	}

	const uint8_t* bytes = reinterpret_cast<const uint8_t*>(mappedRes.pData);
	const size_t byteLength = mappedSpanLength();
	const ets2dc_capture::PixelFormat resourceFormat = ToPixelFormat(desc.Format);
	const ets2dc_capture::PixelFormat viewPxFormat = ToPixelFormat(view.format);

	if (type == Type::Color) {
		if (color == nullptr) {
			return { ets2dc_capture::CaptureErrorCode::InvalidData, "missing color input descriptor" };
		}
		color->data = bytes;
		color->byte_length = byteLength;
		color->width = desc.Width;
		color->height = desc.Height;
		color->row_pitch = static_cast<size_t>(mappedRes.RowPitch);
		color->resource_format = resourceFormat;
		color->view_format = viewPxFormat;
		color->view_dimension = view.dimension;
		color->mip_level = view.mip_level;
		color->array_slice = view.array_slice;
		color->array_size = view.array_size;
		color->subresource = view.subresource;
		color->sample_count = desc.SampleDesc.Count;
		color->orientation = orientation;
		return { ets2dc_capture::CaptureErrorCode::Ok, std::string() };
	}
	if (depth == nullptr) {
		return { ets2dc_capture::CaptureErrorCode::InvalidData, "missing depth input descriptor" };
	}
	depth->data = bytes;
	depth->byte_length = byteLength;
	depth->width = desc.Width;
	depth->height = desc.Height;
	depth->row_pitch = static_cast<size_t>(mappedRes.RowPitch);
	depth->resource_format = resourceFormat;
	depth->view_format = viewPxFormat;
	depth->view_dimension = view.dimension;
	depth->mip_level = view.mip_level;
	depth->array_slice = view.array_slice;
	depth->array_size = view.array_size;
	depth->subresource = view.subresource;
	depth->sample_count = desc.SampleDesc.Count;
	depth->orientation = orientation;
	return { ets2dc_capture::CaptureErrorCode::Ok, std::string() };
}

ets2dc_capture::CaptureResult TextureBuffer::analyze(ets2dc_capture::StreamMetadata& metadata,
	ets2dc_capture::DepthStats* depthStats) const
{
	ets2dc_capture::ColorInput colorInput;
	ets2dc_capture::DepthInput depthInput;
	ets2dc_capture::CaptureResult inputResult = buildInput(&colorInput, &depthInput);
	if (!inputResult.ok()) return inputResult;

	if (type == Type::Color) {
		ets2dc_capture::ColorOutputInfo info;
		ets2dc_capture::CaptureResult result = ets2dc_capture::analyzeColorInput(colorInput, info);
		metadata = info.metadata;
		return result;
	}
	if (type == Type::DepthBuffer) {
		ets2dc_capture::DepthOutputInfo info;
		ets2dc_capture::CaptureResult result = ets2dc_capture::analyzeDepthDpInput(depthInput, info);
		metadata = info.metadata;
		if (depthStats != nullptr) *depthStats = info.stats;
		return result;
	}
	if (type == Type::RealDepthTexture) {
		ets2dc_capture::DepthOutputInfo info;
		ets2dc_capture::CaptureResult result = ets2dc_capture::analyzeDepthDrInput(depthInput, info);
		metadata = info.metadata;
		if (depthStats != nullptr) *depthStats = info.stats;
		return result;
	}
	return { ets2dc_capture::CaptureErrorCode::InvalidData, "unsupported TextureBuffer type" };
}

ets2dc_capture::CaptureResult TextureBuffer::saveScreenshot(const char* fileName)
{
	if (!valid) {
		return { ets2dc_capture::CaptureErrorCode::InvalidData, "invalid texture type" };
	}
	ets2dc_capture::ColorInput input;
	ets2dc_capture::CaptureResult result = buildInput(&input, nullptr);
	if (!result.ok()) return result;
	return ets2dc_capture::writeColorBmp(fileName, input);
}

ets2dc_capture::CaptureResult TextureBuffer::saveDepth(const char* fileName)
{
	if (!valid) {
		return { ets2dc_capture::CaptureErrorCode::InvalidData, "invalid texture type" };
	}
	ets2dc_capture::DepthInput input;
	ets2dc_capture::CaptureResult result = buildInput(nullptr, &input);
	if (!result.ok()) return result;
	return ets2dc_capture::writeDepthDp(fileName, input);
}

ets2dc_capture::CaptureResult TextureBuffer::saveRealDepth(const char* fileName)
{
	if (!valid) {
		return { ets2dc_capture::CaptureErrorCode::InvalidData, "invalid texture type" };
	}
	ets2dc_capture::DepthInput input;
	ets2dc_capture::CaptureResult result = buildInput(nullptr, &input);
	if (!result.ok()) return result;
	return ets2dc_capture::writeDepthDr(fileName, input);
}

ets2dc_capture::CaptureResult TextureBuffer::save(const char* fileName)
{
	if (!valid) {
		PLOGE << "Couldn't read texture";
		return { ets2dc_capture::CaptureErrorCode::InvalidData, "TextureBuffer is not valid" };
	}

	ets2dc_capture::CaptureResult result;
	if (type == Type::Color)
	{
		result = saveScreenshot(fileName);
	}
	else if (type == Type::DepthBuffer)
	{
		result = saveDepth(fileName);
	}
	else if (type == Type::RealDepthTexture)
	{
		result = saveRealDepth(fileName);
	}
	else
	{
		result = { ets2dc_capture::CaptureErrorCode::InvalidData, "invalid texture type" };
	}

	if (!result.ok()) {
		PLOGE << "Error saving texture '" << fileName << "': "
			<< ets2dc_capture::captureErrorName(result.code) << " - " << result.message;
	}
	return result;
}

const size_t TextureBuffer::GetSize()
{
	if (valid)
	{
		return desc.Width * desc.Height;
	}

	return -1;
}
