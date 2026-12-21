#include "main_window.h"
#include "drag_source.h"
#include "preview.h"
#include "theme.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../core/version.h"
#include "../host/host.h"

#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <iterator>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace flare::ui {

namespace {

const wchar_t* kWindowClass = L"FlareProtoWindow";

enum : UINT {
	WM_APP_LOG = WM_APP + 1,
	WM_APP_EVENT = WM_APP + 2,
	WM_APP_REGISTERED = WM_APP + 3,
};
enum : int {
	IDC_DEVICE_INFO = 1001, IDC_CREATE, IDC_JSON, IDC_DATA, IDC_TRACK, IDC_ENUM, IDC_APPLY, IDC_SHARE, IDC_CLEAR, IDC_LOG,
};
enum : UINT_PTR { TIMER_REFRESH = 1, TIMER_STATUS = 2 };

struct ButtonDef { int id; const wchar_t* text; DWORD style; };
const ButtonDef kButtons[] = {
	{ IDC_DEVICE_INFO, L"D3D情報をログに出す", BS_PUSHBUTTON },
	{ IDC_CREATE, L"試作オブジェクトを作成", BS_PUSHBUTTON },
	{ IDC_JSON, L"JSON 往復テスト(選択中)", BS_PUSHBUTTON },
	{ IDC_DATA, L"汎用データ 往復テスト(選択中)", BS_PUSHBUTTON },
	{ IDC_TRACK, L"トラック値を読む(選択中)", BS_PUSHBUTTON },
	{ IDC_ENUM, L"エフェクト一覧・項目名", BS_PUSHBUTTON },
	{ IDC_APPLY, L"プリセットを選択中に適用", BS_PUSHBUTTON },
	{ IDC_SHARE, L"プレビューで本体のデバイスを共有", BS_AUTOCHECKBOX },
	{ IDC_CLEAR, L"ログを消す", BS_PUSHBUTTON },
};

enum class Zone { None, FileCustom, FileAlias, MouseTrack };
struct ZoneDef { Zone zone; const wchar_t* text; };
const ZoneDef kZones[] = {
	{ Zone::FileCustom, L"方式A: 独自拡張子(.flarepreset)をタイムラインへドラッグ" },
	{ Zone::FileAlias, L"方式A': エイリアス(.object)をタイムラインへドラッグ" },
	{ Zone::MouseTrack, L"方式B: マウス追跡でタイムラインへドラッグ" },
};

struct State {
	HWND hwnd = nullptr;
	HWND log = nullptr;
	HWND buttons[std::size(kButtons)] = {};
	RECT zones[std::size(kZones)] = {};
	RECT status = {};
	Preview preview;
	HFONT font = nullptr;
	HBRUSH bg_brush = nullptr;
	HBRUSH panel_brush = nullptr;
	float dpi = 1.0f;
	bool registered = false;
	bool tracking_b = false;
	std::wstring status_text = L"選択中: (なし)";
	std::wstring status_line;
	std::atomic<int> ev_focus{ 0 }, ev_update{ 0 }, ev_frame{ 0 }, ev_scene{ 0 }, ev_state{ 0 };
};
State g;

int px(int v) { return static_cast<int>(v * g.dpi + 0.5f); }

void layout() {
	if (!g.hwnd) return;
	RECT rc;
	GetClientRect(g.hwnd, &rc);
	const int pad = px(theme::kPadding), gap = px(theme::kGap);
	const int bw = px(theme::kButtonW), bh = px(theme::kButtonH);
	int x = pad, y = pad;
	for (size_t i = 0; i < std::size(kButtons); i++) {
		if (x + bw > rc.right - pad && x > pad) { x = pad; y += bh + gap; }
		MoveWindow(g.buttons[i], x, y, bw, bh, TRUE);
		x += bw + gap;
	}
	y += bh + gap;
	const int zn = static_cast<int>(std::size(kZones));
	const int zw = std::max(1, (static_cast<int>(rc.right) - pad * 2 - gap * (zn - 1)) / zn);
	for (int i = 0; i < zn; i++) {
		g.zones[i] = { pad + i * (zw + gap), y, pad + i * (zw + gap) + zw, y + px(theme::kDropZoneH) };
	}
	y += px(theme::kDropZoneH) + gap;
	g.status = { pad, y, rc.right - pad, y + px(theme::kStatusH) };
	y += px(theme::kStatusH) + gap;
	const int remain = std::max(0, static_cast<int>(rc.bottom) - pad - y);
	const int preview_h = remain * 6 / 10;
	MoveWindow(g.preview.hwnd(), pad, y, std::max(1, static_cast<int>(rc.right) - pad * 2), std::max(1, preview_h), TRUE);
	y += preview_h + gap;
	MoveWindow(g.log, pad, y, std::max(1, static_cast<int>(rc.right) - pad * 2), std::max(1, static_cast<int>(rc.bottom) - pad - y), TRUE);
	InvalidateRect(g.hwnd, nullptr, TRUE);
}

void append_log(const std::wstring& line) {
	if (!g.log) return;
	const int len = GetWindowTextLengthW(g.log);
	if (len > 200000) { // 古い方を捨てる
		SendMessageW(g.log, EM_SETSEL, 0, 100000);
		SendMessageW(g.log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(L""));
	}
	const int end = GetWindowTextLengthW(g.log);
	SendMessageW(g.log, EM_SETSEL, end, end);
	std::wstring text = line + L"\r\n";
	SendMessageW(g.log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
}

std::wstring format_ms(double ms) {
	if (ms < 0) return L"-";
	wchar_t b[32];
	_snwprintf_s(b, _countof(b), _TRUNCATE, L"%.3fms", ms);
	return b;
}

void update_status() {
	wchar_t buf[512];
	_snwprintf_s(buf, _countof(buf), _TRUNCATE, L"%ls | イベント 選択%d 更新%d フレーム%d シーン%d 状態%d | GPU 本体側 %ls / プレビュー(%ls) %ls",
		g.status_text.c_str(), g.ev_focus.load(), g.ev_update.load(), g.ev_frame.load(), g.ev_scene.load(), g.ev_state.load(),
		format_ms(host::filter_gpu_ms()).c_str(), g.preview.using_host_device() ? L"共有" : L"別デバイス", format_ms(g.preview.gpu_ms()).c_str());
	g.status_line = buf;
	if (g.hwnd) InvalidateRect(g.hwnd, &g.status, FALSE);
}

void refresh_focus() {
	if (!g.registered || !host::g_edit) return;
	host::FocusValues v;
	if (host::read_focus_values(&v)) {
		wchar_t buf[160];
		_snwprintf_s(buf, _countof(buf), _TRUNCATE, L"選択中: %ls レイヤー%d 光源(%.1f, %.1f)",
			v.is_object ? FLARE_OBJECT_NAME : FLARE_FILTER_NAME, v.layer + 1, v.light_x, v.light_y);
		g.status_text = buf;
		g.preview.set_light_offset(static_cast<float>(v.light_x), static_cast<float>(v.light_y), v.scene_w, v.scene_h);
		g.preview.set_look(static_cast<float>(v.brightness / 100.0), static_cast<float>(v.scale / 100.0));
		g.preview.render();
	} else {
		g.status_text = L"選択中: (試作のフレアではない/なし)";
	}
	update_status();
}

void paint(HDC hdc) {
	RECT rc;
	GetClientRect(g.hwnd, &rc);
	FillRect(hdc, &rc, g.bg_brush);
	SelectObject(hdc, g.font);
	SetBkMode(hdc, TRANSPARENT);
	for (size_t i = 0; i < std::size(kZones); i++) {
		RECT z = g.zones[i];
		HBRUSH b = CreateSolidBrush(theme::kDropZone);
		FillRect(hdc, &z, b);
		DeleteObject(b);
		HPEN pen = CreatePen(PS_DOT, 1, theme::kAccent);
		HGDIOBJ old_pen = SelectObject(hdc, pen);
		HGDIOBJ old_brush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
		Rectangle(hdc, z.left, z.top, z.right, z.bottom);
		SelectObject(hdc, old_brush);
		SelectObject(hdc, old_pen);
		DeleteObject(pen);
		SetTextColor(hdc, theme::kText);
		DrawTextW(hdc, kZones[i].text, -1, &z, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
	}
	SetTextColor(hdc, theme::kTextDim);
	RECT s = g.status;
	FillRect(hdc, &s, g.bg_brush);
	DrawTextW(hdc, g.status_line.c_str(), -1, &s, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

Zone hit_zone(POINT pt) {
	for (size_t i = 0; i < std::size(kZones); i++) {
		if (PtInRect(&g.zones[i], pt)) return kZones[i].zone;
	}
	return Zone::None;
}

void start_file_drag(bool alias) {
	std::wstring path;
	const bool ok = alias ? host::write_temp_alias(&path) : host::write_temp_preset(&path);
	if (!ok) {
		FERR(L"一時ファイルを書けません: %ls", path.c_str());
		return;
	}
	DWORD effect = 0;
	const HRESULT hr = drag_file(path, &effect);
	FINFO(L"方式A%ls: DoDragDrop 結果=0x%08X 効果=0x%X(%ls)", alias ? L"'" : L"", static_cast<unsigned>(hr), effect,
		hr == DRAGDROP_S_DROP ? L"ドロップされた" : hr == DRAGDROP_S_CANCEL ? L"取り消し" : L"失敗");
}

void on_command(int id, int code) {
	if (code != BN_CLICKED) return;
	if (!g.registered) return;
	switch (id) {
	case IDC_DEVICE_INFO: {
		ID3D11Device* d = host::host_device();
		host::log_device_info(d, L"EDIT_HANDLE::get_direct3d_device()");
		FINFO(L"プレビューのデバイス: %ls", g.preview.using_host_device() ? L"本体と共有" : L"別デバイス");
		break;
	}
	case IDC_CREATE: host::tests::create_object_at_cursor(); break;
	case IDC_JSON: host::tests::json_roundtrip(); break;
	case IDC_DATA: host::tests::data_roundtrip(); break;
	case IDC_TRACK: host::tests::read_track_values(); break;
	case IDC_ENUM: host::tests::enum_effects(); break;
	case IDC_APPLY: host::tests::apply_preset_to_focus(); break;
	case IDC_SHARE: {
		const bool share = SendMessageW(GetDlgItem(g.hwnd, IDC_SHARE), BM_GETCHECK, 0, 0) == BST_CHECKED;
		g.preview.init_device(share);
		update_status();
		break;
	}
	case IDC_CLEAR: SetWindowTextW(g.log, L""); break;
	}
	SetFocus(nullptr); // ボタンにフォーカスを残さない(本体のショートカットを妨げない)
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
	switch (msg) {
	case WM_APP_LOG: {
		std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(lp));
		append_log(*text);
		return 0;
	}
	case WM_APP_REGISTERED:
		on_registered();
		return 0;
	case WM_APP_EVENT:
		// イベントはまとめて処理する(連続で来るので少し待つ)
		SetTimer(hwnd, TIMER_REFRESH, 50, nullptr);
		return 0;
	case WM_TIMER:
		if (wp == TIMER_REFRESH) {
			KillTimer(hwnd, TIMER_REFRESH);
			refresh_focus();
		} else if (wp == TIMER_STATUS) {
			update_status();
		}
		return 0;
	case WM_SIZE:
		layout();
		return 0;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC hdc = BeginPaint(hwnd, &ps);
		paint(hdc);
		EndPaint(hwnd, &ps);
		return 0;
	}
	case WM_ERASEBKGND:
		return 1;
	case WM_CTLCOLORSTATIC:
	case WM_CTLCOLOREDIT:
	case WM_CTLCOLORBTN: {
		HDC dc = reinterpret_cast<HDC>(wp);
		SetTextColor(dc, theme::kText);
		SetBkColor(dc, theme::kPanel);
		return reinterpret_cast<LRESULT>(g.panel_brush);
	}
	case WM_COMMAND:
		on_command(LOWORD(wp), HIWORD(wp));
		return 0;
	case WM_LBUTTONDOWN: {
		const POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
		switch (hit_zone(pt)) {
		case Zone::FileCustom: start_file_drag(false); break;
		case Zone::FileAlias: start_file_drag(true); break;
		case Zone::MouseTrack:
			SetCapture(hwnd);
			g.tracking_b = true;
			SetCursor(LoadCursor(nullptr, IDC_HAND));
			break;
		default: break;
		}
		return 0;
	}
	case WM_MOUSEMOVE:
		if (g.tracking_b) SetCursor(LoadCursor(nullptr, IDC_HAND));
		return 0;
	case WM_LBUTTONUP:
		if (g.tracking_b) {
			g.tracking_b = false;
			ReleaseCapture();
			POINT pt;
			GetCursorPos(&pt);
			RECT wr;
			GetWindowRect(hwnd, &wr);
			if (PtInRect(&wr, pt)) {
				FINFO(L"方式B: 自分の窓の中で離したので何もしません");
			} else {
				host::create_preset_at_screen_pos(pt);
			}
		}
		return 0;
	case WM_CAPTURECHANGED:
		g.tracking_b = false;
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

void on_preview_commit(float x, float y) {
	if (!host::write_focus_light(x, y)) {
		FINFO(L"プレビュー: 選択中に試作のフレアが無いため、光源の位置は反映していません");
	}
}

} // namespace

HWND window() { return g.hwnd; }

void post_registered() {
	if (g.hwnd) PostMessageW(g.hwnd, WM_APP_REGISTERED, 0, 0);
}

bool create_and_register(HOST_APP_TABLE* host, HINSTANCE inst) {
	g.bg_brush = CreateSolidBrush(theme::kBackground);
	g.panel_brush = CreateSolidBrush(theme::kPanel);

	WNDCLASSEXW wc = {};
	wc.cbSize = sizeof(wc);
	wc.lpszClassName = kWindowClass;
	wc.lpfnWndProc = wnd_proc;
	wc.hInstance = inst;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	wc.hbrBackground = g.bg_brush;
	if (!RegisterClassExW(&wc)) {
		FERR(L"ウィンドウクラスの登録に失敗 (%lu)", GetLastError());
		return false;
	}
	// 親が無いと WS_CHILD を作れないので WS_POPUP で作る(登録時に WS_CHILD に替わる)
	g.hwnd = CreateWindowExW(0, kWindowClass, FLARE_WINDOW_NAME, WS_POPUP | WS_CLIPCHILDREN,
		CW_USEDEFAULT, CW_USEDEFAULT, 900, 700, nullptr, nullptr, inst, nullptr);
	if (!g.hwnd) {
		FERR(L"ウィンドウの作成に失敗 (%lu)", GetLastError());
		return false;
	}

	LOGFONTW lf = {};
	lf.lfHeight = -MulDiv(theme::kFontPt, 96, 72);
	lf.lfCharSet = DEFAULT_CHARSET;
	lf.lfQuality = CLEARTYPE_QUALITY;
	wcscpy_s(lf.lfFaceName, theme::kFontFace);
	g.font = CreateFontIndirectW(&lf);

	for (size_t i = 0; i < std::size(kButtons); i++) {
		g.buttons[i] = CreateWindowExW(0, WC_BUTTONW, kButtons[i].text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | kButtons[i].style,
			0, 0, 10, 10, g.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kButtons[i].id)), inst, nullptr);
		SendMessageW(g.buttons[i], WM_SETFONT, reinterpret_cast<WPARAM>(g.font), TRUE);
	}
	g.log = CreateWindowExW(0, WC_EDITW, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
		0, 0, 10, 10, g.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LOG)), inst, nullptr);
	SendMessageW(g.log, WM_SETFONT, reinterpret_cast<WPARAM>(g.font), TRUE);
	SendMessageW(g.log, EM_SETLIMITTEXT, 0, 0);

	g.preview.create(g.hwnd, inst);
	g.preview.on_light_committed = on_preview_commit;

	log_set_window(g.hwnd, WM_APP_LOG);
	host->register_window_client(FLARE_WINDOW_NAME, g.hwnd);

	// イベント(イベント通知スレッドから呼ばれる → 窓へ投げるだけ)
	struct Ev { EVENT_TYPE type; std::atomic<int>* counter; };
	static Ev evs[] = {
		{ EVENT_TYPE::CHANGE_FOCUS_OBJECT, &g.ev_focus },
		{ EVENT_TYPE::UPDATE_OBJECT, &g.ev_update },
		{ EVENT_TYPE::CHANGE_EDIT_FRAME, &g.ev_frame },
		{ EVENT_TYPE::CHANGE_EDIT_SCENE, &g.ev_scene },
		{ EVENT_TYPE::CHANGE_EDIT_STATE, &g.ev_state },
	};
	for (auto& e : evs) {
		host->register_event_listener(e.type, &e, [](void* param) {
			auto* ev = static_cast<Ev*>(param);
			ev->counter->fetch_add(1);
			if (g.hwnd) PostMessageW(g.hwnd, WM_APP_EVENT, static_cast<WPARAM>(ev->type), 0);
		});
	}
	FINFO(L"ウィンドウ「%ls」を登録しました", FLARE_WINDOW_NAME);
	return true;
}

void on_registered() {
	g.registered = true;
	if (host::g_edit && host::g_edit->get_high_dpi_ratio) {
		const float r = host::g_edit->get_high_dpi_ratio();
		if (r > 0.5f && r < 8.0f) g.dpi = r;
	}
	layout();
	g.preview.init_device(false);
	SetTimer(g.hwnd, TIMER_STATUS, 1000, nullptr);
	update_status();
}

void destroy() {
	log_set_window(nullptr, 0);
	if (g.hwnd) {
		DestroyWindow(g.hwnd);
		g.hwnd = nullptr;
	}
	if (g.font) DeleteObject(g.font);
	if (g.bg_brush) DeleteObject(g.bg_brush);
	if (g.panel_brush) DeleteObject(g.panel_brush);
	g.font = nullptr;
	g.bg_brush = g.panel_brush = nullptr;
}

} // namespace flare::ui
