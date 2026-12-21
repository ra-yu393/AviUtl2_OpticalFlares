#include "flare_renderer.h"
#include "shaders.h"
#include "state_guard.h"
#include "../core/log.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace flare {

using Microsoft::WRL::ComPtr;

//---------------------------------------------------------------------
// GpuTimer
//---------------------------------------------------------------------
bool GpuTimer::init(ID3D11Device* device) {
	D3D11_QUERY_DESC qd = {};
	for (auto& s : slots_) {
		qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
		if (FAILED(device->CreateQuery(&qd, &s.disjoint))) return false;
		qd.Query = D3D11_QUERY_TIMESTAMP;
		if (FAILED(device->CreateQuery(&qd, &s.start))) return false;
		if (FAILED(device->CreateQuery(&qd, &s.stop))) return false;
	}
	return true;
}

void GpuTimer::begin(ID3D11DeviceContext* ctx) {
	auto& s = slots_[next_];
	if (s.pending || !s.disjoint) { active_ = false; return; } // 回収待ちなら今回は測らない
	ctx->Begin(s.disjoint.Get());
	ctx->End(s.start.Get());
	active_ = true;
}

void GpuTimer::end(ID3D11DeviceContext* ctx) {
	if (!active_) return;
	auto& s = slots_[next_];
	ctx->End(s.stop.Get());
	ctx->End(s.disjoint.Get());
	s.pending = true;
	next_ = (next_ + 1) % kSlots;
	active_ = false;
}

void GpuTimer::collect(ID3D11DeviceContext* ctx) {
	for (auto& s : slots_) {
		if (!s.pending) continue;
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
		if (ctx->GetData(s.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
		UINT64 t0 = 0, t1 = 0;
		if (ctx->GetData(s.start.Get(), &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
		if (ctx->GetData(s.stop.Get(), &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) continue;
		s.pending = false;
		if (dj.Disjoint || dj.Frequency == 0 || t1 < t0) continue;
		samples_[sample_pos_] = double(t1 - t0) * 1000.0 / double(dj.Frequency);
		sample_pos_ = (sample_pos_ + 1) % kAverage;
		sample_count_ = std::min(sample_count_ + 1, kAverage);
	}
}

double GpuTimer::average_ms() const {
	if (sample_count_ == 0) return -1.0;
	double sum = 0;
	for (int i = 0; i < sample_count_; i++) sum += samples_[i];
	return sum / sample_count_;
}

//---------------------------------------------------------------------
// 補助
//---------------------------------------------------------------------
namespace {

struct FrameCB {
	float view_size[2];
	float inv_view_size[2];
	float intensity;
	float time;
	float pad[2];
};
static_assert(sizeof(FrameCB) % 16 == 0, "cbuffer は16バイト単位");

struct CompositeCB {
	UINT size[2];
	UINT mode;
	UINT out_unorm8;
	float exposure;
	float dither;
	float pad[2];
};
static_assert(sizeof(CompositeCB) % 16 == 0, "cbuffer は16バイト単位");

ComPtr<ID3DBlob> compile(const char* source, size_t length, const char* entry, const char* target, const D3D_SHADER_MACRO* defines = nullptr) {
	ComPtr<ID3DBlob> code, errors;
	UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
	HRESULT hr = D3DCompile(source, length, "flare_embedded.hlsl", defines, nullptr, entry, target, flags, 0, &code, &errors);
	if (FAILED(hr)) {
		std::wstring msg = errors ? utf8_to_wide(static_cast<const char*>(errors->GetBufferPointer())) : L"(詳細なし)";
		FERR(L"シェーダーのコンパイルに失敗: %hs (%hs) hr=0x%08X %ls", entry, target, static_cast<unsigned>(hr), msg.c_str());
		return nullptr;
	}
	return code;
}

// TYPELESS をビュー用の型に直す
DXGI_FORMAT view_format(DXGI_FORMAT f) {
	switch (f) {
	case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
	case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
	case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
	case DXGI_FORMAT_R32G32B32A32_TYPELESS: return DXGI_FORMAT_R32G32B32A32_FLOAT;
	default: return f;
	}
}

bool is_srgb(DXGI_FORMAT f) {
	return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

bool is_unorm8(DXGI_FORMAT f) {
	switch (f) {
	case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_R8G8B8A8_TYPELESS:
	case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_TYPELESS:
	case DXGI_FORMAT_B8G8R8X8_UNORM:
		return true;
	default:
		return false;
	}
}

// UAV の宣言型を unorm にするフォーマットか
bool is_unorm(DXGI_FORMAT f) {
	switch (f) {
	case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_R16G16B16A16_UNORM:
	case DXGI_FORMAT_R10G10B10A2_UNORM:
		return true;
	default:
		return false;
	}
}

// 光の色:sRGB の値 → リニア
float srgb_to_linear(float c) {
	c = std::max(c, 0.0f);
	return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

} // namespace

const wchar_t* dxgi_format_name(DXGI_FORMAT format) {
	switch (format) {
	case DXGI_FORMAT_R8G8B8A8_UNORM: return L"R8G8B8A8_UNORM";
	case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return L"R8G8B8A8_UNORM_SRGB";
	case DXGI_FORMAT_R8G8B8A8_TYPELESS: return L"R8G8B8A8_TYPELESS";
	case DXGI_FORMAT_B8G8R8A8_UNORM: return L"B8G8R8A8_UNORM";
	case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return L"B8G8R8A8_UNORM_SRGB";
	case DXGI_FORMAT_B8G8R8A8_TYPELESS: return L"B8G8R8A8_TYPELESS";
	case DXGI_FORMAT_B8G8R8X8_UNORM: return L"B8G8R8X8_UNORM";
	case DXGI_FORMAT_R16G16B16A16_FLOAT: return L"R16G16B16A16_FLOAT";
	case DXGI_FORMAT_R16G16B16A16_UNORM: return L"R16G16B16A16_UNORM";
	case DXGI_FORMAT_R16G16B16A16_TYPELESS: return L"R16G16B16A16_TYPELESS";
	case DXGI_FORMAT_R32G32B32A32_FLOAT: return L"R32G32B32A32_FLOAT";
	case DXGI_FORMAT_R10G10B10A2_UNORM: return L"R10G10B10A2_UNORM";
	default: return L"(その他)";
	}
}

//---------------------------------------------------------------------
// FlareRenderer
//---------------------------------------------------------------------
bool FlareRenderer::init(ID3D11Device* device) {
	ready_ = false;
	device_ = device;
	if (!device_) {
		FERR(L"D3D11デバイスがありません");
		return false;
	}
	if (device_->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) {
		FERR(L"D3D11 機能レベルが 11_0 未満(0x%X)のため描画しません", static_cast<unsigned>(device_->GetFeatureLevel()));
		return false;
	}

	auto el_vs = compile(shaders::kElementHlsl, sizeof(shaders::kElementHlsl) - 1, "vs_element", "vs_5_0");
	auto el_ps = compile(shaders::kElementHlsl, sizeof(shaders::kElementHlsl) - 1, "ps_element", "ps_5_0");
	auto fs_vs = compile(shaders::kCompositeHlsl, sizeof(shaders::kCompositeHlsl) - 1, "vs_fullscreen", "vs_5_0");
	auto co_ps = compile(shaders::kCompositeHlsl, sizeof(shaders::kCompositeHlsl) - 1, "ps_composite", "ps_5_0");
	auto co_cs = compile(shaders::kCompositeHlsl, sizeof(shaders::kCompositeHlsl) - 1, "cs_composite", "cs_5_0");
	const D3D_SHADER_MACRO unorm_defines[] = { { "OUT_UNORM", "1" }, { nullptr, nullptr } };
	auto co_cs_unorm = compile(shaders::kCompositeHlsl, sizeof(shaders::kCompositeHlsl) - 1, "cs_composite", "cs_5_0", unorm_defines);
	if (!el_vs || !el_ps || !fs_vs || !co_ps || !co_cs || !co_cs_unorm) return false;

	if (FAILED(device_->CreateVertexShader(el_vs->GetBufferPointer(), el_vs->GetBufferSize(), nullptr, &vs_element_)) ||
		FAILED(device_->CreatePixelShader(el_ps->GetBufferPointer(), el_ps->GetBufferSize(), nullptr, &ps_element_)) ||
		FAILED(device_->CreateVertexShader(fs_vs->GetBufferPointer(), fs_vs->GetBufferSize(), nullptr, &vs_fullscreen_)) ||
		FAILED(device_->CreatePixelShader(co_ps->GetBufferPointer(), co_ps->GetBufferSize(), nullptr, &ps_composite_)) ||
		FAILED(device_->CreateComputeShader(co_cs->GetBufferPointer(), co_cs->GetBufferSize(), nullptr, &cs_composite_)) ||
		FAILED(device_->CreateComputeShader(co_cs_unorm->GetBufferPointer(), co_cs_unorm->GetBufferSize(), nullptr, &cs_composite_unorm_))) {
		FERR(L"シェーダーオブジェクトの作成に失敗");
		return false;
	}

	D3D11_BUFFER_DESC bd = {};
	bd.Usage = D3D11_USAGE_DYNAMIC;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	bd.ByteWidth = sizeof(FrameCB);
	if (FAILED(device_->CreateBuffer(&bd, nullptr, &frame_cb_))) return false;
	bd.ByteWidth = sizeof(CompositeCB);
	if (FAILED(device_->CreateBuffer(&bd, nullptr, &composite_cb_))) return false;

	bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
	bd.StructureByteStride = sizeof(GpuElement);
	bd.ByteWidth = sizeof(GpuElement) * kMaxElements;
	if (FAILED(device_->CreateBuffer(&bd, nullptr, &element_buffer_))) return false;
	D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.Format = DXGI_FORMAT_UNKNOWN;
	sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	sd.Buffer.FirstElement = 0;
	sd.Buffer.NumElements = kMaxElements;
	if (FAILED(device_->CreateShaderResourceView(element_buffer_.Get(), &sd, &element_srv_))) return false;

	D3D11_BLEND_DESC blend = {};
	blend.RenderTarget[0].BlendEnable = TRUE;
	blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	blend.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
	blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	if (FAILED(device_->CreateBlendState(&blend, &blend_add_))) return false;
	blend.RenderTarget[0].BlendEnable = FALSE;
	if (FAILED(device_->CreateBlendState(&blend, &blend_copy_))) return false;

	D3D11_RASTERIZER_DESC rd = {};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	if (FAILED(device_->CreateRasterizerState(&rd, &raster_))) return false;

	D3D11_DEPTH_STENCIL_DESC dd = {};
	dd.DepthEnable = FALSE;
	dd.StencilEnable = FALSE;
	if (FAILED(device_->CreateDepthStencilState(&dd, &depth_off_))) return false;

	if (!timer_.init(device_.Get())) {
		FWARN(L"GPU時間の計測用クエリを作れません(計測なしで続けます)");
	}

	width_ = height_ = 0;
	ready_ = true;
	return true;
}

bool FlareRenderer::plan(int width, int height) {
	if (!ready_) return false;
	if (width <= 0 || height <= 0 || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
		FWARN(L"作業用テクスチャの大きさが不正です(%dx%d)", width, height);
		return false;
	}
	if (width == width_ && height == height_ && light_tex_) return true;

	light_tex_.Reset();
	light_rtv_.Reset();
	light_srv_.Reset();

	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(width);
	td.Height = static_cast<UINT>(height);
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, &light_tex_)) ||
		FAILED(device_->CreateRenderTargetView(light_tex_.Get(), nullptr, &light_rtv_)) ||
		FAILED(device_->CreateShaderResourceView(light_tex_.Get(), nullptr, &light_srv_))) {
		FERR(L"作業用テクスチャ(RGBA16F %dx%d)の確保に失敗", width, height);
		light_tex_.Reset();
		width_ = height_ = 0;
		return false;
	}
	width_ = width;
	height_ = height;
	FINFO(L"計画: 作業用テクスチャ RGBA16F %dx%d を確保(%.1f MB)", width, height, width * height * 8.0 / (1024.0 * 1024.0));
	return true;
}

void FlareRenderer::build_test_elements(const FlareParams& p, std::vector<GpuElement>& out) const {
	out.clear();
	const float base = static_cast<float>(std::min(width_, height_)) * std::max(p.scale, 0.0f);
	if (base <= 0.0f) return;
	const float lin[3] = { srgb_to_linear(p.color[0]), srgb_to_linear(p.color[1]), srgb_to_linear(p.color[2]) };
	const float lx = p.light_x, ly = p.light_y;
	const float dx = p.center_x - lx, dy = p.center_y - ly;

	auto add = [&](float x, float y, float w, float h, float r, float g, float b, float k, int type, float p0, float p1, float rot) {
		GpuElement e = {};
		e.pos[0] = x; e.pos[1] = y;
		e.size[0] = w; e.size[1] = h;
		e.color[0] = r; e.color[1] = g; e.color[2] = b; e.color[3] = k;
		e.type = static_cast<float>(type);
		e.param0 = p0;
		e.param1 = p1;
		e.rotation = rot;
		out.push_back(e);
	};

	// 光源の Glow(広い)と芯(狭い)
	add(lx, ly, base * 1.4f, base * 1.4f, lin[0], lin[1], lin[2], 0.6f, 0, 7.0f, 0, 0);
	add(lx, ly, base * 0.22f, base * 0.22f, 1.0f, 1.0f, 1.0f, 2.0f, 0, 9.0f, 0, 0);
	// Ring
	add(lx, ly, base * 0.55f, base * 0.55f, lin[0], lin[1], lin[2], 0.12f, 1, 0.82f, 0.05f, 0);
	// Streak(横)
	add(lx, ly, static_cast<float>(width_) * 1.1f * p.scale, base * 0.07f, lin[0] * 0.6f, lin[1] * 0.8f, 1.0f, 0.9f, 3, 5.0f, 0, 0);
	// 光軸上のゴースト(中心をはさんで反対側まで)
	struct Ghost { float t, size, r, g, b, k; };
	const Ghost ghosts[] = {
		{ 0.35f, 0.05f, 1.0f, 0.8f, 0.5f, 0.20f },
		{ 0.60f, 0.12f, 0.5f, 1.0f, 0.6f, 0.08f },
		{ 0.90f, 0.07f, 0.6f, 0.7f, 1.0f, 0.12f },
		{ 1.25f, 0.20f, 1.0f, 0.6f, 0.9f, 0.05f },
		{ 1.60f, 0.10f, 0.7f, 1.0f, 1.0f, 0.10f },
		{ 2.00f, 0.32f, 1.0f, 0.9f, 0.6f, 0.04f },
	};
	for (const auto& g : ghosts) {
		const float s = base * g.size;
		add(lx + dx * g.t, ly + dy * g.t, s, s, g.r * lin[0], g.g * lin[1], g.b * lin[2], g.k, 2, 0.75f, 0, 0);
	}
	if (out.size() > kMaxElements) out.resize(kMaxElements);
}

bool FlareRenderer::render_light(ID3D11DeviceContext* ctx, const FlareParams& params) {
	if (!ready_ || !light_tex_) return false;
	build_test_elements(params, elements_);

	const float clear[4] = { 0, 0, 0, 0 };
	ctx->ClearRenderTargetView(light_rtv_.Get(), clear);
	if (elements_.empty()) return true;

	D3D11_MAPPED_SUBRESOURCE mapped = {};
	if (FAILED(ctx->Map(frame_cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
	FrameCB cb = {};
	cb.view_size[0] = static_cast<float>(width_);
	cb.view_size[1] = static_cast<float>(height_);
	cb.inv_view_size[0] = 1.0f / width_;
	cb.inv_view_size[1] = 1.0f / height_;
	cb.intensity = std::max(params.intensity, 0.0f);
	cb.time = params.time;
	std::memcpy(mapped.pData, &cb, sizeof(cb));
	ctx->Unmap(frame_cb_.Get(), 0);

	if (FAILED(ctx->Map(element_buffer_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
	std::memcpy(mapped.pData, elements_.data(), elements_.size() * sizeof(GpuElement));
	ctx->Unmap(element_buffer_.Get(), 0);

	ctx->IASetInputLayout(nullptr);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ID3D11Buffer* null_vb = nullptr;
	UINT zero = 0;
	ctx->IASetVertexBuffers(0, 1, &null_vb, &zero, &zero);
	ctx->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
	ctx->GSSetShader(nullptr, nullptr, 0);
	ctx->HSSetShader(nullptr, nullptr, 0);
	ctx->DSSetShader(nullptr, nullptr, 0);

	ctx->VSSetShader(vs_element_.Get(), nullptr, 0);
	ID3D11Buffer* cbs[] = { frame_cb_.Get() };
	ctx->VSSetConstantBuffers(0, 1, cbs);
	ID3D11ShaderResourceView* srvs[] = { element_srv_.Get() };
	ctx->VSSetShaderResources(0, 1, srvs);
	ctx->PSSetShader(ps_element_.Get(), nullptr, 0);
	ctx->PSSetConstantBuffers(0, 1, cbs);

	D3D11_VIEWPORT vp = { 0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1 };
	ctx->RSSetViewports(1, &vp);
	ctx->RSSetState(raster_.Get());
	ID3D11RenderTargetView* rtv = light_rtv_.Get();
	ctx->OMSetRenderTargets(1, &rtv, nullptr);
	const float bf[4] = { 0, 0, 0, 0 };
	ctx->OMSetBlendState(blend_add_.Get(), bf, 0xffffffff);
	ctx->OMSetDepthStencilState(depth_off_.Get(), 0);

	ctx->DrawInstanced(4, static_cast<UINT>(elements_.size()), 0, 0);

	ID3D11ShaderResourceView* null_srv = nullptr;
	ctx->VSSetShaderResources(0, 1, &null_srv);
	ctx->OMSetRenderTargets(0, nullptr, nullptr);
	return true;
}

bool FlareRenderer::ensure_source_copy(const D3D11_TEXTURE2D_DESC& desc) {
	if (source_copy_ && source_desc_.Width == desc.Width && source_desc_.Height == desc.Height && source_desc_.Format == desc.Format) {
		return true;
	}
	source_copy_.Reset();
	source_srv_.Reset();
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = desc.Width;
	td.Height = desc.Height;
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = desc.Format;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, &source_copy_))) {
		FERR(L"元画像のコピー用テクスチャを作れません(%ls)", dxgi_format_name(desc.Format));
		return false;
	}
	D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.Format = view_format(desc.Format);
	sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	sd.Texture2D.MipLevels = 1;
	if (FAILED(device_->CreateShaderResourceView(source_copy_.Get(), &sd, &source_srv_))) {
		FERR(L"元画像のコピー用SRVを作れません");
		source_copy_.Reset();
		return false;
	}
	source_desc_ = td;
	return true;
}

bool FlareRenderer::composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const CompositeParams& params, const wchar_t** path) {
	if (path) *path = L"なし";
	if (!ready_ || !light_tex_ || !dst) return false;

	D3D11_TEXTURE2D_DESC desc = {};
	dst->GetDesc(&desc);
	if (static_cast<int>(desc.Width) != width_ || static_cast<int>(desc.Height) != height_) {
		FWARN(L"出力先の大きさ(%ux%u)が計画(%dx%d)と違います", desc.Width, desc.Height, width_, height_);
		return false;
	}
	if (desc.SampleDesc.Count != 1) {
		FWARN(L"出力先がMSAA(%u)のため合成できません", desc.SampleDesc.Count);
		return false;
	}
	const DXGI_FORMAT vf = view_format(desc.Format);

	ID3D11ShaderResourceView* src_srv = nullptr;
	if (params.mode == CompositeMode::AddOverSource) {
		if (!ensure_source_copy(desc)) return false;
		ctx->CopyResource(source_copy_.Get(), dst);
		src_srv = source_srv_.Get();
	}

	D3D11_MAPPED_SUBRESOURCE mapped = {};
	if (FAILED(ctx->Map(composite_cb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
	CompositeCB cb = {};
	cb.size[0] = desc.Width;
	cb.size[1] = desc.Height;
	cb.mode = static_cast<UINT>(params.mode);
	cb.out_unorm8 = is_unorm8(desc.Format) ? 1u : 0u;
	cb.exposure = params.exposure;
	cb.dither = params.dither;
	std::memcpy(mapped.pData, &cb, sizeof(cb));
	ctx->Unmap(composite_cb_.Get(), 0);

	ID3D11Buffer* cbs[] = { composite_cb_.Get() };
	ID3D11ShaderResourceView* srvs[2] = { light_srv_.Get(), src_srv };

	UINT support = 0;
	device_->CheckFormatSupport(vf, &support);
	const bool uav_ok = (desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) && !is_srgb(desc.Format) &&
		(support & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW);
	const bool rtv_ok = (desc.BindFlags & D3D11_BIND_RENDER_TARGET) != 0;

	if (uav_ok) {
		D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {};
		ud.Format = vf;
		ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
		ComPtr<ID3D11UnorderedAccessView> uav;
		if (SUCCEEDED(device_->CreateUnorderedAccessView(dst, &ud, &uav))) {
			const bool unorm_out = is_unorm(vf);
			ctx->CSSetShader(unorm_out ? cs_composite_unorm_.Get() : cs_composite_.Get(), nullptr, 0);
			ctx->CSSetConstantBuffers(0, 1, cbs);
			ctx->CSSetShaderResources(0, 2, srvs);
			ID3D11UnorderedAccessView* u = uav.Get();
			ctx->CSSetUnorderedAccessViews(0, 1, &u, nullptr);
			ctx->Dispatch((desc.Width + 7) / 8, (desc.Height + 7) / 8, 1);
			ID3D11UnorderedAccessView* null_uav = nullptr;
			ID3D11ShaderResourceView* null_srvs[2] = {};
			ctx->CSSetUnorderedAccessViews(0, 1, &null_uav, nullptr);
			ctx->CSSetShaderResources(0, 2, null_srvs);
			if (path) *path = unorm_out ? L"CS/UAV(unorm)" : L"CS/UAV(float)";
			return true;
		}
		FWARN(L"UAVの作成に失敗したのでPSで合成します");
	}
	if (rtv_ok) {
		D3D11_RENDER_TARGET_VIEW_DESC rd = {};
		rd.Format = vf;
		rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
		ComPtr<ID3D11RenderTargetView> rtv;
		if (FAILED(device_->CreateRenderTargetView(dst, &rd, &rtv))) {
			FERR(L"RTVの作成に失敗(%ls)", dxgi_format_name(desc.Format));
			return false;
		}
		ctx->IASetInputLayout(nullptr);
		ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		ctx->VSSetShader(vs_fullscreen_.Get(), nullptr, 0);
		ctx->PSSetShader(ps_composite_.Get(), nullptr, 0);
		ctx->PSSetConstantBuffers(0, 1, cbs);
		ctx->PSSetShaderResources(0, 2, srvs);
		D3D11_VIEWPORT vp = { 0, 0, static_cast<float>(desc.Width), static_cast<float>(desc.Height), 0, 1 };
		ctx->RSSetViewports(1, &vp);
		ctx->RSSetState(raster_.Get());
		ID3D11RenderTargetView* r = rtv.Get();
		ctx->OMSetRenderTargets(1, &r, nullptr);
		const float bf[4] = { 0, 0, 0, 0 };
		ctx->OMSetBlendState(blend_copy_.Get(), bf, 0xffffffff);
		ctx->OMSetDepthStencilState(depth_off_.Get(), 0);
		ctx->Draw(3, 0);
		ID3D11ShaderResourceView* null_srvs[2] = {};
		ctx->PSSetShaderResources(0, 2, null_srvs);
		ctx->OMSetRenderTargets(0, nullptr, nullptr);
		if (path) *path = L"PS/RTV";
		return true;
	}
	FERR(L"出力先(%ls bind=0x%X)は UAV も RTV も使えません", dxgi_format_name(desc.Format), desc.BindFlags);
	return false;
}

} // namespace flare
