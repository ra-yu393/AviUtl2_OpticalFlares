// 作ったプラグイン(.aux2)を、にせものの本体に読み込ませて動かす試験
// 使い方: host_tests <LuminousFlare.aux2> [窓を開いたままにする秒数]
// 窓の試験は本物のマウスとキーの入力で動かすので、実行中はほかの操作をしないこと
#include <windows.h>
#include <d3d11_3.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <filter2.h>
#include <logger2.h>
#include <cache2.h>
#include <config2.h>

#include "check.h"
#include "core/names.h"
#include "flare/model.h"
#include "flare/presets.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <functional>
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
HWND client = nullptr, frame_window = nullptr;
int host_menus = 0; // 本体の右クリックメニューが出る回数
int errors = 0;
int anchors = 0;
void (*drop_handler)(EDIT_SECTION*, LPCWSTR) = nullptr;
void (*menu_handler)(EDIT_SECTION*) = nullptr;
std::map<EVENT_TYPE, void (*)(void*)> listeners;
int writes = 0;      // 「データ」に書かれた回数
bool playing = false; // 再生中は編集できない
std::function<void()> render_scene;
int framebuffer_reads = 0;

// にせもののタイムライン: オブジェクトは1つだけ
int object_storage = 0, song = 0; // song は、レイヤー7 に置いた曲(ファイルの2秒目から)
OBJECT_HANDLE fake_object() { return reinterpret_cast<OBJECT_HANDLE>(&object_storage); }
std::map<std::wstring, std::string> values;
std::string last_alias;
bool focused = false;
std::string returned;
EDIT_INFO info;
EDIT_SECTION edit;

void fill_edit() {
	info.width = 1920; info.height = 1080; info.layer = 2; info.frame = 30; info.layer_max = 2;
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
	edit.count_object_effect = [](OBJECT_HANDLE o, LPCWSTR n) { return wcscmp(n, o == &song ? L"音声ファイル" : FLARE_OBJECT_NAME) == 0 ? 1 : 0; };
	edit.get_object_layer_frame = [](OBJECT_HANDLE o) { return o == &song ? OBJECT_LAYER_FRAME{ 6, 0, 299 } : OBJECT_LAYER_FRAME{ o == edit.find_object(0, 0) ? 0 : o == edit.find_object(1, 0) ? 1 : 2, 0, 100 }; };
	edit.get_object_item_value = [](OBJECT_HANDLE o, LPCWSTR, LPCWSTR item) -> LPCSTR {
		if (o == &song) return !wcscmp(item, L"ファイル") ? "C:\\song.wav" : !wcscmp(item, L"再生位置") ? "2.000,10.000,再生範囲,0" : !wcscmp(item, L"トラック") || !wcscmp(item, L"ループ再生") ? "0" : nullptr;
		const auto it = values.find(item);
		if (it == values.end()) return nullptr;
		returned = it->second;
		return returned.c_str();
	};
	edit.set_object_item_value = [](OBJECT_HANDLE, LPCWSTR, LPCWSTR item, LPCSTR v) {
		values[item] = v;
		if (!wcscmp(item, L"フレア::データ")) writes++;
		listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
		return true;
	};
	edit.get_object_id = [](OBJECT_HANDLE) -> int64_t { return 42; };
	edit.get_focus_object = []() -> OBJECT_HANDLE { return focused ? fake_object() : nullptr; };
	edit.set_focus_object = [](OBJECT_HANDLE) { focused = true; listeners[EVENT_TYPE::CHANGE_FOCUS_OBJECT](nullptr); };
	// レイヤー1 に「街の動画」、レイヤー2 に名前の無い図形
	edit.find_object = [](int l, int f) -> OBJECT_HANDLE { static int others[2]; return l < 2 ? &others[l] : l == 2 ? fake_object() : l == 6 && f < 300 ? &song : nullptr; };
	edit.get_object_name = [](OBJECT_HANDLE o) -> LPCWSTR { return o == edit.find_object(0, 0) ? L"街の動画" : nullptr; };
	edit.find_effect = [](OBJECT_HANDLE o, LPCWSTR) -> EFFECT_HANDLE { return o; };
	edit.get_effect_name = [](EFFECT_HANDLE) -> LPCWSTR { return L"図形"; };
	edit.get_mouse_layer_frame = [](int* l, int* f) { *l = 1; *f = 10; return true; };
	edit.pos_to_layer_frame = [](int, int, int* l, int* f) { *l = 1; *f = 10; return true; };
	edit.get_focus_object_section = []() { return 0; };
	edit.get_object_track_value = [](OBJECT_HANDLE o, LPCWSTR, LPCWSTR item, double, double* v) {
		if (o == &song) { *v = 100; return !wcscmp(item, L"再生速度"); }
		const auto it = values.find(item);
		if (it == values.end()) return false;
		*v = std::atof(it->second.c_str());
		return true;
	};
	edit.get_object_track_info = [](OBJECT_HANDLE, LPCWSTR, LPCWSTR, TRACK_INFO* t, int) { *t = TRACK_INFO{}; t->param_num = 1; return true; };
}

// 曲: 60Hz の音が、1秒ごとに 0.1 秒ずつ鳴る
bool song_info(LPCWSTR file, AUDIO_INFO* a, int) { *a = { 10, 441000, 1, 44100, 2 }; return wcsstr(file, L"song.wav") != nullptr; }
int song_data(LPCWSTR, int, int64_t start, int count, float* left, float* right) {
	int n = 0;
	for (; n < count && start + n < 441000; n++) {
		const double t = static_cast<double>(start + n) / 44100;
		left[n] = right[n] = static_cast<float>(t - std::floor(t) < 0.1 ? 0.7 * std::sin(2 * 3.14159265 * 60 * t) : 0);
	}
	return n;
}

EDIT_HANDLE handle;
int edit_state = EDIT_HANDLE::EDIT_STATE_EDIT;
HOST_APP_TABLE host;
void fill_host() {
	handle.call_edit_section = [](void (*f)(EDIT_SECTION*)) { f(&edit); return true; };
	handle.call_edit_section_param = [](void* p, void (*f)(void*, EDIT_SECTION*)) { if (playing) return false; f(p, &edit); return true; };
	handle.call_read_section_param = [](void* p, void (*f)(void*, EDIT_SECTION*)) { f(p, &edit); return true; };
	// 本体は別のスレッドから結果を返すが、ここではその場で返す
	handle.rendering_scene_video = [](int frame, void* param, void (*f)(void*, int, const void*, int, int, int)) {
		render_scene();
		static const std::vector<uint8_t> blue = [] { std::vector<uint8_t> v; for (int i = 0; i < 16 * 9; i++) v.insert(v.end(), { 0, 0, 200, 255 }); return v; }();
		f(param, frame, blue.data(), 16, 9, 16 * 4);
		return true;
	};
	handle.get_edit_state = [] { return edit_state; };
	handle.get_edit_info = [](EDIT_INFO* i, int size) { std::memcpy(static_cast<void*>(i), &info, static_cast<size_t>(size)); };
	handle.get_high_dpi_ratio = []() { return 1.0f; };
	handle.get_direct3d_device = []() { return static_cast<ID3D11Device3*>(static_cast<ID3D11Device*>(dev.Get())); }; // 使うのは ID3D11Device の関数だけ(古い Wine には Device3 が無い)
	host.set_plugin_information = [](LPCWSTR) {};
	host.register_filter_plugin = [](FILTER_PLUGIN_TABLE* t) { filters.push_back(t); };
	// 本体と同じように、プラグインの窓を本体の窓の子にする
	host.register_window_client = [](LPCWSTR, HWND h) {
		WNDCLASSW wc = {};
		wc.lpszClassName = L"FakeHostWindow";
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
			if (msg == WM_CONTEXTMENU) { host_menus++; return 0; }
			return DefWindowProcW(hwnd, msg, wp, lp);
		};
		RegisterClassW(&wc);
		frame_window = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 1000, 800, nullptr, nullptr, wc.hInstance, nullptr);
		client = h;
		SetWindowLongPtrW(h, GWL_STYLE, (GetWindowLongPtrW(h, GWL_STYLE) & ~static_cast<LONG_PTR>(WS_POPUP)) | WS_CHILD);
		SetParent(h, frame_window);
	};
	host.create_edit_handle = []() { return &handle; };
	host.register_layer_menu = [](LPCWSTR, void (*f)(EDIT_SECTION*)) { menu_handler = f; };
	host.register_file_drop_handler = [](LPCWSTR, LPCWSTR, void (*f)(EDIT_SECTION*, LPCWSTR)) { drop_handler = f; };
	host.register_event_listener = [](EVENT_TYPE type, void*, void (*f)(void*)) { listeners[type] = f; };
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
	cache.get_audio_file_info = song_info;
	cache.get_audio_file_data = song_data;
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

// 光源を探す元の絵(640x360、黒に白い四角。四角の中だけ不透明)
ComPtr<ID3D11Texture2D> picture;
std::wstring copied;
int anchor_flag, anchor_index;
std::vector<char> anchor_param;
void (*anchor_moved)(ANCHOR_SECTION*);
float anchor_at[2] = {};
ComPtr<ID3D11Texture2D> boxes(const std::vector<RECT>& list) {
	std::vector<uint32_t> px(640 * 360);
	for (const RECT& r : list) for (LONG y = r.top; y < r.bottom; y++) for (LONG x = r.left; x < r.right; x++) px[static_cast<size_t>(y * 640 + x)] = 0xffffffff;
	D3D11_TEXTURE2D_DESC d = {};
	d.Width = 640; d.Height = 360;
	d.MipLevels = d.ArraySize = 1;
	d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1;
	d.BindFlags = D3D11_BIND_RENDER_TARGET; // 本体の画像は、そのままでは読めないかもしれない
	const D3D11_SUBRESOURCE_DATA init = { px.data(), 640 * 4, 0 };
	ComPtr<ID3D11Texture2D> t;
	dev->CreateTexture2D(&d, &init, &t);
	return t;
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
		while (GetTickCount() < end && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
		Sleep(5);
	}
}

// 本物の入力(窓の左上は画面の左上に置いてある)
void mouse(int x, int y, DWORD flags = 0) {
	SetCursorPos(x, y);
	pump(60);
	if (!flags) return;
	INPUT in = {};
	in.type = INPUT_MOUSE;
	in.mi.dwFlags = flags;
	SendInput(1, &in, sizeof(in));
	pump(60);
}
void click(int x, int y) {
	mouse(x, y, MOUSEEVENTF_LEFTDOWN);
	mouse(x, y, MOUSEEVENTF_LEFTUP);
	pump(100);
}
void double_click(int x, int y) {
	mouse(x, y);
	INPUT in[4] = {};
	for (int i = 0; i < 4; i++) { in[i].type = INPUT_MOUSE; in[i].mi.dwFlags = i % 2 ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_LEFTDOWN; }
	SendInput(4, in, sizeof(INPUT));
	pump(400);
}
void drag(int x0, int y0, int x1, int y1) {
	mouse(x0, y0, MOUSEEVENTF_LEFTDOWN);
	for (int i = 1; i <= 4; i++) mouse(x0 + (x1 - x0) * i / 4, y0 + (y1 - y0) * i / 4);
	mouse(x1, y1, MOUSEEVENTF_LEFTUP);
	pump(150);
}
void key(WORD vk, bool ctrl = false) {
	const auto send = [](WORD k, bool up) {
		INPUT in = {};
		in.type = INPUT_KEYBOARD;
		in.ki.wVk = k;
		in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
		SendInput(1, &in, sizeof(in));
		pump(50);
	};
	if (ctrl) send(VK_CONTROL, false);
	send(vk, false);
	send(vk, true);
	if (ctrl) send(VK_CONTROL, true);
	pump(150);
}

// 窓が画面に絵を出した時刻。スワップチェーンの Present(同じ種類のもので共通)を差し替えて記録する
using PresentProc = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
PresentProc present = nullptr;
std::vector<double> shown;
double now_ms() {
	LARGE_INTEGER f, t;
	QueryPerformanceFrequency(&f);
	QueryPerformanceCounter(&t);
	return static_cast<double>(t.QuadPart) * 1000 / static_cast<double>(f.QuadPart);
}
bool watch_present() {
	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIAdapter> adapter;
	ComPtr<IDXGIFactory2> factory;
	ComPtr<IDXGISwapChain1> chain;
	DXGI_SWAP_CHAIN_DESC1 d = {};
	d.Width = d.Height = 16;
	d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	d.SampleDesc.Count = 1;
	d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
	d.BufferCount = 2;
	d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
	if (FAILED(dev.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))) || FAILED(factory->CreateSwapChainForHwnd(dev.Get(), frame_window, &d, nullptr, nullptr, &chain))) return false;
	void** slot = *reinterpret_cast<void***>(chain.Get()) + 8; // IUnknown 3、IDXGIObject 4、IDXGIDeviceSubObject 1 の次
	DWORD old;
	if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old)) return false;
	present = reinterpret_cast<PresentProc>(*slot);
	const PresentProc record = [](IDXGISwapChain* c, UINT sync, UINT flags) STDMETHODCALLTYPE -> HRESULT { shown.push_back(now_ms()); return present(c, sync, flags); };
	*slot = reinterpret_cast<void*>(record);
	return true;
}

// オブジェクトに書かれているフレア
flare::FlareDef written() {
	flare::FlareDef d;
	CHECK(flare::load_flare(values[L"フレア::データ"], &d).ok);
	return d;
}

template <class F> F proc(HMODULE m, const char* name) {
	F f = reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(m, name)));
	CHECK(f != nullptr);
	return f;
}

} // namespace

int main(int argc, char** argv) {
	if (argc < 2) return 1;
	std::setvbuf(stdout, nullptr, _IONBF, 0);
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
	static CONFIG_HANDLE config = {};
	config.get_color_code = [](CONFIG_HANDLE*, LPCSTR name) { return strcmp(name, "Background") ? 0 : 0x1c1d20; };
	// プリセットの置き場所。前の試験の残りは消しておく
	wchar_t temp_dir[MAX_PATH];
	GetTempPathW(MAX_PATH, temp_dir);
	const std::filesystem::path data_dir = std::filesystem::path(temp_dir) / L"flare_host_tests";
	std::filesystem::remove_all(data_dir);
	static std::wstring data_text = data_dir.wstring() + L"\\";
	config.app_data_path = data_text.c_str();
	proc<void (*)(CONFIG_HANDLE*)>(dll, "InitializeConfig")(&config);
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
		for (const wchar_t* g : { L"基本", L"つまみ", L"光源", L"画面外", L"遮蔽", L"ちらつき", L"リズム", L"音", L"登場", L"退場", L"モーションブラー", L"光の筋", L"照り返し", L"カメラ", L"仕上げ", L"色空間", L"フレア", L"診断" }) {
			CHECK(names.count(g) && names.count(std::wstring(g) + L"::初期値に戻す"));
		}
	}

	// メディアオブジェクトの描画
	static SCENE_INFO scene = {};
	scene.width = 640; scene.height = 360;
	static OBJECT_INFO object = {};
	static ANCHOR_HANDLE anchor = {};
	anchor.set_anchor_move_point = [](int, float, float, float, int, void (*)(ANCHOR_SECTION*)) { anchors++; };
	anchor.set_anchor_move_point_param = [](int index, float x, float y, float, int flag, void* param, int size, void (*f)(ANCHOR_SECTION*)) {
		anchors++;
		if (index == 1) return; // 光軸の中心
		anchor_at[0] = x; anchor_at[1] = y;
		anchor_flag = flag; anchor_index = index; anchor_moved = f;
		anchor_param.assign(static_cast<char*>(param), static_cast<char*>(param) + size);
	};
	anchor.set_anchor_line_color = [](float, float, float, float, float, float, int, PIXEL_RGBA) { anchors++; };
	static FILTER_PROC_VIDEO video = {};
	video.scene = &scene;
	video.object = &object;
	video.anchor = &anchor;
	video.set_image_data = [](const PIXEL_RGBA*, int w, int h) { make_image(w, h); };
	video.get_image_texture2d = []() { return image.Get(); };
	object.id = 42;
	video.get_framebuffer_texture2d = []() { framebuffer_reads++; return image.Get(); };
	auto* lx = find_item<FILTER_ITEM_TRACK>(filters[0], L"基本::光源X");
	auto* ly = find_item<FILTER_ITEM_TRACK>(filters[0], L"基本::光源Y");
	auto* data = find_item<FILTER_ITEM_STRING>(filters[0], L"フレア::データ");
	lx->value = -100; ly->value = -50;
	CHECK(filters[0]->func_proc_video(&video));
	CHECK(pixel(220, 130) > 240); // 光源の場所が明るい
	CHECK(pixel(639, 359) < 60);
	CHECK(anchors == 3);
	CHECK(errors == 0);

	// つまみ: 0 のときは元のまま、動かすとつないだ値まで変わる
	auto* knob = find_item<FILTER_ITEM_TRACK>(filters[0], L"つまみ::A");
	const LPCWSTR normal_data = data->value;
	data->value = LR"({"schema":1,"elements":[{"type":"iris","size":0.1,"brightness":2,"links":[{"knob":"A","item":"size","to":0.5}]}]})";
	CHECK(filters[0]->func_proc_video(&video));
	std::printf("  つまみ 0: 中心 %d、離れた所 %d\n", pixel(220, 130), pixel(300, 130));
	CHECK(pixel(220, 130) > 60 && pixel(300, 130) < 10);
	const int rim = pixel(262, 130);
	knob->value = 100;
	CHECK(filters[0]->func_proc_video(&video) && pixel(300, 130) > 60);
	knob->value = 40; // 途中の大きさ
	CHECK(filters[0]->func_proc_video(&video));
	std::printf("  つまみ 40: 縁の近く %d → %d、離れた所 %d\n", rim, pixel(262, 130), pixel(300, 130));
	CHECK(pixel(262, 130) > rim + 20 && pixel(300, 130) < 30);
	knob->value = 0;
	data->value = normal_data;
	CHECK(errors == 0);

	// リズムと音: タイムラインのグリッドと、レイヤー7 の曲に合わせて明るくなる
	{
		static int grids;
		edit.get_grid_bpm_list = [](BPM_INFO* list, int num, int) { grids++; if (list && num > 0) list[0] = { 120, 4, 0, 0.1f }; return 1; };
		scene.rate = 30; scene.scale = 1;
		video.edit = &edit;
		data->value = LR"({"schema":1,"elements":[{"type":"iris","size":0.3,"brightness":0.02,"links":[{"knob":"A","item":"size","to":1}]}]})";
		const auto shot = [&](double t, int x = 220) { object.time = t; object.frame = static_cast<int>(t * 30 + 0.5); CHECK(filters[0]->func_proc_video(&video)); return pixel(x, 130); };
		const int normal = shot(3 / 30.0);
		CHECK(grids == 0); // 使わないときは調べない
		auto* rhythm = find_item<FILTER_ITEM_SELECT>(filters[0], L"リズム::動き");
		rhythm->value = 1;
		const int on = shot(3 / 30.0), off = shot(17 / 30.0), next = shot(18 / 30.0);
		std::printf("  リズム: なし %d、拍 %d、次の拍の直前 %d、次の拍 %d\n", normal, on, off, next);
		CHECK(on > normal + 8 && std::abs(off - normal) <= 3 && next == on && grids > 0);
		find_item<FILTER_ITEM_TRACK>(filters[0], L"リズム::明るさ")->value = 0;
		auto* to_knob = find_item<FILTER_ITEM_TRACK>(filters[0], L"リズム::つまみA");
		const int outside = shot(3 / 30.0, 340);
		to_knob->value = 100;
		CHECK(outside < 5 && shot(3 / 30.0, 340) > normal / 2 && shot(17 / 30.0, 340) < 5); // つまみで大きさが変わる
		to_knob->value = 0;
		find_item<FILTER_ITEM_TRACK>(filters[0], L"リズム::明るさ")->value = 100;
		// 光源を順番に: 2つの光源が、1拍ごとに入れ替わる
		auto* two = find_item<FILTER_ITEM_SELECT>(filters[0], L"光源::追加の数");
		auto* chain = find_item<FILTER_ITEM_CHECK>(filters[0], L"リズム::光源を順番に光らせる");
		auto* tail = find_item<FILTER_ITEM_TRACK>(filters[0], L"リズム::光る長さ");
		auto *x2 = find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::X2"), *y2 = find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::Y2");
		two->value = 1; x2->value = 150; y2->value = -50; chain->value = true; tail->value = 0;
		const int a1 = shot(3 / 30.0), b1 = pixel(470, 130), a2 = shot(18 / 30.0), b2 = pixel(470, 130);
		std::printf("  順番: 1拍目 %d・%d、2拍目 %d・%d\n", a1, b1, a2, b2);
		CHECK(a1 > b1 + 10 && b2 > a2 + 10 && std::abs(a1 - b2) <= 3);
		two->value = 0; x2->value = 300; y2->value = -200; chain->value = false; tail->value = 50;
		rhythm->value = 0;

		auto* sound = find_item<FILTER_ITEM_SELECT>(filters[0], L"音::聞く音");
		sound->value = 1;
		const int loud = shot(2.0), quiet = shot(2.8);
		std::printf("  音: 鳴っているとき %d、静かなとき %d\n", loud, quiet);
		CHECK(loud > normal + 8 && std::abs(quiet - normal) <= 3);
		find_item<FILTER_ITEM_SELECT>(filters[0], L"音::音域")->value = 3; // 高い音は鳴っていない
		CHECK(std::abs(shot(2.0) - normal) <= 3);
		find_item<FILTER_ITEM_SELECT>(filters[0], L"音::音域")->value = 1;
		CHECK(shot(2.0) > normal + 8);
		find_item<FILTER_ITEM_TRACK>(filters[0], L"音::レイヤー")->value = 5; // 音声の無いレイヤー
		CHECK(shot(2.0) == normal);
		find_item<FILTER_ITEM_TRACK>(filters[0], L"音::レイヤー")->value = 7;
		CHECK(shot(2.0) > normal + 8);
		sound->value = 2;
		CHECK(shot(2.0) == normal); // ファイルを選んでいない
		find_item<FILTER_ITEM_FILE>(filters[0], L"音::ファイル")->value = L"C:\\song.wav";
		CHECK(shot(2.0) > normal + 8 && std::abs(shot(2.8) - normal) <= 3);
		sound->value = 0;
		object.time = 0; object.frame = 0;
		video.edit = nullptr;
		data->value = normal_data;
		CHECK(errors == 0);
	}

	// 登場と退場: 2秒のオブジェクト
	{
		scene.rate = 30; scene.scale = 1;
		object.time_total = 2;
		data->value = LR"({"schema":1,"elements":[{"type":"iris","size":0.2,"brightness":0.05,"position":2,"follow_brightness":false},{"type":"iris","size":0.2,"brightness":0.05}]})";
		const auto shot = [&](double t, int x = 220, int y = 130) { object.time = t; object.frame = static_cast<int>(t * 30 + 0.5); CHECK(filters[0]->func_proc_video(&video)); return pixel(x, y); };
		const int normal = shot(0), ghost = pixel(420, 230);
		auto *enter = find_item<FILTER_ITEM_SELECT>(filters[0], L"登場::動き"), *leave = find_item<FILTER_ITEM_SELECT>(filters[0], L"退場::動き");
		enter->value = leave->value = 1;
		const int first = shot(0), half = shot(7 / 30.0), full = shot(1), going = shot(53 / 30.0), last = shot(59 / 30.0);
		std::printf("  登場: 元 %d・%d、最初 %d、途中 %d、出たあと %d、消える途中 %d、最後 %d\n", normal, ghost, first, half, full, going, last);
		CHECK(normal > 20 && ghost > 20 && first < 5 && half > 5 && half < normal - 3 && full == normal && going > 3 && going < normal - 3 && last < 5);
		CHECK(shot(0, 420, 230) < 5);
		// 順番にずらすと、反対側のゴーストはあとから出る
		auto* spread = find_item<FILTER_ITEM_TRACK>(filters[0], L"登場::順番にずらす");
		spread->value = 100;
		CHECK(shot(5 / 30.0) > normal - 6 && pixel(420, 230) < 5);
		spread->value = 0;
		// 光源を左から動かす。アンカーは元の位置のまま
		auto* from = find_item<FILTER_ITEM_TRACK>(filters[0], L"登場::始まりのX");
		auto* bright = find_item<FILTER_ITEM_TRACK>(filters[0], L"登場::始まりの明るさ");
		from->value = -100; bright->value = 100;
		const int moved = shot(0, 122), left = pixel(220, 130);
		std::printf("  始まりの位置: ずらした所 %d、元の所 %d、アンカー %.0f\n", moved, left, anchor_at[0]);
		CHECK(moved > normal - 6 && left < 5 && anchor_at[0] == -100 && shot(1) == normal);
		from->value = 0; bright->value = 0;
		enter->value = 2; // フラッシュ
		CHECK(shot(2 / 30.0) > normal + 15 && shot(1) == normal);
		enter->value = leave->value = 0;
		CHECK(shot(0) == normal);
		object.time = 0; object.frame = 0; object.time_total = 0;
		data->value = normal_data;
		CHECK(errors == 0);
	}

	// モーションブラー: 光源X が1フレームに 60 ずつ動く。オブジェクトはシーンの 90 フレーム目から
	{
		scene.rate = 30; scene.scale = 1;
		object.time_total = 2;
		object.frame_s = 90;
		video.edit = &edit;
		object.effect_handle = fake_object();
		static int track_reads;
		static const wchar_t* moving;
		static double speed;
		moving = L"基本::光源X"; speed = 60; track_reads = 0;
		edit.get_effect_track_info = [](EFFECT_HANDLE, LPCWSTR item, TRACK_INFO* t, int) { *t = TRACK_INFO{}; if (!wcscmp(item, moving)) t->mode = L"直線移動"; return true; };
		edit.get_effect_track_value = [](EFFECT_HANDLE, LPCWSTR item, double frame, double* v) { track_reads++; *v = !wcscmp(item, L"基本::光源X") ? -100 + speed * (frame - 100) : 0; return frame >= 90 && frame < 150; };
		data->value = LR"({"schema":1,"elements":[{"type":"iris","size":0.06,"brightness":0.4}]})";
		const auto shot = [&](double t, int x, int y = 130) { object.time = t; object.frame = static_cast<int>(t * 30 + 0.5); lx->value = moving && !wcscmp(moving, L"基本::光源X") ? -100 + speed * (object.frame_s + t * 30 - 100) : -100; CHECK(filters[0]->func_proc_video(&video)); return pixel(x, y); };
		const auto row = [&] { std::vector<int> v; for (int x = 160; x <= 280; x += 15) v.push_back(pixel(x, 130)); return v; };
		const double now = 10 / 30.0; // シーンの 100 フレーム目。光源は (220, 130)
		const int sharp = shot(now, 220), beside = pixel(205, 130);
		CHECK(sharp > 100 && beside < 20 && track_reads == 0); // 使わないときは調べない
		auto* shutter = find_item<FILTER_ITEM_TRACK>(filters[0], L"モーションブラー::シャッター角度");
		CHECK(shutter->value == 0);
		shutter->value = 360;
		const int middle = shot(now, 220);
		const std::vector<int> smear = row();
		std::printf("  モーションブラー: 止めた絵 %d・%d、360 度", sharp, beside);
		for (int v : smear) std::printf(" %d", v);
		std::printf("\n");
		CHECK(track_reads > 5 && middle < sharp - 20 && middle > 30);
		CHECK(std::abs(pixel(200, 130) - middle) <= 4 && std::abs(pixel(240, 130) - middle) <= 4); // むらのない1本の帯になる
		CHECK(pixel(170, 130) < 10 && pixel(270, 130) < 10 && pixel(220, 150) < 10);
		CHECK(anchor_at[0] == -100); // アンカーは今の時刻の位置
		shutter->value = 180; // 半分の長さ
		CHECK(shot(now, 220) > middle + 10 && pixel(186, 130) < 10 && pixel(210, 130) > 30);
		// オブジェクトの始まりより前と、終わりより後の動きは入れない
		shutter->value = 360;
		shot(0, 0);
		moving = L""; // 動く項目が無ければ、くっきりしたまま
		CHECK(shot(now, 220) == sharp && pixel(205, 130) == beside);
		// 登場の動きもぼける
		auto* enter = find_item<FILTER_ITEM_SELECT>(filters[0], L"登場::動き");
		auto *from = find_item<FILTER_ITEM_TRACK>(filters[0], L"登場::始まりのX"), *from_bright = find_item<FILTER_ITEM_TRACK>(filters[0], L"登場::始まりの明るさ"), *from_scale = find_item<FILTER_ITEM_TRACK>(filters[0], L"登場::始まりの大きさ");
		enter->value = 1; from->value = -600; from_bright->value = 100; from_scale->value = 100;
		int widest[2] = {};
		for (int k = 0; k < 2; k++) {
			shutter->value = k ? 360 : 0;
			shot(10 / 30.0, 0);
			for (int x = 0; x < 640; x++) widest[k] += pixel(x, 130) > 20;
		}
		std::printf("  登場の動き: ぼけの幅 %d → %d\n", widest[0], widest[1]);
		CHECK(widest[0] > 5 && widest[1] > widest[0] + 15);
		CHECK(shot(1, 220) == sharp); // 登場が終われば止まっている
		enter->value = 0; from->value = 0; from_bright->value = 0; from_scale->value = 50;
		shutter->value = 0;
		CHECK(shot(now, 220) == sharp);
		object.time = 0; object.frame = 0; object.time_total = 0; object.frame_s = 0;
		object.effect_handle = nullptr;
		video.edit = nullptr;
		lx->value = -100;
		data->value = normal_data;
		CHECK(errors == 0);
	}

	// 光源の種類
	auto* source = find_item<FILTER_ITEM_SELECT>(filters[0], L"光源::種類");
	auto* extra = find_item<FILTER_ITEM_SELECT>(filters[0], L"光源::追加の数");
	auto* only = find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::描く光源");
	auto* layer = find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::レイヤー");
	const auto run = [&] { anchors = 0; CHECK(filters[0]->func_proc_video(&video)); };
	extra->value = 1; // 2つめは (300, -200) なので、画面の右上の外。動かして確かめる
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::X2")->value = 200;
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::Y2")->value = 100;
	run();
	CHECK(pixel(220, 130) > 240 && pixel(520, 280) > 240 && anchors == 4);
	only->value = 2;
	run();
	CHECK(pixel(220, 130) < 200 && pixel(520, 280) > 240);
	only->value = 0;
	extra->value = 0;

	// オブジェクトに付ける: 自動なら、すぐ上のオブジェクト(レイヤー1 = 番号 0)
	object.effect_layer = 2;
	static OBJECT_IMAGE_PARAM target = {};
	target.x = 100; target.y = 50; target.sx = target.sy = 1; target.alpha = 1;
	video.get_image_object = [](int l, double) -> OBJECT_HANDLE { return l == 0 ? &target : nullptr; };
	video.get_output_image_param = [](OBJECT_HANDLE o, double offset, OBJECT_IMAGE_PARAM* p, int size) {
		OBJECT_IMAGE_PARAM v = target;
		if (!o) { v = OBJECT_IMAGE_PARAM{}; v.sx = v.sy = v.sz = v.alpha = 1; }
		else v.x += static_cast<float>(offset * 100); // 1秒に 100 動いている
		std::memcpy(static_cast<void*>(p), &v, static_cast<size_t>(size));
		return true;
	};
	source->value = 1;
	run();
	CHECK(pixel(420, 230) > 240 && pixel(220, 130) < 200 && anchors == 3);
	{
		// 対象のオブジェクトの動き(1秒に 100)も、モーションブラーでぼける
		data->value = LR"({"schema":1,"elements":[{"type":"iris","size":0.06,"brightness":0.4}]})";
		scene.rate = 2; scene.scale = 1; // 1フレームに 50
		auto* shutter = find_item<FILTER_ITEM_TRACK>(filters[0], L"モーションブラー::シャッター角度");
		object.time = 5;
		run();
		const int sharp = pixel(420, 230), beside = pixel(438, 230);
		shutter->value = 360;
		run();
		std::printf("  対象の動き: くっきり %d・%d、ぼかす %d・%d\n", sharp, beside, pixel(420, 230), pixel(438, 230));
		CHECK(beside < 15 && pixel(438, 230) > 30 && pixel(402, 230) > 30 && pixel(420, 230) < sharp - 20);
		shutter->value = 0;
		object.time = 0;
		scene.rate = 30;
		data->value = normal_data;
	}
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::遅れ(秒)")->value = 2;
	run();
	CHECK(pixel(220, 230) > 240 && pixel(420, 230) < 200);
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::遅れ(秒)")->value = 0;
	target.rz = 90; // 回ると、ずれも一緒に回る
	auto* shift = find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::Xのずれ");
	shift->value = 80;
	run();
	CHECK(pixel(420, 310) > 240);
	CHECK(std::fabs(anchor_at[0] - 100) < 0.01f && std::fabs(anchor_at[1] - 130) < 0.01f);
	shift->value = 0;
	layer->value = 2; // 何も無いレイヤー
	run();
	CHECK(pixel(420, 230) < 10);
	layer->value = 0;
	target.alpha = 0; // 透明なら消える
	run();
	CHECK(pixel(420, 230) < 10);
	target.alpha = 1; target.rz = 0;

	// 明るい部分: 下の絵の、白い四角を見つける
	picture = boxes({ { 100, 100, 130, 130 }, { 480, 200, 510, 230 } });
	video.get_framebuffer_texture2d = []() { framebuffer_reads++; return picture.Get(); };
	source->value = 2;
	run();
	CHECK(pixel(115, 115) > 240 && pixel(495, 215) > 240 && pixel(320, 20) < 200 && anchors == 3);
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::最大数")->value = 1;
	run();
	CHECK((pixel(115, 115) > 240) != (pixel(495, 215) > 240));
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::最大数")->value = 8;

	// 形の輪郭: レイヤーの絵を読む。番号を 0 と 1 のどちらから数える本体でも、同じ絵を読む
	source->value = 3;
	target.x = target.y = 0;
	picture = boxes({ { 220, 120, 420, 240 } });
	video.copy_image_resource = [](LPCWSTR, LPCWSTR src) { copied = src; return copied == L"layer:1+"; };
	video.get_image_resource_texture2d = [](LPCWSTR) { return picture.Get(); };
	run();
	CHECK(copied == L"layer:1+" && pixel(320, 120) > 240 && pixel(320, 240) < 230); // 真上から始まる
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::輪郭の位置")->value = 50;
	run();
	CHECK(pixel(320, 240) > 240 && pixel(320, 120) < 230);
	find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::輪郭の位置")->value = 0;

	// 3D座標: カメラ制御が無ければ、Z = 0 が画面と重なる標準の視点
	static int billboard;
	static OBJECT_IMAGE_PARAM placed = {}, own = {};
	static CAMERA_PARAM camera = {};
	static CAMERA_MODE camera_mode = CAMERA_MODE::OFF;
	static float group[16] = { 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 30, 0, 0, 1 };
	own.sx = own.sy = own.sz = own.alpha = 1;
	video.param = &placed;
	video.get_output_image_param = [](OBJECT_HANDLE o, double, OBJECT_IMAGE_PARAM* p, int size) { std::memcpy(static_cast<void*>(p), o ? &target : &own, static_cast<size_t>(size)); return true; };
	video.get_camera_mode = []() { return camera_mode; };
	video.get_camera_param = [](CAMERA_PARAM* p, int size) { if (camera_mode == CAMERA_MODE::OFF) return false; std::memcpy(static_cast<void*>(p), &camera, static_cast<size_t>(size)); return true; };
	video.set_billboard_mode = [](BILLBOARD_MODE m) { billboard = static_cast<int>(m); };
	video.get_group_matrix = [](DirectX::XMMATRIX* m) { std::memcpy(static_cast<void*>(m), group, sizeof(group)); return true; };
	auto* lz = find_item<FILTER_ITEM_TRACK>(filters[0], L"光源::Z");
	const auto bright = [&](int x, int y) { return pixel(x, y) > 240; };
	source->value = 4;
	run();
	CHECK(bright(220, 130) && billboard == 0 && placed.x == 0 && anchor_flag == 0);
	lz->value = 1024;
	run();
	CHECK(bright(270, 155) && !bright(220, 130) && std::fabs(anchor_at[0] + 50) < 0.01f);
	lz->value = -1500; // カメラより後ろ
	run();
	CHECK(pixel(320, 180) == 0 && pixel(220, 130) == 0);
	// カメラ制御: カメラが右へ動くと左にずれ、フレアの面はカメラの正面に付いていく
	lz->value = 0;
	camera.pos = { 200, 0, -1024 }; camera.target = { 200, 0, 0 }; camera.up = { 0, -1, 0 }; camera.distance = 1024;
	camera_mode = CAMERA_MODE::ON;
	object.flag |= OBJECT_INFO::FLAG_CAMERA_TARGET;
	run();
	CHECK(bright(20, 130) && !bright(220, 130) && billboard == 3 && anchor_flag == ANCHOR_HANDLE::FLAG_SCREEN_POSITION);
	CHECK(std::fabs(placed.x - 200) < 0.01f && std::fabs(placed.y) < 0.01f && std::fabs(placed.z) < 0.01f);
	// 本体の画面のアンカーを動かすと、奥行きを変えずに X と Y が決まる
	static std::map<void*, float> moved;
	const auto drag_anchor = [&](float x, float y) {
		moved.clear();
		ANCHOR_SECTION a = {};
		a.index = anchor_index; a.x = x; a.y = y; a.param = anchor_param.data();
		a.set_filter_item_track_value = [](void* item, int, float v) { moved[item] = v; };
		anchor_moved(&a);
	};
	drag_anchor(-150, 40);
	CHECK(moved.size() == 2 && std::fabs(moved[lx] - 50) < 0.01f && std::fabs(moved[ly] - 40) < 0.01f);
	// 横から見ると、画面の左右は Z になる
	camera.pos = { -1024, 0, 0 }; camera.target = { 0, 0, 0 };
	lx->value = 0; ly->value = 0; lz->value = -100;
	run();
	CHECK(bright(420, 180) && std::fabs(anchor_at[0] - 100) < 0.01f);
	drag_anchor(60, 0);
	CHECK(moved.count(lz) && std::fabs(moved[lz] + 60) < 0.01f && std::fabs(moved[lx]) < 0.01f);
	// フレア自身の「標準描画」とグループ制御の分は、打ち消して同じ場所に出す
	own.x = 40; own.y = 20;
	run();
	CHECK(bright(380, 160) && std::fabs(anchor_at[0] - 100) < 0.01f && std::fabs(anchor_at[1]) < 0.01f);
	CHECK(std::fabs(placed.x + 40) < 0.01f && std::fabs(placed.y) < 0.01f && std::fabs(placed.z + 40) < 0.01f);
	own.x = own.y = 0;
	object.flag |= OBJECT_INFO::FLAG_GROUP_TARGET;
	run();
	CHECK(std::fabs(placed.x * 2 + 30) < 0.01f && std::fabs(placed.z) < 0.01f);
	object.flag &= ~OBJECT_INFO::FLAG_GROUP_TARGET;
	// 固定を切ると、面は本体に任せ、面の上の同じ場所に描く
	auto* pinned = find_item<FILTER_ITEM_CHECK>(filters[0], L"カメラ::画面に固定する");
	camera.pos = { 200, 0, -1024 }; camera.target = { 200, 0, 0 };
	lx->value = -100; ly->value = -50; lz->value = 0;
	pinned->value = false; billboard = 0; placed = {};
	run();
	CHECK(bright(220, 130) && billboard == 0 && placed.x == 0 && anchor_flag == 0);
	pinned->value = true;
	// オブジェクトに付ける: 奥にあるオブジェクトも、カメラから見た場所に出す
	source->value = 1;
	target.x = 200; target.y = 100; target.z = 1024; target.sz = 1;
	run();
	CHECK(bright(320, 230));
	// 2D の座標は、カメラが動いても画面の同じ場所
	source->value = 0;
	run();
	CHECK(bright(220, 130) && billboard == 3 && std::fabs(anchor_at[0] + 100) < 0.01f);
	camera_mode = CAMERA_MODE::OFF;
	object.flag &= ~OBJECT_INFO::FLAG_CAMERA_TARGET;
	target.x = target.y = target.z = 0;
	placed = {};
	CHECK(errors == 0);

	// 画面の外で消える
	auto* fade = find_item<FILTER_ITEM_TRACK>(filters[0], L"画面外::消えるまでの距離");
	lx->value = -400;
	run();
	CHECK(pixel(5, 130) > 40);
	fade->value = 10;
	run();
	CHECK(pixel(5, 130) == 0);
	fade->value = 0;
	lx->value = -100;
	CHECK(errors == 0);

	// 光の筋と照り返し: 自動なら、すぐ上のオブジェクト(中央に 200x120 の四角)の絵を使う
	{
		auto* shafts = find_item<FILTER_ITEM_SELECT>(filters[0], L"光の筋::種類");
		auto* shaft_layer = find_item<FILTER_ITEM_TRACK>(filters[0], L"光の筋::レイヤー");
		auto* surface = find_item<FILTER_ITEM_SELECT>(filters[0], L"照り返し::種類");
		auto* surface_layer = find_item<FILTER_ITEM_TRACK>(filters[0], L"照り返し::レイヤー");
		const LPCWSTR keep = data->value;
		data->value = LR"({"schema":1,"elements":[{"type":"glow","size":0.05,"brightness":0.01}]})";
		const auto at = [&](double x, double y, int px, int py) { lx->value = x; ly->value = y; run(); return pixel(px, py); };
		const int none = at(-160, 0, 60, 180), none_right = pixel(440, 180);
		shafts->value = 1;
		copied.clear();
		const int left = at(-160, 0, 60, 180), right = pixel(440, 180), over = pixel(160, 40);
		std::printf("  光の筋: なし %d・%d、手前 %d、四角の後ろ %d、上 %d\n", none, none_right, left, right, over);
		CHECK(copied == L"layer:1+" && left > none + 20 && over > 20 && right < left / 2);
		// ものの後ろに光源が隠れても、筋は消えない
		auto* cover = find_item<FILTER_ITEM_SELECT>(filters[0], L"遮蔽::隠し方");
		cover->value = 1;
		shafts->value = 4;
		CHECK(at(0, 0, 320, 100) > 15);
		cover->value = 0;
		shafts->value = 1;
		target.x = 100000; // 絵が遠くへ動くと、影も無くなる
		CHECK(at(-160, 0, 440, 180) > right + 10);
		target.x = 0;
		shaft_layer->value = 2; // 何も無いレイヤー
		CHECK(at(-160, 0, 60, 180) == none);
		shaft_layer->value = 0;
		shafts->value = 0;

		surface->value = 2; // 輪郭だけ: 光源のほうを向いた左の縁(x = 220)
		const int rim = at(-160, 0, 221, 180), inside = pixel(320, 180), far_rim = pixel(418, 180);
		std::printf("  照り返し: 輪郭 %d、中 %d、反対の縁 %d\n", rim, inside, far_rim);
		CHECK(rim > 30 && inside < rim / 2 && far_rim < rim / 2);
		surface_layer->value = 1;
		CHECK(at(-160, 0, 221, 180) == rim);
		surface_layer->value = 2;
		CHECK(at(-160, 0, 221, 180) < 10);
		surface_layer->value = 0;
		const int reads = framebuffer_reads;
		surface->value = 1; // 全体: 自動なら、下の絵
		run();
		CHECK(framebuffer_reads > reads);
		framebuffer_reads = 0;
		surface->value = 0;
		data->value = keep;
		lx->value = -100; ly->value = -50;
		CHECK(errors == 0);
	}

	// 遮蔽: 自動なら、すぐ上のオブジェクト(中央に 200x120 の四角)の不透明な所に隠れる
	auto* hide = find_item<FILTER_ITEM_SELECT>(filters[0], L"遮蔽::隠し方");
	auto* hide_layer = find_item<FILTER_ITEM_TRACK>(filters[0], L"遮蔽::レイヤー");
	auto* weaken = find_item<FILTER_ITEM_TRACK>(filters[0], L"遮蔽::弱め方");
	const auto light = [&](double x, double y) { lx->value = x; ly->value = y; run(); return pixel(320 + static_cast<int>(x) + 40, 180 + static_cast<int>(y)); }; // 光源から 40 離れた所
	const int clear = light(-200, 0), middle = light(0, 0), edge = light(-100, 0);
	hide->value = 1;
	copied.clear();
	CHECK(light(-200, 0) == clear && copied == L"layer:1+");
	CHECK(light(0, 0) == 0);
	const int half = light(-100, 0);
	std::printf("  遮蔽: 縁で %d → %d\n", edge, half);
	CHECK(half > 10 && half < edge - 10);
	int last_value = 255; // 近づくほど、なめらかに隠れる
	for (int x = -120; x <= -80; x += 4) { const int v = light(x, 0); CHECK(v <= last_value + 1); last_value = v; }
	CHECK(last_value == 0);
	weaken->value = 0;
	CHECK(light(0, 0) == middle);
	weaken->value = 100;
	hide_layer->value = 2; // 何も無いレイヤー
	CHECK(light(0, 0) == middle);
	hide_layer->value = 0;
	target.alpha = 0; // 見えないものには隠れない
	CHECK(light(0, 0) == middle);
	target.alpha = 1; target.x = 200; // ものが動くと、隠れる場所も動く
	CHECK(light(0, 0) == middle && light(200, 0) == 0);
	target.x = 0;
	{
		// 隠すものが2つ以上: レイヤー1(左へ 200)、レイヤー2(右へ 200)。どちらの絵も中央に 200x120 の四角
		static OBJECT_IMAGE_PARAM second = target;
		static std::vector<std::wstring> copies;
		target.x = -200; second.x = 200;
		const auto keep_object = video.get_image_object;
		const auto keep_param = video.get_output_image_param;
		const auto keep_copy = video.copy_image_resource;
		video.get_image_object = [](int l, double) -> OBJECT_HANDLE { return l == 0 ? &target : l == 1 ? &second : nullptr; };
		video.get_output_image_param = [](OBJECT_HANDLE o, double, OBJECT_IMAGE_PARAM* p, int size) {
			OBJECT_IMAGE_PARAM own = {};
			own.sx = own.sy = own.sz = own.alpha = 1;
			std::memcpy(static_cast<void*>(p), o ? o : &own, static_cast<size_t>(size));
			return true;
		};
		video.copy_image_resource = [](LPCWSTR, LPCWSTR src) { copies.push_back(src); return !wcscmp(src, L"layer:1+") || !wcscmp(src, L"layer:2+"); };
		auto* count = find_item<FILTER_ITEM_SELECT>(filters[0], L"遮蔽::追加の数");
		auto* kind2 = find_item<FILTER_ITEM_SELECT>(filters[0], L"遮蔽::隠し方2");
		auto* layer2 = find_item<FILTER_ITEM_TRACK>(filters[0], L"遮蔽::レイヤー2");
		copies.clear();
		CHECK(light(200, 0) == 0 && light(-200, 0) == clear); // 1つなら、すぐ上のオブジェクトだけ
		CHECK(copies.size() == 2 && copies[0] == L"layer:2+");
		count->value = 1;
		copies.clear();
		CHECK(light(200, 0) == 0 && light(-200, 0) == 0 && light(0, 0) == middle); // 自動は、その上のオブジェクトも選ぶ
		CHECK(copies.size() == 6);
		layer2->value = 2; // 番号で選んだものは、自動では選ばない
		CHECK(light(200, 0) == 0 && light(-200, 0) == 0);
		layer2->value = 9; // 無いレイヤーは飛ばす
		CHECK(light(200, 0) == 0 && light(-200, 0) == clear);
		layer2->value = 0;
		// 光源を付けたオブジェクトだけを飛ばして、その手前にあるものには隠れる
		source->value = 1; layer->value = 1;
		target.x = 200; second.x = 200;
		count->value = 0;
		run();
		CHECK(pixel(560, 180) == 0);
		source->value = 0; layer->value = 0;
		target.x = -200;
		// 隠し方を1つずつ変える: 2つめは下の絵の明るい所(中央)
		count->value = 1;
		kind2->value = 2;
		CHECK(light(200, 0) == 0 && light(0, 0) == 0 && light(-200, 0) == clear);
		kind2->value = 1;
		// 数を増やしても、上のオブジェクトが足りなければ、あるものだけに隠れる
		count->value = 5;
		CHECK(light(200, 0) == 0 && light(-200, 0) == 0 && light(0, 0) == middle);
		// 3D: 手前にあるかどうかを1つずつ調べる
		source->value = 4;
		target.sz = second.sz = 1;
		target.x = second.x = 0;
		target.z = 0; second.z = -700;
		lz->value = -500;
		CHECK(light(0, 0) == 0);
		second.z = 700;
		CHECK(light(0, 0) > 0);
		lz->value = 0;
		source->value = 0;
		target.x = target.z = 0;
		count->value = 0;
		video.get_image_object = keep_object;
		video.get_output_image_param = keep_param;
		video.copy_image_resource = keep_copy;
		CHECK(errors == 0);
	}
	// 明るい所・暗い所: 下の絵で決める
	hide->value = 2;
	copied.clear();
	CHECK(light(0, 0) == 0 && light(-200, 0) == clear && copied.empty());
	hide->value = 3;
	CHECK(light(0, 0) == middle && light(-200, 0) == 0);
	// 3D: 光源より手前にあるときだけ隠れる
	hide->value = 1;
	source->value = 4;
	target.sz = 1;
	lz->value = 500;
	CHECK(light(0, 0) == 0);
	lz->value = -500;
	CHECK(light(0, 0) > 0);
	target.z = -700;
	CHECK(light(0, 0) == 0);
	target.z = 0;
	find_item<FILTER_ITEM_CHECK>(filters[0], L"遮蔽::手前のものだけに隠れる")->value = false;
	CHECK(light(0, 0) == 0);
	find_item<FILTER_ITEM_CHECK>(filters[0], L"遮蔽::手前のものだけに隠れる")->value = true;
	lz->value = 0;
	source->value = 0;
	hide->value = 0;
	CHECK(errors == 0);

	// ちらつき: オブジェクトの時間で決まる
	auto* flicker = find_item<FILTER_ITEM_SELECT>(filters[0], L"ちらつき::種類");
	auto* amount = find_item<FILTER_ITEM_TRACK>(filters[0], L"ちらつき::量");
	const auto at_time = [&](double t) { object.time = t; const int v = light(-200, 0); object.time = 0; return v; };
	flicker->value = 3;
	amount->value = 100;
	find_item<FILTER_ITEM_TRACK>(filters[0], L"ちらつき::速さ")->value = 4;
	find_item<FILTER_ITEM_TRACK>(filters[0], L"ちらつき::不規則さ")->value = 0;
	CHECK(at_time(0.01) == clear && at_time(0.135) == 0 && at_time(0.26) == clear && at_time(0.385) == 0);
	amount->value = 50;
	const int dim = at_time(0.135);
	CHECK(dim > 10 && dim < clear - 10);
	flicker->value = 1;
	CHECK(at_time(0.3) != at_time(0.9) && at_time(0.3) == at_time(0.3));
	flicker->value = 0;
	CHECK(at_time(0.135) == clear);
	auto* twinkle = find_item<FILTER_ITEM_TRACK>(filters[0], L"ちらつき::きらめきの量");
	twinkle->value = 100;
	CHECK(at_time(0.2) >= 0);
	twinkle->value = 0;

	// ほかのオブジェクトの絵を要素に使う。相手にもフレアが付いていて、互いに使い合っていても止まらない
	const LPCWSTR object_data = data->value;
	data->value = L"{\"schema\":1,\"elements\":[{\"type\":\"image\",\"file\":\"layer:1\"}]}";
	static int nested = 0;
	static FILTER_PROC_VIDEO inner = video;
	static ComPtr<ID3D11Texture2D> inner_image = boxes({});
	inner.set_image_data = [](const PIXEL_RGBA*, int, int) {};
	inner.get_image_texture2d = []() { return inner_image.Get(); };
	video.copy_image_resource = inner.copy_image_resource = [](LPCWSTR, LPCWSTR src) {
		copied = src;
		nested++;
		CHECK(nested < 20);
		filters[0]->func_proc_video(&inner);
		return copied == L"layer:1+";
	};
	lx->value = ly->value = 0;
	run();
	CHECK(nested > 0 && nested < 20 && copied == L"layer:1+");
	std::printf("  オブジェクトの絵: 中 %d、外 %d、呼ばれた回数 %d\n", pixel(320, 180), pixel(320 + 130, 180), nested);
	CHECK(pixel(320, 180) > 200 && pixel(320 + 130, 180) < pixel(320, 180) / 3);
	data->value = object_data;
	video.copy_image_resource = [](LPCWSTR, LPCWSTR src) { copied = src; return copied == L"layer:1+"; };
	lx->value = -100; ly->value = -50;
	CHECK(errors == 0);
	run();
	framebuffer_reads = 0;
	video.get_framebuffer_texture2d = []() { framebuffer_reads++; return image.Get(); };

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
	// フィルタ効果の遮蔽は、掛ける画像そのもので決める
	auto* filter_hide = find_item<FILTER_ITEM_SELECT>(filters[1], L"遮蔽::隠し方");
	auto *fx = find_item<FILTER_ITEM_TRACK>(filters[1], L"基本::光源X"), *fy = find_item<FILTER_ITEM_TRACK>(filters[1], L"基本::光源Y");
	const double keep_x = fx->value, keep_y = fy->value;
	fx->value = fy->value = 0;
	const auto shine = [&](int kind) {
		filter_hide->value = kind;
		dev->CreateRenderTargetView(image.Get(), nullptr, rtv.ReleaseAndGetAddressOf());
		ctx->ClearRenderTargetView(rtv.Get(), gray);
		filters[1]->func_proc_video(&video);
		return pixel(200, 90);
	};
	const int lit = shine(0);
	std::printf("  フィルタ効果の遮蔽: %d、なし %d、不透明 %d、明るい %d、暗い %d\n", before, lit, shine(1), shine(2), shine(3));
	CHECK(lit > before && shine(1) == before && shine(2) < lit && shine(3) < lit);
	filter_hide->value = 0;
	fx->value = keep_x; fy->value = keep_y;

	// 「仕上げ::品質」の「編集中だけ軽く」は、出力のときだけ標準の絵になる
	{
		auto* quality = find_item<FILTER_ITEM_SELECT>(filters[1], L"仕上げ::品質");
		CHECK(quality && quality->value == 0);
		const auto whole = [&](int value, int state) {
			quality->value = value;
			edit_state = state;
			dev->CreateRenderTargetView(image.Get(), nullptr, rtv.ReleaseAndGetAddressOf());
			ctx->ClearRenderTargetView(rtv.Get(), gray);
			filters[1]->func_proc_video(&video);
			std::vector<int> px;
			for (int y = 0; y < 180; y += 3) for (int x = 0; x < 320; x += 3) px.push_back(pixel(x, y));
			return px;
		};
		const auto fine = whole(0, EDIT_HANDLE::EDIT_STATE_EDIT), light = whole(2, EDIT_HANDLE::EDIT_STATE_EDIT);
		CHECK(fine != light);
		CHECK(whole(1, EDIT_HANDLE::EDIT_STATE_EDIT) == light && whole(1, EDIT_HANDLE::EDIT_STATE_PLAY) == light && whole(1, EDIT_HANDLE::EDIT_STATE_SAVE) == fine);
		CHECK(whole(0, EDIT_HANDLE::EDIT_STATE_SAVE) == fine && whole(2, EDIT_HANDLE::EDIT_STATE_SAVE) == light);
		quality->value = 0;
		edit_state = EDIT_HANDLE::EDIT_STATE_EDIT;
	}

	// 「初期値に戻す」は、描画で値が変わったあとでも元の初期値を書く
	auto* reset = find_item<FILTER_ITEM_BUTTON>(filters[0], L"基本::初期値に戻す");
	reset->callback2(&edit, fake_object(), FLARE_OBJECT_NAME, L"基本::初期値に戻す");
	CHECK(values[L"基本::光源X"] == "-300.00" && values[L"基本::色"] == "ffffff" && values[L"基本::出力"] == utf8(L"黒背景"));
	CHECK(!values.count(L"仕上げ::ディザ"));
	// 反応の範囲を自動で決める: 曲の大きさ(0.7 の正弦波は -6 dB)に合わせる
	values[L"音::聞く音"] = utf8(L"タイムラインの音声");
	find_item<FILTER_ITEM_BUTTON>(filters[0], L"音::反応の範囲を自動で決める")->callback2(&edit, fake_object(), FLARE_OBJECT_NAME, L"");
	std::printf("  反応の範囲: %s〜%s dB\n", values[L"音::反応の始まり(dB)"].c_str(), values[L"音::反応の最大(dB)"].c_str());
	CHECK(std::fabs(std::atof(values[L"音::反応の最大(dB)"].c_str()) + 6) < 1.1 && std::atof(values[L"音::反応の始まり(dB)"].c_str()) <= -11);
	find_item<FILTER_ITEM_BUTTON>(filters[0], L"診断::設定をログに出す")->callback2(&edit, fake_object(), FLARE_OBJECT_NAME, L"");
	values.clear();

	render_scene = [] { filters[0]->func_proc_video(&video); };

	// 窓: 開いて、描けること
	const int width = 1000, height = 800;
	ShowWindow(frame_window, SW_SHOW);
	SetWindowPos(client, HWND_TOP, 0, 0, width, height, 0);
	ShowWindow(client, SW_SHOW);
	SetForegroundWindow(frame_window);
	pump(1500);
	CHECK(errors == 0);

	// プリセットをタイムラインへ(窓の外まで)ドラッグすると、その場所に作る
	const int cell_x = 60, sample_y = height - 245, tab_y = height - 308;
	click(120, tab_y); // 「プリセット」のタブ
	const int preset_x = 220;
	drag(preset_x, sample_y, width + 100, height + 50);
	CHECK(focused && !values[L"フレア::データ"].empty());
	const size_t count = written().elements.size();
	CHECK(count > 1);
	// 光源の位置はシーンの大きさに合わせる(1920x1080 で -300, -200)
	CHECK(std::fabs(std::atof(values[L"基本::光源X"].c_str()) + 300) < 0.1 && std::fabs(std::atof(values[L"基本::光源Y"].c_str()) + 200) < 0.1);
	pump(200);

	if (argc > 2) pump(std::atoi(argv[2]) * 1000);

	// 選ばれたオブジェクトを編集する。変えるたびに書き込まれ、元に戻すこともできる
	writes = 0;
	click(800, 146); // 重ね順の一番上の要素
	key('D', true);
	CHECK(written().elements.size() == count + 1 && writes == 1);
	key('Z', true);
	CHECK(written().elements.size() == count && writes == 2);
	key('Y', true);
	CHECK(written().elements.size() == count + 1);
	key(VK_DELETE);
	CHECK(written().elements.size() == count);
	key('A', true);
	key('G', true);
	CHECK(!written().elements[0].group.empty() && written().elements[0].group == written().elements[count - 1].group);
	key('Z', true);

	// プリセット: 押すだけなら試し見(書かない)、ダブルクリックで適用
	const std::string kept = values[L"フレア::データ"];
	writes = 0;
	click(preset_x + 134, sample_y);
	pump(600);
	CHECK(writes == 0);
	key(VK_ESCAPE);
	double_click(preset_x + 134, sample_y);
	CHECK(writes == 1 && values[L"フレア::データ"] != kept);
	const std::string applied = written().name;
	CHECK(applied == flare::builtin_presets()[1].name);

	// 保存: 名前はそのままで Enter。フォルダーにファイルができる
	key('S', true);
	pump(300);
	key(VK_RETURN);
	pump(300);
	const std::filesystem::path saved = data_dir / L"LuminousFlare" / L"Presets" / (wide(applied.c_str()) + L".lfpreset");
	CHECK(std::filesystem::exists(saved) && std::filesystem::exists(data_dir / L"LuminousFlare" / L"library.json"));
	if (argc > 4) pump(std::atoi(argv[4]) * 1000);
	pump(600);
	writes = 0;
	key('Z', true);
	CHECK(writes == 1 && written().elements.size() == count);

	// 項目のドラッグは、途中で何度変わっても1回だけ書く
	click(800, 146);
	const flare::FlareDef before_drag = written();
	writes = 0;
	drag(840, 462, 900, 462); // 「明るさ」
	CHECK(writes == 1 && written().elements[0].brightness > before_drag.elements[0].brightness);
	key('Z', true);
	CHECK(written().elements[0].brightness == before_drag.elements[0].brightness);

	// つまみ: プレビューの上のつまみを動かすと、離したときに設定項目へ書く。フレアのデータは変わらない
	const auto track = [](const wchar_t* name) { return std::atof(values[name].c_str()); };
	writes = 0;
	drag(152, 112, 192, 112);
	std::printf("  つまみ A: %.1f\n", track(L"つまみ::A"));
	CHECK(track(L"つまみ::A") > 60 && track(L"つまみ::A") <= 100 && writes == 0);
	drag(192, 112, 152, 112);
	CHECK(std::fabs(track(L"つまみ::A")) < 3);
	// 項目名の右の印から、つまみにつなぐ・「100 のとき」の値を変える・外す
	const size_t linked_before = written().elements[0].links.size();
	click(720, 462); // 「明るさ」の印
	pump(300);
	click(760, 545); // 4番目の「D」
	pump(300);
	flare::FlareDef knobbed = written();
	CHECK(linked_before == 0 && knobbed.elements[0].links.size() == 1);
	if (!knobbed.elements[0].links.empty()) {
		const flare::KnobLink& l = knobbed.elements[0].links[0];
		std::printf("  つないだ項目: %c %s %.3f 「%s」\n", flare::knob_letter(l.knob), l.item.c_str(), l.to, knobbed.knob_names[static_cast<size_t>(l.knob)].c_str());
		CHECK(l.knob == 3 && l.item == "brightness" && l.to > knobbed.elements[0].brightness && !knobbed.knob_names[3].empty());
		drag(840, 490, 900, 490); // 「D が 100 のとき」
		CHECK(written().elements[0].links[0].to > l.to && written().elements[0].brightness == knobbed.elements[0].brightness);
	}
	if (argc > 10) pump(std::atoi(argv[10]) * 1000);
	click(954, 490); // 「×」
	CHECK(written().elements[0].links.empty() && written().knob_names[3].empty());
	for (int i = 0; i < 3; i++) key('Z', true); // つなぐ・値・外す
	CHECK(flare::save_flare(written()) == flare::save_flare(before_drag));

	// 重ね順のドラッグ: 1番目を3番目の下へ
	writes = 0;
	drag(800, 146, 800, 146 + 32 * 2 + 10);
	CHECK(writes == 1 && written().elements[2].name == before_drag.elements[0].name && written().elements[0].name == before_drag.elements[1].name);
	key('Z', true);
	CHECK(written().elements[0].name == before_drag.elements[0].name);

	// 要素の一覧を押すと足される
	click(54, tab_y); // 「レンズ要素」のタブ
	pump(300);
	click(cell_x, sample_y);
	CHECK(written().elements.size() == count + 1);
	key('Z', true);
	CHECK(written().elements.size() == count);

	// Lens Ghosts: レンズを選ぶ・色を変える・Iris に分ける
	click(80, 740);
	pump(300);
	CHECK(written().elements.size() == count + 1 && written().elements.back().type == flare::ElementType::LensGhosts);
	click(837, 549); // 「レンズの種類」
	pump(200);
	click(800, 594); // 2番目の「広角レンズ」
	CHECK(written().elements.back().params[flare::lens_ghosts::Lens] == 1);
	const uint32_t coat = written().elements.back().seed;
	click(625, 773); // 「色を変える」
	CHECK(written().elements.back().seed != coat);
	click(712, 773); // 「Iris に分ける」
	const flare::FlareDef parts = written();
	std::printf("  分けたゴースト: %zu 個\n", parts.elements.size() - count);
	CHECK(parts.elements.size() == count + 20 && parts.elements.back().type == flare::ElementType::Iris && !parts.elements.back().group.empty());
	for (int i = 0; i < 4; i++) key('Z', true);
	CHECK(written().elements.size() == count);

	// 再生中は書き込めないので、終わってから書く
	playing = true;
	writes = 0;
	key('D', true);
	CHECK(writes == 0);
	playing = false;
	pump(800);
	CHECK(writes == 1 && written().elements.size() == count + 1);

	// 本体で値が変わったら(元に戻すなど)、窓の側も合わせる
	values[L"フレア::データ"] = "{\"schema\":1,\"elements\":[{\"type\":\"ring\"}]}";
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	key('A', true);
	key('D', true);
	CHECK(written().elements.size() == 2 && written().elements[1].type == flare::ElementType::Ring);

	// プレビューのドラッグで光源の位置が変わる(離したときに書く)
	drag(100, 150, 200, 200);
	const double x1 = std::atof(values[L"基本::光源X"].c_str()), y1 = std::atof(values[L"基本::光源Y"].c_str());
	drag(200, 200, 300, 250);
	const double x2 = std::atof(values[L"基本::光源X"].c_str()), y2 = std::atof(values[L"基本::光源Y"].c_str());
	std::printf("  光源 %.1f,%.1f → %.1f,%.1f\n", x1, y1, x2, y2);
	CHECK(x2 - x1 > 100 && std::fabs((x2 - x1) - 2 * (y2 - y1)) < 5);
	CHECK(errors == 0);

	// 足した光源は、その点をつかんだときだけ動く
	const auto num = [](const wchar_t* name) { return std::atof(values[name].c_str()); };
	const auto screen = [](double x, double y) { return POINT{ static_cast<LONG>(291.5 + x * 551 / 1920), static_cast<LONG>(276.5 + y * 551 / 1920) }; };
	values[L"光源::追加の数"] = utf8(L"1個");
	values[L"光源::X2"] = "600.00"; values[L"光源::Y2"] = "300.00";
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	const POINT second = screen(600, 300);
	drag(second.x, second.y, second.x - 100, second.y - 50);
	CHECK(std::fabs(num(L"光源::X2") - (600 - 100 * 1920 / 551.0)) < 8 && std::fabs(num(L"光源::Y2") - (300 - 50 * 1920 / 551.0)) < 8);
	CHECK(num(L"基本::光源X") == x2);

	// 3D座標: 奥の光源も、見えている所をつかんで動かせる
	values[L"光源::種類"] = utf8(L"3D座標");
	values[L"光源::Z2"] = "1024.00";
	source->value = 4;
	filters[0]->func_proc_video(&video); // 本体が描いたときの視点を、窓も使う
	source->value = 0;
	values[L"光源::X2"] = "600.00"; values[L"光源::Y2"] = "300.00";
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	const POINT far_one = screen(300, 150);
	drag(far_one.x, far_one.y, far_one.x + 40, far_one.y + 20);
	CHECK(std::fabs(num(L"光源::X2") - (600 + 2 * 40 * 1920 / 551.0)) < 16 && std::fabs(num(L"光源::Y2") - (300 + 2 * 20 * 1920 / 551.0)) < 16 && num(L"光源::Z2") == 1024);
	CHECK(num(L"基本::光源X") == x2);
	click(700, 116); // 「フレア全体の設定」の「奥行き Z2」
	pump(300);
	drag(850, 545, 900, 545);
	CHECK(num(L"光源::Z2") > 1100 && num(L"光源::Z") == 0);
	if (argc > 8) pump(std::atoi(argv[8]) * 1000);
	values.erase(L"光源::種類");
	values[L"光源::Z2"] = "0.00";
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);

	// 窓から光源の種類を変えると、オブジェクトの項目に書く
	click(700, 116); // 「フレア全体の設定」
	pump(300);
	if (argc > 5) pump(std::atoi(argv[5]) * 1000);
	click(860, 460); // 「種類」
	pump(300);
	if (argc > 7) pump(std::atoi(argv[7]) * 1000);
	click(800, 555); // 4番目の「明るい部分」
	pump(300);
	std::printf("  種類: %s\n", values[L"光源::種類"].c_str());
	CHECK(values[L"光源::種類"] == utf8(L"明るい部分"));
	source->value = 2;
	picture = boxes({ { 100, 100, 130, 130 }, { 480, 200, 510, 230 } });
	video.get_framebuffer_texture2d = []() { return picture.Get(); };
	filters[0]->func_proc_video(&video); // 本体が描くと、見つけた光源が窓にも出る
	pump(500);
	const POINT spot = screen(115 - 320, 115 - 180); // 大きさが同じなら、上のほうが先
	drag(spot.x, spot.y, spot.x + 60, spot.y + 30);
	CHECK(std::fabs(num(L"光源::Xのずれ") - 60 * 1920 / 551.0) < 8 && std::fabs(num(L"光源::Yのずれ") - 30 * 1920 / 551.0) < 8);
	CHECK(num(L"基本::光源X") == x2);
	if (argc > 6) pump(std::atoi(argv[6]) * 1000);
	source->value = 0;
	values.erase(L"光源::種類");
	video.get_framebuffer_texture2d = []() { framebuffer_reads++; return image.Get(); };
	values.erase(L"光源::追加の数");
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	CHECK(errors == 0);

	// 窓から遮蔽を選ぶと、オブジェクトの項目に書く
	click(700, 551); // 「遮蔽」の見出し
	pump(300);
	click(860, 579); // 「隠し方」
	pump(300);
	click(800, 626); // 2番目の「不透明な所」
	pump(300);
	CHECK(values[L"遮蔽::隠し方"] == utf8(L"不透明な所"));
	click(860, 635); // 「追加の数」
	pump(300);
	click(800, 682); // 2番目の「1個」
	pump(300);
	CHECK(values[L"遮蔽::追加の数"] == utf8(L"1個"));
	if (argc > 13) { std::printf("hold13\n"); std::fflush(stdout); pump(std::atoi(argv[13]) * 1000); }
	values.erase(L"遮蔽::隠し方");
	values.erase(L"遮蔽::追加の数");

	// 窓からリズムを選ぶと、オブジェクトの項目に書く
	click(700, 551); // 「遮蔽」を閉じる
	pump(300);
	click(700, 607); // 「リズム」の見出し
	pump(300);
	click(860, 635); // 「動き」
	pump(300);
	click(800, 685); // 2番目の「拍で光る」
	pump(300);
	CHECK(values[L"リズム::動き"] == utf8(L"拍で光る"));
	values.erase(L"リズム::動き");
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);

	// 窓から登場を選ぶと、オブジェクトの項目に書く。「登場を見る」で再生する
	click(700, 607); // 「リズム」を閉じる
	pump(300);
	click(700, 663); // 「登場」の見出し
	pump(300);
	click(860, 691); // 「動き」
	pump(300);
	click(800, 593); // 下に収まらないので上に開く。2番目の「ふわっと」
	pump(300);
	CHECK(values[L"登場::動き"] == utf8(L"ふわっと"));
	click(800, 780); // 「登場を見る」
	std::printf("  登場を見る\n");
	pump(200);
	if (argc > 11) pump(std::atoi(argv[11]) * 1000);
	click(800, 780);
	values.erase(L"登場::動き");
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	CHECK(errors == 0);

	// 窓からシャッター角度を選ぶ
	click(700, 663); // 「登場」を閉じる
	pump(300);
	click(700, 719); // 「モーションブラー」の見出し
	pump(300);
	click(700, 777); // 「映画 (180 度)」
	pump(300);
	std::printf("  シャッター角度 %s\n", values[L"モーションブラー::シャッター角度"].c_str());
	if (argc > 12) pump(std::atoi(argv[12]) * 1000);
	CHECK(values[L"モーションブラー::シャッター角度"] == "180.00");
	values.erase(L"モーションブラー::シャッター角度");
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);

	// 窓から光の筋と照り返しを選ぶ
	click(700, 719); // 「モーションブラー」を閉じる
	pump(300);
	click(700, 433); // 「光源」を閉じて、場所を空ける
	pump(300);
	const auto wheel = [](int x, int y, int amount) {
		mouse(x, y);
		INPUT in = {};
		in.type = INPUT_MOUSE;
		in.mi.dwFlags = MOUSEEVENTF_WHEEL;
		in.mi.mouseData = static_cast<DWORD>(amount * WHEEL_DELTA);
		SendInput(1, &in, sizeof(in));
		pump(400);
	};
	click(700, 685); // 「光の筋」の見出し
	pump(300);
	click(860, 713); // 「種類」
	pump(300);
	click(800, 615); // 上に開く。2番目の「不透明な所の影」
	pump(300);
	std::printf("  光の筋 %s\n", values[L"光の筋::種類"].c_str());
	CHECK(values[L"光の筋::種類"] == utf8(L"不透明な所の影"));
	if (argc > 14) { wheel(700, 600, -4); std::printf("hold14\n"); std::fflush(stdout); pump(std::atoi(argv[14]) * 1000); wheel(700, 600, 20); }
	values.erase(L"光の筋::種類");
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	click(700, 685);
	pump(300);
	click(700, 713); // 「照り返し」の見出し
	pump(300);
	click(860, 741); // 「種類」
	pump(300);
	if (argc > 15) { std::printf("hold15\n"); std::fflush(stdout); pump(std::atoi(argv[15]) * 1000); }
	click(800, 689); // 上に開く。2番目の「全体と輪郭」
	pump(300);
	std::printf("  照り返し %s\n", values[L"照り返し::種類"].c_str());
	CHECK(values[L"照り返し::種類"] == utf8(L"全体と輪郭"));
	if (argc > 16) { wheel(700, 600, -4); std::printf("hold16\n"); std::fflush(stdout); pump(std::atoi(argv[16]) * 1000); wheel(700, 600, 20); }
	values.erase(L"照り返し::種類");
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	click(700, 713);
	pump(300);
	click(700, 433); // 「光源」を開いておく
	pump(300);

	// ほかのオブジェクトの絵を使う要素: 本体が描いたときの写しを、窓のプレビューでも使う
	const std::string before_layer = values[L"フレア::データ"];
	values[L"フレア::データ"] = "{\"schema\":1,\"elements\":[{\"type\":\"image\",\"size\":0.5,\"file\":\"layer:1\"}]}";
	const std::wstring layer_data = wide(values[L"フレア::データ"].c_str());
	const LPCWSTR host_data = data->value;
	data->value = layer_data.c_str();
	picture = boxes({ { 0, 0, 640, 60 }, { 220, 120, 420, 240 } });
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	filters[0]->func_proc_video(&video);
	pump(500);
	if (argc > 9) pump(std::atoi(argv[9]) * 1000);
	data->value = host_data;
	values[L"フレア::データ"] = before_layer;
	listeners[EVENT_TYPE::UPDATE_OBJECT](nullptr);
	pump(300);
	CHECK(errors == 0);

	// プレビューの背景を「現在のフレーム」にすると、フレアより下の絵を取る
	CHECK(framebuffer_reads == 0);
	click(160, 84);
	click(160, 154);
	pump(200);
	CHECK(framebuffer_reads == 1 && errors == 0);
	info.frame++; // 再生位置が変わったら取り直す
	listeners[EVENT_TYPE::CHANGE_EDIT_FRAME](nullptr);
	pump(300);
	CHECK(framebuffer_reads == 2);

	// 選択を外すと、本体には書かない
	focused = false;
	listeners[EVENT_TYPE::CHANGE_FOCUS_OBJECT](nullptr);
	pump(300);
	writes = 0;
	key('D', true);
	CHECK(writes == 0);

	// 右クリックは窓の中だけで使い、本体のメニューを出さない
	host_menus = 0;
	for (const POINT& p : { POINT{ 160, 280 }, POINT{ 800, 146 }, POINT{ 700, 600 }, POINT{ 300, 700 }, POINT{ 500, 47 } }) {
		mouse(p.x, p.y, MOUSEEVENTF_RIGHTDOWN);
		mouse(p.x, p.y, MOUSEEVENTF_RIGHTUP);
		pump(150);
		key(VK_ESCAPE);
	}
	key(VK_APPS); // キーボードのメニューのキー
	std::printf("  本体のメニュー: %d回\n", host_menus);
	CHECK(host_menus == 0);

	// マウスを休まず動かしている間も、描き続ける(1秒に何百回も知らせるマウスで、描き直しが後回しにならない)
	CHECK(watch_present());
	mouse(200, 200, MOUSEEVENTF_LEFTDOWN);
	shown.clear();
	const double start = now_ms();
	double longest = 0;
	for (double t = 0; t < 1500; t = now_ms() - start) {
		SetCursorPos(200 + static_cast<int>(t / 15), 200 + static_cast<int>(t / 30));
		MSG m;
		while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); }
		Sleep(2);
	}
	const size_t frames = shown.size();
	shown.push_back(now_ms());
	for (size_t i = 0; i < shown.size(); i++) longest = std::max(longest, shown[i] - (i ? shown[i - 1] : start));
	mouse(300, 250, MOUSEEVENTF_LEFTUP);
	std::printf("  ドラッグ中の描き直し: 1.5秒に %d回、間はいちばん長くて %.0f ミリ秒\n", static_cast<int>(frames), longest);
	CHECK(frames >= 5 && longest < 750);
	CHECK(errors == 0);

	// 小さくしても描ける
	SetWindowPos(client, nullptr, 0, 0, 60, 40, SWP_NOZORDER | SWP_NOMOVE);
	pump(100);
	SetWindowPos(client, nullptr, 0, 0, 460, 640, SWP_NOZORDER | SWP_NOMOVE);
	pump(argc > 3 ? 8000 : 200);
	CHECK(errors == 0);

	// メニューとファイルのドロップ
	info.width = 1080; info.height = 1920; // 縦長のシーン
	menu_handler(&edit);
	CHECK(std::fabs(std::atof(values[L"基本::光源X"].c_str()) + 300.0 * 1080 / 1920) < 0.1 && std::fabs(std::atof(values[L"基本::光源Y"].c_str()) + 200.0 * 1920 / 1080) < 0.1);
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
	std::filesystem::remove_all(data_dir);
	FreeLibrary(dll);
	return finish("host_tests");
}
