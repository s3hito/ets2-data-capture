#include "ETS2Hook.h"

#include <wrl/client.h>
#include <wincodec.h>
#include <ShlObj_core.h>
#include <hidusage.h>
#include <strsafe.h>
#include <chrono>
#include <string>
#include <locale>
#include <codecvt>
#include <filesystem>


#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include "imgui/imgui.h"
#include "imgui/imgui_impl_dx11.h"
#include "imgui/imgui_impl_win32.h"

#include "config.h"
#include "ets2dc_imgui.h"
#include "ets2dc_telemetry.h"
#include "TelemetryFile.h"
#include "session_metadata.h"

#define MAX_CCH 256

namespace {

ets2dc_capture::SourceOrientation loadConfiguredOrientation(const char* key, const char* defaultValue, const char* label)
{
	std::string value = ets2dc_config::get(std::string(key), std::string(defaultValue));
	ets2dc_capture::SourceOrientation orientation = ets2dc_capture::SourceOrientation::Unknown;
	if (!ets2dc_capture::parseSourceOrientation(value, orientation)) {
		PLOGE << "Invalid " << label << " source orientation '" << value
			<< "' (expected top-down, bottom-up or unknown); treating as unknown/unverified";
		orientation = ets2dc_capture::SourceOrientation::Unknown;
	}
	PLOGI << label << " source orientation: " << ets2dc_capture::orientationName(orientation);
	return orientation;
}

} // namespace

using namespace Microsoft::WRL;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

WNDPROC ETS2Hook::ETS2_hWndProc = nullptr;
ETS2Hook* ETS2Hook::pThis = nullptr;

ETS2Hook::ETS2Hook() : Initialized(false), capturing(0), simulate(false), inputCaptured(false), queue(100), telemetryFile(nullptr),
	captureDepth(0)
{
	imageFolder = ets2dc_config::get(ets2dc_config::keys::image_folder, ets2dc_config::default_values::image_folder);
	imageFileFormat = ets2dc_config::get(ets2dc_config::keys::image_file_format, ets2dc_config::default_values::image_file_format);
	imageFileName = ets2dc_config::get(ets2dc_config::keys::image_file_name, ets2dc_config::default_values::image_file_name);
	consecutiveFramesCapture = ets2dc_config::get(ets2dc_config::keys::consecutive_frames, ets2dc_config::default_values::consecutive_frames);
	secondsBetweenCaptures = ets2dc_config::get(ets2dc_config::keys::seconds_between_captures, ets2dc_config::default_values::seconds_between_captures);
	colorOrientation = loadConfiguredOrientation(ets2dc_config::keys::color_orientation,
		ets2dc_config::default_values::color_orientation, "Color");
	dpOrientation = loadConfiguredOrientation(ets2dc_config::keys::dp_orientation,
		ets2dc_config::default_values::dp_orientation, "DP");
	drOrientation = loadConfiguredOrientation(ets2dc_config::keys::dr_orientation,
		ets2dc_config::default_values::dr_orientation, "DR");
	
	// TODO: Session management
	// Reinit session number every day
	stats.session = ets2dc_config::get(ets2dc_config::keys::last_session, ets2dc_config::default_values::last_session);

	PLOGI << "Configuration -------------------------------";
	PLOGI << "Image folder: " << imageFolder;
	PLOGI << "Image file Format: " << imageFileFormat;
	PLOGI << "Image file Name: " << imageFileName;
	PLOGI << "Consecutive frames: " << consecutiveFramesCapture;
	PLOGI << "Seconds Between Captures: " << secondsBetweenCaptures;
	PLOGI << "Last session recorded: " << stats.session;
	PLOGI << "----------------------------------------------";

	appSettings = new AppSettings();
}

ETS2Hook::~ETS2Hook()
{
	capturing = false;
	captureThreadRunning = false;

	CloseTelemetryFile();

	shutdownImGui();
	shutdownInput();

	pDeviceContext->Release();
	pDevice->Release();

	delete appSettings;
}

HRESULT ETS2Hook::Init(IDXGISwapChain* pSwapChain)
{
	HRESULT hr = S_OK;

	if (pDevice == nullptr) {
		//hr = pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&pSwapchainImageTexture);

		//if (SUCCEEDED(hr)) {
		//	PLOGD << "Swapchain texture grabbed succesfully";
		//}

		hr = pSwapChain->GetDevice(__uuidof(ID3D11Device), (void**)&pDevice);

		if (SUCCEEDED(hr)) {
			pDevice->GetImmediateContext(&pDeviceContext);

			initImGui(pSwapChain, pDevice, pDeviceContext);
			initInput();

			// Buffer saving thread
			std::thread(&ETS2Hook::saveBuffer, this).detach();
			
			Initialized = true;
			PLOGD << "Euro Truck Simulator 2 Hook initialized";
		}
	}

	return hr;
}

#pragma region ImGui Stuff
void ETS2Hook::initImGui(IDXGISwapChain* pSwapChain, ID3D11Device* pDevice, ID3D11DeviceContext* pDeviceContext)
{
	DXGI_SWAP_CHAIN_DESC desc;
	pSwapChain->GetDesc(&desc);
	outputWindow = desc.OutputWindow;

	IMGUI_CHECKVERSION();
	ImGui::CreateContext();	
	ImGuiIO& io = ImGui::GetIO(); (void)io;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableSetMousePos;
	io.Fonts->AddFontDefault();

	ImGui_ImplWin32_Init(desc.OutputWindow);
	ImGui_ImplDX11_Init(pDevice, pDeviceContext);

    ImGui::StyleColorsDark();
}


void ETS2Hook::renderImGui()
{
	// std::cout << "Drawing ImGui window" << std::endl;
	ImGuiIO& io = ImGui::GetIO();
	io.MouseDrawCursor = true;
	io.WantCaptureMouse = true;

	ImGui_ImplDX11_NewFrame();
	ImGui_ImplWin32_NewFrame();
	ImGui::NewFrame();

	// Here goes our own ImGui drawing code
	appSettings->Draw("ETS2DataCapture settings");
		
	if (ImGui::Begin("ETS2DataCapture settings")) {
		ImGui::Separator();		
		ImGui::Text("Total frames captured since start: %d", stats.total_frames);
		ImGui::Text("Current session: %d", stats.session);
		ImGui::Text("Current frame: %d", stats.frame);
		ImGui::End();
	}

	if (appSettings->hasChanged())
	{
		PLOGD << "Settings changed";
		updateSettings();
	}

	ImGui::EndFrame();
	ImGui::Render();
	ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}

void ETS2Hook::shutdownImGui()
{
	ImGui_ImplDX11_Shutdown();
	ImGui_ImplWin32_Shutdown();
	ImGui::DestroyContext();
}

void ETS2Hook::updateSettings()
{
	consecutiveFramesCapture = appSettings->consecutiveFrames;
	secondsBetweenCaptures = appSettings->secondsBetweenSnapshots;	
	
	// This is a stupid trick, now it allways record real depth texture,
	// change settings and gui to be able to choose it
	captureDepth = appSettings->captureDepth * 2;	

	captureTelemetry = appSettings->captureTelemetry;
	simulate = appSettings->simulate;

	capturing = appSettings->isCapturing ? 1 : 0;
	PLOGD << "Capturing state set to: " << capturing;

	plog::get()->setMaxSeverity(plog::Severity(appSettings->currentLogLevel));
	PLOGI << "Log severity level set to: " << appSettings->currentLogLevel;
}
#pragma endregion

#pragma region Input handling stuff
void ETS2Hook::initInput()
{
	std::cout << "Hooking ETS2 Window Proc" << std::endl;
	pThis = this;
	ETS2_hWndProc = (WNDPROC)SetWindowLongPtr(outputWindow, GWLP_WNDPROC, (LONG_PTR)hWndProcWrapper);

	// mouseHookHandle = SetWindowsHookEx(WH_MOUSE_LL, mouseHookWrapper, NULL, 0);
}

void ETS2Hook::shutdownInput()
{
	if (outputWindow == nullptr || ETS2_hWndProc == nullptr) {
		return;
	}

	std::cout << "Unhooking ETS2 window input" << std::endl;	
	SetWindowLongPtr(outputWindow, GWLP_WNDPROC, (LONG_PTR)ETS2_hWndProc);
	pThis = nullptr;

	// UnhookWindowsHookEx(mouseHookHandle);	
}

LRESULT CALLBACK ETS2Hook::hWndProcWrapper(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	if (pThis != nullptr) {
		return pThis->hWndProc(hWnd, uMsg, wParam, lParam);
	}
	else if (ETS2_hWndProc != nullptr) {
		return CallWindowProc(ETS2_hWndProc, hWnd, uMsg, wParam, lParam);
	}
	return DefWindowProc(hWnd, uMsg, wParam, lParam);

}

LRESULT CALLBACK ETS2Hook::hWndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
	switch (uMsg) {
		case WM_KEYDOWN: {
			// VK_OEM_3 (0xC0) is the backtick/tilde key
			if (wParam == VK_OEM_3 && GetKeyState(VK_CONTROL) & 0x8000) {
				std::wcout << "Setting drawEnabled to " << !imGuiDrawEnabled << std::endl;
				imGuiDrawEnabled = !imGuiDrawEnabled;
			}
			break;
		}
		case WM_INPUT: {
			HRAWINPUT rawInput = (HRAWINPUT)lParam;
			UINT dwSize = 0;
			if (GetRawInputData((HRAWINPUT)rawInput, RID_INPUT, nullptr, &dwSize, sizeof(RAWINPUTHEADER)) == -1) {
				break;
			}

			LPBYTE lpb = new BYTE[dwSize];
			if (lpb == nullptr) {
				break;
			}

			if (GetRawInputData((HRAWINPUT)lParam, RID_INPUT, lpb, &dwSize, sizeof(RAWINPUTHEADER)) != dwSize) {
				std::cout << "GetRawInputData does not return correct size !" << std::endl;
			}

			RAWINPUT* raw = (RAWINPUT*)lpb;

			if (raw->header.dwType == RIM_TYPEMOUSE) {
				if (raw->data.mouse.usButtonFlags)
					processRawMouse(raw->data.mouse);

				/*
				TCHAR szTempOutput[MAX_CCH];
				HRESULT hResult = StringCchPrintf(szTempOutput, MAX_CCH,
					TEXT("Mouse: usFlags=%04x ulButtons=%04x usButtonFlags=%04x usButtonData=%04x ulRawButtons=%04x lLastX=%04x lLastY=%04x ulExtraInformation=%04x\r\n"),
					raw->data.mouse.usFlags,
					raw->data.mouse.ulButtons,
					raw->data.mouse.usButtonFlags,
					raw->data.mouse.usButtonData,
					raw->data.mouse.ulRawButtons,
					raw->data.mouse.lLastX,
					raw->data.mouse.lLastY,
					raw->data.mouse.ulExtraInformation);
				std::wcout << std::dec << szTempOutput << std::endl;
				*/
			}

			delete[]lpb;
			break;
		}
	}

	if (imGuiDrawEnabled) {
		return ImGui_ImplWin32_WndProcHandler(hWnd, uMsg, wParam, lParam);		
	}
	else {
		return CallWindowProc(ETS2_hWndProc, hWnd, uMsg, wParam, lParam);
	}	
}
#pragma endregion

#pragma region MouseHook stuff
LRESULT ETS2Hook::mouseHookWrapper(int nCode, WPARAM wParam, LPARAM lParam)
{
	return pThis->mouseHook(nCode, wParam, lParam);
}
LRESULT ETS2Hook::mouseHook(int nCode, WPARAM wParam, LPARAM lParam)
{
	if (nCode < 0) {
		return CallNextHookEx(mouseHookHandle, nCode, wParam, lParam);
	}

	if (imGuiDrawEnabled) {
		std::cout << "mousehook called, imGuiDrawEnabled: " << imGuiDrawEnabled << std::endl;
		return 1;
	}

	return CallNextHookEx(mouseHookHandle, nCode, wParam, lParam);
}
#pragma endregion

#pragma region Raw Input stuff
void ETS2Hook::getRawMouseDevice()
{
	UINT numDevices;
	GetRegisteredRawInputDevices(NULL, &numDevices, sizeof(RAWINPUTDEVICE));

	RAWINPUTDEVICE* devices = new RAWINPUTDEVICE[numDevices];
	GetRegisteredRawInputDevices(devices, &numDevices, sizeof(RAWINPUTDEVICE));
	
	for (UINT i = 0; i < numDevices; i++) {
		if (devices[i].usUsagePage == HID_USAGE_PAGE_GENERIC && devices[i].usUsage == HID_USAGE_GENERIC_MOUSE) {
			std::cout << std::hex << "Mouse device found flags: " << devices[i].dwFlags << std::endl;
			ETS2RidMouse.usUsagePage = devices[i].usUsagePage;
			ETS2RidMouse.usUsage = devices[i].usUsage;
			ETS2RidMouse.dwFlags = devices[i].dwFlags;
			ETS2RidMouse.hwndTarget = devices[i].hwndTarget;
		}
	}

	delete[] devices;
}

void ETS2Hook::startRawInputCapture()
{
	if (inputCaptured) {
		// Already captured
		return;
	}

	if (ETS2RidMouse.usUsage != HID_USAGE_GENERIC_MOUSE) {
		getRawMouseDevice();
	}

	RAWINPUTDEVICE rid;
	rid.usUsagePage = HID_USAGE_PAGE_GENERIC;          // HID_USAGE_PAGE_GENERIC
	rid.usUsage = HID_USAGE_GENERIC_MOUSE;              // HID_USAGE_GENERIC_MOUSE
	rid.dwFlags = RIDEV_NOLEGACY;						// adds mouse and also ignores legacy mouse messages
	rid.hwndTarget = outputWindow;

	if (RegisterRawInputDevices(&rid, 1, sizeof(rid)) == FALSE) {
		wchar_t buf[256];
		FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
			NULL, GetLastError(), MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
			buf, (sizeof(buf) / sizeof(wchar_t)), NULL);
		std::cout << buf << std::endl;
	}
	else {
		std::cout << "Raw input mouse device registered" << std::endl;
		inputCaptured = true;
	}
}

void ETS2Hook::endRawInputCapture()
{
	if (inputCaptured) {
		RegisterRawInputDevices(&ETS2RidMouse, 1, sizeof(ETS2RidMouse));
		inputCaptured = false;
	}	
}
void ETS2Hook::processRawMouse(RAWMOUSE rawMouse)
{
	ImGuiIO& io = ImGui::GetIO();

	switch (rawMouse.usButtonFlags) 
	{
		case RI_MOUSE_LEFT_BUTTON_DOWN:
			io.MouseDown[0] = true;
			break;
		case RI_MOUSE_RIGHT_BUTTON_DOWN:
			io.MouseDown[1] = true;
			break;
		case RI_MOUSE_MIDDLE_BUTTON_DOWN:
			io.MouseDown[2] = true;
			break;
		case RI_MOUSE_LEFT_BUTTON_UP:
			io.MouseDown[0] = false;
			break;
		case RI_MOUSE_RIGHT_BUTTON_UP:
			io.MouseDown[1] = false;
			break;
		case RI_MOUSE_MIDDLE_BUTTON_UP:
			io.MouseDown[2] = false;
			break;
		default:
			// Nothing to do
			break;
	}
}
#pragma endregion

#pragma region Snapshotting stuff
/// <summary>
/// Takes a screenshot from the current swapChain
/// </summary>
/// <param name="pSwapChain"></param>
/// <param name="fileName">L"C:\\Users\\david\\Documents\\ETS2_CAPTURE\\captures\\screenshot.jpg"</param>
/// <returns></returns>
HRESULT ETS2Hook::TakeScreenshot1(IDXGISwapChain* pSwapChain)
{
	ID3D11Texture2D* pScreenshotTexture;
	HRESULT hr = pSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&pScreenshotTexture);
	std::wstring fileName = GenerateFileName();
	
	if (FAILED(hr) || pScreenshotTexture == NULL) 
	{
		PLOGE << "Error capturing buffer for screenshot to " << fileName;
	}
	else
	{
		std::string fname;
		std::wstring_convert<std::codecvt_utf8<wchar_t>> conv1;
		fname = conv1.to_bytes(fileName);

		TextureBuffer* texture = new TextureBuffer(pDevice, pDeviceContext, pScreenshotTexture, TextureBuffer::Type::Color,
			screenshotViewFormat, colorOrientation);
		texture->save(fname.c_str());
	}
		
	return hr;
}

/// <summary>
/// Takes a screenshot from the current SwapChain.
/// Uses a producer-consumer queue to save the file in background, different thread
/// </summary>
/// <param name="pSwapChain"></param>
/// <param name="fileName"></param>
/// <returns></returns>
HRESULT ETS2Hook::TakeScreenshot2()
{
	HRESULT hr = S_OK;
	bool capture = false;
	std::wstring file_name = GenerateFileName();

	SnapshotData* data = new SnapshotData();
	data->fileName = file_name;
	data->frame_stats = stats;

	if (!simulate) 
	{
		if (pScreenshotTexture != nullptr)
		{
			PLOGV << "Screenshot texture: \n" << ets2dc_utils::DumptTextureData(pScreenshotTexture);
			TextureBuffer* buffer = new TextureBuffer(pDevice, pDeviceContext, pScreenshotTexture, TextureBuffer::Type::Color,
				screenshotViewFormat, colorOrientation);

			if (buffer->type != TextureBuffer::Type::Invalid)
			{
				data->image = buffer;
				capture = true;
			}
			else
			{
				delete buffer;
			}
		}

		if (pDepthTexture != nullptr && captureDepth > 0)
		{
			PLOGV << "Depth texture: \n" << ets2dc_utils::DumptTextureData(pDepthTexture);

			TextureBuffer::Type bufferType = depthTextureIsRealDepth ? TextureBuffer::Type::RealDepthTexture : TextureBuffer::Type::DepthBuffer;
			const ets2dc_capture::SourceOrientation depthOrientation = depthTextureIsRealDepth ? drOrientation : dpOrientation;
			TextureBuffer* buffer = new TextureBuffer(pDevice, pDeviceContext, pDepthTexture, bufferType,
				depthViewFormat, depthOrientation);

			if (buffer->type != TextureBuffer::Type::Invalid)
			{
				data->depth = buffer;
				capture = true;
			}
			else
			{
				delete buffer;
			}
		}

		if (captureTelemetry)
		{
			// data->telemetry = new ets2dc_telemetry::telemetry_state(ets2dc_telemetry::telemetry);
			telemetryFile->Save(snapshotId, ets2dc_telemetry::telemetry);
			capture = true;
		}

		if (capture)
		{
			queue.enqueue(data);
		}
		else {
			hr = E_FAIL;
			delete data;
		}
	}
		
	PLOGD << L"Saved ETS2 snapshot to: " << data->fileName;
	PLOGD << "Saved telemetry data: " << ets2dc_telemetry::telemetry.truck_placement.position << ';' << ets2dc_telemetry::telemetry.truck_placement.orientation << '\n';
	return hr;
}

void ETS2Hook::saveBuffer()
{
	SnapshotData* data;
	ets2dc_capture::SessionSidecar sidecar;

	while (captureThreadRunning) {
		if (capturing) {
			if (queue.try_dequeue(data)) {
				std::wstring_convert<std::codecvt_utf8<wchar_t>> conv1;
				std::string fname;
				fname = conv1.to_bytes(data->fileName);

				const bool hasImage = (data->image != nullptr);
				const bool hasDepth = (data->depth != nullptr);
				if (!hasImage && !hasDepth) {
					delete data;
					continue;
				}

				const std::filesystem::path outputPath = std::filesystem::u8path(fname);
				const std::string sessionDir = outputPath.parent_path().u8string();
				const std::string snapshotName = outputPath.filename().u8string();

				ets2dc_capture::StreamMetadata colorMeta;
				ets2dc_capture::StreamMetadata depthMeta;
				ets2dc_capture::DepthStats depthStats;
				ets2dc_capture::CaptureResult result;

				if (hasImage) {
					result = data->image->analyze(colorMeta, nullptr);
					if (!result.ok()) {
						PLOGE << "Rejecting snapshot '" << snapshotName << "': color "
							<< ets2dc_capture::captureErrorName(result.code) << " - " << result.message;
						delete data;
						continue;
					}
				}
				if (hasDepth) {
					result = data->depth->analyze(depthMeta, &depthStats);
					if (!result.ok()) {
						PLOGE << "Rejecting snapshot '" << snapshotName << "': depth "
							<< ets2dc_capture::captureErrorName(result.code) << " - " << result.message;
						delete data;
						continue;
					}
				}

				if (!sidecar.is_open_for(sessionDir)) {
					result = sidecar.reset(sessionDir);
					if (!result.ok()) {
						PLOGE << "Error initializing session sidecar: " << result.message;
						delete data;
						continue;
					}
				}

				const std::string colorFile = hasImage ? (snapshotName + ".bmp") : std::string();
				const std::string depthFile = hasDepth ? (snapshotName + ".depth.raw") : std::string();
				result = sidecar.prepareSnapshot(snapshotName,
					hasImage ? &colorMeta : nullptr,
					hasDepth ? &depthMeta : nullptr,
					hasDepth ? &depthStats : nullptr,
					colorFile, depthFile);
				if (!result.ok()) {
					PLOGE << "Error writing session sidecar: " << result.message;
					delete data;
					continue;
				}

				if (data->image != nullptr)
				{
					data->image->save(fname.c_str());
				}

				if (data->depth != nullptr)
				{
					data->depth->save(fname.c_str());
				}

				PLOGD << "Dequeed frame: " << data->fileName;
				delete data;
			}
		}
	}
}
#pragma endregion

#pragma region DirectX 11 Hooks
void ETS2Hook::DrawHook(ets2dc_dx11hook::Draw oDraw, ID3D11DeviceContext* context, UINT VertexCount, UINT StartVertexLocation)
{	
	if (IsCapturing()) {
		const bool needScreenshot = (pScreenshotTexture == nullptr);
		const bool needDepthBuffer = (captureDepth > 0 && pDepthTexture == nullptr);

		// Only query render targets while there is still something to update
		if (needScreenshot || needDepthBuffer) {
			// Last draw to depth texture reveals final render target
			// and depth buffer
			ID3D11RenderTargetView* renderTargetView = nullptr;
			ID3D11DepthStencilView* depthStencilView = nullptr;
			context->OMGetRenderTargets(1, &renderTargetView, &depthStencilView);

			if (needScreenshot && renderTargetView != nullptr)
			{
				ID3D11Resource* res = nullptr;
				renderTargetView->GetResource(&res);
				D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
				renderTargetView->GetDesc(&rtvDesc);
				DXGI_FORMAT capturedViewFormat = rtvDesc.Format;

				if (res != nullptr)
				{
					if (pLastScreenshotTexture != nullptr) {
						pLastScreenshotTexture->Release();
						pLastScreenshotTexture = nullptr;
					}
					if (SUCCEEDED(res->QueryInterface(&pLastScreenshotTexture)) && pLastScreenshotTexture != nullptr) {
						if (capturedViewFormat == DXGI_FORMAT_UNKNOWN) {
							D3D11_TEXTURE2D_DESC resourceDesc = {};
							pLastScreenshotTexture->GetDesc(&resourceDesc);
							capturedViewFormat = resourceDesc.Format;
						}
						lastScreenshotViewFormat = capturedViewFormat;
					}
					res->Release();
				}

				PLOGV << "Render buffer resource grabbed";
			}

			// Keep the last bound depth-stencil buffer as a fallback when the game
			// doesn't expose a float depth render target (or depth capture is level 1)
			if (needDepthBuffer && depthStencilView != nullptr)
			{
				ID3D11Resource* res = nullptr;
				depthStencilView->GetResource(&res);
				D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
				depthStencilView->GetDesc(&dsvDesc);
				DXGI_FORMAT capturedViewFormat = dsvDesc.Format;

				if (res != nullptr)
				{
					if (pLastDepthTexture != nullptr) {
						pLastDepthTexture->Release();
						pLastDepthTexture = nullptr;
					}
					if (SUCCEEDED(res->QueryInterface(&pLastDepthTexture)) && pLastDepthTexture != nullptr) {
						if (capturedViewFormat == DXGI_FORMAT_UNKNOWN) {
							D3D11_TEXTURE2D_DESC resourceDesc = {};
							pLastDepthTexture->GetDesc(&resourceDesc);
							capturedViewFormat = resourceDesc.Format;
						}
						lastDepthViewFormat = capturedViewFormat;
					}
					res->Release();
				}

				PLOGV << "Depth buffer resource grabbed";
			}

			if (renderTargetView != nullptr) {
				renderTargetView->Release();
			}
			if (depthStencilView != nullptr) {
				depthStencilView->Release();
			}
		}
	}

	oDraw(context, VertexCount, StartVertexLocation);
}

HRESULT ETS2Hook::CreateTexture2DHook(ets2dc_dx11hook::CreateTexture2D oCreateTexture2D, ID3D11Device* device, D3D11_TEXTURE2D_DESC* pDesc, D3D11_SUBRESOURCE_DATA* pInitialData, ID3D11Texture2D** ppTexture2D)
{
	HRESULT result = oCreateTexture2D(device, pDesc, pInitialData, ppTexture2D);

	// Code only for debugging purpose
	// 
	//if (!FAILED(result) && *ppTexture2D != nullptr && pDesc->BindFlags == D3D11_BIND_DEPTH_STENCIL)
	//{
	//	PLOGD << "---------------------------------------------------" << std::endl
	//		<< "Depth texture created " << std::endl
	//		<< ets2dc_utils::DumptTextureData(*ppTexture2D);
	//}

	return result;
}

void ETS2Hook::ClearDepthStencilViewHook(ets2dc_dx11hook::ClearDepthStencilView oClearDepthStencilView, ID3D11DeviceContext* deviceContext, ID3D11DepthStencilView* pDepthStencilView, UINT ClearFlags, FLOAT Depth, UINT8 Stencil)
{
	ID3D11Resource* res = nullptr;

	// This is a simple way to capture depth-stencil buffer,
	// the problem is there is no simple way to get render-buffer as ETS2
	// uses a temp buffer for this, so we capture both in Draw function
	// 
	// pDepthStencilView->GetResource(&res);
	// if (res != nullptr)
	// {
	//	res->QueryInterface(&pLastDepthTexture);
	// 	res->Release();
	//}

	oClearDepthStencilView(deviceContext, pDepthStencilView, ClearFlags, Depth, Stencil);
}

void ETS2Hook::ClearRenderTargetViewHook(ets2dc_dx11hook::ClearRenderTargetView oClearRenderTargetView, ID3D11DeviceContext* deviceContext, ID3D11RenderTargetView* pRenderTargetView, const FLOAT ColorRGBA[4])
{
	static int clearCalls = 0;
	static int clearDebugBudget = 12;

	if (Initialized && IsCapturing())
	{
		if (frameStart)
		{
			clearCalls = 0;
			frameStart = false;
		}		

		// The "real depth" texture is a float render target cleared every frame.
		// Don't depend on it being exactly the second ClearRenderTargetView call of the
		// frame (clear order/count varies between game versions): prefer the second call
		// like the original heuristic, but accept any float render target as candidate.
		if (captureDepth >= 2 && pDepthTexture == nullptr)
		{
			ID3D11Resource *resource = nullptr;
			pRenderTargetView->GetResource(&resource);

			if (resource != nullptr)
			{
				ID3D11Texture2D* texture = nullptr;
				if (SUCCEEDED(resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&texture)) && texture != nullptr)
				{
					D3D11_TEXTURE2D_DESC desc;
					texture->GetDesc(&desc);

					if (clearDebugBudget > 0)
					{
						clearDebugBudget--;
						PLOGD << "ClearRenderTargetView #" << clearCalls << ": " << desc.Width << "x" << desc.Height
							<< " format " << (int)desc.Format;
					}

					const bool isRealDepthFormat = desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;

					if (isRealDepthFormat && (clearCalls == 1 || pRealDepthCandidate == nullptr))
					{
						if (pRealDepthCandidate != nullptr) {
							pRealDepthCandidate->Release();
						}
						pRealDepthCandidate = texture; // keep the reference owned by QI
						texture = nullptr;
						D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
						pRenderTargetView->GetDesc(&rtvDesc);
						realDepthViewFormat = rtvDesc.Format != DXGI_FORMAT_UNKNOWN ? rtvDesc.Format : desc.Format;

						PLOGD << "Real depth candidate texture grabbed from call #" << clearCalls;
					}

					if (texture != nullptr) {
						texture->Release();
					}
				}

				resource->Release();
			}
		}
	}

	oClearRenderTargetView(deviceContext, pRenderTargetView, ColorRGBA);
	clearCalls++;
}

HRESULT ETS2Hook::PresentHook(ets2dc_dx11hook::Present oPresent, IDXGISwapChain* swapChain, UINT SyncInterval, UINT Flags)
{
	if (!Initialized)
	{
		Init(swapChain);
	}
	

	// Don't need a class property for this, as this class is singleton during app life
	static clock::time_point timer = clock::now(); 

	duration delta = clock::now() - timer;	

	if (IsCapturing()) {
		CaptureBlock(delta.count());
	}
	else {
		PauseBlock(delta.count());		
	}
	
	HRESULT result = oPresent(swapChain, SyncInterval, Flags);
	timer = clock::now();

	frameStart = true;
	return result;
}
#pragma endregion

#pragma region Capture and Pause blocks


void ETS2Hook::CaptureBlock(float deltaTime)
{
	static float accumDelta = 0.0f;

	// End raw input capture just in case is not stopped now
	endRawInputCapture();

	if (IsCapturing()) {
		// Take ownership of the most recently grabbed render target texture
		if (pScreenshotTexture == nullptr && pLastScreenshotTexture != nullptr) {
			pScreenshotTexture = pLastScreenshotTexture;
			pLastScreenshotTexture = nullptr;
			screenshotViewFormat = lastScreenshotViewFormat;
			lastScreenshotViewFormat = DXGI_FORMAT_UNKNOWN;
		}

		// Prefer the float "real depth" render target if the game cleared one
		if (captureDepth > 0 && pDepthTexture == nullptr && pRealDepthCandidate != nullptr) {
			pDepthTexture = pRealDepthCandidate;
			pRealDepthCandidate = nullptr;
			depthTextureIsRealDepth = true;
			depthViewFormat = realDepthViewFormat;
			realDepthViewFormat = DXGI_FORMAT_UNKNOWN;
			PLOGD << "Using real depth (float) render target as depth texture";
		}

		// Fall back to the depth-stencil buffer if no float depth target was found
		if (captureDepth > 0 && pDepthTexture == nullptr && pLastDepthTexture != nullptr) {
			pDepthTexture = pLastDepthTexture;
			pLastDepthTexture = nullptr;
			depthTextureIsRealDepth = false;
			depthViewFormat = lastDepthViewFormat;
			lastDepthViewFormat = DXGI_FORMAT_UNKNOWN;
			PLOGD << "Using depth-stencil buffer as depth texture";
		}

		const bool depthReady = (captureDepth == 0 || pDepthTexture != nullptr);
		if (!depthReady || pScreenshotTexture == nullptr)
		{
			// return until both references are grabbed
			PLOGV << "Depth or Render buffer not grabbed";
			return;
		}

		// capture just restarted
		if (capturing == 1) {
			// this is a new session, reset counters
			stats.snapshot_time = std::chrono::system_clock::now();
			stats.session++;
			stats.frame = 0;

			// Save last session value in config file
			ets2dc_config::begin_save_session();
			ets2dc_config::set(ets2dc_config::keys::last_session, (int)stats.session);
			ets2dc_config::end_save_session();

			// Initialize telemetry file and file format strings
			GenerateFileFormatString();
			InitTelemetryFile();

			accumDelta = 0.0f;
			capturing = 2;
		}		

		if (accumDelta >= (1.0f / consecutiveFramesCapture)) {
			PLOGV << "Time elapsed since last snapshot: " << accumDelta << " taking a new snapshot";
			stats.snapshot_time = std::chrono::system_clock::now();
			stats.frame++;
			stats.total_frames++;

			TakeScreenshot2();
			accumDelta = 0.0f;
		}
		else 
		{
			accumDelta += deltaTime;
		}
	}	
}

void ETS2Hook::PauseBlock(float deltaTime)
{
	// Reset textures, we have gone to pause state
	// Just in case ETS2 decides to change context and
	// invalidate current buffers
	if (pDepthTexture != nullptr)
	{
		pDepthTexture->Release();
		pDepthTexture = nullptr;
		depthViewFormat = DXGI_FORMAT_UNKNOWN;
		depthTextureIsRealDepth = false;
		PLOGV << "Depth texture released";
	}
	
	if (pScreenshotTexture != nullptr)
	{
		pScreenshotTexture->Release();
		pScreenshotTexture = nullptr;
		screenshotViewFormat = DXGI_FORMAT_UNKNOWN;
		PLOGV << "Render texture released";
	}

	if (pRealDepthCandidate != nullptr)
	{
		pRealDepthCandidate->Release();
		pRealDepthCandidate = nullptr;
		realDepthViewFormat = DXGI_FORMAT_UNKNOWN;
	}

	if (pLastScreenshotTexture != nullptr)
	{
		pLastScreenshotTexture->Release();
		pLastScreenshotTexture = nullptr;
		lastScreenshotViewFormat = DXGI_FORMAT_UNKNOWN;
	}

	if (pLastDepthTexture != nullptr)
	{
		pLastDepthTexture->Release();
		pLastDepthTexture = nullptr;
		lastDepthViewFormat = DXGI_FORMAT_UNKNOWN;
	}

	// Do Gui management
	if (imGuiDrawEnabled && ets2dc_telemetry::output_paused) {
		startRawInputCapture();
		renderImGui();
	}
	else {
		endRawInputCapture();
	}
}

#pragma endregion

#pragma region Other usefull functions
bool ETS2Hook::IsCapturing()
{
	// capturing==1 -> just restarted, capturing==2 -> already running
	return ((capturing==1 || capturing==2) && !ets2dc_telemetry::output_paused);
}

void ETS2Hook::GenerateFileFormatString()
{
	std::wstring folderName = stats.formatted(imageFolder);
	if (!ets2dc_utils::CreateFolderIfNotExists(folderName)) {
		PLOGE << L"Error creating capture folder: " << folderName;
	}
	formatString = folderName + imageFileName;
}

const std::wstring ETS2Hook::GenerateFileName()
{
	std::wstring fileName;

	try {
		fileName = stats.formatted(formatString);
		snapshotId = stats.formatted(imageFileName);
	}
	catch (const std::exception& e) {
		PLOGE << "Error trying to format file name variables: " << e.what();
		std::wstring name(ets2dc_config::default_values::image_folder);
		name += ets2dc_config::default_values::image_file_name;

		fileName = stats.formatted(name);
		snapshotId = stats.formatted(ets2dc_config::default_values::image_file_name);
	}

	return fileName;
}

void ETS2Hook::InitTelemetryFile()
{
	CloseTelemetryFile();
	std::wstring folderName = stats.formatted(imageFolder);
	std::wstring telemetryFileName = folderName + L"telemetry.txt";
	telemetryFile = new TelemetryFile(telemetryFileName.c_str());
}

void ETS2Hook::CloseTelemetryFile()
{
	delete telemetryFile;
}
#pragma endregion