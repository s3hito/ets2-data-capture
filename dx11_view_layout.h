#pragma once

#include <cstdint>
#include "capture_writers.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>

namespace ets2dc_capture {

// Pure descriptor -> layout mapping (no device/com calls) so it can be covered
// by the CPU-only test target.
struct CapturedView {
	DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
	ViewDimension dimension = ViewDimension::Other;
	uint32_t mip_level = 0;
	uint32_t array_slice = 0;
	uint32_t array_size = 1;
	uint32_t subresource = 0;
};

CapturedView DescribeRenderTargetView(const D3D11_RENDER_TARGET_VIEW_DESC& viewDesc,
	const D3D11_TEXTURE2D_DESC& resourceDesc);
CapturedView DescribeDepthStencilView(const D3D11_DEPTH_STENCIL_VIEW_DESC& viewDesc,
	const D3D11_TEXTURE2D_DESC& resourceDesc);

} // namespace ets2dc_capture
