#pragma once
#include <array>
#include <cstdint>
#include <vector>

// 光源の位置の決め方。Windows にも D3D にも依存しない
namespace flare {

// 1つの光源。座標は呼ぶ側が決めた単位(画面のピクセルなど)
struct LightSource {
	float x = 0, y = 0;
	float brightness = 1, scale = 1;
	std::array<float, 3> tint{ 1, 1, 1 }; // sRGB の値。フレアの色に掛ける
	uint32_t id = 0;                      // 並べた順の番号。ちらつきを光源ごとに変えるために使う
};
inline constexpr int kMaxLights = 32;

// 画像を粗い升目に縮めたもの(gpu/grid_sampler が作る)。
// rgb は升目の中の明るい所の色(リニア)、w は判定に使う値(明るさ、または不透明度)
struct SampleGrid {
	int w = 0, h = 0;
	std::vector<float> cells; // w * h * 4
	float value(int x, int y) const { return cells[(static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4 + 3]; }
};
// 画像の大きさに合わせた升目の数。短い辺が short_side になる(画像より細かくはしない)
void grid_size(int width, int height, int short_side, int* gw, int* gh);

// 明るい部分から光源を作る。結果の座標は 0〜1(画像の左上から)、明るく大きい順
struct SpotParams {
	float threshold = 0.8f; // sRGB の値
	int max_count = 8;
	float spacing = 0.05f;  // これより近いものは1つにまとめる(短い辺に対する割合)
	float use_color = 0;    // 0〜1。絵の色をフレアに付ける
	float use_size = 0;     // 0〜1。明るい部分の大きさをフレアの大きさにする
};
std::vector<LightSource> find_spots(const SampleGrid& grid, const SpotParams& params);

// 形の輪郭に沿って光源を並べる。結果の座標は 0〜1
struct OutlineParams {
	float threshold = 0.5f;
	bool srgb = false;     // threshold を sRGB の値として比べる(明るさで判定するとき)
	float position = 0;    // 1 で1周。形の真上から時計回り
	int count = 1;         // 等しい間隔に並べる数
	bool all = false;      // true: すべての輪郭を左から順につなげる。false: いちばん長い輪郭だけ
};
std::vector<LightSource> along_outline(const SampleGrid& grid, const OutlineParams& params);

// 画面の外と端での弱め方。長さは画面の短い辺に対する割合
struct EdgeParams {
	float fade = 0;        // 画面の外へこの距離だけ出たら消える。0 なら消さない
	float weaken = 0;      // 0〜1。画面の端での弱め方
	float width = 0.2f;    // 弱め始める、端からの距離
};
// 明るさの倍率。x, y は左上からのピクセル
float edge_factor(float x, float y, float width, float height, const EdgeParams& params);

// 平面の変換(遠近を含む)。(x, y, 1) に m を掛けて、3つめの値で割る
struct Transform2D {
	double m[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }; // 行ごと
	bool invertible() const; // つぶれていないか
	bool apply(float x, float y, float* ox, float* oy) const; // カメラより後ろなどで決まらなければ false(値は 0)
	Transform2D then(const Transform2D& next) const; // 自分の次に next を掛ける
	Transform2D inverse() const;                      // つぶれているときは何もしない変換
	static Transform2D shift(float x, float y);
	static Transform2D place(float x, float y, float degrees, float sx, float sy);
};

// 光源の円のうち、隠れている割合(0〜1)。grid の value は、升目ごとの隠す割合。
// to_picture は、光源と同じ座標から、隠すものの絵の中の位置(左上が 0, 0、右下が 1, 1)への変換
float covered(const SampleGrid& grid, const Transform2D& to_picture, float x, float y, float radius);
// 隠すものがいくつもあるとき。円の中の点ごとに重ねるので、同じ所を隠すものを二重に数えない
struct Cover {
	const SampleGrid* grid = nullptr;
	Transform2D to_picture;
	float alpha = 1; // 隠すものの不透明度
};
float covered(const std::vector<Cover>& covers, float x, float y, float radius);

} // namespace flare
