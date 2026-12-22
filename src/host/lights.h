#pragma once
#include "host.h"
#include "../gpu/grid_sampler.h"

struct ID3D11DeviceContext;

namespace flare::host {

// フレアを描く面(メディアオブジェクト)を、カメラが動いても画面にぴったり重なるように置いた結果
struct PinnedPlane {
	bool pinned = false; // カメラ制御の対象でなければ false(何もしない)
	Transform2D own;     // フレアのオブジェクトの「標準描画」の置き方。画面の上の平行移動・回転・拡大として扱う
};
PinnedPlane pin_to_screen(FILTER_PROC_VIDEO* video);

// 描画の中で光源を決める。image はフィルタ効果を掛ける画像(メディアオブジェクトなら nullptr)。
// width x height は描く画像の大きさ。結果は中心からのずれ(ピクセル)
LightSnapshot resolve_lights(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, GridSampler& sampler, const FlareSettings& settings, ID3D11Texture2D* image, const PinnedPlane& plane, int width, int height);
// 編集ウィンドウのために覚えておく
void remember_lights(FILTER_PROC_VIDEO* video, const LightSnapshot& snapshot);

} // namespace flare::host
