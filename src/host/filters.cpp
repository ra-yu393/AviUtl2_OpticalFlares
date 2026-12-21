// メディアオブジェクト「レンズフレア(試作)」とフィルタ効果「レンズフレア効果(試作)」
// .aux2 の RegisterPlugin から HOST_APP_TABLE::register_filter_plugin で登録する(S0 の確認項目)
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <plugin2.h>
#include <filter2.h>

#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "host.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../core/version.h"
#include "../gpu/flare_renderer.h"
#include "../gpu/state_guard.h"

using Microsoft::WRL::ComPtr;

namespace flare::host {

EDIT_HANDLE* g_edit = nullptr;
CONFIG_HANDLE* g_config = nullptr;
DWORD g_host_version = 0;

//---------------------------------------------------------------------
// デバイスの情報
//---------------------------------------------------------------------
ID3D11Device* host_device() {
	if (!g_edit || !g_edit->get_direct3d_device) return nullptr;
	return g_edit->get_direct3d_device();
}

bool same_device(ID3D11Device* a, ID3D11Device* b) {
	if (!a || !b) return false;
	ComPtr<IUnknown> ua, ub;
	a->QueryInterface(IID_PPV_ARGS(&ua));
	b->QueryInterface(IID_PPV_ARGS(&ub));
	return ua && ua.Get() == ub.Get();
}

bool is_multithread_protected(ID3D11Device* device) {
	if (!device) return false;
	ComPtr<ID3D11DeviceContext> ctx;
	device->GetImmediateContext(&ctx);
	ComPtr<ID3D11Multithread> mt;
	if (FAILED(ctx.As(&mt))) return false;
	return mt->GetMultithreadProtected() != FALSE;
}

void log_device_info(ID3D11Device* device, const wchar_t* label) {
	if (!device) {
		FWARN(L"%ls: デバイスがありません(nullptr)", label);
		return;
	}
	const auto fl = device->GetFeatureLevel();
	std::wstring adapter_name = L"(不明)";
	ComPtr<IDXGIDevice> dxgi;
	if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi)))) {
		ComPtr<IDXGIAdapter> adapter;
		if (SUCCEEDED(dxgi->GetAdapter(&adapter))) {
			DXGI_ADAPTER_DESC ad = {};
			if (SUCCEEDED(adapter->GetDesc(&ad))) adapter_name = ad.Description;
		}
	}
	ComPtr<ID3D11Device3> d3;
	const bool has_d3 = SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&d3)));
	FINFO(L"%ls: 機能レベル %d_%d / アダプター %ls / ID3D11Device3=%ls / マルチスレッド保護=%ls / 作成フラグ=0x%X",
		label, (fl >> 12) & 0xf, (fl >> 8) & 0xf, adapter_name.c_str(), has_d3 ? L"あり" : L"なし",
		is_multithread_protected(device) ? L"有効" : L"無効", device->GetCreationFlags());
}

//---------------------------------------------------------------------
// 設定項目
//---------------------------------------------------------------------
namespace {

// 汎用データ項目の中身(試験用)。S1 以降はフレア定義の JSON に置き換える
struct FlareBlob {
	uint32_t magic = 0x30524C46; // 'FLR0'
	uint32_t version = 1;
	uint32_t write_count = 0;
	uint32_t reserved = 0;
	char note[48] = "default";
};
static_assert(sizeof(FlareBlob) == 64, "FlareBlob");

FILTER_ITEM_SELECT::ITEM g_object_output_list[] = { { L"黒背景", 0 }, { L"透明", 1 }, { nullptr, 0 } };
FILTER_ITEM_SELECT::ITEM g_filter_output_list[] = { { L"元画像に合成", 0 }, { L"光のみ(透明)", 1 }, { L"黒背景", 2 }, { nullptr, 0 } };

void on_reset_basic(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item);
void on_reset_diag(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item);
void on_dump(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item);

// メディアオブジェクトとフィルタ効果で同じ並びの項目を持つ
struct FlareItems {
	explicit FlareItems(FILTER_ITEM_SELECT::ITEM* output_list)
		: output(L"基本::出力", 0, output_list) {}

	FILTER_ITEM_GROUP group_basic{ L"基本" };
	FILTER_ITEM_TRACK light_x{ L"基本::光源X", -300.0, -8000.0, 8000.0, 0.1 };
	FILTER_ITEM_TRACK light_y{ L"基本::光源Y", -200.0, -8000.0, 8000.0, 0.1 };
	FILTER_ITEM_TRACK brightness{ L"基本::明るさ", 100.0, 0.0, 1000.0, 0.1 };
	FILTER_ITEM_TRACK scale{ L"基本::大きさ", 100.0, 0.0, 500.0, 0.1 };
	FILTER_ITEM_COLOR color{ L"基本::色", 0, PIXEL_RGBA::FROM_CODE(0xffd9a8) };
	FILTER_ITEM_SELECT output;
	FILTER_ITEM_BUTTON reset_basic{ L"基本::初期値に戻す", on_reset_basic };

	FILTER_ITEM_GROUP group_data{ L"データ", false };
	FILTER_ITEM_STRING json{ L"データ::JSON", L"{\"schema\":1}" };
	FILTER_ITEM_DATA<FlareBlob> blob{ L"データ::バイナリ" };

	FILTER_ITEM_GROUP group_diag{ L"診断", false };
	FILTER_ITEM_CHECK log_enable{ L"診断::ログ出力", false };
	FILTER_ITEM_CHECK log_camera{ L"診断::カメラ情報", true };
	FILTER_ITEM_CHECK gpu_time{ L"診断::GPU時間", true };
	FILTER_ITEM_BUTTON dump{ L"診断::設定をログに出す", on_dump };
	FILTER_ITEM_BUTTON reset_diag{ L"診断::初期値に戻す", on_reset_diag };

	// 「ログ出力」が切れているときは、その下の細かい項目を隠す(hiderule の確認)
	FILTER_ITEM_HIDE_RULE hide_camera{ L"診断::カメラ情報", L"診断::ログ出力", FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };
	FILTER_ITEM_HIDE_RULE hide_gpu{ L"診断::GPU時間", L"診断::ログ出力", FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };

	void* items[20] = {
		&group_basic, &light_x, &light_y, &brightness, &scale, &color, &output, &reset_basic,
		&group_data, &json, &blob,
		&group_diag, &log_enable, &log_camera, &gpu_time, &dump, &reset_diag,
		&hide_camera, &hide_gpu,
		nullptr,
	};
};

FlareItems g_object_items(g_object_output_list);
FlareItems g_filter_items(g_filter_output_list);

// 実行時の状態(ログを変化したときだけ出すため)
struct ProcState {
	std::wstring last_texture_desc;
	std::wstring last_device_note;
	std::wstring last_path;
	std::wstring last_camera;
	std::wstring last_anchor;
	uint64_t last_json_hash = 0;
	size_t last_json_len = 0;
	uint32_t last_blob_count = 0xffffffff;
	int last_blob_size = -1;
	uint32_t frames = 0;
};
ProcState g_object_state;
ProcState g_filter_state;

// デバイスごとのレンダラー(ふつうは本体のデバイス1つだけ)
struct RendererEntry {
	ComPtr<ID3D11Device> device;
	FlareRenderer renderer;
	std::mutex mutex;
	bool failed = false;
};
std::mutex g_registry_mutex;
std::vector<std::unique_ptr<RendererEntry>> g_registry;
std::atomic<double> g_last_gpu_ms{ -1.0 };

RendererEntry* renderer_for(ID3D11Device* device) {
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	for (auto& e : g_registry) {
		if (e->device.Get() == device) return e->failed ? nullptr : e.get();
	}
	auto e = std::make_unique<RendererEntry>();
	e->device = device;
	log_device_info(device, L"描画デバイス(get_image_texture2d から取得)");
	ID3D11Device* hd = host_device();
	FINFO(L"描画デバイスと EDIT_HANDLE::get_direct3d_device() は %ls", hd ? (same_device(hd, device) ? L"同じデバイス" : L"別のデバイス") : L"比べられません(取得できず)");
	if (!e->renderer.init(device)) {
		FERR(L"レンダラーの初期化に失敗したため、このデバイスでは描きません");
		e->failed = true;
	}
	g_registry.push_back(std::move(e));
	return g_registry.back()->failed ? nullptr : g_registry.back().get();
}

uint64_t fnv1a(const wchar_t* s, size_t* len) {
	uint64_t h = 1469598103934665603ull;
	size_t n = 0;
	for (; s && *s; ++s, ++n) {
		h ^= static_cast<uint64_t>(*s);
		h *= 1099511628211ull;
	}
	*len = n;
	return h;
}

FlareItems& items_for_effect(LPCWSTR effect) {
	// effect は "名前" か "名前:n"
	const size_t n = wcslen(FLARE_FILTER_NAME);
	if (effect && wcsncmp(effect, FLARE_FILTER_NAME, n) == 0) return g_filter_items;
	return g_object_items;
}

// 項目に値を書く。キーが「グループ::項目」か「項目」か分からないので両方試し、結果をログに出す
bool set_item(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR full_name, const char* value) {
	if (edit->set_object_item_value(object, effect, full_name, value)) return true;
	const wchar_t* sep = wcsstr(full_name, L"::");
	if (sep && edit->set_object_item_value(object, effect, sep + 2, value)) {
		FINFO(L"set_object_item_value: 「%ls」は短い名前「%ls」で書けました", full_name, sep + 2);
		return true;
	}
	FWARN(L"set_object_item_value 失敗: %ls = %hs", full_name, value);
	return false;
}

void on_reset_basic(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
	if (!edit || !object) return;
	FlareItems& it = items_for_effect(effect);
	char buf[64];
	int ok = 0, total = 0;
	auto track = [&](FILTER_ITEM_TRACK& t, double v) {
		std::snprintf(buf, sizeof(buf), "%.2f", v);
		total++;
		if (set_item(edit, object, effect, t.name, buf)) ok++;
	};
	track(it.light_x, -300.0);
	track(it.light_y, -200.0);
	track(it.brightness, 100.0);
	track(it.scale, 100.0);
	total++;
	if (set_item(edit, object, effect, it.color.name, "ffd9a8")) ok++;
	// リスト選択の値の書き方(表示名か数値か)は要確認なので両方試す
	total++;
	const wchar_t* first = (&it == &g_object_items) ? g_object_output_list[0].name : g_filter_output_list[0].name;
	if (set_item(edit, object, effect, it.output.name, wide_to_utf8(first).c_str()) || set_item(edit, object, effect, it.output.name, "0")) ok++;
	FINFO(L"基本::初期値に戻す(%ls): %d/%d 項目を戻しました", effect ? effect : L"?", ok, total);
}

void on_reset_diag(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
	if (!edit || !object) return;
	FlareItems& it = items_for_effect(effect);
	int ok = 0;
	ok += set_item(edit, object, effect, it.log_enable.name, "0") ? 1 : 0;
	ok += set_item(edit, object, effect, it.log_camera.name, "1") ? 1 : 0;
	ok += set_item(edit, object, effect, it.gpu_time.name, "1") ? 1 : 0;
	FINFO(L"診断::初期値に戻す(%ls): %d/3 項目を戻しました", effect ? effect : L"?", ok);
}

void on_dump(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
	if (!edit || !object) return;
	FlareItems& it = items_for_effect(effect);
	// ボタンのコールバック時点で各項目の値は更新されている(filter2.h の説明)
	FINFO(L"設定(%ls): 光源=(%.2f, %.2f) 明るさ=%.2f 大きさ=%.2f 色=%02x%02x%02x 出力=%d JSON=%zu文字 データ=%dバイト",
		effect ? effect : L"?", it.light_x.value, it.light_y.value, it.brightness.value, it.scale.value,
		it.color.value.r, it.color.value.g, it.color.value.b, it.output.value,
		it.json.value ? wcslen(it.json.value) : 0, it.blob.size);
	// 同じ値をエイリアス経由でも読んで、キーの形を確かめる
	for (FILTER_ITEM_TRACK* t : { &it.light_x, &it.brightness }) {
		LPCSTR v = edit->get_object_item_value(object, effect, t->name);
		const wchar_t* sep = wcsstr(t->name, L"::");
		LPCSTR v2 = sep ? edit->get_object_item_value(object, effect, sep + 2) : nullptr;
		FINFO(L"get_object_item_value「%ls」=%ls / 短い名前=%ls", t->name, v ? utf8_to_wide(v).c_str() : L"(null)", v2 ? utf8_to_wide(v2).c_str() : L"(null)");
	}
}

//---------------------------------------------------------------------
// 描画
//---------------------------------------------------------------------
void log_camera(FILTER_PROC_VIDEO* video, ProcState& st) {
	wchar_t text[700];
	const CAMERA_MODE mode = video->get_camera_mode ? video->get_camera_mode() : CAMERA_MODE::OFF;
	const OBJECT_HANDLE cam = video->get_camera_control_object ? video->get_camera_control_object() : nullptr;
	CAMERA_PARAM cp = {};
	const bool has_param = video->get_camera_param && video->get_camera_param(&cp, sizeof(cp));
	OBJECT_IMAGE_PARAM ip = {};
	const bool has_ip = video->get_output_image_param && video->get_output_image_param(nullptr, 0.0, &ip, sizeof(ip));
	_snwprintf_s(text, _countof(text), _TRUNCATE,
		L"カメラ: mode=%d 制御=%ls 対象フラグ=%d | param=%ls pos=(%.1f,%.1f,%.1f) target=(%.1f,%.1f,%.1f) up=(%.2f,%.2f,%.2f) 傾き=%.2f 距離=%.1f | 自身の座標=%ls (%.1f,%.1f,%.1f) 回転=(%.1f,%.1f,%.1f)",
		static_cast<int>(mode), cam ? L"あり" : L"なし", video->object->is_camera_target() ? 1 : 0,
		has_param ? L"取得" : L"なし", cp.pos.x, cp.pos.y, cp.pos.z, cp.target.x, cp.target.y, cp.target.z,
		cp.up.x, cp.up.y, cp.up.z, cp.angle, cp.distance,
		has_ip ? L"取得" : L"なし", ip.x, ip.y, ip.z, ip.rx, ip.ry, ip.rz);
	if (st.last_camera != text) {
		st.last_camera = text;
		FINFO(L"%ls", text);
	}
}

void log_data(FlareItems& it, ProcState& st) {
	size_t len = 0;
	const uint64_t h = fnv1a(it.json.value, &len);
	if (h != st.last_json_hash || len != st.last_json_len) {
		st.last_json_hash = h;
		st.last_json_len = len;
		std::wstring head = it.json.value ? std::wstring(it.json.value).substr(0, 60) : L"(null)";
		FINFO(L"JSONを受け取りました: %zu文字 hash=%016llx 先頭「%ls」", len, static_cast<unsigned long long>(h), head.c_str());
	}
	const FlareBlob* b = it.blob.value;
	const uint32_t count = (b && it.blob.size >= static_cast<int>(sizeof(FlareBlob))) ? b->write_count : 0xfffffffe;
	if (count != st.last_blob_count || it.blob.size != st.last_blob_size) {
		st.last_blob_count = count;
		st.last_blob_size = it.blob.size;
		if (b && it.blob.size >= static_cast<int>(sizeof(FlareBlob)) && b->magic == 0x30524C46) {
			char note[49] = {};
			std::memcpy(note, b->note, 48);
			FINFO(L"汎用データを受け取りました: %dバイト 書き込み回数=%u メモ「%hs」", it.blob.size, b->write_count, note);
		} else {
			FINFO(L"汎用データを受け取りました: %dバイト(FlareBlob ではない中身)", it.blob.size);
		}
	}
}

template <FlareItems* Items>
void on_anchor(ANCHOR_SECTION* anchor) {
	// 光源アンカーのドラッグ → トラックバーの値を書く
	// index はトラックバーの区間の値の番号。いまは区間0(移動なし)のみ対応・要確認
	int index = 0;
	if (anchor->edit && anchor->edit->get_focus_object_section) {
		const int s = anchor->edit->get_focus_object_section();
		if (s > 0) index = s;
	}
	anchor->set_filter_item_track_value(&Items->light_x, index, anchor->x);
	anchor->set_filter_item_track_value(&Items->light_y, index, anchor->y);
}

bool proc_video(FILTER_PROC_VIDEO* video, FlareItems& it, ProcState& st, bool is_object) {
	if (!video || !video->object || !video->scene) return true;
	st.frames++;

	int w = 0, h = 0;
	if (is_object) {
		w = video->scene->width;
		h = video->scene->height;
		video->set_image_data(nullptr, w, h);
	} else {
		w = video->object->width;
		h = video->object->height;
	}
	if (w <= 0 || h <= 0) return true;

	ID3D11Texture2D* tex = video->get_image_texture2d();
	if (!tex) {
		if (st.last_texture_desc != L"null") {
			st.last_texture_desc = L"null";
			FWARN(L"get_image_texture2d() が nullptr を返しました");
		}
		return true;
	}

	D3D11_TEXTURE2D_DESC desc = {};
	tex->GetDesc(&desc);
	wchar_t note[300];
	_snwprintf_s(note, _countof(note), _TRUNCATE, L"%ls 画像: %ux%u %ls bind=0x%X misc=0x%X usage=%d MSAA=%u フィルタオブジェクト=%d",
		is_object ? L"メディアオブジェクト" : L"フィルタ効果", desc.Width, desc.Height, dxgi_format_name(desc.Format),
		desc.BindFlags, desc.MiscFlags, static_cast<int>(desc.Usage), desc.SampleDesc.Count, video->object->is_filter_object() ? 1 : 0);
	if (st.last_texture_desc != note) {
		st.last_texture_desc = note;
		FINFO(L"%ls", note);
	}

	ComPtr<ID3D11Device> device;
	tex->GetDevice(&device);
	RendererEntry* entry = renderer_for(device.Get());
	if (!entry) return true;

	FlareParams p;
	p.center_x = w * 0.5f;
	p.center_y = h * 0.5f;
	p.light_x = p.center_x + static_cast<float>(it.light_x.value);
	p.light_y = p.center_y + static_cast<float>(it.light_y.value);
	p.intensity = static_cast<float>(it.brightness.value / 100.0);
	p.scale = static_cast<float>(it.scale.value / 100.0);
	p.color[0] = it.color.value.r / 255.0f;
	p.color[1] = it.color.value.g / 255.0f;
	p.color[2] = it.color.value.b / 255.0f;
	p.time = static_cast<float>(video->object->time);

	CompositeParams cp;
	if (is_object) {
		cp.mode = it.output.value == 1 ? CompositeMode::Transparent : CompositeMode::Black;
	} else {
		cp.mode = it.output.value == 1 ? CompositeMode::Transparent : it.output.value == 2 ? CompositeMode::Black : CompositeMode::AddOverSource;
	}

	const bool diag = it.log_enable.value;
	const bool measure = diag && it.gpu_time.value;
	const wchar_t* path = L"";
	bool ok = false;
	{
		std::lock_guard<std::mutex> lock(entry->mutex);
		ComPtr<ID3D11DeviceContext> ctx;
		device->GetImmediateContext(&ctx);
		StateGuard guard(ctx.Get());
		FlareRenderer& r = entry->renderer;
		if (measure) r.timer().begin(ctx.Get());
		ok = r.plan(w, h) && r.render_light(ctx.Get(), p) && r.composite(ctx.Get(), tex, cp, &path);
		if (measure) {
			r.timer().end(ctx.Get());
			r.timer().collect(ctx.Get());
			g_last_gpu_ms = r.timer().average_ms();
		}
	}
	if (st.last_path != path) {
		st.last_path = path;
		FINFO(L"%ls: 合成の方式 = %ls", is_object ? L"メディアオブジェクト" : L"フィルタ効果", path);
	}
	if (!ok) return true; // 失敗しても後段を止めない(理由はログ済み)

	if (diag) {
		log_data(it, st);
		if (it.log_camera.value) log_camera(video, st);
		if (measure && st.frames % 60 == 0) {
			FINFO(L"GPU時間(平均): %.3f ms (%dx%d)", g_last_gpu_ms.load(), w, h);
		}
	}

	// 本体プレビュー上のアンカーで光源を動かせるか(S0 の確認項目)
	if (video->anchor) {
		auto* cb = is_object ? &on_anchor<&g_object_items> : &on_anchor<&g_filter_items>;
		video->anchor->set_anchor_move_point(0, static_cast<float>(it.light_x.value), static_cast<float>(it.light_y.value), 0.0f, 0, cb);
		video->anchor->set_anchor_line_color(static_cast<float>(it.light_x.value), static_cast<float>(it.light_y.value), 0.0f,
			-static_cast<float>(it.light_x.value), -static_cast<float>(it.light_y.value), 0.0f, 0, PIXEL_RGBA::FROM_CODE(0xffcc66));
		if (st.last_anchor != L"set") {
			st.last_anchor = L"set";
			FINFO(L"アンカーを設定しました(光源の点と光軸の線)");
		}
	} else if (st.last_anchor != L"none") {
		st.last_anchor = L"none";
		FINFO(L"アンカーは使えない状態です(video->anchor == nullptr)");
	}
	return true;
}

bool proc_object(FILTER_PROC_VIDEO* video) { return proc_video(video, g_object_items, g_object_state, true); }
bool proc_filter(FILTER_PROC_VIDEO* video) { return proc_video(video, g_filter_items, g_filter_state, false); }

FILTER_PLUGIN_TABLE g_object_table = {
	FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT,
	FLARE_OBJECT_NAME,
	FLARE_LABEL,
	L"レンズフレア(試作) S0 " FLARE_VERSION_WSTR,
	g_object_items.items,
	proc_object,
	nullptr,
};

FILTER_PLUGIN_TABLE g_filter_table = {
	FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
	FLARE_FILTER_NAME,
	FLARE_LABEL,
	L"レンズフレア効果(試作) S0 " FLARE_VERSION_WSTR,
	g_filter_items.items,
	proc_filter,
	nullptr,
};

} // namespace

void register_filters(HOST_APP_TABLE* host) {
	host->register_filter_plugin(&g_object_table);
	host->register_filter_plugin(&g_filter_table);
	FINFO(L"フィルタを登録しました: メディアオブジェクト「%ls」/ フィルタ効果「%ls」(ラベル「%ls」)", FLARE_OBJECT_NAME, FLARE_FILTER_NAME, FLARE_LABEL);
}

void release_filters() {
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	g_registry.clear();
}

double filter_gpu_ms() { return g_last_gpu_ms.load(); }

} // namespace flare::host
