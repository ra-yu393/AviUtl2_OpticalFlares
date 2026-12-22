#include "main_window.h"
#include "preview.h"
#include "theme.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../core/version.h"
#include "../flare/presets.h"
#include "../host/host.h"

#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <commctrl.h>
#include <commdlg.h>
#include <windowsx.h>
#include <algorithm>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace flare::ui {

namespace {

const wchar_t* kWindowClass = L"LuminousFlareWindow";

enum : UINT {
	WM_APP_LOG = WM_APP + 1,
	WM_APP_EVENT = WM_APP + 2,
	WM_APP_REGISTERED = WM_APP + 3,
};
enum : int {
	IDC_SAMPLE = 1001, IDC_APPLY, IDC_CREATE, IDC_READ, IDC_INFO, IDC_CLEAR, IDC_JSON, IDC_LOG, IDC_MEDIA,
};
enum : UINT_PTR { TIMER_REFRESH = 1, TIMER_STATUS = 2 };

struct ButtonDef { int id; const wchar_t* text; };
const ButtonDef kButtons[] = {
	{ IDC_APPLY, L"選択中のフレアに適用" },
	{ IDC_CREATE, L"カーソル位置に作成" },
	{ IDC_READ, L"選択中から読み込む" },
	{ IDC_MEDIA, L"画像・動画を足す" },
	{ IDC_INFO, L"描画の情報" },
	{ IDC_CLEAR, L"ログを消す" },
};
const wchar_t* kDropText = L"ここをタイムラインへドラッグすると、下のデータのフレアを作ります";

struct State {
	HWND hwnd = nullptr;
	HWND log = nullptr;
	HWND json = nullptr;   // フレアのデータ。適用・作成はこの中身を使う
	HWND sample = nullptr; // 見本のリスト
	HWND buttons[std::size(kButtons)] = {};
	RECT drop = {};
	RECT status = {};
	Preview preview;
	HFONT font = nullptr;
	HBRUSH bg_brush = nullptr;
	HBRUSH panel_brush = nullptr;
	float dpi = 1.0f;
	bool registered = false;
	bool dragging = false;
	std::wstring status_text = L"選択中: なし";
	std::wstring status_line;
};
State g;

int px(int v) { return static_cast<int>(v * g.dpi + 0.5f); }

void layout() {
	if (!g.hwnd) return;
	RECT rc;
	GetClientRect(g.hwnd, &rc);
	const int pad = px(theme::kPadding), gap = px(theme::kGap);
	const int bw = px(theme::kButtonW), bh = px(theme::kButtonH);
	const int right = std::max(static_cast<int>(rc.right) - pad, pad + 1), bottom = static_cast<int>(rc.bottom) - pad;
	int x = pad, y = pad;
	auto place = [&](HWND w, int height) {
		if (x + bw > right && x > pad) { x = pad; y += bh + gap; }
		MoveWindow(w, x, y, bw, height, TRUE);
		x += bw + gap;
	};
	place(g.sample, bh * 10); // 高さは開いたリストを含む
	for (HWND b : g.buttons) place(b, bh);
	y += bh + gap;
	g.drop = { pad, y, right, y + px(theme::kDropZoneH) };
	y = g.drop.bottom + gap;
	g.status = { pad, y, right, y + px(theme::kStatusH) };
	y = g.status.bottom + gap;
	const int preview_h = std::max(1, (bottom - y) * 65 / 100);
	MoveWindow(g.preview.hwnd(), pad, y, right - pad, preview_h, TRUE);
	y += preview_h + gap;
	const int half = std::max(1, (right - pad - gap) / 2), text_h = std::max(1, bottom - y);
	MoveWindow(g.json, pad, y, half, text_h, TRUE);
	MoveWindow(g.log, pad + half + gap, y, half, text_h, TRUE);
	InvalidateRect(g.hwnd, nullptr, TRUE);
}

std::string json_text() {
	std::wstring w(static_cast<size_t>(GetWindowTextLengthW(g.json)) + 1, L'\0');
	w.resize(static_cast<size_t>(GetWindowTextW(g.json, w.data(), static_cast<int>(w.size()))));
	return wide_to_utf8(w.c_str());
}

// 読みやすいように、要素ごとに改行して表示する
void show_json(const std::string& json) {
	std::string text = json;
	const std::string head = "{\"type\"";
	for (size_t p = text.find(head); p != std::string::npos; p = text.find(head, p + head.size() + 2)) text.insert(p, "\r\n");
	SetWindowTextW(g.json, utf8_to_wide(text.c_str()).c_str());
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
	const std::wstring line = g.status_text + L"    GPU時間 本体 " + format_ms(host::filter_gpu_ms()) + L" / 窓 " + format_ms(g.preview.gpu_ms());
	if (line == g.status_line) return;
	g.status_line = line;
	if (g.hwnd) InvalidateRect(g.hwnd, &g.status, FALSE);
}

// 選択が変わったとき・値が変わったときに、選択中のフレアをプレビューに出す
void refresh_focus() {
	if (!g.registered || !host::g_edit) return;
	host::FocusValues v;
	if (host::read_focus_values(&v)) {
		g.status_text = std::wstring(L"選択中: ") + (v.is_object ? FLARE_OBJECT_NAME : FLARE_FILTER_NAME) + L"(レイヤー" + std::to_wstring(v.layer + 1) + L")";
		g.preview.set_settings(v.settings, v.scene_w, v.scene_h);
		g.preview.set_flare(v.json);
		g.preview.render();
	} else {
		g.status_text = L"選択中: フレアではない/なし(プレビューは下のデータか、前に選んだフレア)";
	}
	update_status();
}

void paint(HDC hdc) {
	RECT rc;
	GetClientRect(g.hwnd, &rc);
	FillRect(hdc, &rc, g.bg_brush);
	SelectObject(hdc, g.font);
	SetBkMode(hdc, TRANSPARENT);

	HBRUSH fill = CreateSolidBrush(theme::kDropZone);
	HPEN pen = CreatePen(PS_DOT, 1, theme::kAccent);
	HGDIOBJ old_pen = SelectObject(hdc, pen), old_brush = SelectObject(hdc, fill);
	Rectangle(hdc, g.drop.left, g.drop.top, g.drop.right, g.drop.bottom);
	SelectObject(hdc, old_brush);
	SelectObject(hdc, old_pen);
	DeleteObject(pen);
	DeleteObject(fill);
	SetTextColor(hdc, theme::kText);
	RECT d = g.drop;
	DrawTextW(hdc, kDropText, -1, &d, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

	SetTextColor(hdc, theme::kTextDim);
	RECT s = g.status;
	DrawTextW(hdc, g.status_line.c_str(), -1, &s, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void select_sample() {
	const LRESULT i = SendMessageW(g.sample, CB_GETCURSEL, 0, 0);
	const auto& list = builtin_presets();
	if (i < 0 || static_cast<size_t>(i) >= list.size()) return;
	const std::string& json = list[static_cast<size_t>(i)].json;
	show_json(json);
	g.preview.set_flare(json);
	g.preview.render();
}

void read_from_focus() {
	host::FocusValues v;
	if (!host::read_focus_values(&v)) {
		FWARN(L"フレアのオブジェクトを選択してください");
		return;
	}
	show_json(v.json);
	FINFO(L"選択中のフレアのデータを読み込みました(%zuバイト)", v.json.size());
}

// ファイルを選んで、下のデータの最後に画像・動画の要素を足す
void add_media() {
	wchar_t path[1024] = L"";
	OPENFILENAMEW ofn = {};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = GetAncestor(g.hwnd, GA_ROOT);
	ofn.lpstrFilter = L"画像・動画\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.mp4;*.mov;*.avi;*.mkv;*.webm;*.wmv;*.m2ts;*.mts\0すべてのファイル\0*.*\0";
	ofn.lpstrFile = path;
	ofn.nMaxFile = static_cast<DWORD>(std::size(path));
	ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
	if (!GetOpenFileNameW(&ofn)) return;
	const std::string json = host::add_media_element(json_text(), path);
	if (json.empty()) return;
	show_json(json);
	g.preview.set_flare(json);
	g.preview.render();
	FINFO(L"画像・動画の要素を足しました: %ls", path);
}

void on_command(int id, int code) {
	if (!g.registered) return;
	if (id == IDC_SAMPLE && code == CBN_SELCHANGE) {
		select_sample();
		return;
	}
	if (code != BN_CLICKED) return;
	switch (id) {
	case IDC_APPLY: host::apply_to_focus(json_text()); break;
	case IDC_CREATE: host::create_at_cursor(json_text()); break;
	case IDC_READ: read_from_focus(); break;
	case IDC_MEDIA: add_media(); break;
	case IDC_INFO: host::log_render_info(); break;
	case IDC_CLEAR: SetWindowTextW(g.log, L""); break;
	default: return;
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
	case WM_CTLCOLORLISTBOX:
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
		if (g.registered && PtInRect(&g.drop, pt)) {
			SetCapture(hwnd);
			g.dragging = true;
			SetCursor(LoadCursor(nullptr, IDC_HAND));
		}
		return 0;
	}
	case WM_LBUTTONUP:
		if (g.dragging) {
			g.dragging = false;
			ReleaseCapture();
			POINT pt;
			GetCursorPos(&pt);
			RECT wr;
			GetWindowRect(hwnd, &wr);
			if (!PtInRect(&wr, pt)) host::create_at_screen_pos(pt, json_text()); // 窓の中で離したら取り消し
		}
		return 0;
	case WM_CAPTURECHANGED:
		g.dragging = false;
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wp, lp);
}

void on_preview_commit(double x, double y) { host::write_focus_light(x, y); }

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

	auto child = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id) {
		HWND w = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, g.hwnd,
			reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
		SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(g.font), TRUE);
		return w;
	};
	g.sample = child(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, IDC_SAMPLE);
	for (const auto& p : builtin_presets()) {
		SendMessageW(g.sample, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(utf8_to_wide(p.name.c_str()).c_str()));
	}
	SendMessageW(g.sample, CB_SETCURSEL, 0, 0);
	for (size_t i = 0; i < std::size(kButtons); i++) {
		g.buttons[i] = child(WC_BUTTONW, kButtons[i].text, WS_TABSTOP | BS_PUSHBUTTON, kButtons[i].id);
	}
	g.json = child(WC_EDITW, L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, IDC_JSON);
	g.log = child(WC_EDITW, L"", WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, IDC_LOG);
	SendMessageW(g.json, EM_SETLIMITTEXT, 0, 0);
	SendMessageW(g.log, EM_SETLIMITTEXT, 0, 0);

	g.preview.create(g.hwnd, inst);
	g.preview.on_light_committed = on_preview_commit;

	log_set_window(g.hwnd, WM_APP_LOG);
	host->register_window_client(FLARE_WINDOW_NAME, g.hwnd);

	// イベントは通知用のスレッドから呼ばれるので、窓へ投げるだけにする
	for (EVENT_TYPE type : { EVENT_TYPE::CHANGE_FOCUS_OBJECT, EVENT_TYPE::UPDATE_OBJECT, EVENT_TYPE::CHANGE_EDIT_FRAME, EVENT_TYPE::CHANGE_EDIT_SCENE }) {
		host->register_event_listener(type, nullptr, [](void*) {
			if (g.hwnd) PostMessageW(g.hwnd, WM_APP_EVENT, 0, 0);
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
	g.preview.init_device();
	select_sample();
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
