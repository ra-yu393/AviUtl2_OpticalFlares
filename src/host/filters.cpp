// メディアオブジェクトとフィルタ効果。描画は FlareRenderer に任せ、ここでは項目の値を渡す
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <plugin2.h>
#include <filter2.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "host.h"
#include "items.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../core/version.h"
#include "../flare/presets.h"
#include "../gpu/state_guard.h"

using Microsoft::WRL::ComPtr;

namespace flare::host {

EDIT_HANDLE* g_edit = nullptr;
DWORD g_host_version = 0;

//---------------------------------------------------------------------
// デバイスの情報
//---------------------------------------------------------------------
ID3D11Device* host_device() {
	if (!g_edit || !g_edit->get_direct3d_device) return nullptr;
	return g_edit->get_direct3d_device();
}

void log_device_info(ID3D11Device* device, const wchar_t* label) {
	if (!device) {
		FWARN(L"%ls: デバイスがありません(nullptr)", label);
		return;
	}
	const auto fl = device->GetFeatureLevel();
	std::wstring adapter_name = L"(不明)";
	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIAdapter> adapter;
	DXGI_ADAPTER_DESC ad = {};
	if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&ad))) {
		adapter_name = ad.Description;
	}
	ComPtr<ID3D11DeviceContext> ctx;
	device->GetImmediateContext(&ctx);
	ComPtr<ID3D11Multithread> mt;
	const bool protect = SUCCEEDED(ctx.As(&mt)) && mt->GetMultithreadProtected();
	FINFO(L"%ls: 機能レベル %d_%d / アダプター %ls / マルチスレッド保護=%ls / 作成フラグ=0x%X",
		label, (fl >> 12) & 0xf, (fl >> 8) & 0xf, adapter_name.c_str(), protect ? L"有効" : L"無効", device->GetCreationFlags());
}

//---------------------------------------------------------------------
// 設定項目
//---------------------------------------------------------------------
namespace {

const std::wstring& default_data() {
	static const std::wstring s = utf8_to_wide(builtin_presets().front().json.c_str());
	return s;
}

constexpr const wchar_t* kGroups[] = { L"基本", L"仕上げ", L"色空間", L"フレア", L"診断" };
enum { GroupBasic, GroupFinish, GroupSpace, GroupFlare, GroupDiag };

template <int Group>
void on_reset(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item);
void on_dump(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item);

// メディアオブジェクトとフィルタ効果で同じ並びの項目を持つ
struct FlareItems {
	explicit FlareItems(FILTER_ITEM_SELECT::ITEM* output_list) : output(item::kOutput, output_list[0].value, output_list) {}

	FILTER_ITEM_GROUP group_basic{ kGroups[GroupBasic] };
	FILTER_ITEM_TRACK light_x{ item::kLightX, -300.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK light_y{ item::kLightY, -200.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK center_x{ item::kCenterX, 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK center_y{ item::kCenterY, 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK brightness{ item::kBrightness, 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK scale{ item::kScale, 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK rotation{ item::kRotation, 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1 };
	FILTER_ITEM_TRACK evolution{ item::kEvolution, 0.0, -100000.0, 100000.0, 0.1, nullptr, 0.01 };
	FILTER_ITEM_TRACK evolution_speed{ item::kEvolutionSpeed, 0.0, -1000.0, 1000.0, 0.1, L"止める", 0.2 };
	FILTER_ITEM_COLOR color{ item::kColor, 0, PIXEL_RGBA::FROM_CODE(0xffffff) };
	FILTER_ITEM_SELECT color_mode{ item::kColorMode, 0, item::kColorModeList };
	FILTER_ITEM_SELECT output;
	FILTER_ITEM_BUTTON reset_basic{ L"基本::初期値に戻す", on_reset<GroupBasic> };

	FILTER_ITEM_GROUP group_finish{ kGroups[GroupFinish] };
	FILTER_ITEM_SELECT tonemap{ item::kToneMap, 3, item::kToneMapList };
	FILTER_ITEM_TRACK bloom{ item::kBloom, 15.0, 0.0, 200.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK bloom_radius{ item::kBloomRadius, 60.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_CHECK dither{ item::kDither, true };
	FILTER_ITEM_BUTTON reset_finish{ L"仕上げ::初期値に戻す", on_reset<GroupFinish> };

	FILTER_ITEM_GROUP group_space{ kGroups[GroupSpace], false };
	FILTER_ITEM_SELECT input_space{ item::kInputSpace, 0, item::kInputSpaceList };
	FILTER_ITEM_SELECT work_space{ item::kWorkSpace, 0, item::kWorkSpaceList };
	FILTER_ITEM_BUTTON reset_space{ L"色空間::初期値に戻す", on_reset<GroupSpace> };

	FILTER_ITEM_GROUP group_flare{ kGroups[GroupFlare], false };
	FILTER_ITEM_STRING data{ item::kData, default_data().c_str() };
	FILTER_ITEM_BUTTON reset_flare{ L"フレア::初期値に戻す", on_reset<GroupFlare> };

	FILTER_ITEM_GROUP group_diag{ kGroups[GroupDiag], false };
	FILTER_ITEM_CHECK log_enable{ L"診断::ログ出力", false };
	FILTER_ITEM_CHECK log_camera{ L"診断::カメラ情報", true };
	FILTER_ITEM_CHECK gpu_time{ L"診断::GPU時間", true };
	FILTER_ITEM_BUTTON dump{ L"診断::設定をログに出す", on_dump };
	FILTER_ITEM_BUTTON reset_diag{ L"診断::初期値に戻す", on_reset<GroupDiag> };

	// 「ログ出力」が切れているときは、その下の細かい項目を隠す
	FILTER_ITEM_HIDE_RULE hide_camera{ L"診断::カメラ情報", L"診断::ログ出力", FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };
	FILTER_ITEM_HIDE_RULE hide_gpu{ L"診断::GPU時間", L"診断::ログ出力", FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };

	void* items[36] = {
		&group_basic, &light_x, &light_y, &center_x, &center_y, &brightness, &scale, &rotation, &evolution, &evolution_speed, &color, &color_mode, &output, &reset_basic,
		&group_finish, &tonemap, &bloom, &bloom_radius, &dither, &reset_finish,
		&group_space, &input_space, &work_space, &reset_space,
		&group_flare, &data, &reset_flare,
		&group_diag, &log_enable, &log_camera, &gpu_time, &dump, &reset_diag,
		&hide_camera, &hide_gpu,
		nullptr,
	};
};

FlareItems g_object_items(item::kObjectOutputList);
FlareItems g_filter_items(item::kFilterOutputList);

FlareItems& items_for_effect(LPCWSTR effect) {
	// effect は "名前" か "名前:n"
	const size_t n = wcslen(FLARE_FILTER_NAME);
	return effect && wcsncmp(effect, FLARE_FILTER_NAME, n) == 0 ? g_filter_items : g_object_items;
}

//--- 「初期値に戻す」 ---
// 項目の初期値。value は描画のたびに書き換わるので、登録の前に写しておく
struct DefaultValue {
	std::wstring name;
	std::string value;     // エイリアスの値の書き方
	std::string fallback;  // リスト選択だけ: 名前で書けなかったときの番号
};
std::vector<DefaultValue> g_object_defaults, g_filter_defaults;

std::vector<DefaultValue> take_defaults(const FlareItems& it) {
	std::vector<DefaultValue> list;
	char buf[64];
	for (void* p : it.items) {
		if (!p) break;
		const LPCWSTR type = *static_cast<LPCWSTR*>(p); // どの項目も先頭が type
		if (wcscmp(type, L"track2") == 0) {
			const auto* t = static_cast<FILTER_ITEM_TRACK*>(p);
			std::snprintf(buf, sizeof(buf), "%.2f", t->value);
			list.push_back({ t->name, buf, "" });
		} else if (wcscmp(type, L"check") == 0) {
			const auto* c = static_cast<FILTER_ITEM_CHECK*>(p);
			list.push_back({ c->name, c->value ? "1" : "0", "" });
		} else if (wcscmp(type, L"color2") == 0) {
			const auto* c = static_cast<FILTER_ITEM_COLOR*>(p);
			std::snprintf(buf, sizeof(buf), "%02x%02x%02x", c->value.r, c->value.g, c->value.b);
			list.push_back({ c->name, buf, "" });
		} else if (wcscmp(type, L"select") == 0) {
			const auto* s = static_cast<FILTER_ITEM_SELECT*>(p);
			for (const auto* i = s->list; i->name; i++) {
				if (i->value == s->value) list.push_back({ s->name, wide_to_utf8(i->name), std::to_string(i->value) });
			}
		} else if (wcscmp(type, L"string") == 0) {
			const auto* s = static_cast<FILTER_ITEM_STRING*>(p);
			list.push_back({ s->name, wide_to_utf8(s->value), "" });
		}
	}
	return list;
}

template <int Group>
void on_reset(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
	if (!edit || !object) return;
	const std::wstring prefix = std::wstring(kGroups[Group]) + L"::";
	const auto& defaults = &items_for_effect(effect) == &g_filter_items ? g_filter_defaults : g_object_defaults;
	int ok = 0, total = 0;
	for (const DefaultValue& d : defaults) {
		if (d.name.compare(0, prefix.size(), prefix) != 0) continue;
		total++;
		if (edit->set_object_item_value(object, effect, d.name.c_str(), d.value.c_str()) ||
			(!d.fallback.empty() && edit->set_object_item_value(object, effect, d.name.c_str(), d.fallback.c_str()))) {
			ok++;
		} else {
			FWARN(L"初期値に戻せない項目: %ls", d.name.c_str());
		}
	}
	FINFO(L"「%ls」を初期値に戻しました(%d/%d 項目)", kGroups[Group], ok, total);
}

void on_dump(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
	if (!edit || !object) return;
	const auto& defaults = &items_for_effect(effect) == &g_filter_items ? g_filter_defaults : g_object_defaults;
	std::wstring line;
	for (const DefaultValue& d : defaults) {
		if (d.name == item::kData) continue;
		LPCSTR v = edit->get_object_item_value(object, effect, d.name.c_str());
		line += d.name + L"=" + (v ? utf8_to_wide(v) : L"(読めない)") + L"  ";
	}
	FINFO(L"設定(%ls): %ls", effect ? effect : L"?", line.c_str());
	LPCSTR data = edit->get_object_item_value(object, effect, item::kData);
	const std::wstring w = data ? utf8_to_wide(data) : L"";
	FINFO(L"フレア::データ(%zu文字)", w.size());
	for (size_t i = 0; i < w.size(); i += 800) FINFO(L"%ls", w.substr(i, 800).c_str()); // ログは1行 1024 文字まで
}

//---------------------------------------------------------------------
// フレアのデータ(JSON)の読み込み。同じ文字列は1回だけ読む
//---------------------------------------------------------------------
using FlarePtr = std::shared_ptr<const FlareDef>;

void log_report(const LoadReport& r, size_t elements) {
	if (!r.ok) {
		FERR(L"フレアのデータを読めません: %ls", utf8_to_wide(r.error.c_str()).c_str());
		return;
	}
	if (r.skipped || r.fixed || !r.notes.empty()) {
		FWARN(L"フレアのデータ: 要素 %zu個 / 飛ばした項目 %d / 直した項目 %d", elements, r.skipped, r.fixed);
		for (const auto& n : r.notes) FWARN(L"  %ls", utf8_to_wide(n.c_str()).c_str());
	}
}

class FlareCache {
public:
	FlarePtr get(const wchar_t* text) {
		if (!text) text = L"";
		std::lock_guard<std::mutex> lock(mutex_);
		for (size_t i = 0; i < entries_.size(); i++) {
			if (entries_[i].text == text) {
				std::rotate(entries_.begin(), entries_.begin() + static_cast<ptrdiff_t>(i), entries_.begin() + static_cast<ptrdiff_t>(i) + 1);
				return entries_.front().flare;
			}
		}
		auto def = std::make_shared<FlareDef>();
		const LoadReport r = load_flare(wide_to_utf8(text), def.get());
		log_report(r, def->elements.size());
		if (!r.ok) {
			// 壊れていても描画は止めない
			FWARN(L"既定のフレア「%ls」で描きます", utf8_to_wide(builtin_presets().front().name.c_str()).c_str());
			load_flare(builtin_presets().front().json, def.get());
		}
		entries_.insert(entries_.begin(), { text, def });
		if (entries_.size() > 32) entries_.pop_back();
		return def;
	}

private:
	struct Entry { std::wstring text; FlarePtr flare; };
	std::mutex mutex_;
	std::vector<Entry> entries_; // 使った順
};
FlareCache g_cache;

//---------------------------------------------------------------------
// 描画
//---------------------------------------------------------------------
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
	log_device_info(device, L"描画デバイス");
	if (!e->renderer.init(device)) {
		FERR(L"レンダラーの初期化に失敗したため、このデバイスでは描きません");
		e->failed = true;
	}
	g_registry.push_back(std::move(e));
	return g_registry.back()->failed ? nullptr : g_registry.back().get();
}

// 最後の描画の情報。変わったときにログへ出し、「描画の情報」ボタンでも出す
struct RenderInfo {
	std::wstring texture, path, camera;
	size_t instances = 0;
	uint32_t frames = 0;
};
std::mutex g_info_mutex;
RenderInfo g_object_info, g_filter_info;

void update_camera_info(FILTER_PROC_VIDEO* video, RenderInfo& info) {
	wchar_t text[600];
	const CAMERA_MODE mode = video->get_camera_mode ? video->get_camera_mode() : CAMERA_MODE::OFF;
	const OBJECT_HANDLE cam = video->get_camera_control_object ? video->get_camera_control_object() : nullptr;
	CAMERA_PARAM cp = {};
	const bool has = video->get_camera_param && video->get_camera_param(&cp, sizeof(cp));
	_snwprintf_s(text, _countof(text), _TRUNCATE,
		L"カメラ: mode=%d 制御=%ls 対象=%d 値=%ls 位置=(%.1f,%.1f,%.1f) 目標=(%.1f,%.1f,%.1f) 傾き=%.2f 距離=%.1f",
		static_cast<int>(mode), cam ? L"あり" : L"なし", video->object->is_camera_target() ? 1 : 0, has ? L"取得" : L"なし",
		cp.pos.x, cp.pos.y, cp.pos.z, cp.target.x, cp.target.y, cp.target.z, cp.angle, cp.distance);
	if (info.camera != text) {
		info.camera = text;
		FINFO(L"%ls", text);
	}
}

// 本体のプレビュー上のアンカー。index 0=光源 1=中心
template <FlareItems* Items>
void on_anchor(ANCHOR_SECTION* anchor) {
	// 値の番号は、選択中の区間(中間点)に合わせる ※要確認
	int index = 0;
	if (anchor->edit && anchor->edit->get_focus_object_section) index = std::max(0, anchor->edit->get_focus_object_section());
	const bool light = anchor->index == 0;
	anchor->set_filter_item_track_value(light ? &Items->light_x : &Items->center_x, index, anchor->x);
	anchor->set_filter_item_track_value(light ? &Items->light_y : &Items->center_y, index, anchor->y);
}

template <FlareItems* Items>
void set_anchors(ANCHOR_HANDLE* a) {
	const float lx = static_cast<float>(Items->light_x.value), ly = static_cast<float>(Items->light_y.value);
	const float cx = static_cast<float>(Items->center_x.value), cy = static_cast<float>(Items->center_y.value);
	a->set_anchor_move_point(0, lx, ly, 0.0f, 0, on_anchor<Items>);
	a->set_anchor_move_point(1, cx, cy, 0.0f, ANCHOR_HANDLE::FLAG_SMALL_POINT, on_anchor<Items>);
	a->set_anchor_line_color(lx, ly, 0.0f, cx * 2 - lx, cy * 2 - ly, 0.0f, 0, PIXEL_RGBA::FROM_CODE(0xffcc66)); // 光軸
}

FlareSettings settings_from(const FlareItems& it) {
	FlareSettings s;
	s.light_x = it.light_x.value;
	s.light_y = it.light_y.value;
	s.center_x = it.center_x.value;
	s.center_y = it.center_y.value;
	s.brightness = it.brightness.value;
	s.scale = it.scale.value;
	s.rotation = it.rotation.value;
	s.evolution = it.evolution.value;
	s.evolution_speed = it.evolution_speed.value;
	s.tint = { it.color.value.r / 255.0f, it.color.value.g / 255.0f, it.color.value.b / 255.0f };
	s.colorize = it.color_mode.value == 1;
	s.finish.output = static_cast<OutputMode>(it.output.value);
	s.finish.tonemap = static_cast<ToneMap>(it.tonemap.value);
	s.finish.bloom = static_cast<float>(it.bloom.value / 100.0);
	s.finish.bloom_radius = static_cast<float>(it.bloom_radius.value / 100.0);
	s.finish.dither = it.dither.value;
	s.finish.input_space = static_cast<InputSpace>(it.input_space.value);
	s.finish.work_space = static_cast<WorkSpace>(it.work_space.value);
	return s;
}

template <FlareItems* Items>
bool proc_video(FILTER_PROC_VIDEO* video) {
	if (!video || !video->object || !video->scene) return true;
	constexpr bool is_object = Items == &g_object_items;
	FlareItems& it = *Items;
	RenderInfo& info = is_object ? g_object_info : g_filter_info;
	const wchar_t* label = is_object ? L"メディアオブジェクト" : L"フィルタ効果";

	const int w = is_object ? video->scene->width : video->object->width;
	const int h = is_object ? video->scene->height : video->object->height;
	if (w <= 0 || h <= 0) return true;
	if (is_object) video->set_image_data(nullptr, w, h);
	ID3D11Texture2D* tex = video->get_image_texture2d();

	std::wstring texture = L"get_image_texture2d() が nullptr";
	D3D11_TEXTURE2D_DESC desc = {};
	if (tex) {
		tex->GetDesc(&desc);
		wchar_t note[200];
		_snwprintf_s(note, _countof(note), _TRUNCATE, L"%ux%u %ls bind=0x%X misc=0x%X usage=%d", desc.Width, desc.Height,
			dxgi_format_name(desc.Format), desc.BindFlags, desc.MiscFlags, static_cast<int>(desc.Usage));
		texture = note;
	}
	{
		std::lock_guard<std::mutex> lock(g_info_mutex);
		if (info.texture != texture) {
			info.texture = texture;
			if (tex) FINFO(L"%ls 画像: %ls", label, texture.c_str());
			else FWARN(L"%ls: %ls", label, texture.c_str());
		}
	}
	if (!tex) return true;

	ComPtr<ID3D11Device> device;
	tex->GetDevice(&device);
	RendererEntry* entry = renderer_for(device.Get());
	if (!entry) return true;

	FlareSettings settings = settings_from(it);
	settings.time = video->object->time;
	const FlarePtr flare = g_cache.get(it.data.value);
	const FrameParams frame = make_frame(settings, w, h, w, h, 1.0f);

	const bool diag = it.log_enable.value;
	const bool measure = diag && it.gpu_time.value;
	const wchar_t* path = L"";
	size_t instances = 0;
	{
		std::lock_guard<std::mutex> lock(entry->mutex);
		ComPtr<ID3D11DeviceContext> ctx;
		device->GetImmediateContext(&ctx);
		StateGuard guard(ctx.Get());
		FlareRenderer& r = entry->renderer;
		if (measure) r.timer().begin(ctx.Get());
		r.render(ctx.Get(), tex, *flare, frame, settings.finish, media_source(), &path); // 失敗しても後ろの処理は止めない
		if (measure) {
			r.timer().end(ctx.Get());
			r.timer().collect(ctx.Get());
			g_last_gpu_ms = r.timer().average_ms();
		}
		instances = r.instance_count();
	}
	{
		std::lock_guard<std::mutex> lock(g_info_mutex);
		info.instances = instances;
		if (info.path != path) {
			info.path = path;
			FINFO(L"%ls 合成の方式: %ls", label, path);
		}
		if (diag && it.log_camera.value) update_camera_info(video, info);
		if (measure && ++info.frames % 60 == 0) FINFO(L"GPU時間(平均): %.3f ms (%dx%d 四角形 %zu個)", g_last_gpu_ms.load(), w, h, instances);
	}
	if (video->anchor) set_anchors<Items>(video->anchor);
	return true;
}

FILTER_PLUGIN_TABLE g_object_table = {
	FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT,
	FLARE_OBJECT_NAME,
	FLARE_LABEL,
	L"レンズフレア(メディアオブジェクト) " FLARE_VERSION_WSTR,
	g_object_items.items,
	proc_video<&g_object_items>,
	nullptr,
};

FILTER_PLUGIN_TABLE g_filter_table = {
	FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
	FLARE_FILTER_NAME,
	FLARE_LABEL,
	L"レンズフレア(フィルタ効果) " FLARE_VERSION_WSTR,
	g_filter_items.items,
	proc_video<&g_filter_items>,
	nullptr,
};

} // namespace

FrameParams make_frame(const FlareSettings& s, int width, int height, int out_width, int out_height, float zoom) {
	FrameParams f;
	const float cx = out_width * 0.5f, cy = out_height * 0.5f;
	f.light[0] = cx + static_cast<float>(s.light_x) * zoom;
	f.light[1] = cy + static_cast<float>(s.light_y) * zoom;
	f.center[0] = cx + static_cast<float>(s.center_x) * zoom;
	f.center[1] = cy + static_cast<float>(s.center_y) * zoom;
	f.unit = static_cast<float>(std::min(width, height)) * zoom;
	f.brightness = static_cast<float>(s.brightness / 100.0);
	f.scale = static_cast<float>(s.scale / 100.0);
	f.rotation = static_cast<float>(s.rotation);
	f.evolution = static_cast<float>((s.evolution + s.evolution_speed * s.time) / 100.0);
	f.time = s.time;
	f.tint = s.tint;
	f.colorize = s.colorize;
	return f;
}

std::string add_media_element(const std::string& json, const std::wstring& file) {
	FlareDef def;
	const LoadReport r = load_flare(json, &def);
	log_report(r, def.elements.size());
	if (!r.ok) return "";
	if (def.elements.size() >= kMaxElements) {
		FWARN(L"要素は %zu個までです", kMaxElements);
		return "";
	}
	Element e = make_element(ElementType::Image);
	e.file = wide_to_utf8(file.c_str());
	const size_t slash = file.find_last_of(L"\\/");
	e.name = wide_to_utf8(file.substr(slash == std::wstring::npos ? 0 : slash + 1).c_str());
	def.elements.push_back(std::move(e));
	return save_flare(def);
}

bool check_json(const std::string& json) {
	FlareDef def;
	const LoadReport r = load_flare(json, &def);
	log_report(r, def.elements.size());
	return r.ok;
}

void log_render_info() {
	log_device_info(host_device(), L"本体のデバイス");
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		for (const auto& e : g_registry) {
			ComPtr<IUnknown> a, b;
			e->device.As(&a);
			if (ID3D11Device* hd = host_device()) hd->QueryInterface(IID_PPV_ARGS(&b));
			FINFO(L"描画デバイス: 本体と%ls%ls", a.Get() == b.Get() ? L"同じ" : L"別", e->failed ? L"(初期化に失敗)" : L"");
		}
	}
	std::lock_guard<std::mutex> lock(g_info_mutex);
	for (const RenderInfo* i : { &g_object_info, &g_filter_info }) {
		const wchar_t* label = i == &g_object_info ? L"メディアオブジェクト" : L"フィルタ効果";
		if (i->texture.empty()) FINFO(L"%ls: まだ描いていません", label);
		else FINFO(L"%ls: 画像 %ls / 合成の方式 %ls / 四角形 %zu個", label, i->texture.c_str(), i->path.c_str(), i->instances);
	}
}

void register_filters(HOST_APP_TABLE* host) {
	g_object_defaults = take_defaults(g_object_items);
	g_filter_defaults = take_defaults(g_filter_items);
	host->register_filter_plugin(&g_object_table);
	host->register_filter_plugin(&g_filter_table);
	FINFO(L"登録しました: メディアオブジェクト「%ls」/ フィルタ効果「%ls」(ラベル「%ls」)", FLARE_OBJECT_NAME, FLARE_FILTER_NAME, FLARE_LABEL);
}

void release_filters() {
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	g_registry.clear();
}

double filter_gpu_ms() { return g_last_gpu_ms.load(); }

} // namespace flare::host
