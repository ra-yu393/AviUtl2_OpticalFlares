#include "animate.h"

#include <algorithm>
#include <cmath>

namespace flare {

float random01(uint32_t seed, uint32_t index, uint32_t salt) {
	uint64_t x = (static_cast<uint64_t>(seed) << 32) ^ (static_cast<uint64_t>(salt) << 20) ^ index;
	x += 0x9E3779B97F4A7C15ull;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
	x ^= x >> 31;
	return static_cast<float>(x >> 40) / 16777216.0f;
}

float smooth01(float x) {
	const float t = std::clamp(x, 0.0f, 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

namespace {

// 区間ごとの乱数。区間の番号は負でもよい
float cell_random(uint32_t seed, int64_t cell, uint32_t salt) {
	return random01(seed ^ static_cast<uint32_t>(cell >> 32), static_cast<uint32_t>(cell), salt);
}

// 区間をなめらかにつないだ乱数
float smooth_noise(uint32_t seed, double t, uint32_t salt) {
	const double cell = std::floor(t);
	const auto n = static_cast<int64_t>(cell);
	const float a = cell_random(seed, n, salt), b = cell_random(seed, n + 1, salt);
	return a + (b - a) * smooth01(static_cast<float>(t - cell));
}

constexpr double kMaxPhase = 1e15; // これより大きいと、区間の番号を決められない

} // namespace

//---------------------------------------------------------------------
// ちらつき
//---------------------------------------------------------------------
float flicker_level(const FlickerParams& p, double time, uint32_t light, float shift) {
	// 番号ごとに時刻も大きくずらして、点滅がそろわないようにする
	const uint32_t seed = p.seed * 7919u + (p.each ? light * 104729u : 0u);
	const double t = time * p.speed + (p.each ? shift + random01(p.seed, light, 400) * (light ? 97.0 : 0.0) : 0.0);
	if (!std::isfinite(t) || std::fabs(t) > kMaxPhase) return 1;
	switch (p.kind) {
	case FlickerKind::Smooth: {
		// 炎のように、大きなゆれに細かいゆれを重ねる
		const float n = smooth_noise(seed, t * 0.5, 401) * 0.5f + smooth_noise(seed, t * 1.13, 402) * 0.3f + smooth_noise(seed, t * 2.71, 403) * 0.2f;
		return std::clamp((n - 0.5f) * 1.9f + 0.5f, 0.0f, 1.0f);
	}
	case FlickerKind::Twitch: {
		// ふだんは明るく、ときどき急に暗くなる。変わる時刻も不ぞろいにする
		const double w = t + 0.4 * smooth_noise(seed, t, 404), cell = std::floor(w);
		const auto value = [&](int64_t n) { return cell_random(seed, n, 405) < 0.45f ? 1.0f : cell_random(seed, n, 406); };
		const auto n = static_cast<int64_t>(cell);
		const float a = value(n - 1), b = value(n);
		return a + (b - a) * smooth01(static_cast<float>(w - cell) / 0.2f);
	}
	case FlickerKind::Blink: {
		const double cell = std::floor(t);
		const auto n = static_cast<int64_t>(cell);
		const float x = static_cast<float>(t - cell), k = std::clamp(p.irregular, 0.0f, 1.0f);
		const float on = 0.5f + (cell_random(seed, n, 407) - 0.35f) * k;     // 点いている長さ
		if (x >= on) return 0;
		if (cell_random(seed, n, 408) >= k * 0.5f) return 1;
		const float y = x * 5 + cell_random(seed, n, 409);                    // 切れかけのネオン管のような細かい点滅
		return y - std::floor(y) < 0.6f ? 1.0f : 0.0f;
	}
	default: return 1;
	}
}

//---------------------------------------------------------------------
// きらめき
//---------------------------------------------------------------------
TwinkleStep twinkle_step(double phase) {
	if (!std::isfinite(phase) || std::fabs(phase) > kMaxPhase) return { 0, 0 };
	const double cell = std::floor(phase);
	return { static_cast<int64_t>(cell), smooth01(static_cast<float>(phase - cell)) };
}

float twinkle_level(uint32_t seed, uint32_t index, double phase) {
	const TwinkleStep s = twinkle_step(phase + random01(seed, index, 410));
	const auto value = [&](int64_t cell) { return random01(seed ^ static_cast<uint32_t>(cell * 7919), index, 411); };
	const float a = value(s.cell), b = value(s.cell + 1);
	return a + (b - a) * s.mix;
}

//---------------------------------------------------------------------
// トリガー
//---------------------------------------------------------------------
float trigger_level(const Trigger& t, float x, float y, const TriggerSpace& s) {
	if (t.type == TriggerType::None || !(s.unit > 0) || !std::isfinite(x) || !std::isfinite(y)) return 0;
	const auto fade = [&](float distance, float range) {
		const float d = distance / s.unit - t.width;
		return d <= 0 ? 1.0f : range > 0 ? 1.0f - smooth01(d / range) : 0.0f;
	};
	float level;
	if (t.type == TriggerType::Border) {
		const float ox = std::max({ -x, x - s.width, 0.0f }), oy = std::max({ -y, y - s.height, 0.0f });
		if (ox > 0 || oy > 0) level = fade(std::hypot(ox, oy), t.outer);
		else level = fade(std::min({ x, s.width - x, y, s.height - y }), t.inner);
	} else {
		const float* from = t.type == TriggerType::Light ? s.light : s.center;
		level = fade(std::hypot(x - from[0], y - from[1]), t.outer);
	}
	return t.invert ? 1.0f - level : level;
}

float trigger_amount(const Trigger& t, float x, float y, const TriggerSpace& s) {
	// 光源までの距離は、いつも要素の側から測る
	const bool light = t.by_light && t.type != TriggerType::Light;
	return trigger_level(t, light ? s.light[0] : x, light ? s.light[1] : y, s);
}

} // namespace flare
