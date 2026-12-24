#include "entrance.h"
#include "animate.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kAttack = 0.14f;  // Flash がいちばん明るくなるまでの割合
constexpr float kPeak = 3.0f;     // Flash の強さ 1 で足す明るさ
constexpr float kSteady = 0.86f;  // Flicker がつきっぱなしになる割合
constexpr float kOverlap = 0.75f; // 順番にずらす量が 1 のとき、待ち時間に使う割合

float eased(float t, float ease) {
	const float amount = std::clamp(std::fabs(ease), 0.0f, 1.0f), p = 1 + 3 * amount;
	const float curve = ease > 0 ? 1 - std::pow(1 - t, p) : std::pow(t, p);
	return smooth01(t) + (curve - smooth01(t)) * amount;
}

// ついたり消えたり。だんだん、ついている時間が長くなる
float flicker(const EntranceParams& p, float t) {
	const float steady = smooth01(t);
	if (t >= kSteady) return 1;
	const float cells = std::clamp(std::round(p.length * 18), 9.0f, 200.0f);
	const auto cell = static_cast<uint32_t>(t * cells), group = cell / 3;
	// 3つの区間のうち、1つは必ずついて、1つは必ず消える(いちばん最初は消えている)。残りは、だんだんつきやすくなる
	const uint32_t sure = group ? static_cast<uint32_t>(random01(p.seed, group, 602) * 3) : 1 + static_cast<uint32_t>(random01(p.seed, 0, 602) * 2);
	const bool on = cell % 3 == sure || (cell > 0 && cell % 3 != (sure + 1) % 3 && random01(p.seed, cell, 600) < 0.1f + 0.8f * t);
	const float level = on ? 0.55f + 0.45f * random01(p.seed, cell, 601) : 0.04f * steady;
	return steady + (level - steady) * std::clamp(p.strength, 0.0f, 1.0f);
}

} // namespace

EntrancePose entrance_pose(const EntranceParams& p, float t) {
	EntrancePose pose;
	if (p.kind == EntranceKind::None || !(t < 1)) return pose;
	t = std::max(t, 0.0f);
	const float strength = std::max(p.strength, 0.0f), rest = 1 - t;
	switch (p.kind) {
	case EntranceKind::Fade:
		pose.light = pose.size = pose.motion = eased(t, p.ease);
		break;
	case EntranceKind::Flash: {
		const float up = smooth01(t / kAttack), down = t <= kAttack ? 1.0f : rest / (1 - kAttack);
		pose.light = up;
		pose.flash = kPeak * strength * up * down * down * down;
		pose.size = pose.motion = 1 - rest * rest * rest;
		break;
	}
	case EntranceKind::Flicker:
		pose.light = pose.size = flicker(p, t);
		pose.motion = smooth01(t);
		break;
	case EntranceKind::Bounce:
		pose.light = smooth01(t * 4);
		pose.size = pose.motion = 1 - std::pow(rest, 2.2f) * (1 - strength * (1 - std::cos(3 * kPi * t)));
		break;
	default: break;
	}
	return pose;
}

EntranceTime entrance_time(const EntranceParams& enter, const EntranceParams& leave, double time, double total, double frame) {
	EntranceTime at;
	const auto length = [](const EntranceParams& p) { return p.kind == EntranceKind::None || !(p.length > 0) ? 0.0 : static_cast<double>(p.length); };
	double in = length(enter), out = total > 0 ? length(leave) : 0.0;
	if (total > 0 && in + out > total) {
		const double k = total / (in + out);
		in *= k;
		out *= k;
	}
	// 最初と最後のフレームで何も映らないことがないように、フレームの真ん中の時刻で決める
	const double now = time + frame * 0.5;
	if (in > 0) at.enter = static_cast<float>(std::clamp(now / in, 0.0, 1.0));
	if (out > 0) at.leave = static_cast<float>(std::clamp((total - now) / out, 0.0, 1.0));
	return at;
}

namespace {

float place_of(EntranceOrder order, const EntrancePlace& place) {
	switch (order) {
	case EntranceOrder::Distant: return 1 - place.distance;
	case EntranceOrder::List: return place.list;
	case EntranceOrder::Lights: return place.light;
	default: return place.distance;
	}
}

// 順番が at(0〜1)の要素の進み具合。全体の長さは変えずに、1つずつの動きを短くしてずらす
float turn(const EntranceParams& p, float t, float at) {
	const float wait = std::clamp(p.spread, 0.0f, 1.0f) * kOverlap;
	return std::clamp((t - std::clamp(at, 0.0f, 1.0f) * wait) / (1 - wait), 0.0f, 1.0f);
}

void multiply(const EntranceParams& p, float t, EntranceGain* gain) {
	const EntrancePose pose = entrance_pose(p, t);
	gain->brightness *= std::max(p.brightness + (1 - p.brightness) * pose.light, 0.0f) * (1 + pose.flash);
	gain->scale *= std::max(p.scale + (1 - p.scale) * pose.size, 0.0f);
}

void add(const EntranceParams& p, float t, EntranceShift* shift) {
	const float k = 1 - entrance_pose(p, t).motion;
	shift->rotation += p.rotation * k;
	shift->x += p.x * k;
	shift->y += p.y * k;
	for (size_t i = 0; i < shift->knobs.size(); i++) shift->knobs[i] += p.knobs[i] * k;
}

} // namespace

EntranceGain entrance_gain(const EntranceState& s, const EntrancePlace& place) {
	EntranceGain gain;
	if (s.at.enter < 1) multiply(s.enter, turn(s.enter, s.at.enter, place_of(s.enter.order, place)), &gain);
	// 退場は残りの割合で進むので、先に消えるものほど後ろに並べる
	if (s.at.leave < 1) multiply(s.leave, turn(s.leave, s.at.leave, 1 - place_of(s.leave.order, place)), &gain);
	return gain;
}

EntranceShift entrance_shift(const EntranceState& s) {
	EntranceShift shift;
	if (s.at.enter < 1) add(s.enter, s.at.enter, &shift);
	if (s.at.leave < 1) add(s.leave, s.at.leave, &shift);
	return shift;
}

} // namespace flare
