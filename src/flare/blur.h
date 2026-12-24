#pragma once
#include "layout.h"

#include <memory>
#include <vector>

// モーションブラー: シャッターが開いている間の動きを、部品ごとに読み取って四角形に持たせる。
// 平均はシェーダーが1つの四角形の中で求める(shaders.h の moving)
namespace flare {

// シャッターが開いている間の、ある時刻の様子
struct ShutterKey {
	std::shared_ptr<const FlareDef> flare;
	FrameParams frame;
};
// 等しい間隔に並べた時刻。数は shutter_keys で決める(2 の累乗 + 1)
using Shutter = std::vector<ShutterKey>;

// シャッター角度(度)。360 で1フレームの間ずっと開いている
inline constexpr float kMaxShutterAngle = 720.0f;
// 角度に合った時刻の数。間隔が 1/8 フレームほどになる
size_t shutter_keys(float angle);

// 四角形の数の上限。動きを分けて増えた分を含む
inline constexpr size_t kMaxBlurred = kMaxInstances * 2;

// 要素の一覧を、shutter の間の動きを持つ四角形の一覧にする。止まっている部品は build_instances と同じになる。
// length には、いちばん大きく動いた部品の動き(ピクセル)が入る
void build_blurred(const Shutter& shutter, const ColorSetup& color, int width, int height, const std::vector<MediaInfo>& media, std::vector<Instance>* out, float margin_x = 0, float margin_y = 0, float* length = nullptr);

} // namespace flare
