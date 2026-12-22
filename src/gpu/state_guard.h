#pragma once
#include <d3d11.h>
#include <wrl/client.h>

namespace flare {

// 本体のデバイスコンテキストを借りて描くときに、触るステートを保存して戻す。
// (本体がどのステートを前提にしているか分からないので、使うものは全部戻す)
class StateGuard {
public:
	explicit StateGuard(ID3D11DeviceContext* ctx);
	~StateGuard();
	StateGuard(const StateGuard&) = delete;
	StateGuard& operator=(const StateGuard&) = delete;

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	static constexpr UINT kSrv = 3;
	ID3D11DeviceContext* ctx_;
	// IA
	ComPtr<ID3D11InputLayout> input_layout_;
	D3D11_PRIMITIVE_TOPOLOGY topology_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ComPtr<ID3D11Buffer> vb_;
	UINT vb_stride_ = 0, vb_offset_ = 0;
	ComPtr<ID3D11Buffer> ib_;
	DXGI_FORMAT ib_format_ = DXGI_FORMAT_UNKNOWN;
	UINT ib_offset_ = 0;
	// VS
	ComPtr<ID3D11VertexShader> vs_;
	ComPtr<ID3D11Buffer> vs_cb_;
	ComPtr<ID3D11ShaderResourceView> vs_srv_;
	// PS
	ComPtr<ID3D11PixelShader> ps_;
	ComPtr<ID3D11Buffer> ps_cb_;
	ComPtr<ID3D11ShaderResourceView> ps_srv_[kSrv];
	ComPtr<ID3D11SamplerState> ps_sampler_[2];
	// GS/HS/DS(念のため外して戻す)
	ComPtr<ID3D11GeometryShader> gs_;
	ComPtr<ID3D11HullShader> hs_;
	ComPtr<ID3D11DomainShader> ds_;
	// RS
	ComPtr<ID3D11RasterizerState> rs_;
	UINT viewport_count_ = 0;
	D3D11_VIEWPORT viewports_[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
	UINT scissor_count_ = 0;
	D3D11_RECT scissors_[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
	// OM
	ComPtr<ID3D11RenderTargetView> rtv_[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
	ComPtr<ID3D11DepthStencilView> dsv_;
	ComPtr<ID3D11BlendState> blend_;
	FLOAT blend_factor_[4] = {};
	UINT sample_mask_ = 0xffffffff;
	ComPtr<ID3D11DepthStencilState> depth_;
	UINT stencil_ref_ = 0;
	// CS
	ComPtr<ID3D11ComputeShader> cs_;
	ComPtr<ID3D11Buffer> cs_cb_;
	ComPtr<ID3D11ShaderResourceView> cs_srv_[kSrv];
	ComPtr<ID3D11UnorderedAccessView> cs_uav_;
	ComPtr<ID3D11SamplerState> cs_sampler_;
};

} // namespace flare
