#include "layout.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kGaussExtent = 2.5f; // shaders.h の GAUSS_EXTENT と同じ。ガウスはここで 0 になる
constexpr float kMinSigma = 0.75f;   // これより細い線は、太さをここで止めて、その分だけ暗くする(ちらつき防止)

// シードと番号から 0〜1 の乱数。どの環境でも同じ値になる
float random01(uint32_t seed, uint32_t index, uint32_t salt) {
	uint64_t x = (static_cast<uint64_t>(seed) << 32) ^ (static_cast<uint64_t>(salt) << 20) ^ index;
	x += 0x9E3779B97F4A7C15ull;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
	x ^= x >> 31;
	return static_cast<float>(x >> 40) / 16777216.0f;
}

struct Builder {
	const FrameParams& f;
	const ColorSetup& color;
	float width, height;
	std::vector<Instance>* out;

	Vec3 tint_linear{};

	Vec3 work(const std::array<float, 3>& srgb) const {
		return mul(color.srgb_to_work, { srgb_to_linear(srgb[0]), srgb_to_linear(srgb[1]), srgb_to_linear(srgb[2]) });
	}

	// 色・色収差・合成など、要素で共通のところ
	Instance base(const Element& e, float x, float y, Shape shape) const {
		Instance s{};
		s.pos[0] = x;
		s.pos[1] = y;
		s.dir[0] = 1;
		s.type = static_cast<float>(shape);
		s.chroma = e.chroma * 0.25f; // 1 で外側の色が ±25% ずれる
		s.screen = e.blend == BlendMode::Screen ? 1.0f : 0.0f;
		const size_t n = std::min(e.gradient.size(), kMaxStops);
		s.stops = static_cast<float>(std::max<size_t>(n, 1));
		const float gain = e.brightness * f.brightness;
		for (size_t i = 0; i < kMaxStops; i++) {
			const ColorStop stop = n ? e.gradient[std::min(i, n - 1)] : ColorStop{};
			const Vec3 c = work(stop.rgb);
			const float l = color.luma[0] * c[0] + color.luma[1] * c[1] + color.luma[2] * c[2];
			for (size_t k = 0; k < 3; k++) s.color[i][k] = (f.colorize ? l : c[k]) * tint_linear[k] * gain;
			s.color[i][3] = stop.pos;
		}
		return s;
	}

	void push(Instance s, float gain = 1.0f) const {
		if (out->size() >= kMaxInstances) return;
		// 色収差で外へ広がる分だけ四角形を広げる
		for (int k = 0; k < 2; k++) {
			s.lmin[k] *= 1.0f + s.chroma;
			s.lmax[k] *= 1.0f + s.chroma;
		}
		// 画面にかからないものは描かない
		const float cx = (s.lmin[0] + s.lmax[0]) * 0.5f, cy = (s.lmin[1] + s.lmax[1]) * 0.5f;
		const float hx = (s.lmax[0] - s.lmin[0]) * 0.5f, hy = (s.lmax[1] - s.lmin[1]) * 0.5f;
		const float x = s.pos[0] + cx * s.dir[0] - cy * s.dir[1], y = s.pos[1] + cx * s.dir[1] + cy * s.dir[0];
		const float bx = std::fabs(hx * s.dir[0]) + std::fabs(hy * s.dir[1]), by = std::fabs(hx * s.dir[1]) + std::fabs(hy * s.dir[0]);
		if (!(hx > 0) || !(hy > 0) || x + bx < 0 || y + by < 0 || x - bx > width || y - by > height) return;
		for (auto& c : s.color)
			for (int k = 0; k < 3; k++) c[k] *= gain;
		out->push_back(s);
	}

	// 光の線1本。two_sided なら中心から両側へ伸びる
	void ray(Instance s, float dx, float dy, float length, float sigma, float taper, float falloff, bool two_sided, float gain) const {
		if (!(length > 0.01f) || !(gain > 0)) return;
		const float half = kGaussExtent * std::max(sigma, kMinSigma);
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
		push(s, gain);
	}

	void element(const Element& e) const {
		const float vx = f.center[0] - f.light[0], vy = f.center[1] - f.light[1];
		const float unit = f.unit * f.scale;
		const float x = f.light[0] + vx * e.position * e.move[0] + e.offset[0] * unit;
		const float y = f.light[1] + vy * e.position * e.move[1] + e.offset[1] * unit;
		float angle = (e.rotation + f.rotation) * kPi / 180.0f;
		if (e.align && (vx != 0 || vy != 0)) angle += std::atan2(vy, vx);
		const float ca = std::cos(angle), sa = std::sin(angle);
		const float half = e.size * unit * 0.5f;
		if (!(half > 0)) return;
		// 縦横比は面積が変わらないように縦と横に分ける
		const float ax = std::sqrt(e.aspect), ay = 1.0f / ax;
		const auto& p = e.params;

		switch (e.type) {
		case ElementType::Glow: {
			Instance s = base(e, x, y, Shape::Glow);
			const float hx = half * ax, hy = half * ay;
			s.dir[0] = ca; s.dir[1] = sa;
			s.lmax[0] = hx; s.lmax[1] = hy;
			s.lmin[0] = -hx; s.lmin[1] = -hy;
			s.p[0] = hx; s.p[1] = hy;
			s.p[2] = std::max(p[glow::Core], 0.7f / std::max(std::min(hx, hy), 0.7f));
			s.p[3] = p[glow::Falloff];
			push(s);
			break;
		}
		case ElementType::Ring: {
			Instance s = base(e, x, y, Shape::Ring);
			const float hx = half * ax, hy = half * ay;
			const float min_soft = kMinSigma / std::max(std::min(hx, hy), kMinSigma);
			const float flat = p[ring::Thickness] * 0.5f;
			const float in = std::max(p[ring::SoftIn], min_soft), sout = std::max(p[ring::SoftOut], min_soft);
			const float ext = 1.0f + flat + sout * kGaussExtent;
			s.dir[0] = ca; s.dir[1] = sa;
			s.lmax[0] = hx * ext; s.lmax[1] = hy * ext;
			s.lmin[0] = -hx * ext; s.lmin[1] = -hy * ext;
			s.p[0] = hx; s.p[1] = hy;
			s.p[2] = flat; s.p[3] = in; s.p[4] = sout;
			s.p[5] = p[ring::Arc] * kPi / 360.0f;                          // 範囲の半分(ラジアン)
			s.p[6] = std::max(p[ring::ArcFeather], 0.1f) * kPi / 180.0f;
			s.p[7] = p[ring::Arc] >= 359.95f ? 1.0f : 0.0f;                // 全周なら角度を見ない
			push(s);
			break;
		}
		case ElementType::Glint: {
			const Instance s = base(e, x, y, Shape::Ray);
			const int count = static_cast<int>(p[glint::Count]);
			for (int i = 0; i < count; i++) {
				const auto n = static_cast<uint32_t>(i);
				const float jitter = (random01(e.seed, n, 1) - 0.5f) * p[glint::AngleRandom];
				const float a = (static_cast<float>(i) + jitter) / static_cast<float>(count) * 2.0f * kPi;
				const float lx = std::cos(a) * ax, ly = std::sin(a) * ay;
				const float k = std::sqrt(lx * lx + ly * ly);
				const float wx = (lx * ca - ly * sa) / k, wy = (lx * sa + ly * ca) / k;
				const float length = half * k * (1.0f - p[glint::LengthRandom] * random01(e.seed, n, 2));
				const float gain = 1.0f - p[glint::BrightRandom] * random01(e.seed, n, 3);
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
				const Instance s = base(e, x - off * sa, y + off * ca, Shape::Ray);
				ray(s, ca, sa, length, p[streak::Thickness] * half * ay, p[streak::Taper], p[streak::Falloff], true, gain);
			}
			break;
		}
		case ElementType::Count: break;
		}
	}
};

} // namespace

void build_instances(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, std::vector<Instance>* out) {
	out->clear();
	if (!(frame.brightness > 0) || !(frame.scale > 0) || !(frame.unit > 0)) return;
	Builder b{ frame, color, static_cast<float>(width), static_cast<float>(height), out };
	b.tint_linear = b.work(frame.tint);
	const bool solo = std::any_of(def.elements.begin(), def.elements.end(), [](const Element& e) { return e.visible && e.solo; });
	for (const Element& e : def.elements) {
		if (!e.visible || (solo && !e.solo) || !(e.brightness > 0)) continue;
		b.element(e);
	}
}

} // namespace flare
