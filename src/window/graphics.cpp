#include "graphics.h"
#include "../core/log.h"
#include "../core/names.h"

#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <vector>

namespace flare::ui {

namespace {

constexpr const wchar_t* kPopoutClass = L"LuminousFlarePopout";

ComPtr<ID3D11Texture2D> make_texture(ID3D11Device* device, int w, int h, UINT bind) {
	D3D11_TEXTURE2D_DESC d = {};
	d.Width = static_cast<UINT>(w);
	d.Height = static_cast<UINT>(h);
	d.MipLevels = d.ArraySize = 1;
	d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1;
	d.BindFlags = bind;
	ComPtr<ID3D11Texture2D> t;
	if (FAILED(device->CreateTexture2D(&d, nullptr, &t))) return nullptr;
	return t;
}

constexpr UINT kDrawBind = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;

// 縦横比を保って、枠いっぱいに切り抜きながら縮小・拡大する
std::vector<uint8_t> resample(const host::Picture& p, int w, int h) {
	std::vector<uint8_t> out(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
	const float scale = std::min(static_cast<float>(p.width) / static_cast<float>(w), static_cast<float>(p.height) / static_cast<float>(h));
	const float ox = (static_cast<float>(p.width) - scale * static_cast<float>(w)) * 0.5f, oy = (static_cast<float>(p.height) - scale * static_cast<float>(h)) * 0.5f;
	const int taps = std::clamp(static_cast<int>(scale + 0.5f), 1, 4); // 縮小のときは、間の画素も平均する
	for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
		int sum[3] = {};
		for (int j = 0; j < taps; j++) for (int i = 0; i < taps; i++) {
			const int sx = std::clamp(static_cast<int>(ox + (static_cast<float>(x) + (static_cast<float>(i) + 0.5f) / static_cast<float>(taps)) * scale), 0, p.width - 1);
			const int sy = std::clamp(static_cast<int>(oy + (static_cast<float>(y) + (static_cast<float>(j) + 0.5f) / static_cast<float>(taps)) * scale), 0, p.height - 1);
			const uint8_t* s = &p.rgba[(static_cast<size_t>(sy) * static_cast<size_t>(p.width) + static_cast<size_t>(sx)) * 4];
			for (int k = 0; k < 3; k++) sum[k] += s[k];
		}
		uint8_t* d = &out[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4];
		for (int k = 0; k < 3; k++) d[k] = static_cast<uint8_t>(sum[k] / (taps * taps));
		d[3] = 255;
	}
	return out;
}

} // namespace

void fit_size(int scene_w, int scene_h, float max_w, float max_h, int* w, int* h) {
	const float z = std::min(max_w / static_cast<float>(std::max(scene_w, 1)), max_h / static_cast<float>(std::max(scene_h, 1)));
	*w = std::max(1, static_cast<int>(static_cast<float>(scene_w) * z));
	*h = std::max(1, static_cast<int>(static_cast<float>(scene_h) * z));
}

//---------------------------------------------------------------------
// Graphics
//---------------------------------------------------------------------
bool Graphics::init() {
	ComPtr<IDXGIAdapter> adapter;
	if (ID3D11Device* host = host::host_device()) {
		ComPtr<IDXGIDevice> dxgi;
		if (SUCCEEDED(host->QueryInterface(IID_PPV_ARGS(&dxgi)))) dxgi->GetAdapter(&adapter);
	}
	const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
	const HRESULT hr = D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, nullptr,
		D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &device, nullptr, &ctx);
	if (FAILED(hr)) FERR(L"窓: D3D11デバイスを作れません hr=0x%08X", static_cast<unsigned>(hr));
	return SUCCEEDED(hr);
}

ComPtr<IDXGISwapChain1> Graphics::make_swapchain(HWND hwnd) const {
	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIAdapter> adapter;
	ComPtr<IDXGIFactory2> factory;
	if (!device || FAILED(device.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return nullptr;
	DXGI_SWAP_CHAIN_DESC1 sd = {};
	sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	sd.SampleDesc.Count = 1;
	sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	sd.BufferCount = 2;
	sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	sd.Scaling = DXGI_SCALING_STRETCH;
	sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
	ComPtr<IDXGISwapChain1> sc;
	const HRESULT hr = factory->CreateSwapChainForHwnd(device.Get(), hwnd, &sd, nullptr, nullptr, &sc);
	if (FAILED(hr)) {
		FERR(L"窓: スワップチェーンを作れません hr=0x%08X", static_cast<unsigned>(hr));
		return nullptr;
	}
	factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
	return sc;
}

//---------------------------------------------------------------------
// Canvas
//---------------------------------------------------------------------
bool Canvas::init(const Graphics& gfx) {
	gfx_ = gfx;
	return renderer_.init(gfx.device.Get());
}

void Canvas::release() { *this = Canvas(); }

bool Canvas::prepare_background(const View& view, int w, int h) {
	const host::Picture* p = view.background;
	if (!p || p->width <= 0 || p->height <= 0) return false;
	if (background_ && background_source_ == p && background_version_ == view.background_version) return true;
	background_ = make_texture(gfx_.device.Get(), w, h, D3D11_BIND_SHADER_RESOURCE);
	if (!background_) return false;
	const std::vector<uint8_t> px = resample(*p, w, h);
	gfx_.ctx->UpdateSubresource(background_.Get(), 0, nullptr, px.data(), static_cast<UINT>(w) * 4, 0);
	background_source_ = p;
	background_version_ = view.background_version;
	return true;
}

bool Canvas::render(const View& view, int w, int h) {
	if (!renderer_.ready() || !view.flare || w <= 0 || h <= 0) return false;
	if (!tex_ || w != w_ || h != h_) {
		srv_.Reset();
		background_.Reset();
		tex_ = make_texture(gfx_.device.Get(), w, h, kDrawBind);
		if (!tex_ || FAILED(gfx_.device->CreateShaderResourceView(tex_.Get(), nullptr, &srv_))) {
			tex_.Reset();
			return false;
		}
		w_ = w;
		h_ = h;
	}
	FinishParams finish = view.settings.finish;
	finish.output = OutputMode::Black;
	if (prepare_background(view, w, h)) {
		gfx_.ctx->CopyResource(tex_.Get(), background_.Get());
		finish.output = OutputMode::OverSource;
	}
	const float zoom = static_cast<float>(w) / static_cast<float>(std::max(view.scene_w, 1));
	FlareDef turned;
	const bool knobs = knobs_matter(*view.flare, view.settings.knobs);
	if (knobs) turned = with_knobs(*view.flare, view.settings.knobs);
	renderer_.timer().begin(gfx_.ctx.Get());
	const bool ok = renderer_.render(gfx_.ctx.Get(), tex_.Get(), knobs ? turned : *view.flare,
		host::make_frame(view.settings, view.scene_w, view.scene_h, w, h, zoom), finish, host::media_source(), nullptr);
	renderer_.timer().end(gfx_.ctx.Get());
	renderer_.timer().collect(gfx_.ctx.Get());
	gpu_ms_ = renderer_.timer().average_ms();
	return ok;
}

//---------------------------------------------------------------------
// Thumbnails
//---------------------------------------------------------------------
bool Thumbnails::init(const Graphics& gfx) {
	gfx_ = gfx;
	return renderer_.init(gfx.device.Get());
}

void Thumbnails::release() { *this = Thumbnails(); }

void Thumbnails::forget(const std::string& prefix) {
	for (auto it = items_.lower_bound(prefix); it != items_.end() && it->first.compare(0, prefix.size(), prefix) == 0;) it = items_.erase(it);
}

ID3D11ShaderResourceView* Thumbnails::get(const std::string& key, const FlareDef& flare, bool center) {
	const auto it = items_.find(key);
	if (it != items_.end()) return it->second.Get();
	if (!renderer_.ready()) return nullptr;
	if (budget_ <= 0) {
		pending_ = true;
		return nullptr;
	}
	budget_--;
	ComPtr<ID3D11ShaderResourceView> srv;
	const auto tex = make_texture(gfx_.device.Get(), kWidth, kHeight, kDrawBind);
	if (tex && draw(tex.Get(), flare, center, 0)) gfx_.device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
	items_[key] = srv;
	return srv.Get();
}

bool Thumbnails::draw(ID3D11Texture2D* tex, const FlareDef& flare, bool center, double seconds) {
	host::FlareSettings s;
	// 動かすときは、止まっている絵の位置から始めて、光源をゆっくり回す
	const double x = std::cos(seconds * 1.3), y = std::sin(seconds * 1.3);
	s.light_x = center ? 0 : -kWidth * 0.22 * x;
	s.light_y = center ? 0 : -kHeight * (0.18 * x - 0.16 * y);
	s.time = seconds;
	s.evolution_speed = 30;
	s.finish.bloom = 0.15f;
	return renderer_.render(gfx_.ctx.Get(), tex, flare, host::make_frame(s, kWidth, kHeight, kWidth, kHeight, 1.0f), s.finish, host::media_source(), nullptr);
}

ID3D11ShaderResourceView* Thumbnails::live(const FlareDef& flare, bool center, double seconds) {
	if (!renderer_.ready()) return nullptr;
	if (!live_tex_) {
		live_tex_ = make_texture(gfx_.device.Get(), kWidth, kHeight, kDrawBind);
		if (!live_tex_ || FAILED(gfx_.device->CreateShaderResourceView(live_tex_.Get(), nullptr, &live_srv_))) return nullptr;
	}
	return draw(live_tex_.Get(), flare, center, seconds) ? live_srv_.Get() : nullptr;
}

//---------------------------------------------------------------------
// Popout
//---------------------------------------------------------------------
bool Popout::open(const Graphics& gfx, HWND owner, HINSTANCE inst) {
	if (hwnd_) {
		SetForegroundWindow(hwnd_);
		return true;
	}
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpszClassName = kPopoutClass;
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursor(nullptr, IDC_CROSS);
	wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
	RegisterClassExW(&wc); // 2回目は失敗するが問題ない
	gfx_ = gfx;
	RECT rc = { 0, 0, 1280, 720 };
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
	HWND hwnd = CreateWindowExW(0, kPopoutClass, FLARE_WINDOW_NAME L" プレビュー", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
		rc.right - rc.left, rc.bottom - rc.top, owner, nullptr, inst, this);
	if (!hwnd) return false;
	hwnd_ = hwnd;
	swapchain_ = gfx_.make_swapchain(hwnd_);
	if (!swapchain_ || !canvas_.init(gfx_)) {
		close();
		return false;
	}
	ShowWindow(hwnd_, SW_SHOW);
	return true;
}

void Popout::close() {
	if (hwnd_) DestroyWindow(hwnd_);
}

void Popout::render(const View& view) {
	if (!hwnd_) return;
	// あとで描き直せるように写しておく
	flare_ = *view.flare;
	const bool same = view.background && background_version_ == view.background_version && background_.width > 0;
	if (!view.background) background_ = host::Picture{};
	else if (!same) background_ = *view.background;
	background_version_ = view.background_version;
	view_ = view;
	view_.flare = &flare_;
	view_.background = view.background ? &background_ : nullptr;
	draw();
}

void Popout::draw() {
	RECT rc;
	if (!swapchain_ || !view_.flare || !GetClientRect(hwnd_, &rc) || rc.right <= 0 || rc.bottom <= 0) return;
	int w, h;
	fit_size(view_.scene_w, view_.scene_h, static_cast<float>(rc.right), static_cast<float>(rc.bottom), &w, &h);
	image_.left = (rc.right - w) / 2;
	image_.top = (rc.bottom - h) / 2;
	image_.right = image_.left + w;
	image_.bottom = image_.top + h;
	if (!canvas_.render(view_, w, h)) return;
	gfx_.ctx->ClearState();
	ComPtr<ID3D11Texture2D> back;
	ComPtr<ID3D11RenderTargetView> rtv;
	if (FAILED(swapchain_->GetBuffer(0, IID_PPV_ARGS(&back))) || FAILED(gfx_.device->CreateRenderTargetView(back.Get(), nullptr, &rtv))) return;
	const float black[4] = { 0, 0, 0, 1 };
	gfx_.ctx->ClearRenderTargetView(rtv.Get(), black);
	D3D11_TEXTURE2D_DESC d;
	back->GetDesc(&d);
	const D3D11_BOX box = { 0, 0, 0, std::min(static_cast<UINT>(w), d.Width - std::min(d.Width, static_cast<UINT>(image_.left))), std::min(static_cast<UINT>(h), d.Height - std::min(d.Height, static_cast<UINT>(image_.top))), 1 };
	if (box.right && box.bottom) gfx_.ctx->CopySubresourceRegion(back.Get(), 0, static_cast<UINT>(image_.left), static_cast<UINT>(image_.top), 0, canvas_.texture(), 0, &box);
	swapchain_->Present(0, 0);
}

void Popout::move_light(LPARAM lp, bool done) {
	const double z = static_cast<double>(std::max<LONG>(image_.right - image_.left, 1)) / view_.scene_w;
	const double x = (GET_X_LPARAM(lp) - (image_.left + image_.right) * 0.5) / z, y = (GET_Y_LPARAM(lp) - (image_.top + image_.bottom) * 0.5) / z;
	if (on_light) on_light(x, y, done);
}

LRESULT CALLBACK Popout::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	if (msg == WM_NCCREATE) {
		auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
		SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
	}
	auto* self = reinterpret_cast<Popout*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
	return self ? self->handle(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Popout::handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	switch (msg) {
	case WM_ERASEBKGND:
		return 1;
	case WM_PAINT:
		ValidateRect(hwnd, nullptr);
		draw();
		return 0;
	case WM_SIZE:
		if (swapchain_ && wp != SIZE_MINIMIZED) {
			gfx_.ctx->ClearState();
			swapchain_->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
			draw();
		}
		return 0;
	case WM_LBUTTONDOWN:
		SetCapture(hwnd);
		dragging_ = true;
		move_light(lp, false);
		return 0;
	case WM_MOUSEMOVE:
		if (dragging_) move_light(lp, false);
		return 0;
	case WM_LBUTTONUP:
		if (dragging_) {
			dragging_ = false;
			ReleaseCapture();
			move_light(lp, true);
		}
		return 0;
	case WM_CAPTURECHANGED:
		dragging_ = false;
		return 0;
	case WM_DESTROY:
		canvas_.release();
		swapchain_.Reset();
		gfx_ = Graphics{};
		view_ = View{};
		hwnd_ = nullptr;
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace flare::ui
