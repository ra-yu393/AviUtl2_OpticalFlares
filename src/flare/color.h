#pragma once
#include <array>

// 色の計算(CPU側)。行列は色度座標から作る
namespace flare {

using Vec3 = std::array<float, 3>;
using Mat3 = std::array<Vec3, 3>; // 行の並び

// 本体の画像の色空間(値の意味)
enum class InputSpace : int { sRGB = 0, Rec709 = 1, DisplayP3 = 2, Rec2020 = 3 };
// 光を計算する色空間(すべてリニア)
enum class WorkSpace : int { SameAsInput = 0, Rec2020 = 1, ACEScg = 2 };

float srgb_to_linear(float v);
float linear_to_srgb(float v);
Vec3 mul(const Mat3& m, const Vec3& v);

struct ColorSetup {
	bool srgb_curve = true; // false ならべき(gamma)
	float gamma = 2.4f;
	Mat3 to_work{};     // 入力のリニア → 計算
	Mat3 from_work{};   // 計算 → 入力のリニア
	Mat3 srgb_to_work{}; // sRGB のリニア(色の設定)→ 計算
	Vec3 luma{};        // 計算の RGB の輝度の係数
};
ColorSetup make_color_setup(InputSpace input, WorkSpace work);

} // namespace flare
