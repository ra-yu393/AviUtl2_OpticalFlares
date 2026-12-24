#include "react.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

constexpr float kPi = 3.14159265f;

// 間隔の長さ(拍)
double step_beats(RhythmStep step, int beat) {
	switch (step) {
	case RhythmStep::Bar4: return beat * 4.0;
	case RhythmStep::Bar2: return beat * 2.0;
	case RhythmStep::Bar1: return beat;
	case RhythmStep::Beat2: return 2;
	case RhythmStep::Half: return 0.5;
	case RhythmStep::Third: return 1.0 / 3;
	case RhythmStep::Quarter: return 0.25;
	default: return 1;
	}
}

float accent_of(const RhythmParams& p, const BeatPosition& at) { return at.head ? 1.0f : 1.0f - std::clamp(p.accent, 0.0f, 1.0f); }

// 拍で光って弱まる形。x = 1 でちょうど 0 になる
float decay(float x, float tail) {
	const float k = 1.0f / (0.04f + std::clamp(tail, 0.0f, 1.0f) * 0.7f), end = std::exp(-k);
	return std::clamp((std::exp(-k * std::clamp(x, 0.0f, 1.0f)) - end) / (1 - end), 0.0f, 1.0f);
}

} // namespace

BeatPosition beat_at(const std::vector<TempoSection>& sections, double time, double frame, RhythmStep step, float shift) {
	static const TempoSection standard;
	const TempoSection* s = sections.empty() ? &standard : &sections.front();
	// 区間の境目にぴったり乗ったフレームは、新しい区間に入れる
	for (const TempoSection& t : sections) if (t.start <= time + 1e-6) s = &t;
	const int beat = std::clamp(s->beat, 1, 64);
	const double tempo = std::isfinite(s->tempo) ? std::clamp(s->tempo, 1.0, 9999.0) : 120.0;
	const double beats = step_beats(step, beat), length = beats * 60 / tempo, first = s->start + s->offset + shift * length;
	const double x = (time - first) / length;
	BeatPosition out;
	if (!std::isfinite(x) || std::fabs(x) > 1e12) return out;
	const double cell = std::floor(x + 1e-6);
	out.index = static_cast<int64_t>(cell);
	out.phase = static_cast<float>(std::clamp(x - cell, 0.0, 1.0));
	out.hit = out.phase;
	out.ahead = 1 - out.phase;
	if (frame > 0) {
		const double begin = first + cell * length, end = begin + length;
		out.hit = static_cast<float>(std::clamp((time - std::ceil(begin / frame - 1e-4) * frame) / length, 0.0, 1.0));
		out.ahead = static_cast<float>(std::clamp(((std::ceil(end / frame - 1e-4) - 1) * frame - time) / length, 0.0, 1.0));
	}
	const double in_bar = std::fmod(cell * beats, beat);
	out.head = beats >= beat || std::fabs(in_bar) < 1e-3 || std::fabs(std::fabs(in_bar) - beat) < 1e-3;
	return out;
}

float rhythm_level(const RhythmParams& p, const BeatPosition& at) {
	float v = 0;
	switch (p.kind) {
	case RhythmKind::Pulse: v = decay(at.hit, p.tail); break;
	case RhythmKind::Wave: v = 0.5f + 0.5f * std::cos(2 * kPi * at.phase); break;
	case RhythmKind::Blink: v = at.hit < std::clamp(p.tail, 0.02f, 0.98f) ? 1.0f : 0.0f; break;
	case RhythmKind::Rise: v = decay(at.ahead, p.tail); break;
	default: return 0;
	}
	return v * accent_of(p, at);
}

float chain_level(const RhythmParams& p, const BeatPosition& at, int light, int count) {
	if (count < 1 || p.kind == RhythmKind::None) return 0;
	const int64_t n = count, behind = ((at.index - light) % n + n) % n; // この光源の番から、いくつ進んだか
	switch (p.kind) {
	case RhythmKind::Pulse: {
		// 余韻が長いと、次の光源が光ってからも残る
		const float length = 0.25f + std::clamp(p.tail, 0.0f, 1.0f) * 3.0f, x = (static_cast<float>(behind) + at.hit) / length;
		return x < 1 ? (1 - x) * (1 - x) : 0.0f;
	}
	case RhythmKind::Wave: {
		// 隣の光源へなめらかに移る
		float x = static_cast<float>(behind) + at.phase;
		x = std::min(x, static_cast<float>(count) - x);
		const float c = x < 1 ? std::cos(x * kPi * 0.5f) : 0.0f;
		return count == 1 ? 1.0f : c * c;
	}
	default: return behind == 0 ? rhythm_level(p, at) : 0.0f;
	}
}

} // namespace flare
