#pragma once
#include <cstdint>
#include "model.h"

// 時間と位置で自動的に変わる値。入力だけで決まるので、どのフレームから描いても同じになる
namespace flare {

// シードと番号から 0〜1 の乱数。どの環境でも同じ値になる
float random01(uint32_t seed, uint32_t index, uint32_t salt);
// 0→1 をなめらかにする(範囲の外は 0 と 1)
float smooth01(float x);

//--- 光源のちらつき ---
enum class FlickerKind : int { None = 0, Smooth, Twitch, Blink };
struct FlickerParams {
	FlickerKind kind = FlickerKind::None;
	float speed = 8;        // 1秒あたりに変わる回数
	float amount = 0.5f;    // 0〜1。明るさの変わり方
	float size = 0;         // 0〜1。大きさの変わり方
	float irregular = 0.5f; // 0〜1。点滅の不規則さ(0 で同じ間隔)
	bool each = true;       // 光源ごとに違う動きにする
	uint32_t seed = 1;
};
// 0(いちばん暗い)〜1(元の明るさ)。light は光源の番号、shift は時刻のずらし(速さを掛けたあとの値)
float flicker_level(const FlickerParams& params, double time, uint32_t light, float shift = 0);

//--- きらめき(光の筋や粒を1つずつゆらす) ---
struct TwinkleStep {
	int64_t cell; // 今の区間
	float mix;    // 次の区間へ移った割合 0〜1
};
TwinkleStep twinkle_step(double phase);
// 0〜1。番号ごとに変わる時刻をずらしてある
float twinkle_level(uint32_t seed, uint32_t index, double phase);

//--- トリガー ---
// 測る点と範囲。座標は要素を描く画像の上のピクセル、左上が原点
struct TriggerSpace {
	float width = 0, height = 0, unit = 1;
	float light[2] = { 0, 0 }, center[2] = { 0, 0 };
};
// 測る点が (x, y) にあるときの効き 0〜1(プレビューに範囲を出すときは、これを画面全体で調べる)
float trigger_level(const Trigger& t, float x, float y, const TriggerSpace& space);
// 位置 (x, y) にある要素への効き 0〜1
float trigger_amount(const Trigger& t, float x, float y, const TriggerSpace& space);

} // namespace flare
