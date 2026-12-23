#include "model.h"
#include "json.h"
#include "lens.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>

namespace flare {

const TypeDesc& type_desc(ElementType type) {
	static const TypeDesc descs[] = {
		{ "glow", "Glow", {
			{ "core", "芯の大きさ", 0.08f, 0.001f, 1.0f },
			{ "falloff", "減衰", 1.4f, 0.2f, 8.0f },
		} },
		{ "glint", "Glint", {
			{ "count", "本数", 12, 1, 256, true },
			{ "thickness", "太さ", 0.012f, 0.0002f, 0.5f },
			{ "taper", "先細り", 1.0f, 0.0f, 4.0f },
			{ "falloff", "減衰", 4.0f, 0.0f, 20.0f },
			{ "length_random", "長さのばらつき", 0.4f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.3f, 0.0f, 1.0f },
			{ "angle_random", "角度のばらつき", 0.2f, 0.0f, 1.0f },
		} },
		{ "streak", "Streak", {
			{ "count", "本数", 1, 1, 64, true },
			{ "thickness", "太さ", 0.004f, 0.0002f, 0.5f },
			{ "taper", "先細り", 0.5f, 0.0f, 4.0f },
			{ "falloff", "減衰", 5.0f, 0.0f, 20.0f },
			{ "spread", "縦の広がり", 0.0f, 0.0f, 1.0f },
			{ "length_random", "長さのばらつき", 0.0f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.0f, 0.0f, 1.0f },
		} },
		{ "ring", "Ring", {
			{ "thickness", "太さ", 0.02f, 0.0f, 1.0f },
			{ "soft_in", "内側のぼかし", 0.03f, 0.0f, 1.0f },
			{ "soft_out", "外側のぼかし", 0.03f, 0.0f, 1.0f },
		} },
		{ "multi_glint", "Multi-Glint", {
			{ "points", "光点の数", 12, 1, 200, true },
			{ "spread", "散らばり", 1.0f, 0.0f, 4.0f },
			{ "count", "本数", 6, 1, 32, true },
			{ "thickness", "太さ", 0.03f, 0.0002f, 0.5f },
			{ "taper", "先細り", 1.2f, 0.0f, 4.0f },
			{ "falloff", "減衰", 4.0f, 0.0f, 20.0f },
			{ "size_random", "大きさのばらつき", 0.7f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.6f, 0.0f, 1.0f },
			{ "length_random", "長さのばらつき", 0.3f, 0.0f, 1.0f },
			{ "hue_random", "色のばらつき", 0.0f, 0.0f, 1.0f },
		} },
		{ "hoop", "Hoop", {
			{ "width_in", "内側の幅", 0.12f, 0.0f, 1.0f },
			{ "width_out", "外側の幅", 0.2f, 0.0f, 2.0f },
			{ "density", "線の細かさ", 220, 4, 1000, true },
			{ "contrast", "線の濃淡", 0.8f, 0.0f, 1.0f },
			{ "length_random", "長さのばらつき", 0.7f, 0.0f, 1.0f },
		} },
#define FLARE_IRIS_PARAMS(sides, round, star, soft, fill, edge, line, line_w, tex) \
			{ "sides", "角の数", sides, 3, 16, true }, \
			{ "roundness", "丸み", round, 0.0f, 1.0f }, \
			{ "star", "星形", star, 0.0f, 1.0f }, \
			{ "softness", "ふちのぼかし", soft, 0.0f, 1.0f }, \
			{ "fill", "塗りの明るさ", fill, 0.0f, 4.0f }, \
			{ "edge", "ふちへの偏り", edge, 0.0f, 1.0f }, \
			{ "outline", "ふちの線の明るさ", line, 0.0f, 8.0f }, \
			{ "outline_width", "ふちの線の太さ", line_w, 0.0f, 0.5f }, \
			{ "texture", "むら", tex, 0.0f, 1.0f },
		{ "iris", "Iris", {
			FLARE_IRIS_PARAMS(7, 0.25f, 0.0f, 0.06f, 0.6f, 0.4f, 0.5f, 0.03f, 0.15f)
		} },
		{ "multi_iris", "Multi-Iris", {
			FLARE_IRIS_PARAMS(7, 0.3f, 0.0f, 0.08f, 0.5f, 0.4f, 0.4f, 0.03f, 0.15f)
			{ "count", "個数", 10, 1, 200, true },
			{ "range", "光軸上の範囲", 2.4f, 0.0f, 8.0f },
			{ "scatter", "光軸からのずれ", 0.0f, 0.0f, 1.0f },
			{ "size_random", "大きさのばらつき", 0.7f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.6f, 0.0f, 1.0f },
			{ "rotation_random", "回転のばらつき", 0.0f, 0.0f, 1.0f },
			{ "hue_random", "色のばらつき", 0.4f, 0.0f, 1.0f },
		} },
		{ "lens_ghosts", "Lens Ghosts", {
			FLARE_IRIS_PARAMS(7, 0.35f, 0.0f, 0.05f, 0.55f, 0.45f, 0.45f, 0.025f, 0.15f)
			{ "lens", "レンズの種類", 0, 0, lens::kLensCount - 1, true, lens::lens_labels() },
			{ "count", "個数", 20, 1, 200, true },
			{ "stop", "絞り(F値)", 5.6f, 1.0f, 32.0f },
			{ "focus", "ピント", 0.0f, 0.0f, 1.0f },
			{ "spread", "並びの広がり", 1.0f, 0.0f, 4.0f },
			{ "coating", "コーティングの色", 0.8f, 0.0f, 1.0f },
			{ "even", "明るさをそろえる", 0.5f, 0.0f, 1.0f },
			{ "vignette", "レンズの縁で欠ける量", 1.0f, 0.0f, 1.0f },
		} },
		{ "orbs", "Orbs", {
			FLARE_IRIS_PARAMS(8, 1.0f, 0.0f, 0.15f, 0.5f, 0.5f, 0.3f, 0.05f, 0.2f)
			{ "count", "個数", 80, 1, 1000, true },
			{ "orb_size", "玉の大きさ", 0.06f, 0.001f, 1.0f },
			{ "size_random", "大きさのばらつき", 0.7f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.7f, 0.0f, 1.0f },
			{ "hue_random", "色のばらつき", 0.15f, 0.0f, 1.0f },
			{ "reach", "光の届く範囲", 0.5f, 0.01f, 4.0f },
			{ "on_lens", "レンズに固定", 1.0f, 0.0f, 1.0f },
		} },
		{ "sparkle", "Sparkle", {
			{ "count", "個数", 160, 1, 1000, true },
			{ "inner", "内側の空き", 0.1f, 0.0f, 0.95f },
			{ "length", "粒の長さ", 0.05f, 0.001f, 1.0f },
			{ "thickness", "粒の太さ", 0.003f, 0.0002f, 0.2f },
			{ "falloff", "減衰", 3.0f, 0.0f, 20.0f },
			{ "length_random", "長さのばらつき", 0.7f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.9f, 0.0f, 1.0f },
		} },
		{ "shimmer", "Shimmer", {
			{ "core", "芯の大きさ", 0.15f, 0.001f, 1.0f },
			{ "falloff", "減衰", 1.0f, 0.1f, 8.0f },
			{ "density", "筋の細かさ", 24, 2, 400, true },
			{ "contrast", "筋の濃淡", 0.7f, 0.0f, 1.0f },
			{ "detail", "細かい筋の量", 0.5f, 0.0f, 1.0f },
			{ "length_random", "長さのばらつき", 0.5f, 0.0f, 1.0f },
		} },
		{ "spike_ball", "Spike Ball", {
			{ "count", "本数", 260, 1, 1500, true },
			{ "inner", "内側の空き", 0.03f, 0.0f, 0.95f },
			{ "thickness", "太さ", 0.006f, 0.0002f, 0.2f },
			{ "taper", "先細り", 1.5f, 0.0f, 4.0f },
			{ "falloff", "減衰", 2.5f, 0.0f, 20.0f },
			{ "length_random", "長さのばらつき", 0.7f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.7f, 0.0f, 1.0f },
		} },
		{ "caustic", "Caustic", {
			{ "curve", "曲がり", 0.6f, 0.0f, 1.0f },
			{ "focus", "片側への集まり", 0.5f, 0.0f, 1.0f },
			{ "sharpness", "ふちの鋭さ", 0.8f, 0.0f, 1.0f },
			{ "spread", "内側への広がり", 0.3f, 0.01f, 2.0f },
			{ "detail", "細かい筋の量", 0.3f, 0.0f, 1.0f },
		} },
		{ "stripe", "Stripe", {
			{ "count", "本数", 5, 1, 64, true },
			{ "thickness", "太さ", 0.03f, 0.0002f, 1.0f },
			{ "spacing", "間隔", 0.12f, 0.0f, 2.0f },
			{ "soft_end", "端のぼかし", 0.8f, 0.0f, 1.0f },
			{ "soft_side", "横のぼかし", 0.8f, 0.0f, 1.0f },
			{ "width_random", "太さのばらつき", 0.3f, 0.0f, 1.0f },
			{ "bright_random", "明るさのばらつき", 0.3f, 0.0f, 1.0f },
		} },
		{ "polygon", "Polygon", {
			FLARE_IRIS_PARAMS(6, 0.0f, 0.0f, 0.01f, 0.0f, 0.0f, 1.0f, 0.02f, 0.0f)
		} },
#undef FLARE_IRIS_PARAMS
		{ "lens_texture", "Lens Texture", {
			{ "dust", "ほこり", 1.0f, 0.0f, 4.0f },
			{ "scratch", "傷", 0.5f, 0.0f, 4.0f },
			{ "smudge", "くもり", 0.4f, 0.0f, 4.0f },
			{ "scale", "模様の大きさ", 1.0f, 0.1f, 8.0f },
			{ "reach", "光の届く範囲", 0.5f, 0.01f, 4.0f },
			{ "falloff", "光の減衰", 1.5f, 0.2f, 8.0f },
			{ "fiber", "糸くず", 0.0f, 0.0f, 4.0f },
			{ "rays", "放射状の筋", 0.0f, 0.0f, 4.0f },
		} },
		{ "image", "画像・動画", {
			{ "black", "黒レベル", 0.0f, 0.0f, 0.95f },
			{ "speed", "再生の速さ", 1.0f, 0.0f, 10.0f },
			{ "start", "開始位置(秒)", 0.0f, 0.0f, 36000.0f },
		} },
	};
	static_assert(sizeof(descs) / sizeof(descs[0]) == static_cast<size_t>(ElementType::Count), "種類の数");
	const int i = std::clamp(static_cast<int>(type), 0, static_cast<int>(ElementType::Count) - 1);
	return descs[i];
}

Element make_element(ElementType type) {
	Element e;
	e.type = type;
	const auto& d = type_desc(type);
	e.name = d.label;
	switch (type) { // 1つだけ足したときに見やすい大きさと明るさ
	case ElementType::Iris: case ElementType::Polygon: e.size = 0.25f; break;
	case ElementType::MultiIris: e.size = 0.2f; break;
	case ElementType::LensGhosts: e.brightness = 0.3f; e.chroma = 0.2f; break; // 大きさ 1 がレンズの計算どおり
	case ElementType::Caustic: e.size = 0.5f; break;
	case ElementType::Orbs: e.size = 1.8f; break;
	default: break;
	}
	for (size_t i = 0; i < d.params.size(); i++) e.params[i] = d.params[i].def;
	return e;
}

const std::vector<FieldDesc<Element>>& common_fields() {
	static const std::vector<FieldDesc<Element>> list = {
		{ "brightness", "明るさ", &Element::brightness, 0, 1000 },
		{ "size", "大きさ", &Element::size, 0, 20 },
		{ "aspect", "縦横比", &Element::aspect, 0.01f, 100 },
		{ "rotation", "回転", &Element::rotation, -36000, 36000 },
		{ "position", "光軸上の位置", &Element::position, -20, 20 },
		{ "chroma", "色収差", &Element::chroma, 0, 1 },
		{ "spectrum", "虹色の量", &Element::spectrum, 0, 1 },
		{ "arc", "描く範囲", &Element::arc, 0, 360 },
		{ "arc_feather", "範囲のぼかし", &Element::arc_feather, 0, 360 },
		{ "arc_rotation", "範囲の向き", &Element::arc_rotation, -36000, 36000 },
		{ "speed", "進行の速さ", &Element::speed, -100, 100 },
	};
	return list;
}

const std::vector<FieldDesc<Trigger>>& trigger_fields() {
	static const std::vector<FieldDesc<Trigger>> list = {
		{ "width", "効く幅", &Trigger::width, 0, 4 },
		{ "inner", "内側へ消える距離", &Trigger::inner, 0, 4 },
		{ "outer", "外側へ消える距離", &Trigger::outer, 0, 4 },
		{ "brightness", "明るさの倍率", &Trigger::brightness, 0, 100 },
		{ "size", "大きさの倍率", &Trigger::size, 0, 20 },
		{ "stretch", "縦横比の倍率", &Trigger::stretch, 0.01f, 100 },
		{ "rotation", "足す回転", &Trigger::rotation, -36000, 36000 },
	};
	return list;
}

const TriggerDesc& trigger_desc(TriggerType type) {
	static const TriggerDesc descs[] = { { "none", "なし" }, { "border", "画面の端から" }, { "center", "中心から" }, { "light", "光源から" } };
	static_assert(std::size(descs) == static_cast<size_t>(TriggerType::Count), "種類の数");
	return descs[std::clamp(static_cast<int>(type), 0, static_cast<int>(TriggerType::Count) - 1)];
}

std::string layer_file(int layer) { return "layer:" + std::to_string(layer); }

int file_layer(const std::string& file) {
	if (file.compare(0, 6, "layer:") != 0 || file.size() < 7 || file.size() > 10) return 0;
	int n = 0;
	for (size_t i = 6; i < file.size(); i++) {
		if (file[i] < '0' || file[i] > '9') return 0;
		n = n * 10 + (file[i] - '0');
	}
	return n;
}

const std::vector<FieldDesc<Global>>& global_fields() {
	static const std::vector<FieldDesc<Global>> list = {
		{ "brightness", "明るさ", &Global::brightness, 0, 100 },
		{ "scale", "大きさ", &Global::scale, 0, 20 },
		{ "aspect", "縦横比", &Global::aspect, 0.01f, 100 },
		{ "contrast", "コントラスト", &Global::contrast, 0.1f, 4 },
		{ "saturation", "彩度", &Global::saturation, 0, 4 },
		{ "chroma", "レンズ全体の色収差", &Global::chroma, 0, 1 },
	};
	return list;
}

//---------------------------------------------------------------------
// つまみ
//---------------------------------------------------------------------
namespace {

template <class T, class U> Slot slot_of(const std::vector<FieldDesc<T>>& fields, U& owner, std::string_view key) {
	for (const auto& d : fields) if (key == d.key) return { &(owner.*(d.field)), d.min, d.max, false, d.label };
	return {};
}

bool take_prefix(std::string_view* s, std::string_view prefix) {
	if (s->substr(0, prefix.size()) != prefix) return false;
	s->remove_prefix(prefix.size());
	return true;
}

template <class T> void turn(T& owner, const KnobValues& values) {
	for (const KnobLink& l : owner.links) {
		if (l.knob < 0 || l.knob >= kKnobs) continue;
		const float k = values[static_cast<size_t>(l.knob)];
		const Slot s = find_slot(owner, l.item);
		if (!s.value || k == 0) continue;
		const float v = std::clamp(*s.value + (l.to - *s.value) * k, s.min, s.max);
		*s.value = s.integer ? std::round(v) : v;
	}
}

template <class F> bool any_link(const FlareDef& def, F f) {
	if (std::any_of(def.global.links.begin(), def.global.links.end(), f)) return true;
	return std::any_of(def.elements.begin(), def.elements.end(), [&](const Element& e) { return std::any_of(e.links.begin(), e.links.end(), f); });
}

} // namespace

Slot find_slot(Element& e, std::string_view item) {
	if (take_prefix(&item, "params.")) {
		const auto& params = type_desc(e.type).params;
		for (size_t i = 0; i < params.size(); i++) if (item == params[i].key && !params[i].choices) return { &e.params[i], params[i].min, params[i].max, params[i].integer, params[i].label };
		return {};
	}
	if (take_prefix(&item, "trigger.")) return slot_of(trigger_fields(), e.trigger, item);
	if (item == "offset.x") return { &e.offset[0], -kMaxOffset, kMaxOffset, false, "ずれ X" };
	if (item == "offset.y") return { &e.offset[1], -kMaxOffset, kMaxOffset, false, "ずれ Y" };
	if (item == "move.x") return { &e.move[0], -kMaxOffset, kMaxOffset, false, "移動の倍率 X" };
	if (item == "move.y") return { &e.move[1], -kMaxOffset, kMaxOffset, false, "移動の倍率 Y" };
	return slot_of(common_fields(), e, item);
}

Slot find_slot(Global& g, std::string_view item) { return slot_of(global_fields(), g, item); }

bool knob_used(const FlareDef& def, int knob) {
	return any_link(def, [&](const KnobLink& l) { return l.knob == knob; });
}

bool knobs_matter(const FlareDef& def, const KnobValues& values) {
	if (std::all_of(values.begin(), values.end(), [](float v) { return v == 0; })) return false;
	return any_link(def, [&](const KnobLink& l) { return l.knob >= 0 && l.knob < kKnobs && values[static_cast<size_t>(l.knob)] != 0; });
}

void apply_knobs(Element* e, const KnobValues& values) { turn(*e, values); }

FlareDef with_knobs(const FlareDef& def, const KnobValues& values) {
	FlareDef out = def;
	turn(out.global, values);
	for (Element& e : out.elements) turn(e, values);
	return out;
}

namespace {

using json::Value;

class Reader {
public:
	explicit Reader(LoadReport* r) : r_(r) {}

	void skip(const std::string& what) { r_->skipped++; note("飛ばしました: " + what); }
	void fix(const std::string& what) { r_->fixed++; note("直しました: " + what); }

	void number(const Value& v, const std::string& where, float min, float max, float* out) {
		if (!v.is_number()) { fix(where + "(数値ではない)"); return; }
		const double n = v.number();
		const double c = std::clamp(n, static_cast<double>(min), static_cast<double>(max));
		if (c != n) fix(where + "(範囲外)");
		*out = static_cast<float>(c);
	}
	void boolean(const Value& v, const std::string& where, bool* out) {
		if (v.is_bool()) *out = v.boolean();
		else fix(where + "(true/false ではない)");
	}
	void text(const Value& v, const std::string& where, std::string* out) {
		if (v.is_string()) *out = v.string();
		else fix(where + "(文字列ではない)");
	}
	void pair(const Value& v, const std::string& where, float min, float max, std::array<float, 2>* out) {
		if (!v.is_array() || v.items().size() != 2) { fix(where + "([x, y] ではない)"); return; }
		number(v.items()[0], where, min, max, &(*out)[0]);
		number(v.items()[1], where, min, max, &(*out)[1]);
	}

private:
	void note(const std::string& s) { if (r_->notes.size() < 8) r_->notes.push_back(s); }
	LoadReport* r_;
};

bool parse_color(const std::string& s, std::array<float, 3>* out) {
	if (s.size() != 7 || s[0] != '#') return false;
	int c[6];
	for (int i = 0; i < 6; i++) {
		const char ch = s[static_cast<size_t>(i) + 1];
		if (ch >= '0' && ch <= '9') c[i] = ch - '0';
		else if (ch >= 'a' && ch <= 'f') c[i] = ch - 'a' + 10;
		else if (ch >= 'A' && ch <= 'F') c[i] = ch - 'A' + 10;
		else return false;
	}
	for (size_t i = 0; i < 3; i++) (*out)[i] = static_cast<float>(c[i * 2] * 16 + c[i * 2 + 1]) / 255.0f;
	return true;
}

std::string color_text(const std::array<float, 3>& c) {
	int v[3];
	for (size_t i = 0; i < 3; i++) v[i] = std::clamp(static_cast<int>(std::lround(c[i] * 255.0f)), 0, 255);
	char buf[8];
	std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", v[0] & 255, v[1] & 255, v[2] & 255);
	return buf;
}

void read_gradient(const Value& v, const std::string& where, Reader& rd, std::vector<ColorStop>* out) {
	if (!v.is_array()) { rd.fix(where + "(配列ではない)"); return; }
	std::vector<ColorStop> stops;
	for (const Value& item : v.items()) {
		if (stops.size() == kMaxStops) { rd.fix(where + "(色は4つまで)"); break; }
		ColorStop s;
		if (!item.is_array() || item.items().size() != 2 || !item.items()[1].is_string() || !parse_color(item.items()[1].string(), &s.rgb)) {
			rd.fix(where + "([位置, \"#rrggbb\"] ではない)");
			continue;
		}
		rd.number(item.items()[0], where, 0, 1, &s.pos);
		stops.push_back(s);
	}
	if (stops.empty()) { rd.fix(where + "(色がない)"); return; }
	std::stable_sort(stops.begin(), stops.end(), [](const ColorStop& a, const ColorStop& b) { return a.pos < b.pos; });
	*out = std::move(stops);
}

void read_trigger(const Value& v, const std::string& where, Reader& rd, Trigger* out) {
	if (!v.is_object()) { rd.fix(where); return; }
	Trigger t;
	for (const auto& [key, val] : v.members()) {
		const std::string w = where + "." + key;
		const auto& fields = trigger_fields();
		const auto field = std::find_if(fields.begin(), fields.end(), [&](const FieldDesc<Trigger>& d) { return key == d.key; });
		if (field != fields.end()) rd.number(val, w, field->min, field->max, &(t.*(field->field)));
		else if (key == "invert") rd.boolean(val, w, &t.invert);
		else if (key == "type") {
			std::string name;
			rd.text(val, w, &name);
			int type = 0;
			while (type < static_cast<int>(TriggerType::Count) && name != trigger_desc(static_cast<TriggerType>(type)).key) type++;
			if (type < static_cast<int>(TriggerType::Count)) t.type = static_cast<TriggerType>(type);
			else rd.skip(w + "(この版に無いトリガー " + name + ")");
		} else if (key == "from") {
			std::string from;
			rd.text(val, w, &from);
			if (from == "light" || from == "element") t.by_light = from == "light";
			else rd.skip(w);
		} else if (key == "color") {
			if (!val.is_string() || !parse_color(val.string(), &t.color)) rd.fix(w + "(\"#rrggbb\" ではない)");
		} else rd.skip(w);
	}
	*out = t;
}

// つなげる項目があるかは owner で確かめるので、owner の種類が決まってから呼ぶ
template <class T> void read_links(const Value& v, const std::string& where, Reader& rd, T* owner) {
	if (!v.is_array()) { rd.fix(where + "(配列ではない)"); return; }
	for (const Value& item : v.items()) {
		const Value *knob = item.is_object() ? item.find("knob") : nullptr, *name = item.is_object() ? item.find("item") : nullptr, *to = item.is_object() ? item.find("to") : nullptr;
		if (!knob || !knob->is_string() || !name || !name->is_string() || !to) { rd.fix(where + "({\"knob\", \"item\", \"to\"} ではない)"); continue; }
		KnobLink l;
		l.knob = knob->string().size() == 1 ? knob->string()[0] - 'A' : -1;
		l.item = name->string();
		const Slot s = find_slot(*owner, l.item);
		if (l.knob < 0 || l.knob >= kKnobs || !s.value) { rd.skip(where + "(この版に無い " + knob->string() + " " + l.item + ")"); continue; }
		l.to = *s.value;
		rd.number(*to, where + "." + l.item, s.min, s.max, &l.to);
		if (std::any_of(owner->links.begin(), owner->links.end(), [&](const KnobLink& o) { return o.item == l.item; })) { rd.fix(where + "(同じ項目が2つ: " + l.item + ")"); continue; }
		owner->links.push_back(std::move(l));
	}
}

Value links_value(const std::vector<KnobLink>& links) {
	Value list = Value::array();
	for (const KnobLink& l : links) {
		Value v = Value::object();
		v.set("knob", std::string(1, knob_letter(l.knob)));
		v.set("item", l.item);
		v.set("to", static_cast<double>(l.to));
		list.push(std::move(v));
	}
	return list;
}

bool read_element(const Value& v, const std::string& where, Reader& rd, Element* out) {
	if (!v.is_object()) { rd.skip(where + "(要素の形ではない)"); return false; }
	const Value* t = v.find("type");
	if (!t || !t->is_string()) { rd.skip(where + "(種類がない)"); return false; }
	int type = -1;
	for (int i = 0; i < static_cast<int>(ElementType::Count); i++) {
		if (t->string() == type_desc(static_cast<ElementType>(i)).key) type = i;
	}
	if (type < 0) { rd.skip(where + "(この版に無い種類 " + t->string() + ")"); return false; }

	Element e = make_element(static_cast<ElementType>(type));
	for (const auto& [key, val] : v.members()) {
		const std::string w = where + "." + key;
		if (key == "type") continue;
		const auto& fields = common_fields();
		const auto field = std::find_if(fields.begin(), fields.end(), [&](const FieldDesc<Element>& d) { return key == d.key; });
		if (field != fields.end()) rd.number(val, w, field->min, field->max, &(e.*(field->field)));
		else if (key == "group") rd.text(val, w, &e.group);
		else if (key == "name") rd.text(val, w, &e.name);
		else if (key == "visible") rd.boolean(val, w, &e.visible);
		else if (key == "solo") rd.boolean(val, w, &e.solo);
		else if (key == "locked") rd.boolean(val, w, &e.locked);
		else if (key == "align") rd.boolean(val, w, &e.align);
		else if (key == "follow_brightness") rd.boolean(val, w, &e.follow_brightness);
		else if (key == "follow_scale") rd.boolean(val, w, &e.follow_scale);
		else if (key == "follow_color") rd.boolean(val, w, &e.follow_color);
		else if (key == "file") rd.text(val, w, &e.file);
		else if (key == "offset") rd.pair(val, w, -kMaxOffset, kMaxOffset, &e.offset);
		else if (key == "move") rd.pair(val, w, -kMaxOffset, kMaxOffset, &e.move);
		else if (key == "gradient") read_gradient(val, w, rd, &e.gradient);
		else if (key == "trigger") read_trigger(val, w, rd, &e.trigger);
		else if (key == "links") read_links(val, w, rd, &e);
		else if (key == "seed") {
			float s = 1;
			rd.number(val, w, 0, kMaxSeed, &s);
			e.seed = static_cast<uint32_t>(s);
		} else if (key == "blend") {
			std::string b;
			rd.text(val, w, &b);
			if (b == "add") e.blend = BlendMode::Add;
			else if (b == "screen") e.blend = BlendMode::Screen;
			else rd.skip(w + "(この版に無い合成モード)");
		} else if (key == "params") {
			if (!val.is_object()) { rd.fix(w); continue; }
			const auto& desc = type_desc(e.type).params;
			for (const auto& [pk, pv] : val.members()) {
				// 0.1.0 では、円の範囲は Ring だけの項目だった
				if (e.type == ElementType::Ring && pk == "arc") { rd.number(pv, w + "." + pk, 0, 360, &e.arc); continue; }
				if (e.type == ElementType::Ring && pk == "arc_feather") { rd.number(pv, w + "." + pk, 0, 360, &e.arc_feather); continue; }
				const auto it = std::find_if(desc.begin(), desc.end(), [&](const ParamDesc& d) { return pk == d.key; });
				if (it == desc.end()) { rd.skip(w + "." + pk); continue; }
				float& p = e.params[static_cast<size_t>(it - desc.begin())];
				rd.number(pv, w + "." + pk, it->min, it->max, &p);
				if (it->integer) p = std::round(p);
			}
		} else rd.skip(w);
	}
	*out = std::move(e);
	return true;
}

} // namespace

LoadReport load_flare(std::string_view text, FlareDef* out) {
	LoadReport r;
	Value root;
	if (!json::parse(text, &root, &r.error)) return r;
	const Value* elements = root.is_object() ? root.find("elements") : nullptr;
	if (!elements || !elements->is_array()) {
		r.error = "フレアのデータではありません(elements がない)";
		return r;
	}
	Reader rd(&r);
	FlareDef def;
	for (const auto& [key, val] : root.members()) {
		if (key == "elements") continue;
		if (key == "schema") {
			float v = kSchemaVersion;
			rd.number(val, key, 1, 1000000, &v);
			if (v > kSchemaVersion && r.notes.size() < 8) r.notes.push_back("新しい版で作られたデータです。分かる項目だけ読みます");
		} else if (key == "name") rd.text(val, key, &def.name);
		else if (key == "tags") {
			if (!val.is_array()) { rd.fix(key); continue; }
			for (const Value& t : val.items()) {
				std::string text;
				rd.text(t, key, &text);
				if (!text.empty() && def.tags.size() < kMaxTags) def.tags.push_back(std::move(text));
			}
		}
		else if (key == "knob_names") {
			if (!val.is_array()) { rd.fix(key); continue; }
			for (size_t i = 0; i < val.items().size() && i < def.knob_names.size(); i++) rd.text(val.items()[i], key, &def.knob_names[i]);
		}
		else if (key == "global") {
			if (!val.is_object()) { rd.fix(key); continue; }
			for (const auto& [gk, gv] : val.members()) {
				if (gk == "links") { read_links(gv, "global.links", rd, &def.global); continue; }
				const auto& fields = global_fields();
				const auto it = std::find_if(fields.begin(), fields.end(), [&](const FieldDesc<Global>& d) { return gk == d.key; });
				if (it == fields.end()) rd.skip("global." + gk);
				else rd.number(gv, "global." + gk, it->min, it->max, &(def.global.*(it->field)));
			}
		}
		else rd.skip(key);
	}
	size_t index = 0;
	for (const Value& v : elements->items()) {
		const std::string where = "elements[" + std::to_string(index++) + "]";
		if (def.elements.size() >= kMaxElements) { rd.skip("要素は" + std::to_string(kMaxElements) + "個まで"); break; }
		Element e;
		if (read_element(v, where, rd, &e)) def.elements.push_back(std::move(e));
	}
	*out = std::move(def);
	r.ok = true;
	return r;
}

std::string save_flare(const FlareDef& def) {
	Value root = Value::object();
	root.set("schema", kSchemaVersion);
	root.set("name", def.name);
	if (!def.tags.empty()) {
		Value tags = Value::array();
		for (const std::string& t : def.tags) tags.push(t);
		root.set("tags", std::move(tags));
	}
	if (std::any_of(def.knob_names.begin(), def.knob_names.end(), [](const std::string& s) { return !s.empty(); })) {
		Value names = Value::array();
		for (const std::string& s : def.knob_names) names.push(s);
		root.set("knob_names", std::move(names));
	}
	Value global = Value::object();
	for (const auto& d : global_fields()) global.set(d.key, static_cast<double>(def.global.*(d.field)));
	if (!def.global.links.empty()) global.set("links", links_value(def.global.links));
	root.set("global", std::move(global));
	Value list = Value::array();
	const Element base; // 初期値のままの項目は書かない(データを短くする)
	for (const Element& e : def.elements) {
		const TypeDesc& desc = type_desc(e.type);
		Value v = Value::object();
		v.set("type", desc.key);
		v.set("name", e.name);
		if (!e.group.empty()) v.set("group", e.group);
		if (!e.visible) v.set("visible", false);
		if (e.solo) v.set("solo", true);
		if (e.locked) v.set("locked", true);
		if (e.blend == BlendMode::Screen) v.set("blend", "screen");
		for (const auto& d : common_fields()) {
			// 明るさと大きさは、種類ごとに初期値が違うので必ず書く
			const bool always = d.field == &Element::brightness || d.field == &Element::size;
			if (always || e.*(d.field) != base.*(d.field)) v.set(d.key, static_cast<double>(e.*(d.field)));
		}
		auto pair = [&v](const char* key, const std::array<float, 2>& a, const std::array<float, 2>& def_value) {
			if (a == def_value) return;
			Value p = Value::array();
			p.push(static_cast<double>(a[0]));
			p.push(static_cast<double>(a[1]));
			v.set(key, std::move(p));
		};
		if (e.align) v.set("align", true);
		pair("offset", e.offset, base.offset);
		pair("move", e.move, base.move);
		if (!e.follow_brightness) v.set("follow_brightness", false);
		if (!e.follow_scale) v.set("follow_scale", false);
		if (!e.follow_color) v.set("follow_color", false);
		if (!e.file.empty()) v.set("file", e.file);
		v.set("seed", static_cast<double>(e.seed));
		Value grad = Value::array();
		for (const ColorStop& s : e.gradient) {
			Value stop = Value::array();
			stop.push(static_cast<double>(s.pos));
			stop.push(color_text(s.rgb));
			grad.push(std::move(stop));
		}
		v.set("gradient", std::move(grad));
		Value params = Value::object();
		for (size_t i = 0; i < desc.params.size(); i++) params.set(desc.params[i].key, static_cast<double>(e.params[i]));
		v.set("params", std::move(params));
		if (e.trigger.type != TriggerType::None) {
			const Trigger& t = e.trigger;
			Value trigger = Value::object();
			trigger.set("type", trigger_desc(t.type).key);
			if (t.by_light) trigger.set("from", "light");
			if (t.invert) trigger.set("invert", true);
			for (const auto& d : trigger_fields()) if (t.*(d.field) != base.trigger.*(d.field)) trigger.set(d.key, static_cast<double>(t.*(d.field)));
			if (t.color != base.trigger.color) trigger.set("color", color_text(t.color));
			v.set("trigger", std::move(trigger));
		}
		if (!e.links.empty()) v.set("links", links_value(e.links));
		list.push(std::move(v));
	}
	root.set("elements", std::move(list));
	return root.dump();
}

} // namespace flare
