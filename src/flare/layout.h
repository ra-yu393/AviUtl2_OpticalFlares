#pragma once
#include "color.h"
#include "model.h"

namespace flare {

// フレームごとの値(トラックバーなど)。座標はピクセル、左上が原点
struct FrameParams {
	float light[2] = { 0, 0 };
	float center[2] = { 0, 0 };  // 光軸の中心
	float unit = 1080.0f;        // 要素の大きさの基準(ふつうは画面の短い辺)
	float brightness = 1.0f;
	float scale = 1.0f;
	float rotation = 0.0f;       // 度
	std::array<float, 3> tint{ 1, 1, 1 }; // sRGB の値
	bool colorize = false;       // true: 要素の色を捨てて tint の色にする(明るさは残す)
};

// GPU に送る1つの四角形。HLSL の入力(shaders.h の VSIn)と並びを合わせる
struct Instance {
	float pos[2], dir[2];      // 中心、向き(cos, sin)
	float lmin[2], lmax[2];    // 四角形の範囲(要素の座標、ピクセル)
	float type, chroma, stops, screen;
	float p[8];                // 形ごとの値
	float color[4][4];         // 計算の色空間のリニア × 明るさ、位置
};
static_assert(sizeof(Instance) == 36 * sizeof(float), "shaders.h の VSIn と合わせる");
inline constexpr size_t kMaxInstances = 8192;

// 描く形(Instance::type)
enum class Shape : int { Glow = 0, Ray = 1, Ring = 2 };

// 要素の一覧を四角形の一覧にする。画面にかからないものは省く
void build_instances(const FlareDef& def, const FrameParams& frame, const ColorSetup& color, int width, int height, std::vector<Instance>* out);

} // namespace flare
