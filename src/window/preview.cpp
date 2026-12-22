#include "preview.h"
#include "../core/log.h"

#include <windowsx.h>
#include <algorithm>
#include <iterator>

namespace flare::ui {

using Microsoft::WRL::ComPtr;

namespace {
const wchar_t* kPreviewClass = L"LuminousFlarePreview";
}

bool Preview::create(HWND parent, HINSTANCE inst) {
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpszClassName = kPreviewClass;
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursor(nullptr, IDC_CROSS);
	wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
	RegisterClassExW(&wc); // 2回目は失敗するが問題ない
	hwnd_ = CreateWindowExW(0, kPreviewClass, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, 16, 16, parent, nullptr, inst, this);
	return hwnd_ != nullptr;
}

void Preview::release_device() {
	swapchain_.Reset();
	renderer_ = FlareRenderer();
	ctx_.Reset();
	device_.Reset();
}

bool Preview::init_device() {
	release_device();
	ComPtr<IDXGIAdapter> adapter;
	if (ID3D11Device* host = host::host_device()) {
		ComPtr<IDXGIDevice> dxgi;
		if (SUCCEEDED(host->QueryInterface(IID_PPV_ARGS(&dxgi)))) dxgi->GetAdapter(&adapter);
	}
	const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
	HRESULT hr = D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
		D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &device_, nullptr, nullptr);
	if (FAILED(hr)) {
		FERR(L"プレビュー: D3D11デバイスを作れません hr=0x%08X", static_cast<unsigned>(hr));
		return false;
	}
	device_->GetImmediateContext(&ctx_);

	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIFactory2> factory;
	if (FAILED(device_.As(&dxgi)) || FAILED(dxgi->GetAdapter(adapter.ReleaseAndGetAddressOf())) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
		FERR(L"プレビュー: DXGIファクトリを取得できません");
		release_device();
		return false;
	}
	DXGI_SWAP_CHAIN_DESC1 sd = {};
	sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
	sd.SampleDesc.Count = 1;
	sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.BufferCount = 2;
	sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	sd.Scaling = DXGI_SCALING_STRETCH;
	sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
	hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &sd, nullptr, nullptr, &swapchain_);
	if (FAILED(hr)) {
		FERR(L"プレビュー: スワップチェーンを作れません hr=0x%08X", static_cast<unsigned>(hr));
		release_device();
		return false;
	}
	factory->MakeWindowAssociation(hwnd_, DXGI_MWA_NO_ALT_ENTER);
	if (!renderer_.init(device_.Get())) {
		release_device();
		return false;
	}
	render();
	return true;
}

void Preview::resize() {
	if (!swapchain_) return;
	ctx_->ClearState();
	const HRESULT hr = swapchain_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
	if (FAILED(hr)) FWARN(L"プレビュー: ResizeBuffers 失敗 hr=0x%08X", static_cast<unsigned>(hr));
	render();
}

void Preview::set_settings(const host::FlareSettings& settings, int scene_w, int scene_h) {
	settings_ = settings;
	settings_.finish.output = OutputMode::Black;
	scene_w_ = std::max(scene_w, 1);
	scene_h_ = std::max(scene_h, 1);
}

void Preview::set_flare(const std::string& json) { load_flare(json, &flare_); }

// シーン全体が窓に収まる倍率
float Preview::zoom(float width, float height) const { return std::min(width / scene_w_, height / scene_h_); }

void Preview::client_to_scene(int cx, int cy, double* sx, double* sy) const {
	RECT rc;
	GetClientRect(hwnd_, &rc);
	const float w = static_cast<float>(std::max<LONG>(rc.right, 1)), h = static_cast<float>(std::max<LONG>(rc.bottom, 1));
	const float z = zoom(w, h);
	*sx = (cx - w * 0.5f) / z;
	*sy = (cy - h * 0.5f) / z;
}

void Preview::render() {
	if (!swapchain_ || !renderer_.ready()) return;
	ComPtr<ID3D11Texture2D> back;
	if (FAILED(swapchain_->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
	D3D11_TEXTURE2D_DESC desc = {};
	back->GetDesc(&desc);
	const int w = static_cast<int>(desc.Width), h = static_cast<int>(desc.Height);
	const float z = zoom(static_cast<float>(w), static_cast<float>(h));
	renderer_.timer().begin(ctx_.Get());
	renderer_.render(ctx_.Get(), back.Get(), flare_, host::make_frame(settings_, scene_w_, scene_h_, w, h, z), settings_.finish, host::media_source(), nullptr);
	renderer_.timer().end(ctx_.Get());
	renderer_.timer().collect(ctx_.Get());
	last_gpu_ms_ = renderer_.timer().average_ms();
	swapchain_->Present(0, 0);
}

LRESULT CALLBACK Preview::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	if (msg == WM_NCCREATE) {
		auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
		SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
	}
	auto* self = reinterpret_cast<Preview*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	if (self && self->hwnd_ == hwnd) return self->handle(msg, wp, lp);
	return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Preview::handle(UINT msg, WPARAM wp, LPARAM lp) {
	switch (msg) {
	case WM_ERASEBKGND:
		return swapchain_ ? 1 : DefWindowProcW(hwnd_, msg, wp, lp);
	case WM_PAINT: {
		PAINTSTRUCT ps;
		BeginPaint(hwnd_, &ps);
		EndPaint(hwnd_, &ps);
		render();
		return 0;
	}
	case WM_SIZE:
		resize();
		return 0;
	case WM_LBUTTONDOWN:
		SetCapture(hwnd_);
		dragging_ = true;
		[[fallthrough]];
	case WM_MOUSEMOVE:
		if (dragging_) {
			client_to_scene(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &settings_.light_x, &settings_.light_y);
			render();
		}
		return 0;
	case WM_LBUTTONUP:
		if (dragging_) {
			dragging_ = false;
			ReleaseCapture();
			if (on_light_committed) on_light_committed(settings_.light_x, settings_.light_y);
		}
		return 0;
	case WM_CAPTURECHANGED:
		dragging_ = false;
		return 0;
	case WM_DESTROY:
		release_device();
		return 0;
	}
	return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace flare::ui
