#include "sound.h"

#include <algorithm>
#include <cmath>

namespace flare {

namespace {

// 2次のフィルター(バターワース)。2つ重ねて、分かれ目の外を急に弱くする
class Biquad {
public:
	enum class Kind { LowPass, HighPass };
	Biquad(Kind kind, double frequency, double rate, double q) {
		const double w = 2 * 3.14159265358979 * std::min(frequency / rate, 0.45), c = std::cos(w), a = std::sin(w) / (2 * q), n = 1 + a;
		const double edge = kind == Kind::LowPass ? (1 - c) / 2 : (1 + c) / 2;
		b0_ = edge / n;
		b1_ = (kind == Kind::LowPass ? 1 - c : -(1 + c)) / n;
		a1_ = -2 * c / n;
		a2_ = (1 - a) / n;
	}
	double operator()(double x) {
		const double y = b0_ * x + z1_;
		z1_ = b1_ * x - a1_ * y + z2_;
		z2_ = b0_ * x - a2_ * y;
		return y;
	}

private:
	double b0_, b1_, a1_, a2_, z1_ = 0, z2_ = 0;
};

class Steep {
public:
	Steep(Biquad::Kind kind, double frequency, double rate) : a_(kind, frequency, rate, 0.5412), b_(kind, frequency, rate, 1.3066) {}
	double operator()(double x) { return b_(a_(x)); }

private:
	Biquad a_, b_;
};

constexpr double kLowTop = 150, kMidBottom = 300, kMidTop = 3000, kHighBottom = 6000; // 音域の分かれ目(Hz)
constexpr double kWarmUp = 0.1; // フィルターが落ち着くまでに、手前から読む長さ(秒)

} // namespace

const Loudness::Track& Loudness::track_of(const std::string& file, int track) {
	const auto key = std::make_pair(file, track);
	const auto it = tracks_.find(key);
	if (it != tracks_.end() && (it->second.ok || resting(it->second.tried))) return it->second;
	if (tracks_.size() > 256) tracks_.clear();
	Track& t = tracks_[key];
	t.tried = Clock::now();
	t.ok = reader_->info(file, track, &t.info) && t.info.rate > 0 && t.info.samples > 0;
	return t;
}

double Loudness::length(const std::string& file, int track) {
	std::lock_guard<std::mutex> lock(mutex_);
	const Track& t = track_of(file, track);
	return t.ok ? static_cast<double>(t.info.samples) / t.info.rate : -1;
}

bool Loudness::analyze(const std::string& file, int track, const SoundReader::Info& info, int64_t number, Chunk* out) {
	const double rate = info.rate;
	const auto sample_at = [&](int64_t hop) { return static_cast<int64_t>(std::llround(static_cast<double>(hop) * kHop * rate)); };
	// 1つ手前の区切りから読む。区切りの大きさは、手前の区切りと合わせた 0.02 秒で測る
	const int64_t first = number * kChunk, begin = sample_at(first - 1), end = std::min(sample_at(first + kChunk), info.samples);
	const int64_t from = std::max<int64_t>(begin - static_cast<int64_t>(kWarmUp * rate), 0);
	if (from >= end) return false;
	const int count = static_cast<int>(end - from);
	std::vector<float> left(static_cast<size_t>(count)), right(static_cast<size_t>(count));
	const int read = std::clamp(reader_->read(file, track, from, count, left.data(), right.data()), 0, count);
	if (read == 0) return false;

	constexpr int kBands = static_cast<int>(SoundBand::Count);
	double power[kChunk + 1][kBands] = {};
	int samples[kChunk + 1] = {};
	for (const std::vector<float>* side : { &left, &right }) {
		Steep low(Biquad::Kind::LowPass, kLowTop, rate), mid_low(Biquad::Kind::HighPass, kMidBottom, rate), mid_high(Biquad::Kind::LowPass, kMidTop, rate), high(Biquad::Kind::HighPass, kHighBottom, rate);
		int hop = 0;
		int64_t next = sample_at(first);
		for (int i = 0; i < read; i++) {
			const double raw = (*side)[static_cast<size_t>(i)], x = std::isfinite(raw) ? raw : 0.0;
			const double value[kBands] = { x, low(x), mid_high(mid_low(x)), high(x) };
			const int64_t at = from + i;
			if (at < begin) continue;
			while (at >= next && hop < kChunk) next = sample_at(first + ++hop);
			for (int b = 0; b < kBands; b++) power[hop][b] += value[b] * value[b];
			samples[hop]++;
		}
	}
	for (int i = 0; i < kChunk; i++) {
		const int n = samples[i] + samples[i + 1];
		for (int b = 0; b < kBands; b++) out->db[i][b] = n > 0 ? std::max(static_cast<float>(10 * std::log10((power[i][b] + power[i + 1][b]) / n + 1e-12)), kSilence) : kSilence;
	}
	return true;
}

const Loudness::Chunk* Loudness::chunk(const std::string& file, int track, int64_t number) {
	const Key key(file + "|" + std::to_string(track), number);
	if (last_ && key == last_key_) return last_;
	auto it = chunks_.find(key);
	if (it == chunks_.end()) {
		const Track& t = track_of(file, track);
		if (!t.ok) return nullptr;
		const auto bad = failed_.find(key);
		if (bad != failed_.end() && resting(bad->second)) return nullptr;
		auto made = std::make_unique<Chunk>();
		if (!analyze(file, track, t.info, number, made.get())) {
			if (failed_.size() > 1000) failed_.clear();
			failed_[key] = Clock::now();
			return nullptr;
		}
		while (order_.size() >= kMaxChunks) { chunks_.erase(order_.front()); order_.pop_front(); }
		it = chunks_.emplace(key, std::move(made)).first;
		order_.push_back(key);
	}
	last_key_ = key;
	last_ = it->second.get();
	return last_;
}

float Loudness::db(const std::string& file, int track, double position, SoundBand band) {
	if (!(position >= 0) || position > 1e7) return kSilence;
	const auto hop = static_cast<int64_t>(std::floor(position / kHop));
	std::lock_guard<std::mutex> lock(mutex_);
	const Chunk* c = chunk(file, track, hop / kChunk);
	return c ? c->db[hop % kChunk][static_cast<int>(band)] : kSilence;
}

double clip_position(const SoundClip& c, double time, double length) {
	if (time < c.start || time >= c.end || c.steps.empty() || !(length > 0)) return -1;
	const SoundClip::Step* s = &c.steps.front();
	for (const SoundClip::Step& t : c.steps) if (t.start <= time) s = &t;
	double position = s->position + (time - s->start) * s->speed;
	const bool ranged = c.range_end > c.range_start;
	const double begin = ranged ? c.range_start : 0, end = ranged ? std::min(c.range_end, length) : length;
	if (position >= begin && position < end) return position;
	if (!c.loop || !(end > begin)) return -1;
	position = std::fmod(position - begin, end - begin);
	return begin + (position < 0 ? position + (end - begin) : position);
}

float clips_db(Loudness& loudness, const std::vector<SoundClip>& clips, double time, SoundBand band) {
	for (const SoundClip& c : clips) {
		if (time < c.start || time >= c.end) continue;
		const double at = clip_position(c, time, loudness.length(c.file, c.track));
		return at < 0 ? Loudness::kSilence : loudness.db(c.file, c.track, at, band);
	}
	return Loudness::kSilence;
}

float sound_level(Loudness& loudness, const std::vector<SoundClip>& clips, const SoundParams& p, double time, double frame) {
	if (clips.empty()) return 0;
	const float range = std::max(p.high - p.low, 0.1f);
	const double release = std::clamp(p.release, 0.0f, kMaxRelease);
	const double now = time + p.shift, last = now - release * kReleaseTail;
	double best = 0;
	// このフレームの間に鳴る音は、そのまま使う。それより前の音は、余韻の分だけ弱める
	for (double t = now + std::max(frame, Loudness::kHop) - Loudness::kHop * 0.5; t > last || t >= now; t -= Loudness::kHop) {
		const double weight = t >= now ? 1.0 : release > 0 ? std::exp((t - now) / release) : 0.0;
		if (weight <= best) break; // これより前に、もっと強い反応は無い
		best = std::max(best, weight * std::clamp((clips_db(loudness, clips, t, p.band) - p.low) / range, 0.0f, 1.0f));
	}
	return static_cast<float>(best);
}

bool fit_sound(Loudness& loudness, const std::vector<SoundClip>& clips, SoundBand band, double from, double to, float* low, float* high) {
	std::vector<float> list;
	const double step = std::max(Loudness::kHop * 2, (to - from) / 30000);
	for (double t = from; t < to; t += step) {
		const float v = clips_db(loudness, clips, t, band);
		if (v > -70) list.push_back(v); // 無音の所は数えない
	}
	if (list.size() < 10) return false;
	std::sort(list.begin(), list.end());
	const auto at = [&](double k) { return list[static_cast<size_t>(k * static_cast<double>(list.size() - 1))]; };
	*high = std::round(at(0.96));
	*low = std::min(std::round(at(0.5)), *high - 6);
	return true;
}

} // namespace flare
