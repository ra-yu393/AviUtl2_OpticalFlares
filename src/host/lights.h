#pragma once
#include "host.h"
#include "../gpu/grid_sampler.h"
#include <wrl/client.h>
#include <tuple>

struct ID3D11DeviceContext;

namespace flare::host {

// フレアを描く面(メディアオブジェクト)を、カメラが動いても画面にぴったり重なるように置いた結果
struct PinnedPlane {
	bool pinned = false; // カメラ制御の対象でなければ false(何もしない)
	Transform2D own;     // フレアのオブジェクトの「標準描画」の置き方。画面の上の平行移動・回転・拡大として扱う
};
PinnedPlane pin_to_screen(FILTER_PROC_VIDEO* video);

// ほかのレイヤーのオブジェクトの絵。本体は、絵を作るときに相手のフィルタ(別のフレアかもしれない)も動かすので、
// レンダラーを使い始める前にそろえておく
class LayerImages {
public:
	// 光源・隠すもの・光の筋・照り返し・要素の画像に使うレイヤーの絵を集める。has_image はフィルタ効果のとき true
	void collect(FILTER_PROC_VIDEO* video, const FlareSettings& settings, const FlareDef& flare, bool has_image);
	// layer は 0 から数えた番号。無ければ nullptr
	ID3D11Texture2D* get(int layer) const;

private:
	struct Image { int layer; Microsoft::WRL::ComPtr<ID3D11Texture2D> texture; };
	std::vector<Image> images_;
};

// 光源を探す絵と、隠すものの絵は大きさが違うことが多いので、作業用の画像を分ける。
// 隠すものごとにも分けて、全部を GPU に頼んでから結果を待つ
struct LightSamplers { GridSampler source, occluder[1 + std::tuple_size<decltype(OcclusionOptions::extra)>::value]; };

// 絵(明るい部分・形の輪郭)から見つけた光源。モーションブラーでは、絵を調べなおさずに置き方だけを変える
struct PictureLights {
	SampleGrid grid;
	std::vector<LightSource> found; // 座標は絵の中の 0〜1
	float width = 0, height = 0;    // 絵の大きさ
	OBJECT_HANDLE target = nullptr; // レイヤーの絵なら、そのオブジェクト
	Transform2D place;              // それ以外の絵の、描く画像の中への置き方
};

// 描画の中で光源を決める。image はフィルタ効果を掛ける画像(メディアオブジェクトなら nullptr)。
// width x height は描く画像の大きさ。結果は中心からのずれ(ピクセル)
// picture には、絵から見つけた光源が入る(lights_at で使う)
LightSnapshot resolve_lights(FILTER_PROC_VIDEO* video, ID3D11DeviceContext* ctx, LightSamplers& samplers, const FlareSettings& settings, ID3D11Texture2D* image, const LayerImages& layers, const PinnedPlane& plane, int width, int height, PictureLights* picture);
// 光の筋と照り返しに使う絵と光源。frame は、now の open を光源にして作ったもの
SceneParams resolve_scene(FILTER_PROC_VIDEO* video, const FlareSettings& settings, const FrameParams& frame, ID3D11Texture2D* image, const LayerImages& layers, int width, int height, LightSnapshot* now);
// 今から settings.shift 秒だけ離れた時刻の光源。now は今の時刻の結果で、隠れ具合とカメラはそのまま使う
std::vector<LightSource> lights_at(FILTER_PROC_VIDEO* video, const FlareSettings& settings, const LightSnapshot& now, const PictureLights& picture, int width, int height);
int64_t object_id(FILTER_PROC_VIDEO* video);
// 編集ウィンドウのために覚えておく
void remember_lights(FILTER_PROC_VIDEO* video, const LightSnapshot& snapshot);

} // namespace flare::host
