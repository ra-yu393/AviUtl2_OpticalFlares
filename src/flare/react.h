#pragma once
#include <cstdint>
#include <vector>
#include "model.h"

// 曲のテンポに合わせた動き。時刻だけで決まるので、どのフレームから描いても同じになる
namespace flare {

// テンポの区間。タイムラインのグリッド(BPM)の1区間と同じ
struct TempoSection {
	double start = 0;    // 区間の始まり(秒)
	double tempo = 120;  // 1分あたりの拍の数
	double offset = 0;   // 始まりから1拍目までの秒
	int beat = 4;        // 1小節の拍の数
};

enum class RhythmKind : int { None = 0, Pulse, Wave, Blink, Rise };
enum class RhythmStep : int { Bar4 = 0, Bar2, Bar1, Beat2, Beat1, Half, Third, Quarter };
struct RhythmParams {
	RhythmKind kind = RhythmKind::None;
	RhythmStep step = RhythmStep::Beat1; // 反応する間隔
	float shift = 0;     // 間隔に対する割合。プラスで遅らせる
	float tail = 0.5f;   // 0〜1。光っている長さ
	float accent = 0;    // 0〜1。小節の1拍目のほかを弱める量
	bool chain = false;  // 光源を1つずつ順番に光らせる
};

struct BeatPosition {
	int64_t index = 0;   // 何回目の間隔か(区間の始まりから)
	float phase = 0;     // 0〜1。間隔の中の位置
	float hit = 0;       // 0〜1。間隔に入って最初のフレームからの位置。拍とフレームのずれで、光り方が拍ごとに変わらないようにする
	float ahead = 0;     // 0〜1。次の拍の直前のフレームまでの残り
	bool head = true;    // 小節の1拍目から始まる間隔か
};
// time はシーンの先頭からの秒、frame は1フレームの秒。sections は始まりの順。空なら 120 BPM とみなす
BeatPosition beat_at(const std::vector<TempoSection>& sections, double time, double frame, RhythmStep step, float shift);

// いまの強さ 0〜1
float rhythm_level(const RhythmParams& params, const BeatPosition& at);
// 順番に光らせるとき、count 個のうち light 番目(0 から)の光源の強さ 0〜1
float chain_level(const RhythmParams& params, const BeatPosition& at, int light, int count);

// 強さが 1 のときに足す量。1 で、元の明るさ・大きさと同じだけ足す。つまみは 1 で 100
struct Response {
	float brightness = 1, scale = 0;
	KnobValues knobs{};
};

} // namespace flare
