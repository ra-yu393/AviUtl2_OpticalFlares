#include "preview.h"
#include "../core/log.h"
#include "../gpu/state_guard.h"
#include "../host/host.h"

#include <d3d11_4.h>
#include <windowsx.h>
#include <algorithm>
#include <iterator>

namespace flare::ui {

using Microsoft::WRL::ComPtr;

namespace {
const wchar_t* kPreviewClass = L"FlareProtoPreview";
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
	using_host_ = false;
}

bool Preview::init_device(bool share_host) {
	release_device();
	ID3D11Device* host = host::host_device();
	if (share_host) {
		if (!host) {
			FWARN(L"プレビュー: 本体のデバイスを取得できないため、別デバイスで作ります");
		} else if (!host::is_multithread_protected(host)) {
			FWARN(L"プレビュー: 本体のデバイスはマルチスレッド保護が無効のため共有しません(描画スレッドと衝突するため)。別デバイスで作ります");
		} else {
			device_ = host;
			using_host_ = true;
		}
	}
	if (!device_) {
		ComPtr<IDXGIAdapter> adapter;
		if (host) {
			ComPtr<IDXGIDevice> dxgi;
			if (SUCCEEDED(host->QueryInterface(IID_PPV_ARGS(&dxgi)))) dxgi->GetAdapter(&adapter);
		}
		const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
		const HRESULT hr = D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
			D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &device_, nullptr, nullptr);
		if (FAILED(hr)) {
			FERR(L"プレビュー: D3D11デバイスを作れません hr=0x%08X", static_cast<unsigned>(hr));
			return false;
		}
	}
	device_->GetImmediateContext(&ctx_);
	host::log_device_info(device_.Get(), using_host_ ? L"プレビュー(本体と共有)" : L"プレビュー(別デバイス・同じアダプター)");

	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIAdapter> adapter;
	ComPtr<IDXGIFactory2> factory;
	if (FAILED(device_.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) {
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
	HRESULT hr;
	{
		ComPtr<ID3D11Multithread> mt;
		if (using_host_) ctx_.As(&mt);
		if (mt) mt->Enter();
		hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &sd, nullptr, nullptr, &swapchain_);
		if (mt) mt->Leave();
	}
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
	ComPtr<ID3D11Multithread> mt;
	if (using_host_) ctx_.As(&mt);
	if (mt) mt->Enter();
	ctx_->OMSetRenderTargets(0, nullptr, nullptr);
	const HRESULT hr = swapchain_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
	if (mt) mt->Leave();
	if (FAILED(hr)) FWARN(L"プレビュー: ResizeBuffers 失敗 hr=0x%08X", static_cast<unsigned>(hr));
	render();
}

void Preview::set_light_offset(float x, float y, int scene_w, int scene_h) {
	light_x_ = x;
	light_y_ = y;
	scene_w_ = std::max(scene_w, 1);
	scene_h_ = std::max(scene_h, 1);
}

void Preview::set_look(float brightness, float scale) {
	brightness_ = brightness;
	scale_ = scale;
}

void Preview::client_to_scene(int cx, int cy, float* sx, float* sy) const {
	RECT rc;
	GetClientRect(hwnd_, &rc);
	const float w = static_cast<float>(std::max<LONG>(rc.right, 1));
	const float h = static_cast<float>(std::max<LONG>(rc.bottom, 1));
	const float s = std::min(w / scene_w_, h / scene_h_);
	*sx = (cx - w * 0.5f) / s;
	*sy = (cy - h * 0.5f) / s;
}

void Preview::render() {
	if (!swapchain_ || !renderer_.ready()) return;
	ComPtr<ID3D11Multithread> mt;
	if (using_host_) ctx_.As(&mt);
	if (mt) mt->Enter();
	{
		ComPtr<ID3D11Texture2D> back;
		if (SUCCEEDED(swapchain_->GetBuffer(0, IID_PPV_ARGS(&back)))) {
			D3D11_TEXTURE2D_DESC desc = {};
			back->GetDesc(&desc);
			const float w = static_cast<float>(desc.Width), h = static_cast<float>(desc.Height);
			const float s = std::min(w / scene_w_, h / scene_h_);
			FlareParams p;
			p.center_x = w * 0.5f;
			p.center_y = h * 0.5f;
			p.light_x = p.center_x + light_x_ * s;
			p.light_y = p.center_y + light_y_ * s;
			p.intensity = brightness_;
			// シーンでの大きさに合わせる(最短辺の比)
			p.scale = scale_ * (std::min(scene_w_, scene_h_) * s) / std::max(std::min(w, h), 1.0f);
			p.color[0] = 1.0f; p.color[1] = 0.85f; p.color[2] = 0.66f;
			CompositeParams cp;
			cp.mode = CompositeMode::Black;
			// 本体と共有するときは、本体の描画が前提にしているステートを戻す
			StateGuard* guard = using_host_ ? new StateGuard(ctx_.Get()) : nullptr;
			const wchar_t* path = L"";
			renderer_.timer().begin(ctx_.Get());
			if (renderer_.plan(static_cast<int>(desc.Width), static_cast<int>(desc.Height))) {
				renderer_.render_light(ctx_.Get(), p);
				renderer_.composite(ctx_.Get(), back.Get(), cp, &path);
			}
			renderer_.timer().end(ctx_.Get());
			renderer_.timer().collect(ctx_.Get());
			last_gpu_ms_ = renderer_.timer().average_ms();
			delete guard;
		}
	}
	swapchain_->Present(0, 0);
	if (mt) mt->Leave();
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
			client_to_scene(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &light_x_, &light_y_);
			render();
		}
		return 0;
	case WM_LBUTTONUP:
		if (dragging_) {
			dragging_ = false;
			ReleaseCapture();
			if (on_light_committed) on_light_committed(light_x_, light_y_);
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
