#pragma once
#include <d3d11.h>
#include <wrl/client.h>

#include "../flare/source.h"

namespace flare {

// 升目の value に入れるもの(shaders.h の GridCB と合わせる)
enum class GridValue : int {
	Light = 0, // 明るさ。升目より小さい光も残るように、明るい所を重くする
	Alpha,     // 不透明度
	Bright,    // 明るい所の割合
	Dark,      // 暗い所の割合
};
struct GridRequest {
	GridValue value = GridValue::Light;
	int short_side = 128;               // 升目の、短い辺の数
	float threshold = 0.5f, soft = 0.2f; // Bright と Dark: 分かれ目(sRGB の値)と、そのなだらかさ
	bool opaque = false;                // 画像の不透明度を無視して、全体を不透明とみなす
};

// 画像を粗い升目に縮めて、CPU へ持ってくる(光源を自動で作る・隠れ具合を調べる)。
// 縮めるのはコンピュートシェーダー。結果はそのフレームで使うので、GPU が終わるのを待つ
class GridSampler {
public:
	// 失敗したら理由をログに出して false。画像がそのままでは読めなければ写しを作る
	bool sample(ID3D11DeviceContext* ctx, ID3D11Texture2D* image, const GridRequest& request, SampleGrid* out) { return start(ctx, image, request) && read(ctx, out); }
	// sample を2つに分けたもの。絵がいくつもあるときは、先に全部 start しておくと、GPU を待つのが1回分で済む
	bool start(ID3D11DeviceContext* ctx, ID3D11Texture2D* image, const GridRequest& request);
	bool read(ID3D11DeviceContext* ctx, SampleGrid* out);

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	bool init(ID3D11Device* device);
	bool plan(int w, int h);
	bool give_up(const wchar_t* why);

	ComPtr<ID3D11Device> device_;
	bool failed_ = false, warned_ = false;
	ComPtr<ID3D11ComputeShader> cs_;
	ComPtr<ID3D11Buffer> cb_;
	ComPtr<ID3D11Texture2D> grid_, staging_;
	ComPtr<ID3D11UnorderedAccessView> uav_;
	int w_ = 0, h_ = 0;
	D3D11_TEXTURE2D_DESC asked_ = {}; // 最後に頼まれた画像(ログ用)
	D3D11_TEXTURE2D_DESC copy_desc_ = {};
	ComPtr<ID3D11Texture2D> copy_;
	ComPtr<ID3D11ShaderResourceView> copy_srv_;
};

} // namespace flare
