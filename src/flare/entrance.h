#pragma once
#include <cstdint>
#include "model.h"

// オブジェクトの始まりと終わりの、自動の動き(登場と退場)。時刻だけで決まるので、どのフレームから描いても同じになる
namespace flare {

enum class EntranceKind : int {
	None = 0,
	Fade,    // なめらかに変わる
	Flash,   // 強く光ってから落ち着く
	Flicker, // 切れかけの電球のように、ついたり消えたりする
	Bounce,  // 行きすぎてから戻る
};
// 順番にずらすときの並び
enum class EntranceOrder : int {
	Near = 0, // 光源に近い順
	Distant,  // 光源から遠い順
	List,     // 要素の一覧の上から
	Lights,   // 光源の番号順
};

// 退場は、同じ動きを逆向きにする
struct EntranceParams {
	EntranceKind kind = EntranceKind::None;
	float length = 0.5f;     // 秒
	float strength = 1;      // Flash・Flicker・Bounce の強さ。1 が標準
	float ease = 0;          // Fade の速さの変わり方。-1(あとから速く)〜 0(なめらか)〜 1(はじめに速く)
	float spread = 0;        // 0〜1。要素や光源を順番にずらす量
	EntranceOrder order = EntranceOrder::Near;
	uint32_t seed = 1;       // Flicker の、ついたり消えたりの並び
	// 始まりの値(退場では終わりの値)。明るさと大きさは 1 で元のまま、ほかは足す量
	float brightness = 0, scale = 0.5f;
	float rotation = 0, x = 0, y = 0; // 度、ピクセル
	KnobValues knobs{};
};

// 進み具合 t(0 = 始まりの値、1 = 元の値)での形
struct EntrancePose {
	float light = 1; // 明るさ。0〜1
	float flash = 0; // 明るさに足す割合。1 で2倍
	float size = 1;  // 大きさ。1 を超えることがある
	float motion = 1; // 位置・回転・つまみ。1 を超えることがある
};
EntrancePose entrance_pose(const EntranceParams& params, float t);

// オブジェクトの始まりと終わりからの進み具合 0〜1。登場と退場を足して長さを超えるときは、同じ割合で縮める
struct EntranceTime { float enter = 1, leave = 1; };
// time はオブジェクトの先頭からの秒、total は全体の秒(0 以下なら退場しない)、frame は1フレームの秒
EntranceTime entrance_time(const EntranceParams& enter, const EntranceParams& leave, double time, double total, double frame);

// 描くときの、登場と退場の途中の様子
struct EntranceState {
	EntranceParams enter, leave;
	EntranceTime at;
	bool active() const { return at.enter < 1 || at.leave < 1; }
};
// 要素の場所。どれも 0(最初)〜1(最後)
struct EntrancePlace {
	float distance = 0; // 光源からの距離
	float list = 0;     // 一覧の上から
	float light = 0;    // 光源の番号
};
struct EntranceGain { float brightness = 1, scale = 1; };
// その場所にある要素の、明るさと大きさの倍率
EntranceGain entrance_gain(const EntranceState& state, const EntrancePlace& place);

// フレア全体で1つの値(回転・位置・つまみ)に足す量
struct EntranceShift {
	float rotation = 0, x = 0, y = 0;
	KnobValues knobs{};
};
EntranceShift entrance_shift(const EntranceState& state);

} // namespace flare
