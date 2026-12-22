#pragma once
#include "host.h"
#include "../gpu/grid_sampler.h"

struct ID3D11DeviceContext;

namespace flare::host {

// 描画の中で光源を決める。image はフィルタ効果を掛ける画像(メディアオブジェクトなら nullptr)。
// width x height は描く画像の大きさ。結果は中心からのずれ(ピクセル)
LightSnapshot resolve_lights(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, GridSampler& sampler, const FlareSettings& settings, ID3D11Texture2D* image, int width, int height);
// 編集ウィンドウのために覚えておく
void remember_lights(FILTER_PROC_VIDEO* video, const LightSnapshot& snapshot);

} // namespace flare::host
