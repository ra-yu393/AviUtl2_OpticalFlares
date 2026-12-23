#include "main_window.h"
#include "editor.h"
#include "graphics.h"
#include "theme.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../host/host.h"

#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <imgui.h>
#include <backends/imgui_impl_dx11.h>
#include <backends/imgui_impl_win32.h>
#include <chrono>
#include <memory>
#include <string>
#include <vector>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

namespace flare::ui {

void imgui_assert_failed(const char* expression, const char* file, int line) {
	static int count = 0;
	if (count++ < 5) FERR(L"画面の作りに誤り: %hs (%hs:%d)", expression, file, line);
}

namespace {

const wchar_t* kWindowClass = L"LuminousFlareWindow";

enum : UINT {
	WM_APP_LOG = WM_APP + 1,
	WM_APP_EVENT = WM_APP + 2,      // wParam: 再生位置・選択・シーンが変わったら 1、値だけなら 0
	WM_APP_REGISTERED = WM_APP + 3,
	WM_APP_BACKGROUND = WM_APP + 4, // wParam: 取れたら 1
};
enum : UINT_PTR { TIMER_DRAW = 1, TIMER_SYNC = 2, TIMER_RETRY = 3 };
constexpr UINT kDrawInterval = 16, kSyncDelay = 50, kRetryInterval = 500;
constexpr double kInputGap = 6;  // 入力ですぐに描くとき、前の描画の終わりから空けるミリ秒(本体の処理が止まらないように)
constexpr int kSettleFrames = 4; // 入力が止まってから描き続ける回数(ImGui は結果が次のフレームに出る)

struct State {
	HWND hwnd = nullptr;
	Graphics gfx;
	ComPtr<IDXGISwapChain1> swapchain;
	ImGuiContext* imgui = nullptr;
	Editor editor;
	std::vector<std::wstring> early_log; // 準備が終わる前のログ
	bool ready = false;
	bool busy = false;          // 描画中・ダイアログ表示中(その間に来た WM_PAINT などで入れ子に描かない)
	bool frame_changed = false; // まだ伝えていない変化
	bool timer = false;         // TIMER_DRAW が動いている
	int frames = 0;
	std::chrono::steady_clock::time_point drawn; // 前の描画が終わった時刻
};
State g;

// 画面を1回描く
void draw_frame() {
	if (!g.ready || g.busy || !IsWindowVisible(g.hwnd)) return;
	RECT rc;
	GetClientRect(g.hwnd, &rc);
	if (rc.right < 8 || rc.bottom < 8) return;
	g.busy = true;

	DXGI_SWAP_CHAIN_DESC1 desc;
	g.swapchain->GetDesc1(&desc);
	if (desc.Width != static_cast<UINT>(rc.right) || desc.Height != static_cast<UINT>(rc.bottom)) {
		g.gfx.ctx->ClearState();
		const HRESULT hr = g.swapchain->ResizeBuffers(0, static_cast<UINT>(rc.right), static_cast<UINT>(rc.bottom), DXGI_FORMAT_UNKNOWN, 0);
		if (FAILED(hr)) FERR(L"窓の画像の大きさを変えられません (0x%08lx)", hr);
	}
	ComPtr<ID3D11Texture2D> back;
	ComPtr<ID3D11RenderTargetView> rtv;
	if (SUCCEEDED(g.swapchain->GetBuffer(0, IID_PPV_ARGS(&back))) && SUCCEEDED(g.gfx.device->CreateRenderTargetView(back.Get(), nullptr, &rtv))) {
		ImGui_ImplDX11_NewFrame();
		ImGui_ImplWin32_NewFrame();
		ImGui::NewFrame();
		// プレビューと見本は、この中で別の画像に描く
		g.editor.draw(static_cast<float>(rc.right), static_cast<float>(rc.bottom));
		ImGui::Render();
		const ImVec4 bg = color(g_theme.background);
		g.gfx.ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
		g.gfx.ctx->ClearRenderTargetView(rtv.Get(), &bg.x);
		ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
		g.gfx.ctx->OMSetRenderTargets(0, nullptr, nullptr);
		const HRESULT hr = g.swapchain->Present(0, 0);
		if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
			FERR(L"窓のGPUデバイスが失われました (0x%08lx)。AviUtl2 を開き直すと戻ります", hr);
			g.ready = false;
		}
	}
	if (g.ready) g.editor.run_deferred();
	g.busy = false;
	if (g.frames > 0) g.frames--;
	g.drawn = std::chrono::steady_clock::now();
}

// 入力や変化があったので、しばらく描く
void wake() {
	g.frames = kSettleFrames;
	// 動いているタイマーに SetTimer をすると、待ち時間が最初からになる。マウスが動いている間ずっと描けなくなるので、止まっているときだけ始める
	if (g.ready && !g.timer) g.timer = SetTimer(g.hwnd, TIMER_DRAW, kDrawInterval, nullptr) != 0;
}

// 入力があったとき。タイマーを待たずに描いて、マウスに遅れないようにする
void wake_by_input() {
	wake();
	if (g.ready && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g.drawn).count() >= kInputGap) InvalidateRect(g.hwnd, nullptr, FALSE);
}

void on_timer(UINT_PTR id) {
	switch (id) {
	case TIMER_DRAW:
		draw_frame();
		if (!g.busy && g.frames <= 0 && !(g.ready && IsWindowVisible(g.hwnd) && (g.editor.animating() || ImGui::GetIO().WantTextInput))) {
			KillTimer(g.hwnd, TIMER_DRAW);
			g.timer = false;
		}
		break;
	case TIMER_SYNC:
		if (!g.ready || g.busy) break; // タイマーは残し、次に来たときに行う
		if (!g.editor.sync(g.frame_changed)) break;
		KillTimer(g.hwnd, TIMER_SYNC);
		g.frame_changed = false;
		wake();
		break;
	case TIMER_RETRY:
		if (g.ready && !g.busy) g.editor.retry();
		break;
	}
}

// RegisterPlugin を抜けたあとの準備
void on_registered() {
	float dpi = 1.0f;
	if (host::g_edit && host::g_edit->get_high_dpi_ratio) {
		const float r = host::g_edit->get_high_dpi_ratio();
		if (r > 0.5f && r < 8.0f) dpi = r;
	}
	if (!g.gfx.init()) return; // 理由は init がログに出す
	g.swapchain = g.gfx.make_swapchain(g.hwnd);
	if (!g.swapchain) return;
	IMGUI_CHECKVERSION();
	g.imgui = ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr; // ファイルを勝手に作らない
	io.MouseDoubleClickTime = GetDoubleClickTime() / 1000.0f;  // Windows の設定に合わせる
	io.MouseSingleClickDelay = io.MouseDoubleClickTime + 0.1f;    // ダブルクリックの時間より長くする決まり
	io.LogFilename = nullptr;
	io.ConfigDragClickToInputText = true;
	apply_theme(dpi);
	load_font();
	if (!ImGui_ImplWin32_Init(g.hwnd) || !ImGui_ImplDX11_Init(g.gfx.device.Get(), g.gfx.ctx.Get())) {
		FERR(L"編集画面の準備に失敗しました");
		return;
	}
	if (!g.editor.init(g.gfx, g.hwnd, reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(g.hwnd, GWLP_HINSTANCE)), WM_APP_BACKGROUND)) {
		FERR(L"プレビューの準備に失敗しました");
		return;
	}
	for (const std::wstring& line : g.early_log) g.editor.add_log(line);
	g.early_log.clear();
	g.ready = true;
	SetTimer(g.hwnd, TIMER_SYNC, kSyncDelay, nullptr);
	SetTimer(g.hwnd, TIMER_RETRY, kRetryInterval, nullptr);
	wake();
}

bool is_input(UINT msg) {
	return (msg >= WM_MOUSEFIRST && msg <= WM_MOUSELAST) || (msg >= WM_KEYFIRST && msg <= WM_KEYLAST) || msg == WM_MOUSELEAVE || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_CAPTURECHANGED;
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	if (g.imgui) {
		if (is_input(msg)) wake_by_input();
		if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN) SetFocus(hwnd); // キー入力を受けるため
		if (const LRESULT r = ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return r;
	}
	switch (msg) {
	case WM_APP_LOG: {
		std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lp));
		if (g.ready) g.editor.add_log(*text);
		else g.early_log.push_back(*text);
		wake();
		return 0;
	}
	case WM_APP_REGISTERED:
		on_registered();
		return 0;
	case WM_APP_EVENT:
		// 続けて来るので、少し待ってまとめて処理する
		g.frame_changed = g.frame_changed || wp != 0;
		SetTimer(hwnd, TIMER_SYNC, kSyncDelay, nullptr);
		return 0;
	case WM_APP_BACKGROUND:
		if (g.ready) g.editor.on_background(wp != 0);
		wake();
		return 0;
	case WM_TIMER:
		on_timer(wp);
		return 0;
	case WM_SHOWWINDOW:
	case WM_SIZE:
		wake();
		draw_frame(); // 大きさを変えている間も、伸びた絵を出さない
		return 0;
	case WM_PAINT:
		ValidateRect(hwnd, nullptr);
		wake();
		draw_frame();
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_GETDLGCODE:
		return DLGC_WANTALLKEYS | DLGC_WANTARROWS | DLGC_WANTCHARS; // Tab や矢印もこの窓で受ける
	case WM_KEYDOWN:
	case WM_KEYUP:
	case WM_CHAR:
		return 0;
	case WM_RBUTTONUP:
	case WM_CONTEXTMENU:
		return 0; // DefWindowProc に渡すと親(本体の窓)へ伝わり、本体のメニューが出る
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

// 通知用のスレッドから呼ばれるので、窓へ投げるだけにする
void on_position_event(void*) { if (g.hwnd) PostMessageW(g.hwnd, WM_APP_EVENT, 1, 0); }
void on_value_event(void*) { if (g.hwnd) PostMessageW(g.hwnd, WM_APP_EVENT, 0, 0); }

} // namespace

void post_registered() {
	if (g.hwnd) PostMessageW(g.hwnd, WM_APP_REGISTERED, 0, 0);
}

bool create_and_register(HOST_APP_TABLE* host, HINSTANCE inst) {
	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.style = CS_DBLCLKS;
	wc.lpszClassName = kWindowClass;
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	if (!RegisterClassExW(&wc)) {
		FERR(L"ウィンドウクラスの登録に失敗 (%lu)", GetLastError());
		return false;
	}
	// 親が無いと WS_CHILD を作れないので WS_POPUP で作る(登録時に WS_CHILD に替わる)
	g.hwnd = CreateWindowExW(0, kWindowClass, FLARE_WINDOW_NAME, WS_POPUP | WS_CLIPCHILDREN,
		CW_USEDEFAULT, CW_USEDEFAULT, 1100, 800, nullptr, nullptr, inst, nullptr);
	if (!g.hwnd) {
		FERR(L"ウィンドウの作成に失敗 (%lu)", GetLastError());
		return false;
	}
	log_set_window(g.hwnd, WM_APP_LOG);
	host::watch_lights(g.hwnd, WM_APP_EVENT);
	host->register_window_client(FLARE_WINDOW_NAME, g.hwnd);
	for (EVENT_TYPE type : { EVENT_TYPE::CHANGE_FOCUS_OBJECT, EVENT_TYPE::CHANGE_EDIT_FRAME, EVENT_TYPE::CHANGE_EDIT_SCENE }) {
		host->register_event_listener(type, nullptr, on_position_event);
	}
	host->register_event_listener(EVENT_TYPE::UPDATE_OBJECT, nullptr, on_value_event);
	FINFO(L"ウィンドウ「%ls」を登録しました", FLARE_WINDOW_NAME);
	return true;
}

void destroy() {
	log_set_window(nullptr, 0);
	host::watch_lights(nullptr, 0);
	const HWND hwnd = g.hwnd;
	g.ready = false;
	g.hwnd = nullptr;
	g.editor.release();
	if (g.imgui) {
		if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_Shutdown();
		if (ImGui::GetIO().BackendPlatformUserData) ImGui_ImplWin32_Shutdown();
		ImGui::DestroyContext(g.imgui);
		g.imgui = nullptr;
	}
	g.swapchain.Reset();
	g.gfx = Graphics{};
	if (hwnd) DestroyWindow(hwnd);
}

} // namespace flare::ui
