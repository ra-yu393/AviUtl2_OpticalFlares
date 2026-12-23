#include "lens.h"
#include "animate.h"

#include <algorithm>
#include <cmath>

namespace flare::lens {

namespace {

constexpr float kSensor = 24.0f;       // センサーの短い辺(mm)
constexpr float kMinRadius = 0.006f;   // 収差があるので、像はこれより小さくならない(1 = 画面の短い辺)
constexpr float kMaxRadius = 4.0f;     // これより大きい像は、薄く広がって見えない
constexpr float kMaxPosition = 6.0f;
constexpr float kMaxRim = 6.0f;        // 縁の影の大きさの上限(像の半径 = 1)。solve を参照
constexpr float kTiny = 1e-6f;

// 光線の高さ y と、角度 × 屈折率 nu を、入る光の高さ y0 と角度 t から求める行列:
// y = a y0 + b t、nu = c y0 + d t
struct Ray {
	float a = 1, b = 0, c = 0, d = 1;
	void refract(float power) { c -= a * power; d -= b * power; }
	void go(float reduced) { a += c * reduced; b += d * reduced; } // reduced = 距離 / 屈折率
};

// 色ごとの屈折率。band は -1(赤)・0(緑)・1(青)
float index_of(const Surface& s, float band) {
	if (!(s.abbe > 0)) return s.index;
	return s.index + (s.index - 1.0f) / s.abbe * (band > 0 ? 0.7f : -0.3f) * std::fabs(band);
}

float curvature(const Surface& s) { return s.radius != 0 ? 1.0f / s.radius : 0.0f; }

// 光が通る面と絞りを、通る順に渡す。
// 奥の面 far_side と手前の面 near_side で1回ずつはね返る。far_side < 0 なら、はね返らない
// at(k, ray, z の向き) の k は面の番号、kStop は絞り、kImage はセンサー
constexpr int kStop = -1, kImage = -2;
template <class F> void walk(const Lens& lens, float back, float band, int near_side, int far_side, const F& at) {
	const auto& s = lens.surfaces;
	const int n = static_cast<int>(s.size());
	const auto before = [&](int k) { return k > 0 ? index_of(s[static_cast<size_t>(k - 1)], band) : 1.0f; };
	const auto after = [&](int k) { return index_of(s[static_cast<size_t>(k)], band); };
	Ray r;
	// 面 k のうしろのすき間を進む。絞りはすき間の真ん中にある
	const auto gap = [&](int k) {
		const float g = s[static_cast<size_t>(k)].gap / after(k);
		if (k != lens.stop) { r.go(g); return; }
		r.go(g * 0.5f);
		at(kStop, r);
		r.go(g * 0.5f);
	};
	const auto refract = [&](int k) { r.refract((after(k) - before(k)) * curvature(s[static_cast<size_t>(k)])); };
	const int turn = far_side < 0 ? n : far_side;
	for (int k = 0; k < turn; k++) {
		at(k, r);
		refract(k);
		if (k + 1 < n) gap(k);
	}
	if (far_side >= 0) {
		at(far_side, r);
		r.refract(-2.0f * before(far_side) * curvature(s[static_cast<size_t>(far_side)]));
		for (int k = far_side - 1; k > near_side; k--) {
			gap(k);
			at(k, r);
			refract(k);
		}
		gap(near_side);
		at(near_side, r);
		r.refract(2.0f * after(near_side) * curvature(s[static_cast<size_t>(near_side)]));
		for (int k = near_side + 1; k < n; k++) {
			gap(k - 1);
			at(k, r);
			refract(k);
		}
	}
	r.go(back);
	at(kImage, r);
}

struct Main {
	float stop_a = 1, stop_b = 0; // 絞りの位置
	float chief = 1;              // 画面の中心から像までの距離 / 角度
};
Main main_path(const Lens& lens, float back) {
	Main m;
	walk(lens, back, 0, -1, -1, [&](int k, const Ray& r) {
		if (k == kStop) { m.stop_a = r.a; m.stop_b = r.b; }
		if (k == kImage) m.chief = r.b - r.a * m.stop_b / m.stop_a;
	});
	return m;
}

// 焦点距離を 1 にそろえて、最後の面からセンサーまでと、レンズの縁の大きさを決める
Lens finish(Lens lens) {
	lens.surfaces.back().index = 1;
	lens.surfaces.back().abbe = 0;
	Ray out;
	walk(lens, 0, 0, -1, -1, [&](int k, const Ray& r) { if (k == kImage) out = r; });
	const float focal = -1.0f / out.c;
	for (Surface& s : lens.surfaces) { s.radius /= focal; s.gap /= focal; }
	lens.back = -out.a / out.c / focal;

	// 縁は、開放の F 値の光と、画面の端の光がだいたい通る大きさ
	const Main m = main_path(lens, lens.back);
	const float entrance = 0.5f / lens.widest, field = 21.6f / lens.focal;
	lens.rims.assign(lens.surfaces.size(), 0);
	walk(lens, lens.back, 0, -1, -1, [&](int k, const Ray& r) {
		if (k < 0) return;
		const float chief = (r.b - r.a * m.stop_b / m.stop_a) * field;
		lens.rims[static_cast<size_t>(k)] = std::fabs(r.a) * entrance + 0.6f * std::fabs(chief);
	});
	// ガラスの表と裏は同じ大きさにする
	for (int pass = 0; pass < 2; pass++) {
		for (size_t k = 0; k + 1 < lens.surfaces.size(); k++) {
			if (lens.surfaces[k].index > 1.0f) lens.rims[k] = lens.rims[k + 1] = std::max(lens.rims[k], lens.rims[k + 1]);
		}
	}
	return lens;
}

float focus_back(const Lens& lens, float focus) { return lens.back + std::clamp(focus, 0.0f, 1.0f) * 0.15f; }

// 面の反射率(赤・緑・青)。空気との境の面には、反射を減らすコーティングがある。
// コーティングは弱める色が決まっていて、残った色がゴーストの色になる
Vec3 reflectance(const Lens& lens, int k, const Settings& set) {
	const auto& s = lens.surfaces;
	const float n1 = k > 0 ? s[static_cast<size_t>(k - 1)].index : 1.0f, n2 = s[static_cast<size_t>(k)].index;
	const float bare = (n1 - n2) / (n1 + n2) * ((n1 - n2) / (n1 + n2));
	if (n1 > 1.0f && n2 > 1.0f) return { bare, bare, bare }; // 貼り合わせた面
	const float glass = std::max(n1, n2), film = 1.38f;
	const float a = (1.0f - film) / (1.0f + film), b = (film - glass) / (film + glass);
	const float wave[3] = { 620, 540, 455 };
	const auto n = static_cast<uint32_t>(k);
	const float house = random01(set.seed, 0, 3); // 1本のレンズでは、似た色のコーティングが多い
	const float shift = house + (random01(set.seed, n, 2) - house) * 0.65f;
	const bool layers = random01(set.seed, n, 1) < 0.22f;
	Vec3 r{};
	for (size_t i = 0; i < 3; i++) {
		float c;
		if (layers) {
			// 何層も重ねたもの: 赤と青を弱めて、緑から水色が残る
			const float x = (wave[i] - (500.0f + 60.0f * shift)) / 65.0f;
			c = bare * (0.06f + 0.16f * std::exp(-x * x));
		} else {
			// 1層: いちばん弱める色が 400〜700nm のどれか
			const float cs = std::cos(3.14159265f * (400.0f + 300.0f * shift * shift) / wave[i]);
			c = (a * a + b * b + 2 * a * b * cs) / (1 + a * a * b * b + 2 * a * b * cs);
		}
		r[i] = bare * std::pow(std::max(c / bare, 0.08f), std::clamp(set.coating, 0.0f, 1.0f));
	}
	return r;
}

// 半径 1 の円のうち、中心が d だけ離れた半径 r の円に入る面積の割合
float shared_area(float d, float r) {
	if (d >= 1 + r) return 0;
	if (d <= std::fabs(1 - r)) return std::min(r * r, 1.0f);
	const float a = std::acos(std::clamp((d * d + 1 - r * r) / (2 * d), -1.0f, 1.0f)), b = std::acos(std::clamp((d * d + r * r - 1) / (2 * d * r), -1.0f, 1.0f));
	return std::clamp((a - std::sin(a) * std::cos(a) + r * r * (b - std::sin(b) * std::cos(b))) / 3.14159265f, 0.0f, 1.0f);
}

} // namespace

const std::vector<Lens>& lenses() {
	// 半径・厚み・屈折率は、それぞれの形の特徴が出るように決めた自作の値
	static const std::vector<Lens> list = [] {
		std::vector<Lens> v;
		v.push_back(finish({ "標準レンズ", 50, 1.8f, 4, {
			{ 1.2f, 0.1f, 1.77f, 49 }, { 2.55f, 0.29f, 1, 0 },
			{ 1.67f, 0.19f, 1.69f, 55 }, { 9.22f, 0.043f, 1.67f, 32 }, { 1.1f, 0.28f, 1, 0 },
			{ -6.84f, 0.0087f, 1.7f, 30 }, { 3.72f, 0.09f, 1.76f, 49 }, { -1.21f, 0.011f, 1, 0 },
			{ 3.89f, 0.23f, 1.78f, 47 }, { -1.8f, 0, 1, 0 },
		}, {} }));
		v.push_back(finish({ "広角レンズ", 24, 2.8f, 7, {
			{ 1.83f, 0.0096f, 1.62f, 60 }, { 0.589f, 0.43f, 1, 0 },
			{ 2.56f, 0.097f, 1.59f, 61 }, { 0.719f, 0.43f, 1, 0 },
			{ 1.45f, 0.14f, 1.74f, 33 }, { -5.33f, 0.038f, 1, 0 },
			{ 1.75f, 0.27f, 1.62f, 58 }, { -2.34f, 0.37f, 1, 0 },
			{ -1.12f, 0.016f, 1.8f, 25 }, { 12.2f, 0.21f, 1, 0 },
			{ -6.23f, 0.26f, 1.7f, 55 }, { -1.34f, 0.16f, 1, 0 },
			{ 5.26f, 0.12f, 1.65f, 58 }, { -3.1f, 0, 1, 0 },
		}, {} }));
		v.push_back(finish({ "望遠レンズ", 135, 2.8f, 6, {
			{ 1.31f, 0.29f, 1.5f, 81 }, { -10, 0.089f, 1, 0 },
			{ 1.24f, 0.12f, 1.5f, 81 }, { 8.55f, 0.062f, 1.72f, 29 }, { 1.41f, 0.29f, 1, 0 },
			{ 8, 0.09f, 1.62f, 58 }, { 0.744f, 0.26f, 1, 0 },
			{ 0.814f, 0.19f, 1.8f, 25 }, { 6.82f, 0.27f, 1.59f, 61 }, { -1.08f, 0.01f, 1, 0 },
			{ 11.2f, 0.17f, 1.72f, 50 }, { -2.44f, 0, 1, 0 },
		}, {} }));
		v.push_back(finish({ "ズームレンズ", 40, 2.8f, 12, {
			{ 4.48f, 0.0095f, 1.85f, 24 }, { 3.42f, 0.028f, 1.73f, 54 }, { 5.38f, 0.008f, 1, 0 },
			{ 1.24f, 0.23f, 1.73f, 54 }, { 2.48f, 0.029f, 1, 0 },
			{ 3.9f, 0.013f, 1.8f, 46 }, { 0.587f, 0.11f, 1, 0 },
			{ -0.907f, 0.043f, 1.62f, 63 }, { 0.727f, 0.026f, 1, 0 },
			{ 0.653f, 0.087f, 1.85f, 24 }, { -12.5f, 0.026f, 1.8f, 46 }, { 2.96f, 0.15f, 1, 0 },
			{ 0, 0.078f, 1, 0 },
			{ 0.817f, 0.14f, 1.62f, 63 }, { -3.07f, 0.008f, 1, 0 },
			{ 0.693f, 0.12f, 1.5f, 81 }, { -1.48f, 0.0084f, 1.85f, 24 }, { -2.05f, 0.097f, 1, 0 },
			{ -6.49f, 0.012f, 1.8f, 35 }, { 0.677f, 0.067f, 1, 0 },
			{ 1.41f, 0.22f, 1.5f, 81 }, { -0.833f, 0, 1, 0 },
		}, {} }));
		v.push_back(finish({ "オールドレンズ", 50, 3.5f, 3, {
			{ 0.885f, 0.14f, 1.61f, 57 }, { 2.97f, 0.13f, 1, 0 },
			{ -1.47f, 0.22f, 1.62f, 36 }, { 5.51f, 0.95f, 1, 0 },
			{ 0.573f, 0.3f, 1.61f, 57 }, { -4.61f, 0, 1, 0 },
		}, {} }));
		return v;
	}();
	return list;
}

const Lens& lens_of(int index) { return lenses()[static_cast<size_t>(std::clamp(index, 0, kLensCount - 1))]; }

const char* lens_labels() {
	static const std::string text = [] {
		std::string t;
		for (const Lens& l : lenses()) t += std::string(l.label) + '\0';
		return t;
	}();
	return text.c_str();
}

float stop_radius(const Settings& s) {
	const Lens& lens = lens_of(s.lens);
	return std::fabs(main_path(lens, focus_back(lens, s.focus)).stop_a) * 0.5f / std::max(s.stop, lens.widest);
}

std::vector<Ghost> solve(const Settings& set) {
	const Lens& lens = lens_of(set.lens);
	const float back = focus_back(lens, set.focus);
	const Main main = main_path(lens, back);
	const float unit = kSensor / lens.focal; // 画面の短い辺(焦点距離 = 1)
	const float stop = stop_radius(set);
	const float angle = set.field * unit / main.chief;
	const int n = static_cast<int>(lens.surfaces.size());

	std::vector<Vec3> mirror;
	for (int k = 0; k < n; k++) mirror.push_back(reflectance(lens, k, set));

	struct Edge { float a, b, radius; bool stop; };
	std::vector<Edge> edges; // 光が通る縁と絞り。image を呼ぶたびに入れ直す
	const auto image = [&](int near_side, int far_side, float band) {
		edges.clear();
		Ray out;
		walk(lens, back, band, near_side, far_side, [&](int k, const Ray& r) {
			if (k == kImage) out = r;
			else if (std::fabs(r.a) > kTiny) edges.push_back({ r.a, r.b, k == kStop ? stop : lens.rims[static_cast<size_t>(k)], k == kStop });
		});
		return out;
	};
	// 絞りを3回通る光では、いちばん小さく写るところが像の形になる
	const auto shape = [&] {
		const Edge* best = nullptr;
		for (const Edge& e : edges) if (e.stop && (!best || e.radius / std::fabs(e.a) < best->radius / std::fabs(best->a))) best = &e;
		return best ? *best : Edge{ 1, 0, 0, true };
	};

	std::vector<Ghost> list;
	for (int j = 1; j < n; j++) {
		for (int i = 0; i < j; i++) {
			const Ray out = image(i, j, 0);
			const Edge s = shape();
			if (!(s.radius > 0)) continue;
			Ghost g;
			g.first = j;
			g.second = i;
			g.position = (out.b - out.a * s.b / s.a) / main.chief;
			const float exact = std::fabs(out.a / s.a) * s.radius / unit;
			g.radius = std::sqrt(exact * exact + kMinRadius * kMinRadius);
			if (g.radius > kMaxRadius || std::fabs(g.position) > kMaxPosition) continue;

			// 明るさは、2回の反射率 / 像の面積
			const Vec3 &p = mirror[static_cast<size_t>(j)], &q = mirror[static_cast<size_t>(i)];
			for (size_t k = 0; k < 3; k++) g.tint[k] = p[k] * q[k];
			const float top = std::max({ g.tint[0], g.tint[1], g.tint[2] });
			if (!(top > 0)) continue;
			for (float& c : g.tint) c /= top;
			// 青や赤だけの像は暗く見えるので、目に見える明るさを半分ほどそろえる
			const float seen = 0.3f * g.tint[0] + 0.55f * g.tint[1] + 0.15f * g.tint[2];
			g.gain = top * s.radius * s.radius / (g.radius * g.radius) / (0.3f + 0.7f * seen);
			list.push_back(g);
		}
	}
	// 大きい像も選ばれるように、明るさ × 大きさで選ぶ。
	// 光源の位置では変わらないので、動かしても像が入れ替わらない
	const auto weight = [](const Ghost& g) { return g.gain * g.radius; };
	std::stable_sort(list.begin(), list.end(), [&](const Ghost& a, const Ghost& b) { return weight(a) > weight(b); });
	if (list.size() > static_cast<size_t>(std::max(set.count, 1))) list.resize(static_cast<size_t>(std::max(set.count, 1)));
	float top = 0;
	for (const Ghost& g : list) top = std::max(top, g.gain);
	const float power = 1.0f - std::clamp(set.even, 0.0f, 1.0f);

	for (Ghost& g : list) {
		g.gain = std::pow(g.gain / top, power);
		const auto size = [&](float band) { const Ray o = image(g.second, g.first, band); return std::fabs(o.a / shape().a); };
		const float red = size(-1), blue = size(1);
		g.dispersion = std::min(std::fabs(blue - red) / std::max(std::max(blue, red), kTiny) * 4.0f, 1.0f);

		// 縁の影。残る面積がいちばん小さくなるものだけを使う(光源が動いて縁が入れ替わっても、面積は飛ばない)
		if (!(set.vignette > 0)) continue;
		const Ray out = image(g.second, g.first, 0);
		const Edge s = shape();
		const float center = out.b - out.a * s.b / s.a, scale = 1.0f / (unit * g.radius);
		float left = 1;
		for (const Edge& e : edges) {
			if (e.stop) continue;
			float c = (out.b - out.a * e.b / e.a - center) * angle * scale * set.vignette;
			float r = std::fabs(out.a / e.a) * e.radius * scale / set.vignette;
			// 影が像よりずっと大きいと、光源が数ピクセル動いただけで像がまるごと消えて、ちらついて見える。
			// 半分欠ける場所は変えずに、欠け始めてから消えるまでを長くする
			if (r > kMaxRim) { c *= kMaxRim / r; r = kMaxRim; }
			const float area = shared_area(std::fabs(c), r);
			if (area >= left) continue;
			left = area;
			g.clip_center = c;
			g.clip_radius = std::max(r, 1e-3f);
		}
		if (!(left > 0)) g.gain = 0; // まるごと影に入る
	}
	list.erase(std::remove_if(list.begin(), list.end(), [](const Ghost& g) { return !(g.gain > 0); }), list.end());
	return list;
}

Settings settings_of(const Element& e, float field) {
	Settings s;
	s.lens = static_cast<int>(e.params[lens_ghosts::Lens]);
	s.count = static_cast<int>(e.params[lens_ghosts::Count]);
	s.stop = e.params[lens_ghosts::Stop];
	s.focus = e.params[lens_ghosts::Focus];
	s.coating = e.params[lens_ghosts::Coating];
	s.even = e.params[lens_ghosts::Even];
	s.vignette = e.params[lens_ghosts::Vignette];
	s.seed = e.seed;
	s.field = field;
	return s;
}

std::vector<ColorStop> ghost_gradient(const Element& e, const Ghost& g) {
	std::vector<ColorStop> list = e.gradient;
	for (ColorStop& c : list)
		for (size_t k = 0; k < 3; k++) c.rgb[k] = linear_to_srgb(srgb_to_linear(c.rgb[k]) * g.tint[k]);
	return list;
}

std::vector<Element> split(const Element& e) {
	Settings set = settings_of(e, 0);
	set.vignette = 0;
	std::vector<Element> list;
	for (const Ghost& g : solve(set)) {
		Element it = e;
		it.type = ElementType::Iris;
		it.name = "Ghost " + std::to_string(list.size() + 1);
		it.params.fill(0);
		std::copy_n(e.params.begin(), static_cast<size_t>(iris::Own), it.params.begin());
		it.position = e.position + ghost_axis(e, g);
		it.size = e.size * g.radius * 2;
		it.brightness = e.brightness * g.gain;
		it.chroma = e.chroma * ghost_chroma(g);
		it.seed = (e.seed + static_cast<uint32_t>(list.size()) * 7919u) % static_cast<uint32_t>(kMaxSeed);
		it.gradient = ghost_gradient(e, g);
		// つまみのつなぎも、上と同じ割合に直す。ゴーストの並びの項目は Iris に無いので外す
		it.links.clear();
		for (KnobLink l : e.links) {
			const Slot s = find_slot(it, l.item);
			if (!s.value) continue;
			if (l.item == "position") l.to += ghost_axis(e, g);
			else if (l.item == "size") l.to *= g.radius * 2;
			else if (l.item == "brightness") l.to *= g.gain;
			else if (l.item == "chroma") l.to *= ghost_chroma(g);
			l.to = std::clamp(l.to, s.min, s.max);
			it.links.push_back(std::move(l));
		}
		list.push_back(std::move(it));
	}
	return list;
}

std::vector<PathPoint> trace(const Settings& set, float field, float h, const Ghost* ghost) {
	const Lens& lens = lens_of(set.lens);
	const float back = focus_back(lens, set.focus);
	const Main main = main_path(lens, back);
	const float angle = field * (kSensor / lens.focal) / main.chief;
	const float y0 = h * 0.5f / std::max(set.stop, lens.widest) - main.stop_b / main.stop_a * angle;
	std::vector<float> z{ 0 };
	for (const Surface& s : lens.surfaces) z.push_back(z.back() + s.gap);
	const float end = z[lens.surfaces.size() - 1] + back;
	std::vector<PathPoint> path{ { -0.3f, y0 - 0.3f * angle } };
	walk(lens, back, 0, ghost ? ghost->second : -1, ghost ? ghost->first : -1, [&](int k, const Ray& r) {
		if (k == kStop) return;
		const float y = r.a * y0 + r.b * angle;
		const float bend = k >= 0 ? curvature(lens.surfaces[static_cast<size_t>(k)]) * y * y * 0.5f : 0.0f;
		path.push_back({ (k == kImage ? end : z[static_cast<size_t>(k)]) + bend, y });
	});
	return path;
}

} // namespace flare::lens
