// 曲と音に合わせて動かす: タイムラインのグリッド(BPM)と音声を探して、明るさ・大きさ・つまみに足す。登場と退場もここで足す
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <filter2.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "host.h"
#include "items.h"
#include "../core/log.h"

namespace flare::host {

namespace {

// 音声を読み込むエフェクトの名前と項目(本体のエイリアスでの書き方)
constexpr const wchar_t* kAudioEffect = L"音声ファイル";
constexpr const wchar_t* kAudioPosition = L"再生位置";
constexpr const wchar_t* kAudioSpeed = L"再生速度";
constexpr const wchar_t* kAudioFile = L"ファイル";
constexpr const wchar_t* kAudioTrack = L"トラック";
constexpr const wchar_t* kAudioLoop = L"ループ再生";
constexpr const char* kRangeMode = "再生範囲";
constexpr int kMaxLayers = 200, kMaxClips = 256;

Loudness& loudness() {
	static Loudness l(sound_reader());
	return l;
}

double fps_of(const FlareSettings& s) { return s.frame_time > 0 ? 1 / s.frame_time : 60.0; }

std::string item_text(EDIT_SECTION* edit, OBJECT_HANDLE o, const wchar_t* name) {
	LPCSTR v = edit->get_object_item_value(o, kAudioEffect, name);
	return v ? v : "";
}

double track_at(EDIT_SECTION* edit, OBJECT_HANDLE o, const wchar_t* name, double frame, double fallback) {
	double v = fallback;
	return edit->get_object_track_value(o, kAudioEffect, name, frame, &v) && std::isfinite(v) ? v : fallback;
}

// 「再生範囲」のときの値は「始まり,終わり,再生範囲,0」。それ以外は、鳴らす位置
SoundClip clip_of(EDIT_SECTION* edit, OBJECT_HANDLE o, const OBJECT_LAYER_FRAME& at, double fps, double now) {
	SoundClip c;
	c.start = at.start / fps;
	c.end = (at.end + 1) / fps;
	c.file = item_text(edit, o, kAudioFile);
	c.track = std::max(std::atoi(item_text(edit, o, kAudioTrack).c_str()), 0);
	c.loop = item_text(edit, o, kAudioLoop) == "1";
	const std::string position = item_text(edit, o, kAudioPosition);
	const bool ranged = position.find(kRangeMode) != std::string::npos;
	const double first = std::strtod(position.c_str(), nullptr);
	if (ranged) {
		c.range_start = first;
		const size_t comma = position.find(',');
		c.range_end = comma == std::string::npos ? 0 : std::strtod(position.c_str() + comma + 1, nullptr);
	} else if (position.find(',') != std::string::npos) {
		// 位置に移動が付いている。今の位置の前後だけ合わせる
		const double t = std::clamp(now, c.start, c.end - 1 / fps);
		c.steps.push_back({ t, track_at(edit, o, kAudioPosition, t * fps, first), track_at(edit, o, kAudioSpeed, t * fps, 100) / 100 });
		return c;
	}
	// 速さは中間点でだけ変わる
	const int sections = edit->get_object_section_num && edit->get_object_section_frame ? std::clamp(edit->get_object_section_num(o), 1, 1000) : 1;
	double place = first;
	for (int i = 0; i < sections; i++) {
		const int frame = i == 0 ? at.start : edit->get_object_section_frame(o, i);
		if (frame < at.start || frame > at.end) continue;
		const double start = frame / fps, speed = track_at(edit, o, kAudioSpeed, frame, 100) / 100;
		if (i == 0 && ranged && speed < 0 && c.range_end > c.range_start) place = c.range_end; // 逆再生は終わりから
		if (!c.steps.empty()) place = c.steps.back().position + (start - c.steps.back().start) * c.steps.back().speed;
		c.steps.push_back({ start, place, speed });
	}
	return c;
}

// レイヤーにある音声のうち、from から to 秒までに鳴るもの
std::vector<SoundClip> clips_on(EDIT_SECTION* edit, int layer, double from, double to, double fps, double now) {
	std::vector<SoundClip> list;
	int frame = std::max(static_cast<int>(std::floor(from * fps)), 0);
	const int last = static_cast<int>(std::ceil(to * fps));
	for (int guard = 0; guard < kMaxClips && frame <= last; guard++) {
		OBJECT_HANDLE o = edit->find_object(layer, frame);
		if (!o) break;
		const OBJECT_LAYER_FRAME at = edit->get_object_layer_frame(o);
		if (at.layer != layer || at.start > last || at.end < frame) break;
		if (edit->count_object_effect(o, kAudioEffect) > 0) {
			SoundClip c = clip_of(edit, o, at, fps, now);
			if (!c.file.empty()) list.push_back(std::move(c));
		}
		frame = at.end + 1;
	}
	return list;
}

std::vector<TempoSection> tempo_sections(EDIT_SECTION* edit, const FlareSettings& s) {
	// BPM を数字で決めたときは、オブジェクトの先頭を1拍目にする
	if (s.rhythm.bpm > 0) return { { 0, s.rhythm.bpm, s.scene_start, 4 } };
	std::vector<TempoSection> list;
	if (!edit || !edit->get_grid_bpm_list) return list;
	const int count = std::clamp(edit->get_grid_bpm_list(nullptr, 0, sizeof(BPM_INFO)), 0, 4096);
	std::vector<BPM_INFO> info(static_cast<size_t>(count));
	const int got = count ? std::clamp(edit->get_grid_bpm_list(info.data(), count, sizeof(BPM_INFO)), 0, count) : 0;
	for (int i = 0; i < got; i++) {
		const BPM_INFO& b = info[static_cast<size_t>(i)];
		if (b.tempo > 0) list.push_back({ b.start, b.tempo, b.offset, b.beat });
	}
	std::stable_sort(list.begin(), list.end(), [](const TempoSection& a, const TempoSection& b) { return a.start < b.start; });
	return list;
}

void find_clips(EDIT_SECTION* edit, FlareSettings* s, double from, double to, double now) {
	SoundOptions& a = s->sound;
	a.clips.clear();
	if (a.from == SoundFrom::File) {
		if (!a.file.empty()) a.clips.push_back({ a.file, 0, s->scene_start, 1e9, { { s->scene_start, 0, 1 } }, 0, 0, false });
		return;
	}
	if (a.from != SoundFrom::Timeline || !edit || !edit->find_object) return;
	const double fps = fps_of(*s);
	if (a.layer > 0) {
		a.clips = clips_on(edit, a.layer - 1, from, to, fps, now);
		return;
	}
	// 自動: 今鳴っている音声のうち、いちばん長いもの(曲)のレイヤー。鳴っていなければ、近くにあるもの
	double best = -1;
	for (int layer = 0; layer < kMaxLayers; layer++) {
		std::vector<SoundClip> list = clips_on(edit, layer, from, to, fps, now);
		double score = -1;
		for (const SoundClip& c : list) score = std::max(score, c.end - c.start + (c.start <= now && now < c.end ? 1e8 : 0));
		if (score > best) {
			best = score;
			a.clips = std::move(list);
		}
	}
}

} // namespace

void find_tempo_and_sound(EDIT_SECTION* edit, FlareSettings* s, double now, double ahead) {
	if (s->rhythm.params.kind != RhythmKind::None) s->rhythm.sections = tempo_sections(edit, *s);
	if (s->sound.from == SoundFrom::None) return;
	const double at = now + s->sound.params.shift, tail = std::clamp(s->sound.params.release, 0.0f, kMaxRelease) * kReleaseTail;
	find_clips(edit, s, at - tail, at + s->frame_time + ahead, at);
}

SoundMeter measure_sound(const FlareSettings& s) {
	SoundMeter m;
	if (s.sound.from == SoundFrom::None) return m;
	const double now = s.scene_start + s.time;
	m.db = clips_db(loudness(), s.sound.clips, now + s.sound.params.shift, s.sound.params.band);
	m.level = sound_level(loudness(), s.sound.clips, s.sound.params, now, s.frame_time);
	return m;
}

FlareSettings reacted(FlareSettings s) {
	const auto add = [&](const Response& to, float level, bool light) {
		if (light) {
			s.brightness *= std::max(1.0 + to.brightness * level, 0.0);
			s.scale *= std::max(1.0 + to.scale * level, 0.0);
		}
		for (size_t i = 0; i < s.knobs.size(); i++) s.knobs[i] = std::clamp(s.knobs[i] + to.knobs[i] * level, -1.0f, 1.0f);
	};
	const RhythmParams& r = s.rhythm.params;
	if (r.kind != RhythmKind::None) {
		// 光源を順番に光らせるときの明るさと大きさは、光源ごとに変える(make_frame)
		add(s.rhythm.to, rhythm_level(r, beat_at(s.rhythm.sections, s.scene_start + s.time, s.frame_time, r.step, r.shift)), !r.chain);
	}
	if (s.sound.from != SoundFrom::None) add(s.sound.to, measure_sound(s).level, true);
	// 登場と退場の明るさと大きさは、要素ごとに変える(make_frame)
	const EntranceShift shift = entrance_shift({ s.enter, s.leave, entrance_time(s.enter, s.leave, s.time + s.shift, s.time_total, s.frame_time) });
	s.rotation += shift.rotation;
	s.light_shift = { shift.x, shift.y };
	for (size_t i = 0; i < s.knobs.size(); i++) s.knobs[i] = std::clamp(s.knobs[i] + shift.knobs[i], -1.0f, 1.0f);
	return s;
}

bool fit_sound_items(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect) {
	if (!edit || !object || !effect) return false;
	EDIT_INFO info = {};
	if (edit->info) info = *edit->info;
	const double fps = info.rate > 0 && info.scale > 0 ? static_cast<double>(info.rate) / info.scale : 60.0;
	const OBJECT_LAYER_FRAME at = edit->get_object_layer_frame(object);
	FlareSettings s;
	s.scene_start = at.start / fps;
	s.frame_time = 1 / fps;
	read_reaction(&s, [&](const wchar_t* name, double* v) { edit->get_object_track_value(object, effect, name, at.start, v); }, [&](const wchar_t* name) {
		LPCSTR v = edit->get_object_item_value(object, effect, name);
		return std::string(v ? v : "");
	});
	if (s.sound.from == SoundFrom::None) return false;
	const double from = s.scene_start + s.sound.params.shift, to = from + std::min((at.end + 1 - at.start) / fps, 600.0);
	find_clips(edit, &s, from, to, from);
	float low = 0, high = 0;
	if (!fit_sound(loudness(), s.sound.clips, s.sound.params.band, from, to, &low, &high)) {
		FWARN(L"音の範囲を決められません(フレアの長さの間に、読める音声がありません)");
		return false;
	}
	char a[32], b[32];
	std::snprintf(a, sizeof(a), "%.2f", low);
	std::snprintf(b, sizeof(b), "%.2f", high);
	const bool ok = edit->set_object_item_value(object, effect, item::kSoundLow, a) && edit->set_object_item_value(object, effect, item::kSoundHigh, b);
	if (ok) FINFO(L"音に反応する範囲を %.0f〜%.0f dB にしました", low, high);
	else FERR(L"音に反応する範囲を書き込めません");
	return ok;
}

} // namespace flare::host
