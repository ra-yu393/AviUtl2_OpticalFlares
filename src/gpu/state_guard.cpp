#include "state_guard.h"

namespace flare {

StateGuard::StateGuard(ID3D11DeviceContext* ctx) : ctx_(ctx) {
	ctx_->IAGetInputLayout(&input_layout_);
	ctx_->IAGetPrimitiveTopology(&topology_);
	ctx_->IAGetVertexBuffers(0, 1, &vb_, &vb_stride_, &vb_offset_);
	ctx_->IAGetIndexBuffer(&ib_, &ib_format_, &ib_offset_);

	ctx_->VSGetShader(&vs_, nullptr, nullptr);
	ctx_->VSGetConstantBuffers(0, 1, &vs_cb_);
	ctx_->VSGetShaderResources(0, 1, &vs_srv_);

	ctx_->PSGetShader(&ps_, nullptr, nullptr);
	ctx_->PSGetConstantBuffers(0, 1, &ps_cb_);
	ID3D11ShaderResourceView* ps_srv[kSrv] = {};
	ctx_->PSGetShaderResources(0, kSrv, ps_srv);
	for (UINT i = 0; i < kSrv; i++) ps_srv_[i].Attach(ps_srv[i]);
	ID3D11SamplerState* ps_sampler[2] = {};
	ctx_->PSGetSamplers(0, 2, ps_sampler);
	for (size_t i = 0; i < 2; i++) ps_sampler_[i].Attach(ps_sampler[i]);

	ctx_->GSGetShader(&gs_, nullptr, nullptr);
	ctx_->HSGetShader(&hs_, nullptr, nullptr);
	ctx_->DSGetShader(&ds_, nullptr, nullptr);

	ctx_->RSGetState(&rs_);
	viewport_count_ = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
	ctx_->RSGetViewports(&viewport_count_, viewports_);
	scissor_count_ = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
	ctx_->RSGetScissorRects(&scissor_count_, scissors_);

	ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
	ctx_->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv_);
	for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++) rtv_[i].Attach(rtv[i]);
	ctx_->OMGetBlendState(&blend_, blend_factor_, &sample_mask_);
	ctx_->OMGetDepthStencilState(&depth_, &stencil_ref_);

	ctx_->CSGetShader(&cs_, nullptr, nullptr);
	ctx_->CSGetConstantBuffers(0, 1, &cs_cb_);
	ID3D11ShaderResourceView* cs_srv[kSrv] = {};
	ctx_->CSGetShaderResources(0, kSrv, cs_srv);
	for (UINT i = 0; i < kSrv; i++) cs_srv_[i].Attach(cs_srv[i]);
	ctx_->CSGetUnorderedAccessViews(0, 1, &cs_uav_);
	ctx_->CSGetSamplers(0, 1, &cs_sampler_);
}

StateGuard::~StateGuard() {
	// 先に自分の出力を外してから戻す(SRV と UAV/RTV の衝突を避ける)
	ID3D11UnorderedAccessView* null_uav = nullptr;
	ctx_->CSSetUnorderedAccessViews(0, 1, &null_uav, nullptr);
	ctx_->OMSetRenderTargets(0, nullptr, nullptr);

	ctx_->IASetInputLayout(input_layout_.Get());
	ctx_->IASetPrimitiveTopology(topology_);
	ID3D11Buffer* vb = vb_.Get();
	ctx_->IASetVertexBuffers(0, 1, &vb, &vb_stride_, &vb_offset_);
	ctx_->IASetIndexBuffer(ib_.Get(), ib_format_, ib_offset_);

	ctx_->VSSetShader(vs_.Get(), nullptr, 0);
	ID3D11Buffer* vs_cb = vs_cb_.Get();
	ctx_->VSSetConstantBuffers(0, 1, &vs_cb);
	ID3D11ShaderResourceView* vs_srv = vs_srv_.Get();
	ctx_->VSSetShaderResources(0, 1, &vs_srv);

	ctx_->PSSetShader(ps_.Get(), nullptr, 0);
	ID3D11Buffer* ps_cb = ps_cb_.Get();
	ctx_->PSSetConstantBuffers(0, 1, &ps_cb);
	ID3D11ShaderResourceView* ps_srv[kSrv];
	for (UINT i = 0; i < kSrv; i++) ps_srv[i] = ps_srv_[i].Get();
	ctx_->PSSetShaderResources(0, kSrv, ps_srv);
	ID3D11SamplerState* const ps_sampler[2] = { ps_sampler_[0].Get(), ps_sampler_[1].Get() };
	ctx_->PSSetSamplers(0, 2, ps_sampler);

	ctx_->GSSetShader(gs_.Get(), nullptr, 0);
	ctx_->HSSetShader(hs_.Get(), nullptr, 0);
	ctx_->DSSetShader(ds_.Get(), nullptr, 0);

	ctx_->RSSetState(rs_.Get());
	ctx_->RSSetViewports(viewport_count_, viewports_);
	ctx_->RSSetScissorRects(scissor_count_, scissors_);

	ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
	for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++) rtv[i] = rtv_[i].Get();
	ctx_->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv_.Get());
	ctx_->OMSetBlendState(blend_.Get(), blend_factor_, sample_mask_);
	ctx_->OMSetDepthStencilState(depth_.Get(), stencil_ref_);

	ctx_->CSSetShader(cs_.Get(), nullptr, 0);
	ID3D11Buffer* cs_cb = cs_cb_.Get();
	ctx_->CSSetConstantBuffers(0, 1, &cs_cb);
	ID3D11ShaderResourceView* cs_srv[kSrv];
	for (UINT i = 0; i < kSrv; i++) cs_srv[i] = cs_srv_[i].Get();
	ctx_->CSSetShaderResources(0, kSrv, cs_srv);
	ID3D11UnorderedAccessView* cs_uav = cs_uav_.Get();
	ctx_->CSSetUnorderedAccessViews(0, 1, &cs_uav, nullptr);
	ID3D11SamplerState* cs_sampler = cs_sampler_.Get();
	ctx_->CSSetSamplers(0, 1, &cs_sampler);
}

} // namespace flare
