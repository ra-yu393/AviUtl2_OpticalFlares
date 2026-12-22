#pragma once
#include <d3d11.h>
#include <wrl/client.h>

#include "../flare/source.h"

namespace flare {

// 画像を粗い升目に縮めて、CPU へ持ってくる(光源を自動で作るため)。
// 縮めるのはコンピュートシェーダー。結果はそのフレームで使うので、GPU が終わるのを待つ
class GridSampler {
public:
	// 失敗したら理由をログに出して false。画像がそのままでは読めなければ写しを作る
	bool sample(ID3D11DeviceContext* ctx, ID3D11Texture2D* image, int short_side, bool alpha, SampleGrid* out);

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	bool init(ID3D11Device* device);
	bool plan(int w, int h);

	ComPtr<ID3D11Device> device_;
	bool failed_ = false, warned_ = false;
	ComPtr<ID3D11ComputeShader> cs_;
	ComPtr<ID3D11Buffer> cb_;
	ComPtr<ID3D11Texture2D> grid_, staging_;
	ComPtr<ID3D11UnorderedAccessView> uav_;
	int w_ = 0, h_ = 0;
	D3D11_TEXTURE2D_DESC copy_desc_ = {};
	ComPtr<ID3D11Texture2D> copy_;
	ComPtr<ID3D11ShaderResourceView> copy_srv_;
};

} // namespace flare
