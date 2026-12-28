#include "scene_light.h"
#include "flare_renderer.h"
#include "shaders.h"
#include "../core/log.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace flare {

namespace {
// shaders.h の SceneCB と並びを合わせる
struct SceneCB {
	int size[4];
	int opt[4];
	float curve[4];
	float to_work[3][4];
	float to_picture[3][4];
	float sweep[4];
	float turn[4];
	float shaft[4];
	float surface[4];
	float rim[4];
	float light_at[SceneLight::kMaxSurface][4];
	float light_color[SceneLight::kMaxSurface][4];
};
static_assert(sizeof(SceneCB) == 16 * (3 + 3 + 3 + 5 + SceneLight::kMaxSurface * 2), "shaders.h の SceneCB と合わせる");

void put(const Transform2D& t, float (&rows)[3][4]) {
	for (size_t r = 0; r < 3; r++) for (size_t c = 0; c < 3; c++) rows[r][c] = static_cast<float>(t.m[r * 3 + c]);
}
} // namespace

bool SceneLight::init(ID3D11Device* device) {
	if (device_.Get() == device) return !failed_;
	*this = SceneLight{};
	device_ = device;
	failed_ = true;
	const auto shader = [&](const char* entry, ComPtr<ID3D11ComputeShader>* out) {
		const auto code = compile_shader(shaders::kSceneHlsl, sizeof(shaders::kSceneHlsl) - 1, entry, "cs_5_0");
		return code && SUCCEEDED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, out->ReleaseAndGetAddressOf()));
	};
	D3D11_BUFFER_DESC bd = {};
	bd.ByteWidth = sizeof(SceneCB);
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	D3D11_SAMPLER_DESC sd = {};
	sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	if (!shader("cs_mask", &mask_cs_) || !shader("cs_sweep", &sweep_cs_) || !shader("cs_light", &light_cs_) || FAILED(device->CreateBuffer(&bd, nullptr, &cb_)) || FAILED(device->CreateSamplerState(&sd, &border_))) {
		FERR(L"光の筋と照り返しのシェーダーを用意できません。どちらも描かずに続けます");
		return false;
	}
	failed_ = false;
	return true;
}

bool SceneLight::make(Target* t, int w, int h) {
	if (t->w == w && t->h == h) return true;
	*t = Target{};
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(w);
	td.Height = static_cast<UINT>(h);
	td.MipLevels = td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	td.SampleDesc.Count = 1;
	td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, &t->tex)) || FAILED(device_->CreateShaderResourceView(t->tex.Get(), nullptr, &t->srv)) || FAILED(device_->CreateUnorderedAccessView(t->tex.Get(), nullptr, &t->uav))) {
		if (!warned_) FERR(L"光の筋と照り返しの作業用テクスチャ(%dx%d)を確保できません", w, h);
		warned_ = true;
		*t = Target{};
		return false;
	}
	t->w = w;
	t->h = h;
	return true;
}

// 本体の画像は描き込み先として使われていることがあるので、いつも写しから読む
bool SceneLight::copy(ID3D11DeviceContext* ctx, ID3D11Texture2D* from, Copy* to) {
	D3D11_TEXTURE2D_DESC desc;
	from->GetDesc(&desc);
	const auto give_up = [&] {
		if (!warned_) FERR(L"光の筋と照り返しに使う絵を読めません(%ux%u %ls サンプル数 %u)", desc.Width, desc.Height, dxgi_format_name(desc.Format), desc.SampleDesc.Count);
		warned_ = true; // 毎フレーム同じログを出さない
		return false;
	};
	if (desc.SampleDesc.Count != 1) return give_up();
	if (!to->tex || to->desc.Width != desc.Width || to->desc.Height != desc.Height || to->desc.Format != desc.Format) {
		*to = Copy{};
		D3D11_TEXTURE2D_DESC td = desc;
		td.MipLevels = td.ArraySize = 1;
		td.Usage = D3D11_USAGE_DEFAULT;
		td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		td.CPUAccessFlags = td.MiscFlags = 0;
		D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
		sd.Format = view_format(desc.Format);
		sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		sd.Texture2D.MipLevels = 1;
		if (FAILED(device_->CreateTexture2D(&td, nullptr, &to->tex)) || FAILED(device_->CreateShaderResourceView(to->tex.Get(), &sd, &to->srv))) {
			*to = Copy{};
			return give_up();
		}
		to->desc = desc;
	}
	ctx->CopySubresourceRegion(to->tex.Get(), 0, 0, 0, 0, from, 0, nullptr);
	return true;
}

void SceneLight::run(ID3D11DeviceContext* ctx, ID3D11ComputeShader* cs, const Target& out, const std::array<ID3D11ShaderResourceView*, kSrvs>& srvs) {
	ctx->CSSetShader(cs, nullptr, 0);
	ctx->CSSetConstantBuffers(0, 1, cb_.GetAddressOf());
	ctx->CSSetSamplers(0, 1, border_.GetAddressOf());
	ctx->CSSetShaderResources(0, kSrvs, srvs.data());
	ctx->CSSetUnorderedAccessViews(0, 1, out.uav.GetAddressOf(), nullptr);
	ctx->Dispatch(static_cast<UINT>(out.w + 7) / 8, static_cast<UINT>(out.h + 7) / 8, 1);
	ID3D11UnorderedAccessView* no_uav = nullptr;
	ID3D11ShaderResourceView* no_srv[kSrvs] = {};
	ctx->CSSetUnorderedAccessViews(0, 1, &no_uav, nullptr);
	ctx->CSSetShaderResources(0, kSrvs, no_srv);
}

ID3D11ShaderResourceView* SceneLight::render(ID3D11DeviceContext* ctx, const SceneParams& scene, const ColorSetup& color, const Vec3& hue, int width, int height, bool light_quality) {
	ComPtr<ID3D11Device> device;
	ctx->GetDevice(&device);
	if (!scene.used() || !init(device.Get())) return nullptr;
	const float unit = static_cast<float>(std::min(width, height));
	// 明るい順
	std::vector<size_t> order;
	for (size_t i = 0; i < scene.lights.size(); i++) if (scene.lights[i].brightness > 1e-4f) order.push_back(i);
	std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return scene.lights[a].brightness > scene.lights[b].brightness; });
	if (order.empty()) return nullptr;
	const int lights = static_cast<int>(std::min<size_t>(order.size(), kMaxSurface));

	const bool shafts = scene.shafts.kind != ShaftKind::None && scene.shaft_picture.texture && scene.shafts.strength > 0 && copy(ctx, scene.shaft_picture.texture, &copies_[0]);
	bool surface = scene.surface.kind != SurfaceKind::None && scene.surface_picture.texture && scene.surface.strength > 0;
	const bool shared = shafts && scene.surface_picture.texture == scene.shaft_picture.texture;
	if (surface && !shared) surface = copy(ctx, scene.surface_picture.texture, &copies_[1]);
	if ((!shafts && !surface) || !make(&out_, width, height)) return nullptr;

	SceneCB cb = {};
	for (size_t r = 0; r < 3; r++) for (size_t c = 0; c < 3; c++) cb.to_work[r][c] = color.to_work[r][c];
	cb.curve[0] = color.srgb_curve ? 0.0f : color.gamma;
	int rays = 0;
	if (shafts) {
		const ShaftParams& s = scene.shafts;
		const bool shadow = s.kind == ShaftKind::AlphaShadow || s.kind == ShaftKind::DarkShadow;
		// 短い辺が 540 くらいになるまで粗くする
		const int cell = std::max(static_cast<int>(std::lround(unit / 540)), 1) * (light_quality ? 2 : 1);
		const int w = (width + cell - 1) / cell, h = (height + cell - 1) / cell;
		const int count = std::min(lights, kMaxShafts);
		bool ok = make(&mask_, w, h) && make(&temp_, w, h);
		for (int i = 0; i < count; i++) ok = ok && make(&rays_[i], w, h);
		if (!ok) return nullptr;

		const D3D11_TEXTURE2D_DESC& desc = copies_[0].desc;
		cb.size[0] = w; cb.size[1] = h;
		cb.size[2] = static_cast<int>(desc.Width); cb.size[3] = static_cast<int>(desc.Height);
		cb.opt[0] = static_cast<int>(s.kind);
		cb.opt[1] = scene.shaft_picture.opaque ? 1 : 0;
		cb.curve[1] = static_cast<float>(cell);
		cb.curve[2] = std::clamp(scene.shaft_picture.alpha, 0.0f, 1.0f);
		const float half = std::max(s.feather, 0.01f) * 0.5f;
		cb.sweep[0] = s.threshold - half;
		cb.sweep[1] = s.threshold + half;
		put(scene.shaft_picture.to_picture, cb.to_picture);
		ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &cb, 0, 0);
		run(ctx, mask_cs_.Get(), mask_, { copies_[0].srv.Get() });

		// 光源までの間を 8 x 8 x 8 か所、同じ比で近づきながら読む。重みも同じ比で変わるので、3段に分けても1度に読むのと同じ
		constexpr int kTaps = 8;
		const float power = 1 / std::clamp(s.length, 0.02f, 8.0f);
		const float nearest = std::pow(2.0f, -std::min(9 / power, 6.0f)); // これより光源に近い所は、重みが小さいので読まない
		const float spread = std::clamp(s.soft, 0.0f, 1.0f) * 0.35f;       // やわらかさ: 光源のまわりの角度(ラジアン)
		for (; rays < count; rays++) {
			const LightSource& l = scene.lights[order[static_cast<size_t>(rays)]];
			struct Pass { float scale, turn; };
			std::vector<Pass> passes;
			const float fine = std::pow(nearest, 1.0f / (kTaps * kTaps * kTaps - 1));
			for (float a = fine; passes.size() < 3; a = std::pow(a, static_cast<float>(kTaps))) passes.push_back({ a, 0 });
			if (spread > 0) {
				passes.push_back({ 1, spread / kTaps });
				passes.push_back({ 1, spread / (kTaps * kTaps) });
			}
			// 最後に rays_ へ入るように、行き先を交互に替える
			const Target* from = &mask_;
			for (size_t i = 0; i < passes.size(); i++) {
				const Target* to = (passes.size() - i) % 2 ? &rays_[rays] : &temp_;
				cb.sweep[0] = l.x / static_cast<float>(cell);
				cb.sweep[1] = l.y / static_cast<float>(cell);
				cb.sweep[2] = passes[i].scale;
				cb.sweep[3] = std::pow(passes[i].scale, power);
				cb.turn[0] = passes[i].turn;
				ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &cb, 0, 0);
				run(ctx, sweep_cs_.Get(), *to, { from->srv.Get() });
				from = to;
			}
			const size_t index = order[static_cast<size_t>(rays)];
			const bool clear = shadow && index < scene.in_front.size() && scene.in_front[index];
			cb.light_at[rays][2] = clear ? 0.0f : 1.0f;
		}
		cb.shaft[0] = s.strength;
		cb.shaft[1] = 1 / (std::max(s.reach, 0.01f) * unit);
		cb.shaft[2] = 1 + std::clamp(s.contrast, 0.0f, 1.0f) * (s.kind == ShaftKind::AlphaShadow ? 6.0f : 2.0f); // 暗い所は画面に広くあるので、影がつながりやすい
		cb.shaft[3] = 1 / static_cast<float>(cell);
	}
	cb.size[0] = width; cb.size[1] = height;
	cb.opt[2] = rays;
	cb.opt[3] = lights;
	Copy& under = copies_[shared ? 0 : 1];
	if (surface) {
		const SurfaceParams& s = scene.surface;
		cb.size[2] = static_cast<int>(under.desc.Width); cb.size[3] = static_cast<int>(under.desc.Height);
		cb.surface[0] = s.kind == SurfaceKind::Whole ? s.strength : 0.0f;
		cb.surface[1] = 1 / (std::max(s.reach, 0.01f) * unit);
		cb.surface[2] = std::max(s.relief, 0.0f);
		cb.surface[3] = unit * 0.004f; // 凹凸を見る間隔
		cb.rim[0] = s.strength * std::max(s.rim, 0.0f);
		cb.rim[1] = std::max(s.rim_width * unit, 0.5f);
		cb.rim[2] = std::clamp(scene.surface_picture.alpha, 0.0f, 1.0f);
		cb.rim[3] = scene.surface_picture.opaque ? 1.0f : 0.0f;
		put(scene.surface_picture.to_picture, cb.to_picture);
	}
	for (int i = 0; i < lights; i++) {
		const LightSource& l = scene.lights[order[static_cast<size_t>(i)]];
		const Vec3 tint = mul(color.srgb_to_work, { srgb_to_linear(l.tint[0]), srgb_to_linear(l.tint[1]), srgb_to_linear(l.tint[2]) });
		cb.light_at[i][0] = l.x;
		cb.light_at[i][1] = l.y;
		for (size_t k = 0; k < 3; k++) cb.light_color[i][k] = hue[k] * tint[k] * std::min(l.brightness, 100.0f);
	}
	ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &cb, 0, 0);
	std::array<ID3D11ShaderResourceView*, kSrvs> srvs{ surface ? under.srv.Get() : nullptr, nullptr };
	for (int i = 0; i < rays; i++) srvs[static_cast<size_t>(2 + i)] = rays_[i].srv.Get();
	run(ctx, light_cs_.Get(), out_, srvs);
	return out_.srv.Get();
}

} // namespace flare
