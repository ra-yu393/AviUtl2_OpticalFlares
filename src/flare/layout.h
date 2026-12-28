#pragma once
#include "color.h"
#include "entrance.h"
#include "model.h"
#include "source.h"

#include <optional>

namespace flare {

// フレームごとの値(トラックバーなど)。座標はピクセル、左上が原点
struct FrameParams {
	float light[2] = { 0, 0 };
	std::optional<std::vector<LightSource>> lights; // あれば light の代わりに、この数だけ描く(空なら何も描かない)
	float center[2] = { 0, 0 };  // 光軸の中心
	float unit = 1080.0f;        // 要素の大きさの基準(ふつうは画面の短い辺)
	float brightness = 1.0f;
	float scale = 1.0f;
	float rotation = 0.0f;       // 度
	std::array<float, 3> tint{ 1, 1, 1 }; // sRGB の値
	bool colorize = false;       // true: 要素の色を捨てて tint の色にする(明るさは残す)
	float evolution = 0.0f;      // 進行。1 ごとに模様が入れ替わる
	double time = 0.0;           // 秒。動画の要素の再生位置
	float twinkle = 0.0f;        // きらめき(光の筋や粒を1つずつゆらす)の量 0〜1
	double twinkle_phase = 0.0;  // 1 ごとに明るさが入れ替わる
	EntranceState entrance;      // 登場と退場の途中
};

// 読み込んだ画像・動画。要素の file と名前で結びつける
struct MediaInfo {
	std::string file;
	double start = 0, speed = 1; // 動画の再生位置の決め方(要素ごとに違うと別の画像になる)
	float aspect = 1;            // 幅 / 高さ
	bool linear = false;         // サンプルした値がすでにリニアか
	bool premultiplied = false;  // 色に不透明度を掛けてあるか(本体のオブジェクトの絵)
};
// 要素に使う画像を探す。無ければ -1
int find_media(const std::vector<MediaInfo>& media, const Element& e);
// 要素の動画の開始位置と速さ
void media_timing(const Element& e, double* start, double* speed);

// GPU に送る1つの四角形。HLSL の入力(shaders.h の VSIn)と並びを合わせる
struct Instance {
	float pos[2], dir[2];      // 中心、向き(cos, sin)
	float lmin[2], lmax[2];    // 四角形の範囲(要素の座標、ピクセル)
	float type, chroma, media, screen;    // media は画像の番号(CPU で使う)。画像でなければ負で、-n なら1ピクセルを n x n か所で求める
	                                      // screen は 0 なら足し算、正ならスクリーン(1 で全部、1/n なら n 個重ねて1つ分)
	float arc, arc_feather, arc_rotation; // 円の範囲の半分(ラジアン、負なら全周)、ぼかし、向き
	float spectrum;
	float p[12];               // 形ごとの値
	float q[4];                // 形ごとの値の続き
	float color[4][4];         // 計算の色空間のリニア × 明るさ、位置
	float motion[4];           // シャッターが開いている間の動き(要素の座標): 平行移動 xy(ピクセル)、回転(ラジアン)、大きさの伸び。すべて 0 なら止まっている
};
static_assert(sizeof(Instance) == 52 * sizeof(float), "shaders.h の VSIn と合わせる");
inline constexpr size_t kMaxInstances = 8192;

// 描く形(Instance::type)
enum class Shape : int { Glow = 0, Ray, Ring, Iris, Bar, Hoop, Shimmer, Caustic, LensTexture, Image, LensImage };
// 形の種類ごとにピクセルシェーダーを分ける(重い模様の計算を、軽い形に混ぜない)
enum class Family : int { Simple = 0, Pattern, Image, Dirt, DirtBaked, Count };
inline Family family_of(float type) {
	const int t = static_cast<int>(type);
	return t >= static_cast<int>(Shape::Image) ? Family::Image : t == static_cast<int>(Shape::LensTexture) ? Family::Dirt : t >= static_cast<int>(Shape::Hoop) ? Family::Pattern : Family::Simple;
}

// 要素の一覧を四角形の一覧にする。画面にかからないものは省く。margin は画面の外に、上下左右へ足して描く幅
void build_instances(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media, std::vector<Instance>* out, float margin_x = 0, float margin_y = 0);

// フレアの光の色(計算の色空間のリニア、いちばん大きい成分が、色の設定の明るさになる)。
// 光源のそばにある要素の色を、明るさと広さで重みを付けて平均する。何も無ければ、色の設定そのもの
Vec3 light_hue(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media);

// 画面(と、足した幅)にかかるか
bool on_screen(const Instance& s, float width, float height, float margin_x, float margin_y);

// 四角形と、それがどの光源・要素の何番目の部品か。同じ部品は、時刻が変わっても同じ番号になる
struct Piece {
	uint64_t id;
	Instance shape;
};
// 画面の外のものも省かずに、番号を付けて作る(モーションブラー用)
void build_pieces(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media, std::vector<Piece>* out, float margin_x = 0, float margin_y = 0);

} // namespace flare
