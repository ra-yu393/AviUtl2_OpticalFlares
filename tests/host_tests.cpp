// 作ったプラグイン(.aux2)を、にせものの本体に読み込ませて動かす試験
// 使い方: host_tests <LuminousFlare.aux2> [窓の画像の保存先.bmp]
#include <windows.h>
#include <d3d11_3.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <filter2.h>
#include <logger2.h>
#include <cache2.h>

#include "check.h"
#include "core/names.h"
#include "flare/presets.h"

#include <cstring>
#include <map>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

std::string utf8(const wchar_t* w) {
	const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
	std::string s(static_cast<size_t>(n), '\0');
	WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
	s.pop_back();
	return s;
}
std::wstring wide(const char* a) {
	const int n = MultiByteToWideChar(CP_UTF8, 0, a, -1, nullptr, 0);
	std::wstring s(static_cast<size_t>(n), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, a, -1, s.data(), n);
	s.pop_back();
	return s;
}

ComPtr<ID3D11Device> dev;
ComPtr<ID3D11DeviceContext> ctx;
ComPtr<ID3D11Texture2D> image;
std::vector<FILTER_PLUGIN_TABLE*> filters;
HWND client = nullptr;
int errors = 0;
int anchors = 0;
void (*drop_handler)(EDIT_SECTION*, LPCWSTR) = nullptr;
void (*menu_handler)(EDIT_SECTION*) = nullptr;
std::vector<void (*)(void*)> listeners;

// にせもののタイムライン: オブジェクトは1つだけ
int object_storage = 0;
OBJECT_HANDLE fake_object() { return reinterpret_cast<OBJECT_HANDLE>(&object_storage); }
std::map<std::wstring, std::string> values;
std::string last_alias;
bool focused = false;
std::string returned;
EDIT_INFO info;
EDIT_SECTION edit;

void fill_edit() {
	info.width = 1920; info.height = 1080; info.layer = 2; info.frame = 30;
	edit.info = &info;
	edit.create_object_from_alias = [](LPCSTR alias, int, int, int) -> OBJECT_HANDLE {
		last_alias = alias;
		// 本体と同じように「キー=値」を1行ずつ読む
		std::string text = alias;
		for (size_t p = 0; p < text.size();) {
			const size_t e = text.find('\n', p);
			const std::string line = text.substr(p, e - p);
			const size_t q = line.find('=');
			if (q != std::string::npos) values[wide(line.substr(0, q).c_str())] = line.substr(q + 1);
			if (e == std::string::npos) break;
			p = e + 1;
		}
		return fake_object();
	};
	edit.count_object_effect = [](OBJECT_HANDLE, LPCWSTR n) { return wcscmp(n, FLARE_OBJECT_NAME) == 0 ? 1 : 0; };
	edit.get_object_layer_frame = [](OBJECT_HANDLE) { return OBJECT_LAYER_FRAME{ 2, 0, 100 }; };
	edit.get_object_item_value = [](OBJECT_HANDLE, LPCWSTR, LPCWSTR item) -> LPCSTR {
		const auto it = values.find(item);
		if (it == values.end()) return nullptr;
		returned = it->second;
		return returned.c_str();
	};
	edit.set_object_item_value = [](OBJECT_HANDLE, LPCWSTR, LPCWSTR item, LPCSTR v) { values[item] = v; return true; };
	edit.get_focus_object = []() -> OBJECT_HANDLE { return focused ? fake_object() : nullptr; };
	edit.set_focus_object = [](OBJECT_HANDLE) { focused = true; };
	edit.get_mouse_layer_frame = [](int* l, int* f) { *l = 1; *f = 10; return true; };
	edit.pos_to_layer_frame = [](int, int, int* l, int* f) { *l = 1; *f = 10; return true; };
	edit.get_focus_object_section = []() { return 0; };
	edit.get_object_track_value = [](OBJECT_HANDLE, LPCWSTR, LPCWSTR item, double, double* v) {
		const auto it = values.find(item);
		if (it == values.end()) return false;
		*v = std::atof(it->second.c_str());
		return true;
	};
	edit.get_object_track_info = [](OBJECT_HANDLE, LPCWSTR, LPCWSTR, TRACK_INFO* t, int) { *t = TRACK_INFO{}; t->param_num = 1; return true; };
}

EDIT_HANDLE handle;
HOST_APP_TABLE host;
void fill_host() {
	handle.call_edit_section = [](void (*f)(EDIT_SECTION*)) { f(&edit); return true; };
	handle.call_edit_section_param = [](void* p, void (*f)(void*, EDIT_SECTION*)) { f(p, &edit); return true; };
	handle.call_read_section_param = handle.call_edit_section_param;
	handle.get_edit_info = [](EDIT_INFO* i, int size) { std::memcpy(static_cast<void*>(i), &info, static_cast<size_t>(size)); };
	handle.get_high_dpi_ratio = []() { return 1.0f; };
	handle.get_direct3d_device = []() { return static_cast<ID3D11Device3*>(static_cast<ID3D11Device*>(dev.Get())); }; // 使うのは ID3D11Device の関数だけ(古い Wine には Device3 が無い)
	host.set_plugin_information = [](LPCWSTR) {};
	host.register_filter_plugin = [](FILTER_PLUGIN_TABLE* t) { filters.push_back(t); };
	host.register_window_client = [](LPCWSTR, HWND h) { client = h; };
	host.create_edit_handle = []() { return &handle; };
	host.register_layer_menu = [](LPCWSTR, void (*f)(EDIT_SECTION*)) { menu_handler = f; };
	host.register_file_drop_handler = [](LPCWSTR, LPCWSTR, void (*f)(EDIT_SECTION*, LPCWSTR)) { drop_handler = f; };
	host.register_event_listener = [](EVENT_TYPE, void*, void (*f)(void*)) { listeners.push_back(f); };
}

// にせもののキャッシュ: a.png は緑の画像、v.mp4 は 0 番が赤・ほかが緑の動画(30fps・60フレーム)
CACHE_HANDLE cache;
int last_frame = -1, released = 0;
CACHE_FILE_IMAGE fake_frame(bool ok, uint32_t color) {
	static uint32_t px[8 * 8];
	for (auto& p : px) p = color;
	return { { [](void*) { released++; }, px }, ok ? px : nullptr, 8, 8, 8 * 4, INPUT_PIXEL_FORMAT::RGBA };
}
void fill_cache() {
	cache.get_video_file_info = [](LPCWSTR file, VIDEO_INFO* v, int) {
		if (!wcsstr(file, L"v.mp4")) return false;
		*v = { 2.0, 60, 1, 8, 8, 30, 1 };
		return true;
	};
	cache.get_image_file_cache = [](LPCWSTR file) { return fake_frame(wcsstr(file, L"a.png") != nullptr, 0xff00ff00); };
	cache.get_video_file_cache = [](LPCWSTR, int, int frame) { last_frame = frame; return fake_frame(true, frame ? 0xff00ff00 : 0xff0000ff); };
}

void make_image(int w, int h) {
	D3D11_TEXTURE2D_DESC d = {};
	d.Width = static_cast<UINT>(w); d.Height = static_cast<UINT>(h);
	d.MipLevels = d.ArraySize = 1;
	d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1;
	d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET | D3D11_BIND_UNORDERED_ACCESS;
	dev->CreateTexture2D(&d, nullptr, image.ReleaseAndGetAddressOf());
}

// 画像の1点(R)
int pixel(int x, int y) {
	D3D11_TEXTURE2D_DESC d;
	image->GetDesc(&d);
	d.BindFlags = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ComPtr<ID3D11Texture2D> s;
	dev->CreateTexture2D(&d, nullptr, &s);
	ctx->CopyResource(s.Get(), image.Get());
	D3D11_MAPPED_SUBRESOURCE m = {};
	ctx->Map(s.Get(), 0, D3D11_MAP_READ, 0, &m);
	const int v = static_cast<uint8_t*>(m.pData)[m.RowPitch * static_cast<UINT>(y) + static_cast<UINT>(x) * 4];
	ctx->Unmap(s.Get(), 0);
	return v;
}

template <class T> T* find_item(FILTER_PLUGIN_TABLE* t, const wchar_t* name) {
	for (void** p = t->items; *p; p++) {
		struct Head { LPCWSTR type, name; };
		if (wcscmp(static_cast<Head*>(*p)->name, name) == 0) return static_cast<T*>(*p);
	}
	std::printf("項目が無い: %s\n", utf8(name).c_str());
	return nullptr;
}

void pump(int ms) {
	const DWORD end = GetTickCount() + static_cast<DWORD>(ms);
	MSG m;
	while (GetTickCount() < end) {
		while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
		Sleep(5);
	}
}

void save_window(HWND hwnd, const char* path) {
	RECT r;
	GetClientRect(hwnd, &r);
	HDC wnd = GetDC(hwnd), mem = CreateCompatibleDC(wnd);
	BITMAPINFO bi = {};
	bi.bmiHeader = { sizeof(BITMAPINFOHEADER), r.right, -r.bottom, 1, 32, BI_RGB, 0, 0, 0, 0, 0 };
	void* bits = nullptr;
	HBITMAP bmp = CreateDIBSection(wnd, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
	SelectObject(mem, bmp);
	BitBlt(mem, 0, 0, r.right, r.bottom, wnd, 0, 0, SRCCOPY);
	GdiFlush();
	const DWORD size = static_cast<DWORD>(r.right * r.bottom * 4);
	BITMAPFILEHEADER fh = { 0x4D42, static_cast<DWORD>(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER)) + size, 0, 0, sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER) };
	if (FILE* f = std::fopen(path, "wb")) {
		std::fwrite(&fh, sizeof(fh), 1, f);
		std::fwrite(&bi.bmiHeader, sizeof(bi.bmiHeader), 1, f);
		std::fwrite(bits, size, 1, f);
		std::fclose(f);
	}
}

template <class F> F proc(HMODULE m, const char* name) {
	F f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name)));
	CHECK(f != nullptr);
	return f;
}

} // namespace

int main(int argc, char** argv) {
	if (argc < 2) return 1;
	const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
	CHECK(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &want, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx)));
	if (!dev) return finish("host_tests");
	HMODULE dll = LoadLibraryW(wide(argv[1]).c_str());
	CHECK(dll != nullptr);
	if (!dll) return finish("host_tests");

	static LOG_HANDLE logger;
	logger.log = logger.info = logger.verbose = [](LOG_HANDLE*, LPCWSTR m) { std::printf("  %s\n", utf8(m).c_str()); };
	logger.warn = logger.error = [](LOG_HANDLE*, LPCWSTR m) { errors++; std::printf("! %s\n", utf8(m).c_str()); };
	fill_edit();
	fill_host();
	fill_cache();
	proc<void (*)(CACHE_HANDLE*)>(dll, "InitializeCache")(&cache); // 本体は InitializePlugin より先に呼ぶ
	proc<void (*)(LOG_HANDLE*)>(dll, "InitializeLogger")(&logger);
	CHECK(proc<bool (*)(DWORD)>(dll, "InitializePlugin")(2004900));
	CHECK(wcscmp(proc<COMMON_PLUGIN_TABLE* (*)()>(dll, "GetCommonPluginTable")()->name, FLARE_PLUGIN_NAME) == 0);
	proc<void (*)(HOST_APP_TABLE*)>(dll, "RegisterPlugin")(&host);
	CHECK(filters.size() == 2 && client && drop_handler && menu_handler);
	if (g_failed) return finish("host_tests");

	// 項目名が重なっていない・「初期値に戻す」が各グループにある
	for (auto* f : filters) {
		std::map<std::wstring, int> names;
		for (void** p = f->items; *p; p++) {
			const LPCWSTR* head = static_cast<LPCWSTR*>(*p);
			if (wcscmp(head[0], L"hiderule") != 0) names[head[1]]++;
		}
		for (const auto& n : names) CHECK(n.second == 1);
		for (const wchar_t* g : { L"基本", L"仕上げ", L"色空間", L"フレア", L"診断" }) {
			CHECK(names.count(g) && names.count(std::wstring(g) + L"::初期値に戻す"));
		}
	}

	// メディアオブジェクトの描画
	static SCENE_INFO scene = {};
	scene.width = 640; scene.height = 360;
	static OBJECT_INFO object = {};
	static ANCHOR_HANDLE anchor = {};
	anchor.set_anchor_move_point = [](int, float, float, float, int, void (*)(ANCHOR_SECTION*)) { anchors++; };
	anchor.set_anchor_line_color = [](float, float, float, float, float, float, int, PIXEL_RGBA) { anchors++; };
	static FILTER_PROC_VIDEO video = {};
	video.scene = &scene;
	video.object = &object;
	video.anchor = &anchor;
	video.set_image_data = [](const PIXEL_RGBA*, int w, int h) { make_image(w, h); };
	video.get_image_texture2d = []() { return image.Get(); };
	auto* lx = find_item<FILTER_ITEM_TRACK>(filters[0], L"基本::光源X");
	auto* ly = find_item<FILTER_ITEM_TRACK>(filters[0], L"基本::光源Y");
	auto* data = find_item<FILTER_ITEM_STRING>(filters[0], L"フレア::データ");
	lx->value = -100; ly->value = -50;
	CHECK(filters[0]->func_proc_video(&video));
	CHECK(pixel(220, 130) > 240); // 光源の場所が明るい
	CHECK(pixel(639, 359) < 60);
	CHECK(anchors == 3);
	CHECK(errors == 0);

	// 壊れたデータでも描画は続き、理由が1回だけログに出る
	const LPCWSTR good = data->value;
	data->value = L"{\"schema\":1,\"elements\":[";
	filters[0]->func_proc_video(&video);
	const int first = errors;
	filters[0]->func_proc_video(&video);
	CHECK(first > 0 && errors == first);
	CHECK(pixel(220, 130) > 240);
	errors = 0;

	// 画像と動画の要素。動画はオブジェクトの時間で進み、終わったら先頭に戻る
	data->value = L"{\"schema\":1,\"elements\":[{\"type\":\"image\",\"file\":\"C:\\\\絵\\\\a.png\"}]}";
	filters[0]->func_proc_video(&video);
	CHECK(pixel(220, 130) < 60);
	data->value = L"{\"schema\":1,\"elements\":[{\"type\":\"image\",\"file\":\"C:\\\\絵\\\\v.mp4\"}]}";
	filters[0]->func_proc_video(&video);
	CHECK(last_frame == 0 && pixel(220, 130) > 200);
	object.time = 0.5;
	filters[0]->func_proc_video(&video);
	CHECK(last_frame == 15 && pixel(220, 130) < 60);
	object.time = 2.1;
	filters[0]->func_proc_video(&video);
	CHECK(last_frame == 3);
	CHECK(released >= 4 && errors == 0); // キャッシュの参照は毎回返す
	data->value = L"{\"schema\":1,\"elements\":[{\"type\":\"image\",\"file\":\"C:\\\\none.png\"}]}";
	filters[0]->func_proc_video(&video);
	filters[0]->func_proc_video(&video);
	CHECK(errors == 1); // 読めないことは1回だけログに出す
	errors = 0;
	object.time = 0;
	data->value = good;

	// フィルタ効果: 明るさ 0 なら画像は変わらない
	object.width = 320; object.height = 180;
	make_image(320, 180);
	const float gray[4] = { 0.5f, 0.5f, 0.5f, 1 };
	ComPtr<ID3D11RenderTargetView> rtv;
	dev->CreateRenderTargetView(image.Get(), nullptr, &rtv);
	ctx->ClearRenderTargetView(rtv.Get(), gray);
	const int before = pixel(160, 90);
	auto* br = find_item<FILTER_ITEM_TRACK>(filters[1], L"基本::明るさ");
	br->value = 0;
	filters[1]->func_proc_video(&video);
	CHECK(pixel(160, 90) == before);
	br->value = 100;
	filters[1]->func_proc_video(&video);
	CHECK(pixel(10, 5) >= before);

	// 「初期値に戻す」は、描画で値が変わったあとでも元の初期値を書く
	auto* reset = find_item<FILTER_ITEM_BUTTON>(filters[0], L"基本::初期値に戻す");
	reset->callback2(&edit, fake_object(), FLARE_OBJECT_NAME, L"基本::初期値に戻す");
	CHECK(values[L"基本::光源X"] == "-300.00" && values[L"基本::色"] == "ffffff" && values[L"基本::出力"] == utf8(L"黒背景"));
	CHECK(!values.count(L"仕上げ::ディザ"));
	find_item<FILTER_ITEM_BUTTON>(filters[0], L"診断::設定をログに出す")->callback2(&edit, fake_object(), FLARE_OBJECT_NAME, L"");
	values.clear();

	// 窓: 見本を選んで作成し、選択中に適用する
	ShowWindow(client, SW_SHOW);
	SetWindowPos(client, nullptr, 0, 0, 1000, 800, SWP_NOZORDER);
	pump(500);
	HWND combo = GetDlgItem(client, 1001);
	CHECK(SendMessageW(combo, CB_GETCOUNT, 0, 0) == static_cast<LRESULT>(flare::builtin_presets().size()));
	auto pick = [&](int i) {
		SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
		SendMessageW(client, WM_COMMAND, MAKEWPARAM(1001, CBN_SELCHANGE), reinterpret_cast<LPARAM>(combo));
	};
	pick(1);
	SendMessageW(client, WM_COMMAND, 1003, 0);
	CHECK(focused && last_alias.find(utf8(L"青いアナモルフィック")) != std::string::npos);
	CHECK(!values[L"フレア::データ"].empty());
	const std::string blue = values[L"フレア::データ"];
	pick(3);
	SendMessageW(client, WM_COMMAND, 1002, 0);
	CHECK(values[L"フレア::データ"] != blue && values[L"フレア::データ"].find('\n') == std::string::npos);
	data->value = nullptr;
	const std::wstring applied = wide(values[L"フレア::データ"].c_str());
	data->value = applied.c_str();
	filters[0]->func_proc_video(&video);
	CHECK(errors == 0);
	SendMessageW(client, WM_COMMAND, 1005, 0); // 描画の情報
	for (auto f : listeners) f(nullptr);
	pump(400);
	if (argc > 2) save_window(client, argv[2]);

	// プレビューのドラッグで光源の位置が変わる
	HWND preview = FindWindowExW(client, nullptr, L"LuminousFlarePreview", nullptr);
	CHECK(preview != nullptr);
	RECT pr;
	GetClientRect(preview, &pr);
	SendMessageW(preview, WM_LBUTTONDOWN, 0, MAKELPARAM(pr.right / 2, pr.bottom / 2));
	SendMessageW(preview, WM_LBUTTONUP, 0, MAKELPARAM(pr.right / 2, pr.bottom / 2));
	CHECK(std::fabs(std::atof(values[L"基本::光源X"].c_str())) < 3);

	// メニューとファイルのドロップ
	menu_handler(&edit);
	CHECK(last_alias.find(utf8(L"あたたかい太陽")) != std::string::npos);
	wchar_t tmp[MAX_PATH];
	GetTempPathW(MAX_PATH, tmp);
	const std::wstring file = std::wstring(tmp) + L"test.lfpreset";
	if (FILE* f = _wfopen(file.c_str(), L"wb")) {
		std::fputs("\xEF\xBB\xBF{\"schema\":1,\r\n\"name\":\"drop\",\"elements\":[{\"type\":\"ring\"}]}\r\n", f);
		std::fclose(f);
	}
	drop_handler(&edit, file.c_str());
	CHECK(values[L"フレア::データ"].find("drop") != std::string::npos);
	CHECK(errors == 0);
	DeleteFileW(file.c_str());

	proc<void (*)()>(dll, "UninitializePlugin")();
	FreeLibrary(dll);
	return finish("host_tests");
}
