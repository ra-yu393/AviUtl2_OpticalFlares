// 窓・メニュー・ドロップから行う編集(作成・適用・選択中の値の読み書き)
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <filter2.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "host.h"
#include "items.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../flare/presets.h"

namespace flare::host {

namespace {

std::atomic<int64_t> g_focus_object{ 0 }; // 編集ウィンドウで見ているフレア

// 選択中のオブジェクトが持っているフレアのエフェクト名(無ければ nullptr)
const wchar_t* our_effect(EDIT_SECTION* e, OBJECT_HANDLE o) {
	if (!o) return nullptr;
	if (e->count_object_effect(o, FLARE_OBJECT_NAME) > 0) return FLARE_OBJECT_NAME;
	if (e->count_object_effect(o, FLARE_FILTER_NAME) > 0) return FLARE_FILTER_NAME;
	return nullptr;
}

// エイリアスは1行に1項目なので、改行を空白にする(JSON の文字列の中に生の改行は無い)
std::string one_line(std::string s) {
	for (auto& c : s) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
	return s;
}

void create_object(EDIT_SECTION* edit, int layer, int frame, const std::string& json) {
	// 光源の初期の位置は、項目の初期値(1920x1080 の画面での位置)を今のシーンの大きさに合わせる
	char light[128] = "";
	if (edit->info->width > 0 && edit->info->height > 0) {
		const FlareSettings base;
		std::snprintf(light, sizeof(light), "%s=%.2f\n%s=%.2f\n", wide_to_utf8(item::kLightX).c_str(), base.light_x * edit->info->width / 1920,
			wide_to_utf8(item::kLightY).c_str(), base.light_y * edit->info->height / 1080);
	}
	const std::string alias = "[Object]\n[Object.0]\neffect.name=" + wide_to_utf8(FLARE_OBJECT_NAME) + "\n" +
		wide_to_utf8(item::kData) + "=" + one_line(json) + "\n" + light + "[Object.1]\neffect.name=標準描画\n";
	OBJECT_HANDLE obj = edit->create_object_from_alias(alias.c_str(), layer, frame, 0);
	if (!obj) {
		FWARN(L"レイヤー%d フレーム%d に作れません(ほかのオブジェクトと重なっている可能性があります)", layer + 1, frame + 1);
		return;
	}
	edit->set_focus_object(obj);
	FINFO(L"フレアを作りました: レイヤー%d フレーム%d", layer + 1, frame + 1);
}

} // namespace

bool read_text_file(const wchar_t* path, std::string* out) {
	HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) return false;
	LARGE_INTEGER size = {};
	bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart <= 4 * 1024 * 1024;
	if (ok) {
		out->resize(static_cast<size_t>(size.QuadPart));
		DWORD read = 0;
		ok = ReadFile(f, out->data(), static_cast<DWORD>(out->size()), &read, nullptr) && read == out->size();
	}
	CloseHandle(f);
	if (ok && out->compare(0, 3, "\xEF\xBB\xBF") == 0) out->erase(0, 3);
	return ok;
}

bool write_text_file(const wchar_t* path, const std::string& text) {
	HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) return false;
	DWORD written = 0;
	const bool ok = WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
	return CloseHandle(f) && ok;
}

namespace {

const wchar_t* kBusy = L"いまは編集できません(再生中・出力中・ドラッグ中など)";

struct PosParam { POINT pt; const std::string* json; };

} // namespace

void create_at_cursor(const std::string& json) {
	if (!check_json(json)) return;
	const bool ok = g_edit->call_edit_section_param(const_cast<std::string*>(&json), [](void* param, EDIT_SECTION* edit) {
		create_object(edit, edit->info->layer, edit->info->frame, *static_cast<std::string*>(param));
	});
	if (!ok) FWARN(L"%ls", kBusy);
}

void create_at_screen_pos(POINT screen_pos, const std::string& json) {
	if (!check_json(json)) return;
	PosParam p{ screen_pos, &json };
	const bool ok = g_edit->call_edit_section_param(&p, [](void* param, EDIT_SECTION* edit) {
		const auto& p = *static_cast<PosParam*>(param);
		int layer = -1, frame = -1;
		if (!edit->pos_to_layer_frame(p.pt.x, p.pt.y, &layer, &frame)) {
			FINFO(L"離した位置がタイムラインの上ではないので、何も作りません");
			return;
		}
		create_object(edit, layer, frame, *p.json);
	});
	if (!ok) FWARN(L"%ls", kBusy);
}

void create_from_menu(EDIT_SECTION* edit) {
	int layer = edit->info->layer, frame = edit->info->frame;
	edit->get_mouse_layer_frame(&layer, &frame); // 取れなければカーソル位置のまま
	create_object(edit, layer, frame, builtin_presets().front().json);
}

void on_file_drop(EDIT_SECTION* edit, LPCWSTR file) {
	int layer = -1, frame = -1;
	if (!edit->get_mouse_layer_frame(&layer, &frame)) return;
	std::string json;
	if (!file || !read_text_file(file, &json)) {
		FERR(L"プリセットファイルを読めません: %ls", file ? file : L"?");
		return;
	}
	if (check_json(json)) create_object(edit, layer, frame, json);
}

ApplyResult apply_to_focus(const std::string& json, int64_t object) {
	struct P { std::string json; int64_t object; bool done; } p{ one_line(json), object, false };
	const bool ok = g_edit->call_edit_section_param(&p, [](void* param, EDIT_SECTION* edit) {
		auto& p = *static_cast<P*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj);
		if (!eff || edit->get_object_id(obj) != p.object) return;
		p.done = edit->set_object_item_value(obj, eff, item::kData, p.json.c_str());
		if (!p.done) FERR(L"「%ls」に書き込めません", item::kData);
	});
	return !ok ? ApplyResult::Busy : p.done ? ApplyResult::Done : ApplyResult::Lost;
}

//---------------------------------------------------------------------
// 選択中のフレアの値(プレビュー用)
//---------------------------------------------------------------------
namespace {
int pick(const std::string& v, const FILTER_ITEM_SELECT::ITEM* list, int def) {
	for (const auto* i = list; i->name; i++) if (v == wide_to_utf8(i->name) || v == std::to_string(i->value)) return i->value;
	return def;
}
} // namespace

void read_reaction(FlareSettings* s, const std::function<void(const wchar_t*, double*)>& track, const std::function<std::string(const wchar_t*)>& text) {
	const auto value = [&](const wchar_t* name, double def) {
		double v = def;
		track(name, &v);
		return v;
	};
	const auto ratio = [&](const wchar_t* name, double def) { return static_cast<float>(value(name, def) / 100); };
	const auto response = [&](const wchar_t* brightness, const wchar_t* scale, const wchar_t* const (&knobs)[4]) {
		Response to{ ratio(brightness, 100), ratio(scale, 0), {} };
		for (size_t i = 0; i < to.knobs.size(); i++) to.knobs[i] = ratio(knobs[i], 0);
		return to;
	};
	s->rhythm.params.kind = static_cast<RhythmKind>(pick(text(item::kRhythm), item::kRhythmList, 0));
	s->rhythm.params.step = static_cast<RhythmStep>(pick(text(item::kRhythmStep), item::kRhythmStepList, 4));
	s->rhythm.params.shift = ratio(item::kRhythmShift, 0);
	s->rhythm.params.tail = ratio(item::kRhythmTail, 50);
	s->rhythm.params.accent = ratio(item::kRhythmAccent, 0);
	s->rhythm.params.chain = text(item::kRhythmChain) == "1";
	s->rhythm.bpm = value(item::kRhythmBpm, 0);
	s->rhythm.to = response(item::kRhythmBrightness, item::kRhythmScale, item::kRhythmKnob);
	SoundOptions& a = s->sound;
	a.from = static_cast<SoundFrom>(pick(text(item::kSound), item::kSoundList, 0));
	a.layer = static_cast<int>(value(item::kSoundLayer, 0));
	a.file = text(item::kSoundFile);
	a.params.band = static_cast<SoundBand>(pick(text(item::kSoundBand), item::kSoundBandList, 0));
	a.params.low = static_cast<float>(value(item::kSoundLow, -30));
	a.params.high = static_cast<float>(value(item::kSoundHigh, -6));
	a.params.release = static_cast<float>(value(item::kSoundRelease, 0.15));
	a.params.shift = value(item::kSoundShift, 0);
	a.to = response(item::kSoundBrightness, item::kSoundScale, item::kSoundKnob);
	const auto entrance = [&](const item::EntranceNames& n, const FILTER_ITEM_SELECT::ITEM* kinds) {
		EntranceParams e;
		e.kind = static_cast<EntranceKind>(pick(text(n.kind), kinds, 0));
		e.length = static_cast<float>(value(n.length, 0.5));
		e.strength = ratio(n.strength, 100);
		e.ease = ratio(n.ease, 0);
		e.spread = ratio(n.spread, 0);
		e.order = static_cast<EntranceOrder>(pick(text(n.order), item::kEntranceOrderList, 0));
		e.brightness = ratio(n.brightness, 0);
		e.scale = ratio(n.scale, 50);
		e.rotation = static_cast<float>(value(n.rotation, 0));
		e.x = static_cast<float>(value(n.x, 0));
		e.y = static_cast<float>(value(n.y, 0));
		for (size_t i = 0; i < e.knobs.size(); i++) e.knobs[i] = ratio(n.knob[i], 0);
		e.seed = static_cast<uint32_t>(std::max(value(n.seed, 1), 0.0));
		return e;
	};
	s->enter = entrance(item::kEnter, item::kEnterList);
	s->leave = entrance(item::kLeave, item::kLeaveList);
}

bool read_focus_values(FocusValues* out) {
	*out = FocusValues{};
	EDIT_INFO info = {};
	g_edit->get_edit_info(&info, sizeof(info));
	if (info.width > 0 && info.height > 0) {
		out->scene_w = info.width;
		out->scene_h = info.height;
	}
	const double fps = info.rate > 0 && info.scale > 0 ? static_cast<double>(info.rate) / info.scale : 60.0;
	struct Ctx { FocusValues* out; int frame; double fps; } ctx{ out, info.frame, fps };
	const bool ok = g_edit->call_read_section_param(&ctx, [](void* param, EDIT_SECTION* edit) {
		auto& c = *static_cast<Ctx*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj);
		if (!eff) return;
		const OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
		c.out->layer = lf.layer;
		c.out->object = edit->get_object_id(obj);
		c.out->is_object = wcscmp(eff, FLARE_OBJECT_NAME) == 0;
		// フレームの指定方法(全体か、オブジェクトの先頭からか)は要確認。範囲外なら開始位置で読む
		const double f = c.frame >= lf.start && c.frame <= lf.end ? c.frame : lf.start;
		auto track = [&](const wchar_t* name, double* v) { edit->get_object_track_value(obj, eff, name, f, v); };
		auto text = [&](const wchar_t* name) {
			LPCSTR v = edit->get_object_item_value(obj, eff, name);
			return std::string(v ? v : "");
		};
		// リスト選択の値は、選択肢の名前か番号のどちらでも読めるようにする
		auto select = [&](const wchar_t* name, const FILTER_ITEM_SELECT::ITEM* list, int def) { return pick(text(name), list, def); };
		FlareSettings& s = c.out->settings;
		track(item::kLightX, &s.light_x);
		track(item::kLightY, &s.light_y);
		track(item::kCenterX, &s.center_x);
		track(item::kCenterY, &s.center_y);
		track(item::kBrightness, &s.brightness);
		track(item::kScale, &s.scale);
		track(item::kRotation, &s.rotation);
		track(item::kEvolution, &s.evolution);
		track(item::kEvolutionSpeed, &s.evolution_speed);
		track(item::kShutter, &s.shutter);
		for (size_t i = 0; i < s.knobs.size(); i++) {
			double knob = 0;
			track(item::kKnob[i], &knob);
			s.knobs[i] = static_cast<float>(knob / 100);
		}
		s.time = (f - lf.start) / c.fps;
		s.time_total = (lf.end + 1 - lf.start) / c.fps;
		s.scene_start = lf.start / c.fps;
		s.frame_time = 1 / c.fps;
		// リズム・音・登場・退場。プレビューの ▶ で先まで動かすので、少し先の音声も探しておく
		read_reaction(&s, track, text);
		find_tempo_and_sound(edit, &s, s.scene_start + s.time, 60);
		const std::string color = text(item::kColor);
		if (color.size() >= 6) {
			const unsigned long code = std::strtoul(color.substr(0, 6).c_str(), nullptr, 16);
			s.tint = { ((code >> 16) & 255) / 255.0f, ((code >> 8) & 255) / 255.0f, (code & 255) / 255.0f };
		}
		s.colorize = select(item::kColorMode, item::kColorModeList, 0) == 1;
		s.finish.tonemap = static_cast<ToneMap>(select(item::kToneMap, item::kToneMapList, 3));
		double bloom = 15, radius = 60;
		track(item::kBloom, &bloom);
		track(item::kBloomRadius, &radius);
		s.finish.bloom = static_cast<float>(bloom / 100.0);
		s.finish.bloom_radius = static_cast<float>(radius / 100.0);
		s.finish.input_space = static_cast<InputSpace>(select(item::kInputSpace, item::kInputSpaceList, 0));
		s.finish.work_space = static_cast<WorkSpace>(select(item::kWorkSpace, item::kWorkSpaceList, 0));
		// 光源。値を読めない項目は、項目の初期値のまま
		LightOptions& o = s.source;
		o.kind = static_cast<LightKind>(select(item::kSource, item::kSourceList, 0));
		o.extra_count = select(item::kExtraCount, item::kExtraCountList, 0);
		track(item::kLightZ, &s.light_z);
		track(item::kFacingX, &o.facing_x);
		track(item::kFacingY, &o.facing_y);
		for (int i = 0; i < item::kExtraMax; i++) {
			track(item::kExtraZ[i], &o.extra[i].z);
			track(item::kExtraX[i], &o.extra[i].x);
			track(item::kExtraY[i], &o.extra[i].y);
			track(item::kExtraBrightness[i], &o.extra[i].brightness);
		}
		double only = 0, layer = 0, fade = 0, weaken = 0, width = 20;
		track(item::kOnly, &only);
		track(item::kLayer, &layer);
		track(item::kOffsetX, &o.offset_x);
		track(item::kOffsetY, &o.offset_y);
		track(item::kEdgeFade, &fade);
		track(item::kEdgeWeaken, &weaken);
		track(item::kEdgeWidth, &width);
		o.only = static_cast<int>(only);
		o.layer = static_cast<int>(layer);
		o.edge = { static_cast<float>(fade / 100), static_cast<float>(weaken / 100), static_cast<float>(width / 100) };
		double size = 50, dim = 50, reference = 0, facing = 0, spread = 120;
		track(item::kDepthSize, &size);
		track(item::kDepthBrightness, &dim);
		track(item::kDepthReference, &reference);
		track(item::kFacing, &facing);
		track(item::kSpread, &spread);
		o.depth = { static_cast<float>(size / 100), static_cast<float>(dim / 100), static_cast<float>(reference), static_cast<float>(facing / 100), static_cast<float>(spread) };
		OcclusionOptions& q = s.occlusion;
		const auto ratio = [&](const wchar_t* name, float* v) {
			double percent = *v * 100.0;
			track(name, &percent);
			*v = static_cast<float>(percent / 100);
		};
		const auto occluder = [&](const item::OccluderNames& n, const FILTER_ITEM_SELECT::ITEM* list, OccluderOptions* to) {
			to->kind = static_cast<OcclusionKind>(select(n.kind, list, static_cast<int>(to->kind)));
			double number = 0;
			track(n.layer, &number);
			to->layer = static_cast<int>(number);
			ratio(n.threshold, &to->threshold);
			ratio(n.soft, &to->soft);
		};
		occluder({ item::kOcclusion, item::kOcclusionLayer, item::kOcclusionThreshold, item::kOcclusionSoft }, item::kOcclusionList, &q.first);
		q.extra_count = select(item::kOccluderCount, item::kExtraCountList, 0);
		for (size_t i = 0; i < q.extra.size(); i++) occluder(item::kOccluder[i], item::kOccluderList, &q.extra[i]);
		ratio(item::kOcclusionRadius, &q.radius);
		ratio(item::kOcclusionStrength, &q.strength);
		ratio(item::kOcclusionShrink, &q.shrink);
		s.shafts.kind = static_cast<ShaftKind>(select(item::kShafts, item::kShaftsList, 0));
		s.surface.kind = static_cast<SurfaceKind>(select(item::kSurface, item::kSurfaceList, 0));
		const auto number = [&](const wchar_t* name, int* to) {
			double v = 0;
			track(name, &v);
			*to = static_cast<int>(v);
		};
		number(item::kShaftLayer, &s.shaft_layer);
		number(item::kSurfaceLayer, &s.surface_layer);
		ratio(item::kShaftStrength, &s.shafts.strength);
		ratio(item::kShaftLength, &s.shafts.length);
		ratio(item::kShaftReach, &s.shafts.reach);
		ratio(item::kShaftSoft, &s.shafts.soft);
		ratio(item::kShaftContrast, &s.shafts.contrast);
		ratio(item::kShaftThreshold, &s.shafts.threshold);
		ratio(item::kShaftFeather, &s.shafts.feather);
		ratio(item::kSurfaceStrength, &s.surface.strength);
		ratio(item::kSurfaceReach, &s.surface.reach);
		ratio(item::kSurfaceRelief, &s.surface.relief);
		ratio(item::kSurfaceRim, &s.surface.rim);
		ratio(item::kSurfaceRimWidth, &s.surface.rim_width);
		FlickerParams& k = s.flicker;
		k.kind = static_cast<FlickerKind>(select(item::kFlicker, item::kFlickerList, 0));
		double speed = k.speed, seed = k.seed;
		track(item::kFlickerSpeed, &speed);
		track(item::kFlickerSeed, &seed);
		k.speed = static_cast<float>(speed);
		k.seed = static_cast<uint32_t>(std::max(seed, 0.0));
		ratio(item::kFlickerAmount, &k.amount);
		ratio(item::kFlickerIrregular, &k.irregular);
		ratio(item::kFlickerSize, &k.size);
		k.each = text(item::kFlickerEach) != "0";
		track(item::kTwinkle, &s.twinkle);
		track(item::kTwinkleSpeed, &s.twinkle_speed);
		// 自動で決まる光源とカメラは、本体が最後に描いたときのものを使う
		c.out->has_snapshot = needs_snapshot(s) && last_lights(c.out->object, &c.out->snapshot);
		if (o.kind == LightKind::Point || o.kind == LightKind::Space) place_points(&s, c.out->snapshot, c.out->scene_w, c.out->scene_h);
		else if (c.out->has_snapshot) {
			// 登場と退場で動いた分は除いておき、描くときに足す
			s.lights = c.out->snapshot.lights;
			for (LightSource& l : *s.lights) {
				l.x -= c.out->snapshot.shift[0];
				l.y -= c.out->snapshot.shift[1];
			}
		}
		c.out->json = text(item::kData);
		c.out->valid = true;
	});
	g_focus_object = ok && out->valid ? out->object : 0;
	return ok && out->valid;
}

bool wants_object_picture(int64_t object) {
	return object != 0 && object == g_focus_object && (!g_edit->get_edit_state || g_edit->get_edit_state() == EDIT_HANDLE::EDIT_STATE_EDIT);
}

bool write_focus_point(int point, double x, double y, const double* z) {
	struct P { const wchar_t *name_x, *name_y, *name_z; double x, y; const double* z; bool done; } p{ item::kLightX, item::kLightY, item::kLightZ, x, y, z, false };
	if (point == PointCenter) { p.name_x = item::kCenterX; p.name_y = item::kCenterY; }
	else if (point == PointOffset) { p.name_x = item::kOffsetX; p.name_y = item::kOffsetY; }
	else if (point >= PointExtra && point < PointExtra + item::kExtraMax) { p.name_x = item::kExtraX[point - PointExtra]; p.name_y = item::kExtraY[point - PointExtra]; p.name_z = item::kExtraZ[point - PointExtra]; }
	const bool ok = g_edit->call_edit_section_param(&p, [](void* param, EDIT_SECTION* edit) {
		auto& p = *static_cast<P*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj);
		if (!eff) return;
		char bx[32], by[32], bz[32];
		std::snprintf(bx, sizeof(bx), "%.2f", p.x);
		std::snprintf(by, sizeof(by), "%.2f", p.y);
		std::snprintf(bz, sizeof(bz), "%.2f", p.z ? *p.z : 0.0);
		// 移動が付いた項目に1つの値を書くと移動が消えるので、付いていたら書かない
		for (const wchar_t* name : { p.name_x, p.name_y, p.z ? p.name_z : p.name_y }) {
			TRACK_INFO ti = {};
			if (edit->get_object_track_info(obj, eff, name, &ti, sizeof(ti)) && ti.mode) {
				FWARN(L"「%ls」に移動が付いているので、窓のプレビューからは動かしません(本体の画面のアンカーを使ってください)", name);
				return;
			}
		}
		p.done = edit->set_object_item_value(obj, eff, p.name_x, bx) && edit->set_object_item_value(obj, eff, p.name_y, by) && (!p.z || edit->set_object_item_value(obj, eff, p.name_z, bz));
	});
	return ok && p.done;
}

bool fit_focus_sound() {
	bool done = false;
	const bool ok = g_edit->call_edit_section_param(&done, [](void* param, EDIT_SECTION* edit) {
		OBJECT_HANDLE obj = edit->get_focus_object();
		if (const wchar_t* eff = our_effect(edit, obj)) *static_cast<bool*>(param) = fit_sound_items(edit, obj, eff);
	});
	if (!ok) FWARN(L"%ls", kBusy);
	return ok && done;
}

bool write_focus_item(const wchar_t* name, const std::string& value, const std::string& fallback) {
	struct P { const wchar_t* name; const std::string &value, &fallback; bool done; } p{ name, value, fallback, false };
	const bool ok = g_edit->call_edit_section_param(&p, [](void* param, EDIT_SECTION* edit) {
		auto& p = *static_cast<P*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj);
		if (!eff) return;
		p.done = edit->set_object_item_value(obj, eff, p.name, p.value.c_str()) || (!p.fallback.empty() && edit->set_object_item_value(obj, eff, p.name, p.fallback.c_str()));
		if (!p.done) FERR(L"「%ls」に書き込めません", p.name);
	});
	if (!ok) FWARN(L"%ls", kBusy);
	return ok && p.done;
}

bool write_focus_track(const wchar_t* name, double value) {
	struct P { const wchar_t* name; double value; bool done; } p{ name, value, false };
	const bool ok = g_edit->call_edit_section_param(&p, [](void* param, EDIT_SECTION* edit) {
		auto& p = *static_cast<P*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj);
		if (!eff) return;
		// 移動が付いた項目に1つの値を書くと移動が消えるので、付いていたら書かない
		TRACK_INFO ti = {};
		if (edit->get_object_track_info(obj, eff, p.name, &ti, sizeof(ti)) && ti.mode) {
			FWARN(L"「%ls」に移動が付いているので、窓からは変えません(本体の設定項目を使ってください)", p.name);
			return;
		}
		char text[32];
		std::snprintf(text, sizeof(text), "%.2f", p.value);
		p.done = edit->set_object_item_value(obj, eff, p.name, text);
		if (!p.done) FERR(L"「%ls」に書き込めません", p.name);
	});
	if (!ok) FWARN(L"%ls", kBusy);
	return ok && p.done;
}

std::vector<LayerEntry> list_layers() {
	struct Ctx { std::vector<LayerEntry> list; EDIT_INFO info; } ctx;
	ctx.info = EDIT_INFO{};
	g_edit->get_edit_info(&ctx.info, sizeof(ctx.info));
	g_edit->call_read_section_param(&ctx, [](void* param, EDIT_SECTION* edit) {
		auto& c = *static_cast<Ctx*>(param);
		const OBJECT_HANDLE self = edit->get_focus_object();
		for (int layer = 0; layer <= std::min(c.info.layer_max, 999); layer++) {
			OBJECT_HANDLE obj = edit->find_object(layer, c.info.frame);
			if (!obj || obj == self) continue;
			const OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
			if (lf.layer != layer || c.info.frame < lf.start || c.info.frame > lf.end) continue;
			LPCWSTR name = edit->get_object_name(obj);
			if (!name || !*name) {
				// 名前を付けていなければ、先頭のエフェクトの名前(「動画ファイル」など)
				const EFFECT_HANDLE first = edit->find_effect ? edit->find_effect(obj, nullptr) : nullptr;
				name = first ? edit->get_effect_name(first) : nullptr;
			}
			c.list.push_back({ layer, name ? wide_to_utf8(name) : std::string() });
		}
	});
	return ctx.list;
}

} // namespace flare::host
