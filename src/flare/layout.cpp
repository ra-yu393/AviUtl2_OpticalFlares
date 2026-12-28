#include "layout.h"
#include "animate.h"
#include "lens.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kGaussExtent = 2.5f; // shaders.h の GAUSS_EXTENT と同じ。ガウスはここで 0 になる
constexpr float kMinDisc = 3.0f;    // 円い模様(Hoop・Shimmer・Caustic)の半径の下限(ピクセル)
constexpr float kMinSigma = 0.75f;   // これより細い線は、太さをここで止めて、その分だけ暗くする(ちらつき防止)

// 0→1 の虹色。平均の明るさがほぼ 1 になる。shaders.h の rainbow と同じ
Vec3 rainbow(float x) {
	const float center[3] = { 0.85f, 0.5f, 0.15f };
	Vec3 c{};
	for (size_t k = 0; k < 3; k++) {
		const float w = std::max(0.0f, 1.0f - std::fabs(x - center[k]) / 0.45f);
		c[k] = 2.4f * w * w * (3.0f - 2.0f * w);
	}
	return c;
}

// 色収差は少しずつずらした8枚を重ねるので、ふちがそのずれより鋭いと縞に見える。これより鋭くしない
constexpr float kChromaStep = 0.3f;

// トリガーと、登場・退場による変化
struct Boost {
	float brightness = 1, size = 1, stretch = 1, turn = 0; // turn はラジアン
	Vec3 color{ 1, 1, 1 };
};

struct Builder {
	const FrameParams& f;
	const Global& global;
	const std::vector<MediaInfo>& media;
	const ColorSetup& color;
	float width, height;
	std::vector<Instance>* out; // 画面にかかるものだけを入れる
	std::vector<Piece>* pieces; // あれば out の代わりに、すべてを番号付きで入れる
	float margin_x, margin_y; // 画面の外に足して描く幅
	float list = 0, light = 0; // 登場と退場の順番: 要素の一覧と光源の中での場所(0〜1)
	uint64_t owner = 0;        // 光源と要素の番号(Piece::id の上のほう)
	mutable uint32_t piece = 0; // 要素の中での番号

	Vec3 tint_linear{};

	// 進行で滑らかに変わる乱数。進行が 0 なら random01 と同じ値
	float animated(const Element& e, uint32_t index, uint32_t salt) const {
		// 番号ごとに変わる時刻をずらして、全部が同時に入れ替わらないようにする。
		// ずらしすぎると最初の区間が短くなって急に変わるので、0.6 までにする
		const float phase = random01(e.seed, index, salt + 100) * 0.6f;
		const float evo = f.evolution * e.speed;
		if (evo == 0) return random01(e.seed, index, salt);
		const float t = evo + phase, cell = std::floor(t), x = t - cell;
		const auto value = [&](float c) {
			const auto n = static_cast<int64_t>(c);
			return n == 0 ? random01(e.seed, index, salt) : random01(e.seed ^ static_cast<uint32_t>(n * 7919), index, salt + 200);
		};
		const float a = value(cell), b = value(cell + 1);
		// 進行 0 の近くでも値が飛ばないように、最初の区間は phase から始める
		const float from = cell == 0 ? phase : 0.0f, u = std::clamp((x - from) / (1.0f - from), 0.0f, 1.0f);
		return a + (b - a) * u * u * (3.0f - 2.0f * u);
	}

	Vec3 work(const std::array<float, 3>& srgb) const {
		return mul(color.srgb_to_work, { srgb_to_linear(srgb[0]), srgb_to_linear(srgb[1]), srgb_to_linear(srgb[2]) });
	}

	// 位置 (x, y) にある要素の変化
	Boost boost(const Element& e, float x, float y) const {
		Boost b = triggered(e, x, y);
		if (!f.entrance.active()) return b;
		// 光源からの距離は、中心をはさんだ反対側までを 1 とする
		const float reach = std::max(2 * std::hypot(f.center[0] - f.light[0], f.center[1] - f.light[1]), f.unit);
		const EntranceGain gain = entrance_gain(f.entrance, { std::min(std::hypot(x - f.light[0], y - f.light[1]) / reach, 1.0f), list, light });
		b.brightness *= gain.brightness;
		b.size *= gain.scale;
		return b;
	}
	Boost triggered(const Element& e, float x, float y) const {
		Boost b;
		const Trigger& t = e.trigger;
		if (t.type == TriggerType::None) return b;
		const TriggerSpace space{ width, height, f.unit, { f.light[0], f.light[1] }, { f.center[0], f.center[1] } };
		const float k = trigger_amount(t, x, y, space);
		if (!(k > 0)) return b;
		b.brightness += (t.brightness - 1) * k;
		b.size += (t.size - 1) * k;
		b.stretch += (t.stretch - 1) * k;
		b.turn = t.rotation * k * kPi / 180.0f;
		const Vec3 c = work(t.color);
		for (size_t i = 0; i < 3; i++) b.color[i] += (c[i] - 1) * k;
		return b;
	}

	// きらめきでの倍率。sensitivity は効きやすさ
	float twinkle(const Element& e, uint32_t index, float sensitivity = 1.0f) const {
		return f.twinkle > 0 ? 1.0f - std::min(f.twinkle * sensitivity, 1.0f) * twinkle_level(e.seed, index, f.twinkle_phase * e.speed) : 1.0f;
	}
	// シェーダーで模様を作る要素のきらめき
	void twinkle(const Element& e, Instance* s) const {
		if (!(f.twinkle > 0)) return;
		const TwinkleStep t = twinkle_step(f.twinkle_phase * e.speed);
		const auto key = [](int64_t cell) { return static_cast<float>(((cell % 1021) + 1021) % 1021) * 17.0f + 300.0f; };
		s->q[0] = std::min(f.twinkle, 1.0f);
		s->q[1] = t.mix;
		s->q[2] = key(t.cell);
		s->q[3] = key(t.cell + 1);
	}

	// 色・色収差・合成など、要素で共通のところ
	Instance base(const Element& e, float x, float y, Shape shape, const Boost& boost) const {
		Instance s{};
		s.pos[0] = x;
		s.pos[1] = y;
		s.dir[0] = 1;
		s.type = static_cast<float>(shape);
		s.media = -1;
		s.arc = e.arc >= 359.95f ? -1.0f : e.arc * kPi / 360.0f;
		s.arc_feather = std::max(e.arc_feather, 0.1f) * kPi / 180.0f;
		s.arc_rotation = std::remainder(e.arc_rotation, 360.0f) * kPi / 180.0f;
		s.spectrum = e.spectrum;
		s.chroma = e.chroma * 0.25f; // 1 で外側の色が ±25% ずれる
		s.screen = e.blend == BlendMode::Screen ? 1.0f : 0.0f;
		const size_t n = std::min(e.gradient.size(), kMaxStops);
		const float gain = e.brightness * boost.brightness * (e.follow_brightness ? f.brightness * global.brightness : 1.0f);
		for (size_t i = 0; i < kMaxStops; i++) {
			const ColorStop stop = n ? e.gradient[std::min(i, n - 1)] : ColorStop{};
			const Vec3 c = work(stop.rgb);
			const float l = color.luma[0] * c[0] + color.luma[1] * c[1] + color.luma[2] * c[2];
			for (size_t k = 0; k < 3; k++) s.color[i][k] = (e.follow_color ? (f.colorize ? l : c[k]) * tint_linear[k] : c[k]) * boost.color[k] * gain;
			s.color[i][3] = stop.pos;
		}
		return s;
	}

	// fine は、形のいちばん細かい所の大きさ(ピクセル)
	void push(Instance s, float gain = 1.0f, float fine = 1000.0f) const {
		if ((pieces ? pieces->size() : out->size()) >= kMaxInstances) return;
		// 色収差で外へ広がる分だけ四角形を広げる
		for (int k = 0; k < 2; k++) {
			s.lmin[k] *= 1.0f + s.chroma;
			s.lmax[k] *= 1.0f + s.chroma;
		}
		// ピクセルと同じくらい細かい形は、1ピクセルの中を何か所かで求めてちらつきを防ぐ(shaders.h の ps_element)
		if (s.media < 0 && family_of(s.type) <= Family::Pattern && fine < 6.0f) {
			s.media = fine < 2.0f ? -4.0f : -2.0f;
			for (int k = 0; k < 2; k++) {
				s.lmin[k] -= 1.0f;
				s.lmax[k] += 1.0f;
			}
		}
		// 画面にかからないものは描かない
		if (!pieces && !on_screen(s, width, height, margin_x, margin_y)) return;
		for (auto& c : s.color)
			for (int k = 0; k < 3; k++) c[k] *= gain;
		if (pieces) pieces->push_back({ owner | piece, s });
		else out->push_back(s);
	}

	// 光の線1本。two_sided なら中心から両側へ伸びる
	void ray(Instance s, float dx, float dy, float length, float sigma, float taper, float falloff, bool two_sided, float gain) const {
		if (!(length > 0.01f) || !(gain > 0)) return;
		if (length < 1.0f) { // 1ピクセルより短い線は、その分だけ暗くする
			gain *= length;
			length = 1.0f;
		}
		const float half = kGaussExtent * std::max(sigma, kMinSigma);
		s.arc = -1;
		s.dir[0] = dx;
		s.dir[1] = dy;
		s.lmin[0] = two_sided ? -length : -half; // 片側の線は、根元に丸い端を付ける
		s.lmax[0] = length;
		s.lmin[1] = -half;
		s.lmax[1] = half;
		s.p[0] = length;
		s.p[1] = sigma;
		s.p[2] = taper;
		s.p[3] = falloff;
		s.p[4] = two_sided ? 1.0f : 0.0f;
		s.p[5] = kMinSigma;
		push(s, gain, length / (1.0f + falloff));
	}

	// 円の範囲(arc)での明るさ。1本ずつ描く要素では、シェーダーの代わりにここで掛ける
	float arc_gain(const Instance& s, float angle) const {
		if (s.arc < 0) return 1;
		const float d = std::fabs(std::remainder(angle - s.arc_rotation, 2 * kPi));
		const float t = std::clamp((d - s.arc) / s.arc_feather + 0.5f, 0.0f, 1.0f);
		return 1.0f - t * t * (3.0f - 2.0f * t);
	}

	static void set_color_gain(Instance& s, const Vec3& c, float amount) {
		for (auto& stop : s.color)
			for (size_t k = 0; k < 3; k++) stop[k] *= 1.0f + (c[k] - 1.0f) * amount;
	}

	// 絞りの形(Iris・Polygon・MultiIris・LensGhosts・Orbs)。file があれば画像を代わりに描く
	void iris(const Element& e, Instance s, float hx, float hy, float ca, float sa, float gain, uint32_t index) const {
		const auto& p = e.params;
		s.dir[0] = ca;
		s.dir[1] = sa;
		const int m = find_media(media, e);
		if (m >= 0) {
			picture(e, s, m, hx, hy, gain);
			return;
		}
		const float px = std::min(hx, hy);
		if (!(px > 0.05f)) return;
		const float n = p[iris::Sides], inner = std::cos(kPi / n) * (1.0f - 0.8f * p[iris::Star]);
		const float fine = std::max(kMinSigma / std::max(px, kMinSigma), s.chroma * kChromaStep);
		const float soft = std::max(p[iris::Softness], fine);
		const float ext = 1.0f + soft;
		s.lmax[0] = hx * ext; s.lmax[1] = hy * ext;
		s.lmin[0] = -hx * ext; s.lmin[1] = -hy * ext;
		s.p[0] = hx; s.p[1] = hy;
		s.p[2] = n;
		s.p[3] = (1.0f - inner * std::cos(kPi / n)) / (inner * std::sin(kPi / n)); // 辺の傾き(shaders.h の iris)
		s.p[4] = p[iris::Roundness];
		s.p[5] = soft;
		s.p[6] = p[iris::Fill];
		s.p[7] = p[iris::Edge];
		s.p[8] = p[iris::Outline];
		s.p[9] = std::max(p[iris::OutlineWidth], fine);
		s.p[10] = p[iris::Texture];
		s.p[11] = random01(e.seed, index, 50) * 97.0f;
		push(s, gain, px * 0.5f);
	}

	void picture(const Element& e, Instance s, int m, float hx, float hy, float gain) const {
		const MediaInfo& info = media[static_cast<size_t>(m)];
		// 長い辺が size になる
		hx *= std::min(info.aspect, 1.0f);
		hy *= std::min(1.0f / info.aspect, 1.0f);
		s.type = static_cast<float>(Shape::Image);
		s.media = static_cast<float>(m);
		s.lmax[0] = hx; s.lmax[1] = hy;
		s.lmin[0] = -hx; s.lmin[1] = -hy;
		s.p[0] = hx; s.p[1] = hy;
		s.p[2] = e.type == ElementType::Image ? e.params[image::Black] : 0.0f;
		s.p[3] = info.linear ? 1.0f : 0.0f;
		s.q[0] = info.premultiplied ? 1.0f : 0.0f;
		push(s, gain);
	}

	// レンズの模様。レンズ(画面)に固定で、光の近くだけ見える
	void lens_texture(const Element& e, float x, float y, float angle, float unit, const Boost& boost) const {
		Instance s = base(e, width * 0.5f, height * 0.5f, Shape::LensTexture, boost);
		const auto& p = e.params;
		s.arc = -1;
		s.chroma = 0;
		s.lmax[0] = width * 0.5f + margin_x; s.lmax[1] = height * 0.5f + margin_y;
		s.lmin[0] = -s.lmax[0]; s.lmin[1] = -s.lmax[1];
		s.p[0] = x - width * 0.5f; s.p[1] = y - height * 0.5f;
		s.p[2] = std::max(p[lens_texture::Reach] * e.size * boost.size * unit, 1.0f); // size は光の届く範囲に効く
		s.p[7] = angle;
		s.q[3] = p[lens_texture::Falloff];
		const int m = find_media(media, e);
		if (m >= 0) {
			// 画面をちょうど覆う大きさが 1。回して足りなくなった所は、折り返して埋める
			const MediaInfo& info = media[static_cast<size_t>(m)];
			const float hy = std::max(height, width / info.aspect) * 0.5f * p[lens_texture::Scale];
			s.type = static_cast<float>(Shape::LensImage);
			s.media = static_cast<float>(m);
			s.p[3] = info.linear ? 1.0f : 0.0f;
			s.p[4] = hy * info.aspect; s.p[5] = hy;
			s.q[0] = info.premultiplied ? 1.0f : 0.0f;
		} else {
			s.p[3] = p[lens_texture::Scale] * f.unit;
			s.p[4] = p[lens_texture::Dust];
			s.p[5] = p[lens_texture::Scratch];
			s.p[6] = p[lens_texture::Smudge];
			s.p[9] = random01(e.seed, 0, 50) * 97.0f;
			s.q[0] = p[lens_texture::Fiber];
			s.q[1] = p[lens_texture::Rays];
		}
		push(s);
	}

	void element(const Element& e) const {
		piece = 0;
		const float vx = f.center[0] - f.light[0], vy = f.center[1] - f.light[1];
		const float unit = f.unit * (e.follow_scale ? f.scale * global.scale : 1.0f);
		const float axis = std::atan2(vy, vx);
		const auto place = [&](float t, float ox, float oy, float* x, float* y) {
			*x = f.light[0] + vx * t * e.move[0] + (e.offset[0] + ox) * unit;
			*y = f.light[1] + vy * t * e.move[1] + (e.offset[1] + oy) * unit;
		};
		float x, y;
		place(e.position, 0, 0, &x, &y);
		// たくさん並ぶ要素は、1つずつの位置で効かせる
		const bool pieces = e.type == ElementType::MultiIris || e.type == ElementType::LensGhosts || e.type == ElementType::Orbs;
		const Boost whole = pieces ? Boost{} : boost(e, x, y);
		float angle = (e.rotation + f.rotation) * kPi / 180.0f + whole.turn;
		if (e.align && (vx != 0 || vy != 0)) angle += axis;
		const float ca = std::cos(angle), sa = std::sin(angle);
		const float half = e.size * whole.size * unit * 0.5f;
		if (!(half > 0) || !(whole.brightness > 0)) return;
		// 縦横比は面積が変わらないように縦と横に分ける
		const float ax = std::sqrt(e.aspect * global.aspect * whole.stretch), ay = 1.0f / ax;
		const auto& p = e.params;
		// 要素の座標(縦横比を掛ける前)の角度を、画面上の向きと伸びにする
		const auto spoke = [&](float a, float* wx, float* wy) {
			const float lx = std::cos(a) * ax, ly = std::sin(a) * ay;
			const float k = std::sqrt(lx * lx + ly * ly);
			*wx = (lx * ca - ly * sa) / k;
			*wy = (lx * sa + ly * ca) / k;
			return k;
		};
		const auto random = [&](uint32_t n, uint32_t salt) { return random01(e.seed, n, salt); };
		// 円い形の共通の用意
		const auto disc = [&](Shape shape, float ext) {
			Instance s = base(e, x, y, shape, whole);
			s.dir[0] = ca; s.dir[1] = sa;
			// 数ピクセルより小さくなったら、大きさを止めて、その分だけ暗くする
			const float r = half * std::min(ax, ay), grow = std::max(kMinDisc / std::max(r, 1e-3f), 1.0f);
			for (auto& c : s.color)
				for (int k = 0; k < 3; k++) c[k] /= grow * grow;
			s.p[0] = half * ax * grow; s.p[1] = half * ay * grow;
			s.lmax[0] = s.p[0] * ext; s.lmax[1] = s.p[1] * ext;
			s.lmin[0] = -s.lmax[0]; s.lmin[1] = -s.lmax[1];
			return s;
		};
		const float evo = f.evolution * e.speed;

		switch (e.type) {
		case ElementType::Glow: {
			Instance s = base(e, x, y, Shape::Glow, whole);
			const float hx = half * ax, hy = half * ay;
			s.dir[0] = ca; s.dir[1] = sa;
			s.lmax[0] = hx; s.lmax[1] = hy;
			s.lmin[0] = -hx; s.lmin[1] = -hy;
			s.p[0] = hx; s.p[1] = hy;
			const float r = std::min(hx, hy), core = std::max(p[glow::Core], 0.7f / std::max(r, 0.7f));
			s.p[2] = core;
			s.p[3] = p[glow::Falloff];
			push(s, 1.0f, r < 32.0f ? core * r : 1000.0f);
			break;
		}
		case ElementType::Ring: {
			Instance s = base(e, x, y, Shape::Ring, whole);
			const float hx = half * ax, hy = half * ay;
			const float min_soft = std::max(kMinSigma / std::max(std::min(hx, hy), kMinSigma), s.chroma * kChromaStep);
			const float flat = p[ring::Thickness] * 0.5f;
			const float in = std::max(p[ring::SoftIn], min_soft), sout = std::max(p[ring::SoftOut], min_soft);
			const float ext = 1.0f + flat + sout * kGaussExtent;
			s.dir[0] = ca; s.dir[1] = sa;
			s.lmax[0] = hx * ext; s.lmax[1] = hy * ext;
			s.lmin[0] = -hx * ext; s.lmin[1] = -hy * ext;
			s.p[0] = hx; s.p[1] = hy;
			s.p[2] = flat; s.p[3] = in; s.p[4] = sout;
			push(s, 1.0f, std::min(hx, hy) * std::min(0.5f, 3.0f * std::min(in, sout)));
			break;
		}
		case ElementType::Glint: {
			const Instance s = base(e, x, y, Shape::Ray, whole);
			const int count = static_cast<int>(p[glint::Count]);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				const float jitter = (random01(e.seed, n, 1) - 0.5f) * p[glint::AngleRandom];
				const float a = (static_cast<float>(i) + jitter) / static_cast<float>(count) * 2.0f * kPi;
				float wx, wy;
				piece = n;
				const float length = half * spoke(a, &wx, &wy) * (1.0f - p[glint::LengthRandom] * animated(e, n, 2)) * twinkle(e, n, 0.6f);
				const float gain = (1.0f - p[glint::BrightRandom] * animated(e, n, 3)) * twinkle(e, n) * arc_gain(s, a);
				ray(s, wx, wy, length, p[glint::Thickness] * half, p[glint::Taper], p[glint::Falloff], false, gain);
			}
			break;
		}
		case ElementType::Streak: {
			const int count = static_cast<int>(p[streak::Count]);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				// 1本目は必ず中心を通す
				const float off = i == 0 ? 0.0f : (random01(e.seed, n, 1) * 2.0f - 1.0f) * p[streak::Spread] * half * ay;
				const float length = half * ax * (i == 0 ? 1.0f : 1.0f - p[streak::LengthRandom] * random01(e.seed, n, 2));
				const float gain = i == 0 ? 1.0f : 1.0f - p[streak::BrightRandom] * random01(e.seed, n, 3);
				const Instance s = base(e, x - off * sa, y + off * ca, Shape::Ray, whole);
				piece = n;
				ray(s, ca, sa, length, p[streak::Thickness] * half * ay, p[streak::Taper], p[streak::Falloff], true, gain);
			}
			break;
		}
		case ElementType::MultiGlint: {
			const int points = static_cast<int>(p[multi_glint::Points]), count = static_cast<int>(p[multi_glint::Count]);
			for (int j = 0; j < points; j++) {
				const auto n = static_cast<uint32_t>(j);
				// 円の中に一様に散らす。1つ目は中心
				const float r = j == 0 ? 0.0f : std::sqrt(random(n, 1)) * p[multi_glint::Spread] * half, a = random(n, 2) * 2 * kPi;
				const float lx = std::cos(a) * r * ax, ly = std::sin(a) * r * ay;
				Instance s = base(e, x + lx * ca - ly * sa, y + lx * sa + ly * ca, Shape::Ray, whole);
				set_color_gain(s, rainbow(random(n, 3)), p[multi_glint::HueRandom]);
				const float size = 0.25f * half * (j == 0 ? 1.0f : 1.0f - p[multi_glint::SizeRandom] * random(n, 4)) * twinkle(e, n, 0.6f);
				const float bright = (j == 0 ? 1.0f : 1.0f - p[multi_glint::BrightRandom] * animated(e, n, 5)) * twinkle(e, n) * arc_gain(s, a);
				for (int i = 0; i < count; i++) {
					const float ra = angle + static_cast<float>(i) / static_cast<float>(count) * 2 * kPi;
					const float length = size * (1.0f - p[multi_glint::LengthRandom] * random(n * 64 + static_cast<uint32_t>(i), 6));
					piece = n * 256 + static_cast<uint32_t>(i);
					ray(s, std::cos(ra), std::sin(ra), length, p[multi_glint::Thickness] * size, p[multi_glint::Taper], p[multi_glint::Falloff], false, bright);
				}
			}
			break;
		}
		case ElementType::Hoop: {
			Instance s = disc(Shape::Hoop, 1.0f + std::max(p[hoop::WidthOut], 0.01f));
			s.p[2] = std::max(p[hoop::WidthIn], 0.005f);
			s.p[3] = std::max(p[hoop::WidthOut], 0.005f);
			s.p[4] = p[hoop::Density];
			s.p[5] = p[hoop::Contrast];
			s.p[6] = p[hoop::LengthRandom];
			twinkle(e, &s);
			s.p[8] = evo;
			s.p[9] = random(0, 50) * 97.0f;
			s.p[10] = std::max(std::min(s.p[0], s.p[1]), 1.0f);
			push(s, 1.0f, s.p[10] * 0.125f);
			break;
		}
		case ElementType::Iris:
		case ElementType::Polygon:
			iris(e, base(e, x, y, Shape::Iris, whole), half * ax, half * ay, ca, sa, 1.0f, 0);
			break;
		case ElementType::MultiIris: {
			const int count = static_cast<int>(p[multi_iris::Count]);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				// 光軸に沿って、少し不ぞろいに並べる
				const float t = (static_cast<float>(i) + 0.2f + 0.6f * random(n, 1)) / static_cast<float>(count);
				const float side = (random(n, 2) - 0.5f) * p[multi_iris::Scatter];
				float ix, iy;
				place(e.position + (t - 0.5f) * p[multi_iris::Range], -std::sin(axis) * side, std::cos(axis) * side, &ix, &iy);
				const Boost b = boost(e, ix, iy);
				const float stretch = std::sqrt(b.stretch);
				Instance s = base(e, ix, iy, Shape::Iris, b);
				set_color_gain(s, rainbow(random(n, 3)), p[multi_iris::HueRandom]);
				const float k = (1.0f - p[multi_iris::SizeRandom] * random(n, 4)) * b.size;
				const float turn = angle + b.turn + p[multi_iris::RotationRandom] * random(n, 5) * 2 * kPi;
				piece = n;
				iris(e, s, half * ax * k * stretch, half * ay * k / stretch, std::cos(turn), std::sin(turn), 1.0f - p[multi_iris::BrightRandom] * random(n, 6), n);
			}
			break;
		}
		case ElementType::LensGhosts: {
			const float reach = std::sqrt(vx * vx + vy * vy);
			uint32_t n = 0;
			Element tinted = e;
			for (const lens::Ghost& g : lens::solve(lens::settings_of(e, reach / f.unit))) {
				float ix, iy;
				place(e.position + lens::ghost_axis(e, g), 0, 0, &ix, &iy);
				const Boost b = boost(e, ix, iy);
				const float stretch = std::sqrt(b.stretch), turn = angle + b.turn, radius = half * 2 * g.radius * b.size;
				tinted.gradient = lens::ghost_gradient(e, g);
				Instance s = base(tinted, ix, iy, Shape::Iris, b);
				s.chroma *= lens::ghost_chroma(g);
				piece = static_cast<uint32_t>(g.first * 256 + g.second); // 並びは光源の位置で変わるので、はね返る面で見分ける
				if (g.clip_radius > 0) {
					// 縁の影の中心を、回す前の要素の座標にする
					const float lx = -vx / reach * g.clip_center, ly = -vy / reach * g.clip_center, ct = std::cos(turn), st = std::sin(turn);
					s.q[0] = lx * ct + ly * st;
					s.q[1] = ly * ct - lx * st;
					s.q[2] = g.clip_radius;
				}
				iris(e, s, radius * ax * stretch, radius * ay / stretch, std::cos(turn), std::sin(turn), g.gain, n++);
			}
			break;
		}
		case ElementType::Orbs: {
			const int count = static_cast<int>(p[orbs::Count]);
			// レンズに固定: 玉は画面の中心を基準に置き、光が近いところだけ明るくなる
			const float lens = p[orbs::OnLens];
			const float ox = x + (width * 0.5f - x) * lens, oy = y + (height * 0.5f - y) * lens;
			const float reach = std::max(p[orbs::Reach] * unit, 1.0f);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				const float r = std::sqrt(random(n, 1)), a = random(n, 2) * 2 * kPi;
				const float lx = std::cos(a) * r * half * ax, ly = std::sin(a) * r * half * ay;
				const float px = ox + lx * ca - ly * sa, py = oy + lx * sa + ly * ca;
				const float d2 = ((px - x) * (px - x) + (py - y) * (py - y)) / (reach * reach);
				const float light = 1.0f / ((1.0f + d2) * (1.0f + d2));
				const Boost b = boost(e, px, py);
				const float stretch = std::sqrt(b.stretch), turn = angle + b.turn;
				Instance s = base(e, px, py, Shape::Iris, b);
				s.arc = -1;
				set_color_gain(s, rainbow(random(n, 3)), p[orbs::HueRandom]);
				const float size = p[orbs::OrbSize] * unit * 0.5f * (1.0f - p[orbs::SizeRandom] * random(n, 4)) * b.size;
				piece = n;
				iris(e, s, size * stretch, size / stretch, std::cos(turn), std::sin(turn), light * (1.0f - p[orbs::BrightRandom] * animated(e, n, 5)), n);
			}
			break;
		}
		case ElementType::Sparkle: {
			const int count = static_cast<int>(p[sparkle::Count]);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				const float a = random(n, 1) * 2 * kPi, inner = p[sparkle::Inner];
				const float r = inner + (1.0f - inner) * random(n, 2);
				float wx, wy;
				const float k = spoke(a, &wx, &wy) * half;
				Instance s = base(e, x + wx * k * r, y + wy * k * r, Shape::Ray, whole);
				// ばらつきは2乗して、強く光る粒を少なくする
				const float b = (1.0f - p[sparkle::BrightRandom] * animated(e, n, 3)) * twinkle(e, n);
				const float length = p[sparkle::Length] * half * (1.0f - p[sparkle::LengthRandom] * random(n, 4));
				piece = n;
				ray(s, wx, wy, length, p[sparkle::Thickness] * half, 1.0f, 1.0f, true, b * b * std::exp(-p[sparkle::Falloff] * r) * arc_gain(s, a));
			}
			break;
		}
		case ElementType::Shimmer: {
			Instance s = disc(Shape::Shimmer, 1.0f);
			s.p[2] = p[shimmer::Core];
			s.p[3] = p[shimmer::Falloff];
			s.p[4] = p[shimmer::Density];
			s.p[5] = p[shimmer::Contrast];
			s.p[6] = p[shimmer::Detail];
			s.p[7] = p[shimmer::LengthRandom];
			twinkle(e, &s);
			s.p[8] = evo;
			s.p[9] = random(0, 50) * 97.0f;
			s.p[10] = std::max(std::min(s.p[0], s.p[1]), 1.0f);
			push(s, 1.0f, s.p[10] * 0.125f);
			break;
		}
		case ElementType::SpikeBall: {
			const int count = static_cast<int>(p[spike_ball::Count]);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				const float a = random(n, 1) * 2 * kPi, inner = p[spike_ball::Inner];
				float wx, wy;
				const float k = spoke(a, &wx, &wy) * half;
				Instance s = base(e, x + wx * k * inner, y + wy * k * inner, Shape::Ray, whole);
				piece = n;
				const float length = k * (1.0f - inner) * (1.0f - p[spike_ball::LengthRandom] * animated(e, n, 2)) * twinkle(e, n, 0.6f);
				const float gain = (1.0f - p[spike_ball::BrightRandom] * animated(e, n, 3)) * twinkle(e, n) * arc_gain(s, a);
				ray(s, wx, wy, length, p[spike_ball::Thickness] * half, p[spike_ball::Taper], p[spike_ball::Falloff], false, gain);
			}
			break;
		}
		case ElementType::Caustic: {
			Instance s = disc(Shape::Caustic, 1.1f);
			s.p[2] = p[caustic::Curve];
			s.p[3] = p[caustic::Focus];
			s.p[4] = std::max(0.12f * (1.0f - p[caustic::Sharpness]) * (1.0f - p[caustic::Sharpness]), std::max(1.0f / std::max(std::min(s.p[0], s.p[1]), 1.0f), s.chroma * kChromaStep));
			s.p[5] = p[caustic::Spread];
			s.p[6] = p[caustic::Detail];
			s.p[8] = evo;
			s.p[9] = random(0, 50) * 97.0f;
			s.p[10] = std::max(std::min(s.p[0], s.p[1]), 1.0f);
			push(s, 1.0f, s.p[10] * 0.125f);
			break;
		}
		case ElementType::Stripe: {
			const int count = static_cast<int>(p[stripe::Count]);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				const float off = (static_cast<float>(i) - static_cast<float>(count - 1) * 0.5f) * p[stripe::Spacing] * half * ay;
				Instance s = base(e, x - off * sa, y + off * ca, Shape::Bar, whole);
				s.arc = -1;
				s.dir[0] = ca; s.dir[1] = sa;
				const float hy = p[stripe::Thickness] * half * ay * (1.0f - p[stripe::WidthRandom] * random(n, 1));
				const float drawn = std::max(hy, 1.0f); // 1ピクセルより細い線は、その分だけ暗くする
				piece = n;
				s.lmax[0] = s.p[0] = half * ax;
				s.lmax[1] = s.p[1] = drawn;
				s.lmin[0] = -s.lmax[0]; s.lmin[1] = -s.lmax[1];
				s.p[2] = std::max(p[stripe::SoftEnd], 1.0f / std::max(s.p[0], 1.0f));
				s.p[3] = std::max(p[stripe::SoftSide], 1.0f / drawn);
				push(s, hy / drawn * (1.0f - p[stripe::BrightRandom] * animated(e, n, 2)), drawn < 3.0f ? 3.0f : 1000.0f);
			}
			break;
		}
		case ElementType::LensTexture:
			lens_texture(e, x, y, angle, unit, whole);
			break;
		case ElementType::Image: {
			const int m = find_media(media, e);
			if (m < 0) break; // 読めない画像は描かない(理由は読み込みのときにログへ出す)
			Instance s = base(e, x, y, Shape::Image, whole);
			s.dir[0] = ca; s.dir[1] = sa;
			picture(e, s, m, half * ax, half * ay, 1.0f);
			break;
		}
		case ElementType::Count: break;
		}
	}
};

} // namespace

void media_timing(const Element& e, double* start, double* speed) {
	const bool image = e.type == ElementType::Image;
	*start = image ? e.params[image::Start] : 0.0;
	*speed = image ? e.params[image::Speed] : 1.0;
}

int find_media(const std::vector<MediaInfo>& media, const Element& e) {
	if (e.file.empty()) return -1;
	double start, speed;
	media_timing(e, &start, &speed);
	for (size_t i = 0; i < media.size(); i++) {
		if (media[i].file == e.file && media[i].start == start && media[i].speed == speed) return static_cast<int>(i);
	}
	return -1;
}

bool on_screen(const Instance& s, float width, float height, float margin_x, float margin_y) {
	const float cx = (s.lmin[0] + s.lmax[0]) * 0.5f, cy = (s.lmin[1] + s.lmax[1]) * 0.5f;
	const float hx = (s.lmax[0] - s.lmin[0]) * 0.5f, hy = (s.lmax[1] - s.lmin[1]) * 0.5f;
	const float x = s.pos[0] + cx * s.dir[0] - cy * s.dir[1], y = s.pos[1] + cx * s.dir[1] + cy * s.dir[0];
	const float bx = std::fabs(hx * s.dir[0]) + std::fabs(hy * s.dir[1]), by = std::fabs(hx * s.dir[1]) + std::fabs(hy * s.dir[0]);
	return hx > 0 && hy > 0 && x + bx >= -margin_x && y + by >= -margin_y && x - bx <= width + margin_x && y - by <= height + margin_y;
}

namespace {

// out か pieces のどちらかに入れる
void build(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media, std::vector<Instance>* out, std::vector<Piece>* pieces, float margin_x, float margin_y) {
	if (!(frame.brightness > 0) || !(frame.scale > 0) || !(frame.unit > 0)) return;
	const bool solo = std::any_of(def.elements.begin(), def.elements.end(), [](const Element& e) { return e.visible && e.solo; });
	const auto shown = [solo](const Element& e) { return e.visible && (!solo || e.solo) && e.brightness > 0; };
	const auto count = std::count_if(def.elements.begin(), def.elements.end(), shown);
	const auto draw = [&](const FrameParams& f, float light, size_t index) {
		Builder b{ f, def.global, media, color, static_cast<float>(width), static_cast<float>(height), out, pieces, margin_x, margin_y };
		b.tint_linear = b.work(f.tint);
		b.light = light;
		int n = 0;
		for (size_t i = 0; i < def.elements.size(); i++) {
			const Element& e = def.elements[i];
			if (!shown(e)) continue;
			b.owner = static_cast<uint64_t>(index) << 48 | static_cast<uint64_t>(i) << 32;
			b.list = count > 1 ? static_cast<float>(n++) / static_cast<float>(count - 1) : 0.0f;
			b.element(e);
		}
	};
	if (!frame.lights) { draw(frame, 0, 0); return; }
	FrameParams f = frame;
	f.lights.reset();
	const size_t lights = frame.lights->size();
	for (size_t i = 0; i < lights; i++) {
		const LightSource& l = (*frame.lights)[i];
		if (!(l.brightness > 0) || !(l.scale > 0) || !std::isfinite(l.x) || !std::isfinite(l.y)) continue;
		f.light[0] = l.x;
		f.light[1] = l.y;
		f.brightness = frame.brightness * l.brightness;
		f.scale = frame.scale * l.scale;
		for (size_t k = 0; k < 3; k++) f.tint[k] = frame.tint[k] * l.tint[k];
		draw(f, lights > 1 ? static_cast<float>(i) / static_cast<float>(lights - 1) : 0.0f, i);
	}
}

} // namespace

void build_instances(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media, std::vector<Instance>* out, float margin_x, float margin_y) {
	out->clear();
	build(def, frame, color, width, height, media, out, nullptr, margin_x, margin_y);
}

void build_pieces(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media, std::vector<Piece>* out, float margin_x, float margin_y) {
	out->clear();
	build(def, frame, color, width, height, media, nullptr, out, margin_x, margin_y);
}

Vec3 light_hue(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media) {
	// 光源が隠れていても、端で弱めてあっても、同じ色になるように、画面の決まった所に1つだけ置いて調べる
	FrameParams f = frame;
	f.lights.reset();
	f.entrance = {};
	f.brightness = f.scale = 1;
	f.twinkle = 0;
	f.center[0] = static_cast<float>(width) * 0.5f;
	f.center[1] = static_cast<float>(height) * 0.5f;
	f.light[0] = f.center[0] - f.unit * 0.3f;
	f.light[1] = f.center[1] - f.unit * 0.2f;
	std::vector<Instance> shapes;
	build_instances(def, f, color, width, height, media, &shapes);
	Vec3 sum{ 0, 0, 0 };
	for (const Instance& s : shapes) {
		if (std::hypot(s.pos[0] - f.light[0], s.pos[1] - f.light[1]) > f.unit * 0.02f) continue;
		const float area = std::max((s.lmax[0] - s.lmin[0]) * (s.lmax[1] - s.lmin[1]), 0.0f);
		for (size_t k = 0; k < 3; k++) sum[k] += std::max(s.color[0][k] + s.color[1][k], 0.0f) * std::sqrt(area);
	}
	const Vec3 tint = mul(color.srgb_to_work, { srgb_to_linear(f.tint[0]), srgb_to_linear(f.tint[1]), srgb_to_linear(f.tint[2]) });
	const float top = std::max({ sum[0], sum[1], sum[2] }), level = std::max({ tint[0], tint[1], tint[2], 0.0f });
	if (!(top > 0) || !std::isfinite(top)) return tint;
	return { sum[0] / top * level, sum[1] / top * level, sum[2] / top * level };
}

} // namespace flare
