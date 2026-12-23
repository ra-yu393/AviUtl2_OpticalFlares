#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <functional>

namespace flare {

// 描くのにかかるGPU時間を、終わるのを待ちながら測る(編集ウィンドウの「重さ」用)。
// 描画のたびに測る診断の GpuTimer と違って、待つ間は画面が止まる
class GpuMeter {
public:
	bool init(ID3D11Device* device);
	// draw を budget_ms くらいの間くり返し、まん中の値(ミリ秒)を返す。描けないか測れなければ負の値
	double measure(ID3D11DeviceContext* ctx, const std::function<bool()>& draw, double budget_ms);

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	ComPtr<ID3D11Query> disjoint_, start_, stop_;
};

} // namespace flare
