#include "dx11_view_layout.h"

namespace ets2dc_capture {
namespace {

uint32_t ResolveSubresource(uint32_t mipLevel, uint32_t arraySlice, uint32_t mipLevels)
{
	const uint64_t levels = mipLevels == 0 ? 1u : static_cast<uint64_t>(mipLevels);
	const uint64_t subresource = static_cast<uint64_t>(mipLevel) + static_cast<uint64_t>(arraySlice) * levels;
	if (subresource > static_cast<uint64_t>(UINT32_MAX)) {
		return UINT32_MAX;
	}
	return static_cast<uint32_t>(subresource);
}

DXGI_FORMAT PickFormat(DXGI_FORMAT viewFormat, DXGI_FORMAT resourceFormat)
{
	return viewFormat != DXGI_FORMAT_UNKNOWN ? viewFormat : resourceFormat;
}

} // namespace

CapturedView DescribeRenderTargetView(const D3D11_RENDER_TARGET_VIEW_DESC& viewDesc,
	const D3D11_TEXTURE2D_DESC& resourceDesc)
{
	CapturedView view;
	view.format = PickFormat(viewDesc.Format, resourceDesc.Format);
	switch (viewDesc.ViewDimension) {
	case D3D11_RTV_DIMENSION_TEXTURE2D:
		view.dimension = ViewDimension::Texture2D;
		view.mip_level = viewDesc.Texture2D.MipSlice;
		view.array_slice = 0;
		view.array_size = 1;
		break;
	case D3D11_RTV_DIMENSION_TEXTURE2DARRAY:
		view.dimension = ViewDimension::Texture2DArray;
		view.mip_level = viewDesc.Texture2DArray.MipSlice;
		view.array_slice = viewDesc.Texture2DArray.FirstArraySlice;
		view.array_size = viewDesc.Texture2DArray.ArraySize;
		break;
	case D3D11_RTV_DIMENSION_TEXTURE2DMS:
		view.dimension = ViewDimension::Texture2DMS;
		view.mip_level = 0;
		view.array_slice = 0;
		view.array_size = 1;
		break;
	case D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY:
		view.dimension = ViewDimension::Texture2DMSArray;
		view.mip_level = 0;
		view.array_slice = viewDesc.Texture2DMSArray.FirstArraySlice;
		view.array_size = viewDesc.Texture2DMSArray.ArraySize;
		break;
	default:
		view.dimension = ViewDimension::Other;
		break;
	}
	view.subresource = ResolveSubresource(view.mip_level, view.array_slice, resourceDesc.MipLevels);
	return view;
}

CapturedView DescribeDepthStencilView(const D3D11_DEPTH_STENCIL_VIEW_DESC& viewDesc,
	const D3D11_TEXTURE2D_DESC& resourceDesc)
{
	CapturedView view;
	view.format = PickFormat(viewDesc.Format, resourceDesc.Format);
	switch (viewDesc.ViewDimension) {
	case D3D11_DSV_DIMENSION_TEXTURE2D:
		view.dimension = ViewDimension::Texture2D;
		view.mip_level = viewDesc.Texture2D.MipSlice;
		view.array_slice = 0;
		view.array_size = 1;
		break;
	case D3D11_DSV_DIMENSION_TEXTURE2DARRAY:
		view.dimension = ViewDimension::Texture2DArray;
		view.mip_level = viewDesc.Texture2DArray.MipSlice;
		view.array_slice = viewDesc.Texture2DArray.FirstArraySlice;
		view.array_size = viewDesc.Texture2DArray.ArraySize;
		break;
	case D3D11_DSV_DIMENSION_TEXTURE2DMS:
		view.dimension = ViewDimension::Texture2DMS;
		view.mip_level = 0;
		view.array_slice = 0;
		view.array_size = 1;
		break;
	case D3D11_DSV_DIMENSION_TEXTURE2DMSARRAY:
		view.dimension = ViewDimension::Texture2DMSArray;
		view.mip_level = 0;
		view.array_slice = viewDesc.Texture2DMSArray.FirstArraySlice;
		view.array_size = viewDesc.Texture2DMSArray.ArraySize;
		break;
	default:
		view.dimension = ViewDimension::Other;
		break;
	}
	view.subresource = ResolveSubresource(view.mip_level, view.array_slice, resourceDesc.MipLevels);
	return view;
}

} // namespace ets2dc_capture
