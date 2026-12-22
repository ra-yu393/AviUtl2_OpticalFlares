#include "model.h"
#include "json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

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
			{ "arc", "角度の範囲", 360.0f, 0.0f, 360.0f },
			{ "arc_feather", "角度のぼかし", 40.0f, 0.0f, 180.0f },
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
	for (size_t i = 0; i < d.params.size(); i++) e.params[i] = d.params[i].def;
	return e;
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
		else if (key == "name") rd.text(val, w, &e.name);
		else if (key == "visible") rd.boolean(val, w, &e.visible);
		else if (key == "solo") rd.boolean(val, w, &e.solo);
		else if (key == "locked") rd.boolean(val, w, &e.locked);
		else if (key == "brightness") rd.number(val, w, 0, 1000, &e.brightness);
		else if (key == "size") rd.number(val, w, 0, 20, &e.size);
		else if (key == "aspect") rd.number(val, w, 0.01f, 100, &e.aspect);
		else if (key == "rotation") rd.number(val, w, -36000, 36000, &e.rotation);
		else if (key == "align") rd.boolean(val, w, &e.align);
		else if (key == "chroma") rd.number(val, w, 0, 1, &e.chroma);
		else if (key == "position") rd.number(val, w, -20, 20, &e.position);
		else if (key == "offset") rd.pair(val, w, -20, 20, &e.offset);
		else if (key == "move") rd.pair(val, w, -20, 20, &e.move);
		else if (key == "gradient") read_gradient(val, w, rd, &e.gradient);
		else if (key == "seed") {
			float s = 1;
			rd.number(val, w, 0, 999999, &s);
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
	Value list = Value::array();
	for (const Element& e : def.elements) {
		const TypeDesc& desc = type_desc(e.type);
		Value v = Value::object();
		v.set("type", desc.key);
		v.set("name", e.name);
		if (!e.visible) v.set("visible", false);
		if (e.solo) v.set("solo", true);
		if (e.locked) v.set("locked", true);
		if (e.blend == BlendMode::Screen) v.set("blend", "screen");
		v.set("brightness", static_cast<double>(e.brightness));
		v.set("size", static_cast<double>(e.size));
		v.set("aspect", static_cast<double>(e.aspect));
		v.set("rotation", static_cast<double>(e.rotation));
		v.set("align", e.align);
		v.set("chroma", static_cast<double>(e.chroma));
		v.set("position", static_cast<double>(e.position));
		auto pair = [](const std::array<float, 2>& a) {
			Value p = Value::array();
			p.push(static_cast<double>(a[0]));
			p.push(static_cast<double>(a[1]));
			return p;
		};
		v.set("offset", pair(e.offset));
		v.set("move", pair(e.move));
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
		list.push(std::move(v));
	}
	root.set("elements", std::move(list));
	return root.dump();
}

} // namespace flare
