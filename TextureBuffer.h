#pragma once

#include "globals.h"
#include "capture_writers.h"
#include "dx11_view_layout.h"

struct TextureBufferStagingOps {
	HRESULT (*createTexture)(ID3D11Device*, const D3D11_TEXTURE2D_DESC*, ID3D11Texture2D**) = nullptr;
	void (*copyResource)(ID3D11DeviceContext*, ID3D11Texture2D*, ID3D11Texture2D*) = nullptr;
	HRESULT (*map)(ID3D11DeviceContext*, ID3D11Texture2D*, D3D11_MAPPED_SUBRESOURCE*) = nullptr;
};

class TextureBuffer
{
	std::vector<uint8_t> data;

	D3D11_TEXTURE2D_DESC desc;
	ID3D11Texture2D* texture;

	D3D11_MAPPED_SUBRESOURCE mappedRes;
	ets2dc_capture::CapturedView view;
	ets2dc_capture::SourceOrientation orientation;

	ets2dc_capture::CaptureResult saveScreenshot(const char* fileName);
	ets2dc_capture::CaptureResult saveDepth(const char* fileName);
	ets2dc_capture::CaptureResult saveRealDepth(const char* fileName);
	size_t mappedSpanLength() const;
	ets2dc_capture::CaptureResult buildInput(ets2dc_capture::ColorInput* color,
		ets2dc_capture::DepthInput* depth) const;

public:
	enum Type
	{
		Color,
		DepthBuffer,
		RealDepthTexture,
		Invalid
	};

	TextureBuffer::Type type;
	bool valid;

	TextureBuffer(ID3D11Device* pDevice, ID3D11DeviceContext* pDeviceContext, ID3D11Texture2D* origTexture,
		Type textureType, const ets2dc_capture::CapturedView& view, ets2dc_capture::SourceOrientation orientation,
		const TextureBufferStagingOps* stagingOps = nullptr);
	~TextureBuffer();

	ets2dc_capture::CaptureResult analyze(ets2dc_capture::StreamMetadata& metadata,
		ets2dc_capture::DepthStats* depthStats = nullptr) const;
	ets2dc_capture::CaptureResult save(const char* fileName);
	const size_t GetSize();
};
