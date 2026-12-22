#include "flare_renderer.h"
#include "shaders.h"
#include "../core/log.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <string>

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

// shaders.h の PostCB と並びを合わせる
struct PostCB {
	int size[4];
	int opt[4];
	float val[4];
	float grade[4];
	float to_work[3][4];
	float from_work[3][4];
	float luma[4];
};
struct ViewCB {
	float view[4];
	float srgb_to_work[3][4];
};
static_assert(sizeof(PostCB) == 176, "shaders.h の PostCB と合わせる");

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

} // namespace

ComPtr<ID3DBlob> compile_shader(const char* source, size_t length, const char* entry, const char* target, const D3D_SHADER_MACRO* defines) {
	// 1つのプロセスの中では1回だけコンパイルする(本体・窓・サムネイルで同じものを使う)
	static std::mutex mutex;
	static std::map<std::string, ComPtr<ID3DBlob>> cache;
	std::string key = std::string(entry) + "/" + target;
	for (const D3D_SHADER_MACRO* d = defines; d && d->Name; d++) key += std::string("/") + d->Name + "=" + d->Definition;
	std::lock_guard<std::mutex> lock(mutex);
	const auto it = cache.find(key);
	if (it != cache.end()) return it->second;

	ComPtr<ID3DBlob> code, errors;
	UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
	HRESULT hr = D3DCompile(source, length, "flare_embedded.hlsl", defines, nullptr, entry, target, flags, 0, &code, &errors);
	if (FAILED(hr)) {
		std::wstring msg = errors ? utf8_to_wide(static_cast<const char*>(errors->GetBufferPointer())) : L"(詳細なし)";
		FERR(L"シェーダーのコンパイルに失敗: %hs (%hs) hr=0x%08X %ls", entry, target, static_cast<unsigned>(hr), msg.c_str());
		return nullptr;
	}
	cache[key] = code;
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

	const char* el = shaders::kElementHlsl;
	const char* po = shaders::kPostHlsl;
	const size_t el_n = sizeof(shaders::kElementHlsl) - 1, po_n = sizeof(shaders::kPostHlsl) - 1;
#ifdef FLARE_TEST_NO_UNORM_UAV // 試験用: 古い Wine のコンパイラは unorm float4 を読めない
	const D3D_SHADER_MACRO unorm[] = { { "OUT_TYPE", "float4" }, { nullptr, nullptr } };
#else
	const D3D_SHADER_MACRO unorm[] = { { "OUT_TYPE", "unorm float4" }, { nullptr, nullptr } };
#endif
	auto vs = [&](const char* src, size_t n, const char* entry, ComPtr<ID3D11VertexShader>& out) {
		auto code = compile_shader(src, n, entry, "vs_5_0");
		if (code && FAILED(device_->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out))) code.Reset();
		return code;
	};
	auto ps = [&](const char* src, size_t n, const char* entry, ComPtr<ID3D11PixelShader>& out, const D3D_SHADER_MACRO* defines = nullptr) {
		auto code = compile_shader(src, n, entry, "ps_5_0", defines);
		return code && SUCCEEDED(device_->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out));
	};
	auto cs = [&](const char* entry, ComPtr<ID3D11ComputeShader>& out, const D3D_SHADER_MACRO* defines = nullptr) {
		auto code = compile_shader(po, po_n, entry, "cs_5_0", defines);
		return code && SUCCEEDED(device_->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &out));
	};
	const ULONGLONG compile_start = GetTickCount64();
	auto el_vs = vs(el, el_n, "vs_element", vs_element_);
	const char* family_names[] = { "0", "1", "2" };
	bool families = el_vs != nullptr;
	for (int i = 0; i < static_cast<int>(Family::Count); i++) {
		const D3D_SHADER_MACRO family[] = { { "FAMILY", family_names[i] }, { nullptr, nullptr } };
		families = families && ps(el, el_n, "ps_element", ps_element_[i], family);
	}
	if (!families || !vs(po, po_n, "vs_fullscreen", vs_fullscreen_) ||
		!ps(po, po_n, "ps_composite", ps_composite_) || !cs("cs_down", cs_down_) || !cs("cs_up", cs_up_) ||
		!cs("cs_composite", cs_composite_) || !cs("cs_composite", cs_composite_unorm_, unorm)) {
		FERR(L"シェーダーを用意できません");
		return false;
	}
	FINFO(L"シェーダーのコンパイル: %llu ミリ秒", GetTickCount64() - compile_start);

	constexpr UINT kInputs = sizeof(Instance) / 16;
	D3D11_INPUT_ELEMENT_DESC il[kInputs] = {};
	for (UINT i = 0; i < kInputs; i++) {
		il[i] = { "INST", i, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, i * 16, D3D11_INPUT_PER_INSTANCE_DATA, 1 };
	}
	if (FAILED(device_->CreateInputLayout(il, kInputs, el_vs->GetBufferPointer(), el_vs->GetBufferSize(), &layout_))) {
		FERR(L"入力レイアウトを作れません");
		return false;
	}

	D3D11_BUFFER_DESC bd = {};
	bd.Usage = D3D11_USAGE_DYNAMIC;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	bd.ByteWidth = sizeof(ViewCB);
	if (FAILED(device_->CreateBuffer(&bd, nullptr, &view_cb_))) return false;
	bd.ByteWidth = sizeof(PostCB);
	if (FAILED(device_->CreateBuffer(&bd, nullptr, &post_cb_))) return false;

	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	if (FAILED(device_->CreateSamplerState(&sd, &sampler_))) return false;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_MIRROR;
	if (FAILED(device_->CreateSamplerState(&sd, &mirror_sampler_))) return false;

	D3D11_BLEND_DESC blend = {};
	auto& rt = blend.RenderTarget[0];
	rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_ONE;
	rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_ONE;
	rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
	if (FAILED(device_->CreateBlendState(&blend, &blend_copy_))) return false;
	rt.BlendEnable = TRUE;
	if (FAILED(device_->CreateBlendState(&blend, &blend_add_))) return false;
	// スクリーン: 下 + 上 × (1 - 下)。下が 1 を超えても暗くならないよう、上から見て 下 × (1 - 上) + 上 の形にする
	rt.DestBlend = D3D11_BLEND_INV_SRC_COLOR;
	if (FAILED(device_->CreateBlendState(&blend, &blend_screen_))) return false;

	D3D11_RASTERIZER_DESC rd = {};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	if (FAILED(device_->CreateRasterizerState(&rd, &raster_))) return false;

	D3D11_DEPTH_STENCIL_DESC dd = {};
	dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
	dd.FrontFace = dd.BackFace = { D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS };
	if (FAILED(device_->CreateDepthStencilState(&dd, &depth_off_))) return false;

	if (!timer_.init(device_.Get())) {
		FWARN(L"GPU時間の計測用クエリを作れません(計測なしで続けます)");
	}
	media_.init(device_.Get());
	ready_ = true;
	return true;
}

bool FlareRenderer::make_target(Target* t, int w, int h, UINT bind) {
	*t = Target{};
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(w);
	td.Height = static_cast<UINT>(h);
	td.MipLevels = td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = bind | D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, &t->tex)) ||
		FAILED(device_->CreateShaderResourceView(t->tex.Get(), nullptr, &t->srv)) ||
		((bind & D3D11_BIND_RENDER_TARGET) && FAILED(device_->CreateRenderTargetView(t->tex.Get(), nullptr, &t->rtv))) ||
		((bind & D3D11_BIND_UNORDERED_ACCESS) && FAILED(device_->CreateUnorderedAccessView(t->tex.Get(), nullptr, &t->uav)))) {
		FERR(L"作業用テクスチャ(RGBA16F %dx%d)を確保できません", w, h);
		*t = Target{};
		return false;
	}
	t->w = w;
	t->h = h;
	return true;
}

// 大きさが変わったときだけ作り直す
bool FlareRenderer::plan(int width, int height) {
	if (width <= 0 || height <= 0 || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
		return false;
	}
	if (light_.w == width && light_.h == height) return true;
	for (int i = 0; i < kMaxLevels; i++) down_[i] = up_[i] = Target{};
	levels_ = 0;
	return make_target(&light_, width, height, D3D11_BIND_RENDER_TARGET);
}

// ブルームの段は、使うときに初めて確保する
bool FlareRenderer::plan_bloom() {
	if (levels_ > 0) return true;
	int w = light_.w, h = light_.h, n = 0;
	while (n < kMaxLevels && std::min(w, h) > 8) {
		w = (w + 1) / 2;
		h = (h + 1) / 2;
		if (!make_target(&down_[n], w, h, D3D11_BIND_UNORDERED_ACCESS) || !make_target(&up_[n], w, h, D3D11_BIND_UNORDERED_ACCESS)) return false;
		n++;
	}
	levels_ = n;
	return n > 0;
}

bool FlareRenderer::draw_elements(ID3D11DeviceContext* ctx, const ColorSetup& color) {
	const float clear[4] = { 0, 0, 0, 0 };
	ctx->ClearRenderTargetView(light_.rtv.Get(), clear);
	if (instances_.empty()) return true;

	if (instances_.size() > instance_capacity_) {
		size_t cap = 256;
		while (cap < instances_.size()) cap *= 2;
		D3D11_BUFFER_DESC bd = {};
		bd.Usage = D3D11_USAGE_DYNAMIC;
		bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		bd.ByteWidth = static_cast<UINT>(cap * sizeof(Instance));
		instance_vb_.Reset();
		instance_capacity_ = 0;
		if (FAILED(device_->CreateBuffer(&bd, nullptr, &instance_vb_))) {
			FERR(L"要素のバッファ(%zu個)を確保できません", cap);
			return false;
		}
		instance_capacity_ = cap;
	}
	ViewCB view = {};
	view.view[0] = 1.0f / light_.w;
	view.view[1] = 1.0f / light_.h;
	for (size_t r = 0; r < 3; r++)
		for (size_t c = 0; c < 3; c++) view.srgb_to_work[r][c] = color.srgb_to_work[r][c];
	if (!upload(ctx, view_cb_.Get(), &view, sizeof(view)) ||
		!upload(ctx, instance_vb_.Get(), instances_.data(), instances_.size() * sizeof(Instance))) return false;

	const UINT stride = sizeof(Instance), offset = 0;
	ctx->IASetInputLayout(layout_.Get());
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->IASetVertexBuffers(0, 1, instance_vb_.GetAddressOf(), &stride, &offset);
	ctx->VSSetShader(vs_element_.Get(), nullptr, 0);
	ctx->VSSetConstantBuffers(0, 1, view_cb_.GetAddressOf());
	ctx->PSSetConstantBuffers(0, 1, view_cb_.GetAddressOf());
	ID3D11SamplerState* const samplers[2] = { sampler_.Get(), mirror_sampler_.Get() };
	ctx->PSSetSamplers(0, 2, samplers);
	set_output(ctx, light_.rtv.Get(), light_.w, light_.h);

	// 並び順を守りながら、同じ合成モード・形の種類・画像が続くところをまとめて描く
	const float bf[4] = { 0, 0, 0, 0 };
	for (size_t i = 0; i < instances_.size();) {
		const Instance& a = instances_[i];
		const Family family = family_of(a.type);
		size_t j = i + 1;
		while (j < instances_.size() && instances_[j].screen == a.screen && instances_[j].media == a.media && family_of(instances_[j].type) == family) j++;
		ctx->PSSetShader(ps_element_[static_cast<int>(family)].Get(), nullptr, 0);
		if (family == Family::Image) {
			ID3D11ShaderResourceView* srv = media_.view(static_cast<int>(a.media));
			ctx->PSSetShaderResources(0, 1, &srv);
		}
		ctx->OMSetBlendState(a.screen > 0.5f ? blend_screen_.Get() : blend_add_.Get(), bf, 0xffffffff);
		ctx->DrawInstanced(4, static_cast<UINT>(j - i), 0, static_cast<UINT>(i));
		i = j;
	}
	ID3D11ShaderResourceView* no_srv = nullptr;
	ctx->PSSetShaderResources(0, 1, &no_srv);
	ctx->OMSetRenderTargets(0, nullptr, nullptr);
	return true;
}

void FlareRenderer::set_output(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, int w, int h) {
	ctx->GSSetShader(nullptr, nullptr, 0);
	ctx->HSSetShader(nullptr, nullptr, 0);
	ctx->DSSetShader(nullptr, nullptr, 0);
	const D3D11_VIEWPORT vp = { 0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1 };
	ctx->RSSetViewports(1, &vp);
	ctx->RSSetState(raster_.Get());
	ctx->OMSetRenderTargets(1, &rtv, nullptr);
	ctx->OMSetDepthStencilState(depth_off_.Get(), 0);
}

bool FlareRenderer::upload(ID3D11DeviceContext* ctx, ID3D11Buffer* buffer, const void* data, size_t size) {
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (FAILED(ctx->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return false;
	std::memcpy(m.pData, data, size);
	ctx->Unmap(buffer, 0);
	return true;
}

void FlareRenderer::dispatch(ID3D11DeviceContext* ctx, ID3D11ComputeShader* cs, ID3D11UnorderedAccessView* uav, ID3D11ShaderResourceView* const (&srvs)[3], int w, int h) {
	ctx->CSSetShader(cs, nullptr, 0);
	ctx->CSSetConstantBuffers(0, 1, post_cb_.GetAddressOf());
	ctx->CSSetSamplers(0, 1, sampler_.GetAddressOf());
	ctx->CSSetShaderResources(0, 3, srvs);
	ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
	ctx->Dispatch(static_cast<UINT>(w + 7) / 8, static_cast<UINT>(h + 7) / 8, 1);
	ID3D11UnorderedAccessView* no_uav = nullptr;
	ID3D11ShaderResourceView* no_srv[3] = {};
	ctx->CSSetUnorderedAccessViews(0, 1, &no_uav, nullptr);
	ctx->CSSetShaderResources(0, 3, no_srv);
}

bool FlareRenderer::run_bloom(ID3D11DeviceContext* ctx, const FinishParams& finish) {
	const Target* src = &light_;
	for (int i = 0; i < levels_; i++) {
		PostCB cb = {};
		cb.size[0] = down_[i].w; cb.size[1] = down_[i].h;
		cb.size[2] = src->w; cb.size[3] = src->h;
		if (!upload(ctx, post_cb_.Get(), &cb, sizeof(cb))) return false;
		dispatch(ctx, cs_down_.Get(), down_[i].uav.Get(), { src->srv.Get(), nullptr, nullptr }, down_[i].w, down_[i].h);
		src = &down_[i];
	}
	// 段の重み。広がりの値を中心にしたなだらかな山で、合計は 1(強さが広がりで変わらない)
	float weight[kMaxLevels] = {}, sum = 0;
	// 段の数は解像度で変わるので、短い辺が 1080 のときの広がりに揃える(どの解像度でも同じ見た目になる)
	constexpr float kBaseSize = 1080, kBaseSteps = 7;
	const float shift = std::log2(static_cast<float>(std::max(std::min(light_.w, light_.h), 1)) / kBaseSize);
	const float peak = std::clamp(std::clamp(finish.bloom_radius, 0.0f, 1.0f) * kBaseSteps + shift, 0.0f, static_cast<float>(levels_ - 1));
	for (int i = 0; i < levels_; i++) {
		const float d = (static_cast<float>(i) - peak) / 1.5f;
		sum += weight[i] = std::exp(-0.5f * d * d);
	}
	for (int i = levels_ - 1; i >= 0; i--) {
		const bool has_small = i + 1 < levels_;
		PostCB cb = {};
		cb.size[0] = up_[i].w; cb.size[1] = up_[i].h;
		cb.size[2] = has_small ? up_[i + 1].w : 1; cb.size[3] = has_small ? up_[i + 1].h : 1;
		cb.opt[0] = has_small ? 1 : 0;
		cb.val[0] = weight[i] / sum;
		if (!upload(ctx, post_cb_.Get(), &cb, sizeof(cb))) return false;
		dispatch(ctx, cs_up_.Get(), up_[i].uav.Get(), { down_[i].srv.Get(), has_small ? up_[i + 1].srv.Get() : nullptr, nullptr }, up_[i].w, up_[i].h);
	}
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
	td.MipLevels = td.ArraySize = 1;
	td.Format = desc.Format;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.Format = view_format(desc.Format);
	sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	sd.Texture2D.MipLevels = 1;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, &source_copy_)) ||
		FAILED(device_->CreateShaderResourceView(source_copy_.Get(), &sd, &source_srv_))) {
		FERR(L"元画像のコピー用テクスチャを作れません(%ls)", dxgi_format_name(desc.Format));
		source_copy_.Reset();
		return false;
	}
	source_desc_ = td;
	return true;
}

bool FlareRenderer::composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const D3D11_TEXTURE2D_DESC& desc, const FinishParams& finish, const Global& global, const ColorSetup& color, bool bloom, const wchar_t** path) {
	const DXGI_FORMAT vf = view_format(desc.Format);
	ID3D11ShaderResourceView* src = nullptr;
	if (finish.output == OutputMode::OverSource) {
		if (!ensure_source_copy(desc)) return false;
		ctx->CopySubresourceRegion(source_copy_.Get(), 0, 0, 0, 0, dst, 0, nullptr);
		src = source_srv_.Get();
	}

	PostCB cb = {};
	cb.size[0] = light_.w; cb.size[1] = light_.h;
	cb.size[2] = bloom ? up_[0].w : 1; cb.size[3] = bloom ? up_[0].h : 1;
	cb.opt[0] = static_cast<int>(finish.output);
	cb.opt[1] = static_cast<int>(finish.tonemap);
	cb.opt[2] = is_unorm8(desc.Format) ? 1 : 0;
	cb.opt[3] = bloom ? 1 : 0;
	cb.val[0] = finish.bloom;
	cb.val[1] = finish.dither ? 1.0f : 0.0f;
	cb.val[2] = color.srgb_curve ? 0.0f : color.gamma;
	cb.val[3] = global.chroma;
	cb.grade[0] = global.contrast;
	cb.grade[1] = global.saturation;
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			cb.to_work[r][c] = color.to_work[static_cast<size_t>(r)][static_cast<size_t>(c)];
			cb.from_work[r][c] = color.from_work[static_cast<size_t>(r)][static_cast<size_t>(c)];
		}
		cb.luma[r] = color.luma[static_cast<size_t>(r)];
	}
	if (!upload(ctx, post_cb_.Get(), &cb, sizeof(cb))) return false;
	ID3D11ShaderResourceView* const srvs[3] = { light_.srv.Get(), src, bloom ? up_[0].srv.Get() : nullptr };

	UINT support = 0;
	device_->CheckFormatSupport(vf, &support);
	if ((desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) && (support & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW)) {
		D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {};
		ud.Format = vf;
		ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
		ComPtr<ID3D11UnorderedAccessView> uav;
		if (SUCCEEDED(device_->CreateUnorderedAccessView(dst, &ud, &uav))) {
			const bool unorm_out = is_unorm(vf);
			dispatch(ctx, unorm_out ? cs_composite_unorm_.Get() : cs_composite_.Get(), uav.Get(), srvs, light_.w, light_.h);
			if (path) *path = unorm_out ? L"CS/UAV(unorm)" : L"CS/UAV(float)";
			return true;
		}
	}
	if (desc.BindFlags & D3D11_BIND_RENDER_TARGET) {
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
		ctx->PSSetConstantBuffers(0, 1, post_cb_.GetAddressOf());
		ctx->PSSetSamplers(0, 1, sampler_.GetAddressOf());
		set_output(ctx, rtv.Get(), light_.w, light_.h);
		ctx->PSSetShaderResources(0, 3, srvs);
		const float bf[4] = { 0, 0, 0, 0 };
		ctx->OMSetBlendState(blend_copy_.Get(), bf, 0xffffffff);
		ctx->Draw(3, 0);
		ID3D11ShaderResourceView* no_srv[3] = {};
		ctx->PSSetShaderResources(0, 3, no_srv);
		ctx->OMSetRenderTargets(0, nullptr, nullptr);
		if (path) *path = L"PS/RTV";
		return true;
	}
	FERR(L"出力先(%ls bind=0x%X)は UAV も RTV も使えません", dxgi_format_name(desc.Format), desc.BindFlags);
	return false;
}

bool FlareRenderer::render(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const FlareDef& def, const FrameParams& frame, const FinishParams& finish, MediaSource* media, const wchar_t** path) {
	if (path) *path = L"なし";
	if (!ready_ || !dst) return false;
	D3D11_TEXTURE2D_DESC desc = {};
	dst->GetDesc(&desc);
	if (desc.SampleDesc.Count != 1 || !plan(static_cast<int>(desc.Width), static_cast<int>(desc.Height))) return false;

	const ColorSetup color = make_color_setup(finish.input_space, finish.work_space);
	build_instances(def, frame, color, light_.w, light_.h, media_.prepare(ctx, def, frame.time, media), &instances_);
	if (!draw_elements(ctx, color)) return false;
	// ブルームが作れなくても、光そのものは描く
	const bool bloom = finish.bloom > 0 && !instances_.empty() && plan_bloom() && run_bloom(ctx, finish);
	return composite(ctx, dst, desc, finish, def.global, color, bloom, path);
}

} // namespace flare
