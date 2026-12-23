#pragma once
#include "color.h"
#include "model.h"

#include <cstdint>
#include <vector>

// レンズの中の反射(ゴースト)の計算。
// 光は、レンズの面で2回はね返ってからセンサーに届くと、絞りの形のぼけた像になる。
// 光軸に近い光線の近似(近軸光線)で、面の組み合わせごとに像の位置・大きさ・明るさ・色を求める。
namespace flare::lens {

// 1つの面。レンズの形は自作の簡単なもので、特定の製品とは関係ない
struct Surface {
	float radius; // 曲率半径。光の来る側にふくらむ面が正、0 は平ら
	float gap;    // 次の面までの距離
	float index;  // 面のうしろの屈折率。1 は空気
	float abbe;   // 色による屈折の違いにくさ(アッベ数)。空気は 0
};
struct Lens {
	const char* label;
	float focal;                    // 焦点距離(mm)。センサーの短い辺を 24mm とする
	float widest;                   // 開放の F 値
	int stop;                       // 絞りの前にある面の番号
	std::vector<Surface> surfaces;  // 焦点距離が 1 になるようにそろえてある
	std::vector<float> rims;        // 面ごとの半径(レンズの縁)
	float back = 0;                 // 最後の面からセンサーまで
};
// 編集データは番号で覚えるので、並びを変えない。足すときは最後に足す
const std::vector<Lens>& lenses();
const Lens& lens_of(int index); // 範囲の外は端にする
// 編集ウィンドウの選択肢("\0" 区切り)
const char* lens_labels();
inline constexpr int kLensCount = 5;

struct Settings {
	int lens = 0;
	int count = 20;       // 目立つ順にこの数まで
	float stop = 5.6f;    // F 値
	float focus = 0;      // 0 = 無限遠、1 = 近く
	float coating = 0.8f; // コーティングの効き。色はコーティングの違いで付く
	float even = 0.5f;    // 明るさをそろえる量。0 = 計算どおり、1 = 全部同じ
	float vignette = 1;   // レンズの縁で欠ける量
	uint32_t seed = 1;    // 面ごとのコーティングの違い
	float field = 0;      // 中心から光源までの距離。1 = 画面の短い辺。欠けの計算だけに使う
};

struct Ghost {
	float position = 0;  // 光源と中心の間の位置。1 = 光源、0 = 中心、-1 = 反対側
	float radius = 0;    // 1 = 画面の短い辺
	float gain = 0;      // 0〜1
	Vec3 tint{ 1, 1, 1 }; // リニア。いちばん強い色が 1
	float dispersion = 0; // 色による大きさの違い(0〜1)
	// レンズの縁の影。中心は像の中心から光源の向きへ clip_center、半径 clip_radius(どちらも像の半径を 1 とする)。
	// clip_radius が 0 なら欠けない
	float clip_center = 0, clip_radius = 0;
	int first = 0, second = 0; // はね返る面(奥の面、手前の面)
};

// 目立つ順に並べる。縁の影にまるごと入ったものは除く
std::vector<Ghost> solve(const Settings& s);

// 絞りの半径(焦点距離 = 1)
float stop_radius(const Settings& s);

// 断面図のための光線の道すじ。絞りの h(-1〜1)を通る、画面の中心から field だけ離れた光。
// 長さは焦点距離を 1 として、z は最初の面から、y は光軸から
struct PathPoint { float z, y; };
// ghost が null なら、はね返らずに像を作る光
std::vector<PathPoint> trace(const Settings& s, float field, float h, const Ghost* ghost);

// 要素(LensGhosts)の項目から作る
Settings settings_of(const Element& e, float field);
// 像の光軸上の位置(Element::position と同じ数え方)と、色収差の掛かり方
inline float ghost_axis(const Element& e, const Ghost& g) { return 1.0f - g.position * e.params[lens_ghosts::Spread]; }
inline float ghost_chroma(const Ghost& g) { return 0.3f + 0.7f * g.dispersion; }
// コーティングの色を掛けた、要素の色
std::vector<ColorStop> ghost_gradient(const Element& e, const Ghost& g);
// 要素(LensGhosts)を、同じ見た目の Iris に分ける。レンズの縁の欠けは入らない
std::vector<Element> split(const Element& e);

} // namespace flare::lens
