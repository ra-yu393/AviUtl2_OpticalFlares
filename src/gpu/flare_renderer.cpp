#include "flare_renderer.h"
#include "shaders.h"
#include "../core/log.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <future>
#include <map>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>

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
	float map[4];
	float to_work[3][4];
	float from_work[3][4];
	float luma[4];
};
struct ViewCB {
	float view[4];
	float srgb_to_work[3][4];
};
static_assert(sizeof(PostCB) == 192, "shaders.h の PostCB と合わせる");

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
	// 1つのプロセスの中では1回だけコンパイルする(本体・窓・サムネイルで同じものを使う)。
	// ほかのスレッドがコンパイルしている最中なら、終わるのを待って結果をもらう
	using Code = ComPtr<ID3DBlob>;
	static std::mutex mutex;
	static std::map<std::string, std::shared_future<Code>> cache;
	std::string key = std::string(entry) + "/" + target;
	for (const D3D_SHADER_MACRO* d = defines; d && d->Name; d++) key += std::string("/") + d->Name + "=" + d->Definition;
	std::promise<Code> promise;
	std::shared_future<Code> made;
	{
		std::lock_guard<std::mutex> lock(mutex);
		const auto it = cache.find(key);
		if (it != cache.end()) made = it->second;
		else cache[key] = promise.get_future().share();
	}
	if (made.valid()) return made.get();

	Code code, errors;
	UINT flags = D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS;
	HRESULT hr = D3DCompile(source, length, "flare_embedded.hlsl", defines, nullptr, entry, target, flags, 0, &code, &errors);
	if (FAILED(hr)) {
		std::wstring msg = errors ? utf8_to_wide(static_cast<const char*>(errors->GetBufferPointer())) : L"(詳細なし)";
		FERR(L"シェーダーのコンパイルに失敗: %hs (%hs) hr=0x%08X %ls", entry, target, static_cast<unsigned>(hr), msg.c_str());
		code.Reset();
	}
	promise.set_value(code);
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
	case DXGI_FORMAT_R16_FLOAT: return L"R16_FLOAT";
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
	using Macro = D3D_SHADER_MACRO;
#ifdef FLARE_TEST_NO_UNORM_UAV // 試験用: 古い Wine のコンパイラは unorm float4 を読めない
	static const Macro unorm[] = { { "OUT_TYPE", "float4" }, { nullptr, nullptr } };
#else
	static const Macro unorm[] = { { "OUT_TYPE", "unorm float4" }, { nullptr, nullptr } };
#endif
	static const Macro families[][2] = { { { "FAMILY", "0" }, {} }, { { "FAMILY", "1" }, {} }, { { "FAMILY", "2" }, {} }, { { "FAMILY", "3" }, {} }, { { "FAMILY", "4" }, {} } };
	static_assert(std::size(families) == static_cast<size_t>(Family::Count), "種類の数だけシェーダーを作る");

	struct Job {
		const char* source;
		size_t length;
		const char *entry, *target;
		const Macro* defines;
		ComPtr<ID3DBlob> code;
	};
	enum { VsElement = 0, PsElement, PsBake = PsElement + static_cast<int>(Family::Count), VsFullscreen, PsComposite, CsDown, CsUp, CsSpread, CsComposite, CsCompositeUnorm, Jobs };
	Job jobs[Jobs] = {};
	jobs[VsElement] = { el, el_n, "vs_element", "vs_5_0", nullptr, nullptr };
	for (int i = 0; i < static_cast<int>(Family::Count); i++) jobs[PsElement + i] = { el, el_n, "ps_element", "ps_5_0", families[i], nullptr };
	jobs[PsBake] = { el, el_n, "ps_bake", "ps_5_0", families[static_cast<int>(Family::Dirt)], nullptr };
	jobs[VsFullscreen] = { po, po_n, "vs_fullscreen", "vs_5_0", nullptr, nullptr };
	jobs[PsComposite] = { po, po_n, "ps_composite", "ps_5_0", nullptr, nullptr };
	jobs[CsDown] = { po, po_n, "cs_down", "cs_5_0", nullptr, nullptr };
	jobs[CsUp] = { po, po_n, "cs_up", "cs_5_0", nullptr, nullptr };
	jobs[CsSpread] = { po, po_n, "cs_spread", "cs_5_0", nullptr, nullptr };
	jobs[CsComposite] = { po, po_n, "cs_composite", "cs_5_0", nullptr, nullptr };
	jobs[CsCompositeUnorm] = { po, po_n, "cs_composite", "cs_5_0", unorm, nullptr };

	// 最初の1枚が出るまでを短くするため、手分けしてコンパイルする
	const ULONGLONG compile_start = GetTickCount64();
	std::atomic<int> next{ 0 };
	const auto work = [&] {
		for (int i = next++; i < Jobs; i = next++) jobs[i].code = compile_shader(jobs[i].source, jobs[i].length, jobs[i].entry, jobs[i].target, jobs[i].defines);
	};
	std::vector<std::thread> threads;
	const int helpers = std::clamp(static_cast<int>(std::thread::hardware_concurrency()), 1, static_cast<int>(Jobs)) - 1;
	try {
		for (int i = 0; i < helpers; i++) threads.emplace_back(work);
	} catch (const std::system_error&) {
		// スレッドを増やせなければ、あるだけで進める
	}
	work();
	for (auto& t : threads) t.join();

	bool made = std::all_of(std::begin(jobs), std::end(jobs), [](const Job& j) { return j.code != nullptr; });
	const auto vs = [&](int job, ComPtr<ID3D11VertexShader>& out) { made = made && SUCCEEDED(device_->CreateVertexShader(jobs[job].code->GetBufferPointer(), jobs[job].code->GetBufferSize(), nullptr, &out)); };
	const auto ps = [&](int job, ComPtr<ID3D11PixelShader>& out) { made = made && SUCCEEDED(device_->CreatePixelShader(jobs[job].code->GetBufferPointer(), jobs[job].code->GetBufferSize(), nullptr, &out)); };
	const auto cs = [&](int job, ComPtr<ID3D11ComputeShader>& out) { made = made && SUCCEEDED(device_->CreateComputeShader(jobs[job].code->GetBufferPointer(), jobs[job].code->GetBufferSize(), nullptr, &out)); };
	vs(VsElement, vs_element_);
	for (int i = 0; i < static_cast<int>(Family::Count); i++) ps(PsElement + i, ps_element_[i]);
	ps(PsBake, ps_bake_);
	vs(VsFullscreen, vs_fullscreen_);
	ps(PsComposite, ps_composite_);
	cs(CsDown, cs_down_);
	cs(CsUp, cs_up_);
	cs(CsSpread, cs_spread_);
	cs(CsComposite, cs_composite_);
	cs(CsCompositeUnorm, cs_composite_unorm_);
	if (!made) {
		FERR(L"シェーダーを用意できません");
		return false;
	}
	FINFO(L"シェーダーのコンパイル: %llu ミリ秒", GetTickCount64() - compile_start);

	constexpr UINT kInputs = sizeof(Instance) / 16;
	D3D11_INPUT_ELEMENT_DESC il[kInputs] = {};
	for (UINT i = 0; i < kInputs; i++) {
		il[i] = { "INST", i, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, i * 16, D3D11_INPUT_PER_INSTANCE_DATA, 1 };
	}
	if (FAILED(device_->CreateInputLayout(il, kInputs, jobs[VsElement].code->GetBufferPointer(), jobs[VsElement].code->GetBufferSize(), &layout_))) {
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

bool FlareRenderer::make_target(Target* t, int w, int h, UINT bind, DXGI_FORMAT format) {
	*t = Target{};
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(w);
	td.Height = static_cast<UINT>(h);
	td.MipLevels = td.ArraySize = 1;
	td.Format = format;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = bind | D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, &t->tex)) ||
		FAILED(device_->CreateShaderResourceView(t->tex.Get(), nullptr, &t->srv)) ||
		((bind & D3D11_BIND_RENDER_TARGET) && FAILED(device_->CreateRenderTargetView(t->tex.Get(), nullptr, &t->rtv))) ||
		((bind & D3D11_BIND_UNORDERED_ACCESS) && FAILED(device_->CreateUnorderedAccessView(t->tex.Get(), nullptr, &t->uav)))) {
		FERR(L"作業用テクスチャ(%ls %dx%d)を確保できません", dxgi_format_name(format), w, h);
		*t = Target{};
		return false;
	}
	t->w = w;
	t->h = h;
	return true;
}

size_t FlareRenderer::Work::bytes() const {
	size_t pixels = static_cast<size_t>(light.w) * static_cast<size_t>(light.h);
	for (int i = 0; i < levels; i++) pixels += static_cast<size_t>(down[i].w) * static_cast<size_t>(down[i].h) * 2;
	return pixels * 8 + static_cast<size_t>(source_desc.Width) * source_desc.Height * 8;
}

// 描く大きさを決めて、作業用テクスチャを選ぶ(無ければ作る)
bool FlareRenderer::plan(int width, int height, float chroma, Quality quality) {
	work_ = nullptr;
	if (width <= 0 || height <= 0 || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
		return false;
	}
	plan_ = Plan{};
	plan_.out_w = plan_.width = width;
	plan_.out_h = plan_.height = height;
	if (quality == Quality::Light) {
		plan_.width = (width + 1) / 2;
		plan_.height = (height + 1) / 2;
		plan_.scale = 0.5f;
	}
	if (chroma > 0) {
		// shaders.h の spread が読む、いちばん外の位置まで
		const float grow = 1.0f / (1.0f - std::min(chroma, 1.0f) * 0.1f * 8.0f / 7.0f) - 1.0f;
		const auto margin = [&](int size) {
			const int need = (static_cast<int>(static_cast<float>(size) * 0.5f * grow) + 2 + 7) / 8 * 8;
			return std::clamp(need, 0, (D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION - size) / 2);
		};
		plan_.margin_x = margin(plan_.width);
		plan_.margin_y = margin(plan_.height);
	}
	const int w = plan_.width + plan_.margin_x * 2, h = plan_.height + plan_.margin_y * 2;

	renders_++;
	for (const auto& t : works_)
		if (t->light.w == w && t->light.h == h) work_ = t.get();
	if (!work_) {
		// 古いものから手放す。しばらく使っていない大きさも残さない
		std::sort(works_.begin(), works_.end(), [](const auto& a, const auto& b) { return a->used > b->used; });
		size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 8 * 2, keep = 0;
		while (keep < works_.size() && keep + 1 < kMaxWorks && works_[keep]->used + 300 > renders_ && (bytes += works_[keep]->bytes()) <= kMaxWorkBytes) keep++;
		works_.resize(keep);
		auto made = std::make_unique<Work>();
		if (!make_target(&made->light, w, h, D3D11_BIND_RENDER_TARGET)) return false;
		works_.push_back(std::move(made));
		work_ = works_.back().get();
	}
	work_->used = renders_;
	return true;
}

// ブルームの段は、使うときに初めて確保する
bool FlareRenderer::plan_bloom() {
	Work& k = *work_;
	if (k.levels > 0) return true;
	int w = k.light.w, h = k.light.h, n = 0;
	while (n < kMaxLevels && std::min(w, h) > 8) {
		w = (w + 1) / 2;
		h = (h + 1) / 2;
		if (!make_target(&k.down[n], w, h, D3D11_BIND_UNORDERED_ACCESS) || !make_target(&k.up[n], w, h, D3D11_BIND_UNORDERED_ACCESS)) return false;
		n++;
	}
	k.levels = n;
	return n > 0;
}

// レンズの汚れの模様は画面に固定で、光が動いても変わらない。同じ模様が続いたら焼いておいて使い回す。
// まだ焼いていなければ nullptr(その回は、その場で計算して描く)
ID3D11ShaderResourceView* FlareRenderer::baked_dirt(ID3D11DeviceContext* ctx, size_t index) {
	const Instance& s = instances_[index];
	const Target& light = work_->light;
	if (!(s.p[4] > 0) && !(s.p[5] > 0) && !(s.p[6] > 0) && !(s.q[0] > 0)) return nullptr; // 筋だけなら焼くものが無い
	const float key[12] = { static_cast<float>(light.w), static_cast<float>(light.h), s.pos[0] + static_cast<float>(plan_.margin_x), s.pos[1] + static_cast<float>(plan_.margin_y),
		s.p[3], s.p[4], s.p[5], s.p[6], s.p[7], s.p[9], s.q[0], 0 };
	Dirt* d = nullptr;
	for (auto& t : dirts_)
		if (std::equal(std::begin(key), std::end(key), std::begin(t.key))) d = &t;
	if (!d) {
		if (dirts_.size() < kMaxDirts) {
			d = &dirts_.emplace_back();
		} else {
			d = &*std::min_element(dirts_.begin(), dirts_.end(), [](const Dirt& a, const Dirt& b) { return a.used < b.used; });
			if (d->used == renders_) return nullptr; // 1つのフレアにたくさんあるときは、入りきる分だけ
			*d = Dirt{};
		}
		std::copy(std::begin(key), std::end(key), std::begin(d->key));
	}
	if (d->used != renders_) d->seen++;
	d->used = renders_;
	// 光の動きをいくつかに分けて描くときは、同じ模様を何度も使うので、すぐに焼く
	if (d->seen < 2 && !(blur_length_ > 0)) return nullptr;
	if (!d->baked.tex) {
		if (!make_target(&d->baked, light.w, light.h, D3D11_BIND_RENDER_TARGET, DXGI_FORMAT_R16_FLOAT)) {
			d->seen = -600; // しばらく試さない
			return nullptr;
		}
		const float none[4] = { 0, 0, 0, 0 };
		ctx->PSSetShader(ps_bake_.Get(), nullptr, 0);
		set_output(ctx, d->baked.rtv.Get(), light.w, light.h);
		ctx->OMSetBlendState(blend_copy_.Get(), none, 0xffffffff);
		ctx->DrawInstanced(4, 1, 0, static_cast<UINT>(index));
		ctx->OMSetRenderTargets(0, nullptr, nullptr);
	}
	return d->baked.srv.Get();
}

bool FlareRenderer::draw_elements(ID3D11DeviceContext* ctx, const ColorSetup& color) {
	const Target& light = work_->light;
	const float clear[4] = { 0, 0, 0, 0 };
	ctx->ClearRenderTargetView(light.rtv.Get(), clear);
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
	view.view[0] = 1.0f / static_cast<float>(light.w);
	view.view[1] = 1.0f / static_cast<float>(light.h);
	view.view[2] = static_cast<float>(plan_.margin_x);
	view.view[3] = static_cast<float>(plan_.margin_y);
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
	std::vector<ID3D11ShaderResourceView*> dirt(instances_.size(), nullptr);
	for (size_t i = 0; i < instances_.size(); i++)
		if (family_of(instances_[i].type) == Family::Dirt) dirt[i] = baked_dirt(ctx, i);
	set_output(ctx, light.rtv.Get(), light.w, light.h);

	// 並び順を守りながら、同じ合成モード・形の種類・画像が続くところをまとめて描く
	const float bf[4] = { 0, 0, 0, 0 };
	for (size_t i = 0; i < instances_.size();) {
		const Instance& a = instances_[i];
		Family family = family_of(a.type);
		size_t j = i + 1;
		while (j < instances_.size() && (instances_[j].screen > 0) == (a.screen > 0) && (instances_[j].media == a.media || (instances_[j].media < 0 && a.media < 0)) && dirt[j] == dirt[i] && family_of(instances_[j].type) == family) j++;
		if (dirt[i]) {
			family = Family::DirtBaked;
			ctx->PSSetShaderResources(0, 1, &dirt[i]);
		}
		ctx->PSSetShader(ps_element_[static_cast<int>(family)].Get(), nullptr, 0);
		if (family == Family::Image) {
			ID3D11ShaderResourceView* srv = media_.view(static_cast<int>(a.media));
			ctx->PSSetShaderResources(0, 1, &srv);
		}
		ctx->OMSetBlendState(a.screen > 0 ? blend_screen_.Get() : blend_add_.Get(), bf, 0xffffffff);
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

void FlareRenderer::dispatch(ID3D11DeviceContext* ctx, ID3D11ComputeShader* cs, ID3D11UnorderedAccessView* uav, ID3D11ShaderResourceView* const (&srvs)[4], int w, int h) {
	ctx->CSSetShader(cs, nullptr, 0);
	ctx->CSSetConstantBuffers(0, 1, post_cb_.GetAddressOf());
	ctx->CSSetSamplers(0, 1, sampler_.GetAddressOf());
	ctx->CSSetShaderResources(0, 4, srvs);
	ctx->CSSetUnorderedAccessViews(0, 1, &uav, nullptr);
	ctx->Dispatch(static_cast<UINT>(w + 7) / 8, static_cast<UINT>(h + 7) / 8, 1);
	ID3D11UnorderedAccessView* no_uav = nullptr;
	ID3D11ShaderResourceView* no_srv[4] = {};
	ctx->CSSetUnorderedAccessViews(0, 1, &no_uav, nullptr);
	ctx->CSSetShaderResources(0, 4, no_srv);
}

bool FlareRenderer::run_bloom(ID3D11DeviceContext* ctx, const FinishParams& finish, float chroma) {
	Target* const down_ = work_->down;
	Target* const up_ = work_->up;
	const int levels_ = work_->levels;
	const Target* src = &work_->light;
	for (int i = 0; i < levels_; i++) {
		PostCB cb = {};
		cb.size[0] = down_[i].w; cb.size[1] = down_[i].h;
		cb.size[2] = src->w; cb.size[3] = src->h;
		if (!upload(ctx, post_cb_.Get(), &cb, sizeof(cb))) return false;
		dispatch(ctx, cs_down_.Get(), down_[i].uav.Get(), { src->srv.Get(), nullptr, nullptr, nullptr }, down_[i].w, down_[i].h);
		src = &down_[i];
	}
	// 段の重み。広がりの値を中心にしたなだらかな山で、合計は 1(強さが広がりで変わらない)
	float weight[kMaxLevels] = {}, sum = 0;
	// 段の数は解像度で変わるので、短い辺が 1080 のときの広がりに揃える(どの解像度でも同じ見た目になる)
	constexpr float kBaseSize = 1080, kBaseSteps = 7;
	const float shift = std::log2(static_cast<float>(std::max(std::min(plan_.width, plan_.height), 1)) / kBaseSize);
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
		dispatch(ctx, cs_up_.Get(), up_[i].uav.Get(), { down_[i].srv.Get(), has_small ? up_[i + 1].srv.Get() : nullptr, nullptr, nullptr }, up_[i].w, up_[i].h);
	}
	if (chroma > 0) {
		// 縮小した画像はもう要らないので、書き込み先に使い回す
		PostCB cb = {};
		cb.size[0] = cb.size[2] = up_[0].w;
		cb.size[1] = cb.size[3] = up_[0].h;
		cb.val[3] = chroma;
		cb.map[1] = (static_cast<float>(plan_.out_w) * 0.5f * plan_.scale + static_cast<float>(plan_.margin_x)) * 0.5f;
		cb.map[2] = (static_cast<float>(plan_.out_h) * 0.5f * plan_.scale + static_cast<float>(plan_.margin_y)) * 0.5f;
		cb.map[3] = chroma_steps(finish.quality);
		if (!upload(ctx, post_cb_.Get(), &cb, sizeof(cb))) return false;
		dispatch(ctx, cs_spread_.Get(), down_[0].uav.Get(), { up_[0].srv.Get(), nullptr, nullptr, nullptr }, up_[0].w, up_[0].h);
	}
	return true;
}

bool FlareRenderer::ensure_source_copy(const D3D11_TEXTURE2D_DESC& desc) {
	auto& source_copy_ = work_->source_copy;
	auto& source_srv_ = work_->source_srv;
	auto& source_desc_ = work_->source_desc;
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

bool FlareRenderer::composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const D3D11_TEXTURE2D_DESC& desc, const FinishParams& finish, const Global& global, const ColorSetup& color, bool bloom, ID3D11ShaderResourceView* scene, const wchar_t** path) {
	const DXGI_FORMAT vf = view_format(desc.Format);
	ID3D11ShaderResourceView* src = nullptr;
	if (finish.output == OutputMode::OverSource) {
		if (!ensure_source_copy(desc)) return false;
		ctx->CopySubresourceRegion(work_->source_copy.Get(), 0, 0, 0, 0, dst, 0, nullptr);
		src = work_->source_srv.Get();
	}

	PostCB cb = {};
	const Target& light = work_->light;
	const Target* glow = bloom ? global.chroma > 0 ? &work_->down[0] : &work_->up[0] : nullptr;
	const int width = static_cast<int>(desc.Width), height = static_cast<int>(desc.Height);
	cb.size[0] = width; cb.size[1] = height;
	cb.size[2] = light.w; cb.size[3] = light.h;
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
	cb.grade[2] = glow ? static_cast<float>(glow->w) : 1.0f;
	cb.grade[3] = glow ? static_cast<float>(glow->h) : 1.0f;
	cb.map[0] = plan_.scale;
	cb.map[1] = static_cast<float>(plan_.margin_x);
	cb.map[2] = static_cast<float>(plan_.margin_y);
	cb.map[3] = chroma_steps(finish.quality);
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			cb.to_work[r][c] = color.to_work[static_cast<size_t>(r)][static_cast<size_t>(c)];
			cb.from_work[r][c] = color.from_work[static_cast<size_t>(r)][static_cast<size_t>(c)];
		}
		cb.luma[r] = color.luma[static_cast<size_t>(r)];
	}
	cb.luma[3] = scene ? 1.0f : 0.0f;
	if (!upload(ctx, post_cb_.Get(), &cb, sizeof(cb))) return false;
	ID3D11ShaderResourceView* const srvs[4] = { light.srv.Get(), src, glow ? glow->srv.Get() : nullptr, scene };

	UINT support = 0;
	device_->CheckFormatSupport(vf, &support);
	if ((desc.BindFlags & D3D11_BIND_UNORDERED_ACCESS) && (support & D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW)) {
		D3D11_UNORDERED_ACCESS_VIEW_DESC ud = {};
		ud.Format = vf;
		ud.ViewDimension = D3D11_UAV_DIMENSION_TEXTURE2D;
		ComPtr<ID3D11UnorderedAccessView> uav;
		if (SUCCEEDED(device_->CreateUnorderedAccessView(dst, &ud, &uav))) {
			const bool unorm_out = is_unorm(vf);
			dispatch(ctx, unorm_out ? cs_composite_unorm_.Get() : cs_composite_.Get(), uav.Get(), srvs, width, height);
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
		set_output(ctx, rtv.Get(), width, height);
		ctx->PSSetShaderResources(0, 4, srvs);
		const float bf[4] = { 0, 0, 0, 0 };
		ctx->OMSetBlendState(blend_copy_.Get(), bf, 0xffffffff);
		ctx->Draw(3, 0);
		ID3D11ShaderResourceView* no_srv[4] = {};
		ctx->PSSetShaderResources(0, 4, no_srv);
		ctx->OMSetRenderTargets(0, nullptr, nullptr);
		if (path) *path = L"PS/RTV";
		return true;
	}
	FERR(L"出力先(%ls bind=0x%X)は UAV も RTV も使えません", dxgi_format_name(desc.Format), desc.BindFlags);
	return false;
}

bool FlareRenderer::render(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const FlareDef& def, const FrameParams& frame, const FinishParams& finish, MediaSource* media, const wchar_t** path, const Shutter* shutter, const SceneParams* scene) {
	if (path) *path = L"なし";
	if (!ready_ || !dst) return false;
	D3D11_TEXTURE2D_DESC desc = {};
	dst->GetDesc(&desc);
	const float chroma = std::max(def.global.chroma, 0.0f);
	if (desc.SampleDesc.Count != 1 || !plan(static_cast<int>(desc.Width), static_cast<int>(desc.Height), chroma, finish.quality)) return false;

	const auto to_work = [&](FrameParams f) {
		if (plan_.scale == 1.0f) return f;
		for (int k = 0; k < 2; k++) {
			f.light[k] *= plan_.scale;
			f.center[k] *= plan_.scale;
		}
		f.unit *= plan_.scale;
		if (f.lights) {
			for (LightSource& l : *f.lights) {
				l.x *= plan_.scale;
				l.y *= plan_.scale;
			}
		}
		return f;
	};
	const ColorSetup color = make_color_setup(finish.input_space, finish.work_space);
	const std::vector<MediaInfo>& pictures = media_.prepare(ctx, def, frame.time, media);
	const float margin_x = static_cast<float>(plan_.margin_x), margin_y = static_cast<float>(plan_.margin_y);
	blur_length_ = 0;
	if (shutter && shutter->size() > 1) {
		Shutter keys = *shutter;
		for (ShutterKey& k : keys) k.frame = to_work(std::move(k.frame));
		build_blurred(keys, color, plan_.width, plan_.height, pictures, &instances_, margin_x, margin_y, &blur_length_);
		blur_length_ /= plan_.scale;
	} else {
		build_instances(def, to_work(frame), color, plan_.width, plan_.height, pictures, &instances_, margin_x, margin_y);
	}
	if (!draw_elements(ctx, color)) return false;
	// ブルームが作れなくても、光そのものは描く
	const bool bloom = finish.bloom > 0 && !instances_.empty() && plan_bloom() && run_bloom(ctx, finish, chroma);
	// 光の筋と照り返しも、作れなければ省く
	ID3D11ShaderResourceView* added = nullptr;
	if (scene && scene->used()) added = scene_.render(ctx, *scene, color, light_hue(def, to_work(frame), color, plan_.width, plan_.height, pictures), plan_.out_w, plan_.out_h, finish.quality == Quality::Light);
	return composite(ctx, dst, desc, finish, def.global, color, bloom, added, path);
}

} // namespace flare
