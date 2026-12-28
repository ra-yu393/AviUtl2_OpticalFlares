// 実際に D3D11 で描いて確かめる試験。引数にフォルダを渡すと、サンプルの画像(PPM)も書き出す
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <logger2.h>

#include "check.h"
#include "core/log.h"
#include "flare/lens.h"
#include "flare/presets.h"
#include "gpu/flare_renderer.h"
#include "gpu/gpu_meter.h"
#include "gpu/grid_sampler.h"
#include "gpu/state_guard.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace flare;
using Microsoft::WRL::ComPtr;

namespace {

ComPtr<ID3D11Device> dev;
ComPtr<ID3D11DeviceContext> ctx;
FlareRenderer renderer;
MediaSource* media = nullptr;

struct Image {
	int w = 0, h = 0;
	std::vector<float> px;
	const float* at(int x, int y) const { return &px[static_cast<size_t>(y * w + x) * 4]; }
};

float half_to_float(uint16_t h) {
	const int e = (h >> 10) & 31, m = h & 1023;
	const float s = h & 0x8000 ? -1.0f : 1.0f;
	if (e == 31) return m ? NAN : s * INFINITY;
	return s * (e ? std::ldexp(1.0f + m / 1024.0f, e - 15) : std::ldexp(m / 1024.0f, -14));
}

ComPtr<ID3D11Texture2D> texture(int w, int h, DXGI_FORMAT fmt, UINT bind, const float* fill = nullptr) {
	D3D11_TEXTURE2D_DESC d = {};
	d.Width = static_cast<UINT>(w); d.Height = static_cast<UINT>(h);
	d.MipLevels = d.ArraySize = 1;
	d.Format = fmt;
	d.SampleDesc.Count = 1;
	d.BindFlags = bind;
	std::vector<uint8_t> data(static_cast<size_t>(w * h) * 4);
	D3D11_SUBRESOURCE_DATA init = { data.data(), static_cast<UINT>(w * 4), 0 };
	if (fill) for (size_t i = 0; i < data.size(); i++) data[i] = static_cast<uint8_t>(std::lround(fill[i % 4] * 255));
	ComPtr<ID3D11Texture2D> t;
	dev->CreateTexture2D(&d, fill ? &init : nullptr, &t);
	return t;
}

Image read(ID3D11Texture2D* t) {
	D3D11_TEXTURE2D_DESC d;
	t->GetDesc(&d);
	const DXGI_FORMAT fmt = d.Format;
	d.BindFlags = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ComPtr<ID3D11Texture2D> s;
	dev->CreateTexture2D(&d, nullptr, &s);
	ctx->CopyResource(s.Get(), t);
	Image im;
	im.w = static_cast<int>(d.Width); im.h = static_cast<int>(d.Height);
	im.px.resize(static_cast<size_t>(im.w * im.h) * 4);
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (FAILED(ctx->Map(s.Get(), 0, D3D11_MAP_READ, 0, &m))) return im;
	for (int y = 0; y < im.h; y++) {
		const uint8_t* row = static_cast<uint8_t*>(m.pData) + m.RowPitch * static_cast<size_t>(y);
		for (int x = 0; x < im.w * 4; x++) {
			float& o = im.px[static_cast<size_t>(y * im.w * 4 + x)];
			if (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) { uint16_t v; std::memcpy(&v, row + x * 2, 2); o = half_to_float(v); }
			else o = row[x] / 255.0f;
		}
	}
	ctx->Unmap(s.Get(), 0);
	return im;
}

FrameParams frame_for(int w, int h, float lx = 0.3f, float ly = 0.3f) {
	FrameParams f;
	f.light[0] = w * lx; f.light[1] = h * ly;
	f.center[0] = w * 0.5f; f.center[1] = h * 0.5f;
	f.unit = static_cast<float>(std::min(w, h));
	return f;
}

constexpr UINT kUavBind = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

Image draw(int w, int h, const FlareDef& def, const FrameParams& f, const FinishParams& fin, DXGI_FORMAT fmt = DXGI_FORMAT_R16G16B16A16_FLOAT, UINT bind = kUavBind, const float* fill = nullptr, const wchar_t** path = nullptr) {
	auto t = texture(w, h, fmt, bind, fill);
	CHECK(t != nullptr);
	if (!t) return {};
	const wchar_t* p = L"";
	CHECK(renderer.render(ctx.Get(), t.Get(), def, f, fin, media, &p));
	if (path) *path = p;
	return read(t.Get());
}

float max_diff(const Image& a, const Image& b) {
	if (a.px.size() != b.px.size() || a.px.empty()) return 1e9f;
	float d = 0;
	for (size_t i = 0; i < a.px.size(); i++) d = std::max(d, std::fabs(a.px[i] - b.px[i]));
	return d;
}

bool all_finite(const Image& a) {
	return !a.px.empty() && std::all_of(a.px.begin(), a.px.end(), [](float v) { return std::isfinite(v) && v >= 0; });
}

void save_ppm(const Image& im, const std::string& path) {
	FILE* f = std::fopen(path.c_str(), "wb");
	if (!f) return;
	std::fprintf(f, "P6\n%d %d\n255\n", im.w, im.h);
	for (size_t i = 0; i < im.px.size(); i += 4)
		for (size_t k = 0; k < 3; k++) std::fputc(static_cast<int>(std::lround(std::clamp(im.px[i + k], 0.0f, 1.0f) * 255)), f);
	std::fclose(f);
}

FlareDef preset(size_t i) {
	FlareDef d;
	load_flare(builtin_presets()[i].json, &d);
	return d;
}
FlareDef single(ElementType t) {
	FlareDef d;
	d.elements = { make_element(t) };
	return d;
}

void test_passthrough() {
	const float fill[4] = { 0.2f, 0.4f, 0.1f, 0.6f }; // 乗算済みα
	FinishParams fin;
	fin.output = OutputMode::OverSource;
	fin.bloom = 0.5f;
	FrameParams f = frame_for(64, 48);
	f.brightness = 0;
	FlareDef d = preset(0);
	d.global.contrast = 1.5f; // 全体の設定は光だけに掛かり、元画像を変えない
	d.global.saturation = 0.2f;
	d.global.chroma = 1;
	for (int tm = 0; tm < 4; tm++) for (int sp = 0; sp < 4; sp++) {
		fin.tonemap = static_cast<ToneMap>(tm);
		fin.input_space = static_cast<InputSpace>(sp);
		const Image im = draw(64, 48, d, f, fin, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind, fill);
		bool same = true;
		for (size_t i = 0; i < im.px.size(); i++) same = same && std::fabs(im.px[i] - std::lround(fill[i % 4] * 255) / 255.0f) < 1e-4f;
		CHECK(same); // 明るさ0なら元画像と完全に同じ
	}
}

void test_alpha() {
	FinishParams fin;
	fin.output = OutputMode::Transparent;
	fin.dither = false;
	const FlareDef d = single(ElementType::Glow);
	const Image im = draw(320, 180, d, frame_for(320, 180), fin);
	CHECK(all_finite(im));
	bool ok = true;
	for (size_t i = 0; i < im.px.size(); i += 4) {
		const float m = std::min(std::max({ im.px[i], im.px[i + 1], im.px[i + 2] }), 1.0f);
		ok = ok && std::fabs(im.px[i + 3] - m) < 2e-3f;
	}
	CHECK(ok);                          // 透明: α = 光の明るさ
	CHECK(im.at(319, 179)[3] == 0);     // 光の届かない所は透明
	fin.output = OutputMode::Black;
	CHECK(draw(320, 180, d, frame_for(320, 180), fin).at(319, 179)[3] == 1);
}

// 解像度を変えても見た目が変わらない
void test_resolution() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	for (float bloom : { 0.0f, 0.5f }) {
		fin.bloom = bloom;
		const FlareDef d = single(ElementType::Glow);
		const Image a = draw(480, 270, d, frame_for(480, 270), fin), b = draw(960, 540, d, frame_for(960, 540), fin);
		float diff = 0;
		for (int y = 0; y < 270; y += 3) for (int x = 0; x < 480; x += 3) for (int k = 0; k < 3; k++) {
			const float v = (b.at(x * 2, y * 2)[k] + b.at(x * 2 + 1, y * 2)[k] + b.at(x * 2, y * 2 + 1)[k] + b.at(x * 2 + 1, y * 2 + 1)[k]) / 4;
			diff = std::max(diff, std::fabs(a.at(x, y)[k] - v));
		}
		std::printf("  解像度2倍との差(ブルーム %.1f): %.4f\n", bloom, diff);
		CHECK(diff < (bloom > 0 ? 0.06f : 0.02f));
	}
}

// 縦長・正方形・横長で、光源のまわりの見た目が変わらない(基準は短い辺)
void test_aspect() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	fin.bloom = 0.4f;
	FlareDef d = single(ElementType::Glow);
	d.elements[0].size = 0.3f;
	const int n = 270;
	const Image base = draw(n, n, d, frame_for(n, n, 0.5f, 0.5f), fin);
	for (auto [w, h] : { std::pair{ 480, n }, std::pair{ n, 480 } }) {
		const Image im = draw(w, h, d, frame_for(w, h, 0.5f, 0.5f), fin);
		float diff = 0;
		for (int y = 0; y < n; y += 3) for (int x = 0; x < n; x += 3) for (int k = 0; k < 3; k++)
			diff = std::max(diff, std::fabs(base.at(x, y)[k] - im.at(x + (w - n) / 2, y + (h - n) / 2)[k]));
		std::printf("  正方形との差 %dx%d: %.4f\n", w, h, diff);
		CHECK(diff < 0.03f);
	}
}

// 画像の明るい部分と形を、GPU で縮めて見つける
void test_grid() {
	GridSampler sampler;
	const int w = 640, h = 360;
	auto t = texture(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind);
	std::vector<uint8_t> px(static_cast<size_t>(w * h) * 4);
	const auto box = [&](int x0, int y0, int x1, int y1, std::array<int, 4> c) {
		for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) for (size_t k = 0; k < 4; k++) px[static_cast<size_t>(y * w + x) * 4 + k] = static_cast<uint8_t>(c[k]);
	};
	box(0, 0, w, h, { 60, 60, 60, 0 });
	box(100, 80, 140, 120, { 255, 255, 255, 255 });
	box(500, 300, 502, 302, { 40, 40, 255, 0 }); // 升目より小さい、青い点
	ctx->UpdateSubresource(t.Get(), 0, nullptr, px.data(), static_cast<UINT>(w * 4), 0);
	SampleGrid grid;
	GridRequest want;
	want.short_side = 90;
	CHECK(sampler.sample(ctx.Get(), t.Get(), want, &grid) && grid.w == 160 && grid.h == 90);
	SpotParams sp;
	sp.threshold = 0.6f;
	sp.use_color = 1;
	auto v = find_spots(grid, sp);
	CHECK(v.size() == 2);
	if (v.size() == 2) {
		std::printf("  見つけた光: %.1f,%.1f / %.1f,%.1f\n", v[0].x * w, v[0].y * h, v[1].x * w, v[1].y * h);
		CHECK(std::fabs(v[0].x * w - 120) < 1 && std::fabs(v[0].y * h - 100) < 1);
		CHECK(std::fabs(v[1].x * w - 501) < 3 && std::fabs(v[1].y * h - 301) < 3 && v[1].tint[2] > 0.999f && v[1].tint[0] < 0.4f);
	}
	want.short_side = 180;
	want.value = GridValue::Alpha;
	CHECK(sampler.sample(ctx.Get(), t.Get(), want, &grid) && grid.h == 180);
	OutlineParams op;
	op.count = 8;
	for (const LightSource& l : along_outline(grid, op)) { // 40x40 の四角の縁(角は少し丸くなる)
		const float dx = std::fabs(l.x * w - 120), dy = std::fabs(l.y * h - 100);
		CHECK(std::fabs(std::max(dx, dy) - 20) < 1.5f);
	}
	// 遮蔽に使う値: 明るい所・暗い所・不透明な所
	const auto cell = [&](float x, float y) { return grid.value(static_cast<int>(x * grid.w / w), static_cast<int>(y * grid.h / h)); };
	want = GridRequest{};
	want.short_side = 90;
	want.value = GridValue::Alpha;
	CHECK(sampler.sample(ctx.Get(), t.Get(), want, &grid) && cell(120, 100) > 0.99f && cell(300, 200) < 0.01f);
	want.value = GridValue::Bright;
	CHECK(sampler.sample(ctx.Get(), t.Get(), want, &grid) && cell(120, 100) > 0.99f && cell(300, 200) < 0.01f);
	want.value = GridValue::Dark;
	CHECK(sampler.sample(ctx.Get(), t.Get(), want, &grid) && cell(120, 100) < 0.01f && cell(300, 200) < 0.01f); // 透明な所は隠さない
	want.opaque = true;
	CHECK(sampler.sample(ctx.Get(), t.Get(), want, &grid) && cell(120, 100) < 0.01f && cell(300, 200) > 0.99f);
	want.threshold = 60 / 255.0f; // しきい値ちょうどなら半分
	want.soft = 0.2f;
	CHECK(sampler.sample(ctx.Get(), t.Get(), want, &grid));
	CHECK_NEAR(cell(300, 200), 0.5, 0.05);
	// 半端な大きさと、ほかの形式
	auto f = texture(333, 77, DXGI_FORMAT_R16G16B16A16_FLOAT, D3D11_BIND_RENDER_TARGET);
	CHECK(sampler.sample(ctx.Get(), f.Get(), GridRequest{}, &grid) && grid.w == 333 && grid.h == 77 && find_spots(grid, sp).empty());
}

// 光源が2つなら、1つずつ描いて足したものと同じ
void test_two_lights() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	const FlareDef d = preset(0);
	FrameParams f = frame_for(320, 180);
	const auto with = [&](std::vector<std::pair<float, float>> at) {
		f.lights = std::vector<LightSource>();
		for (const auto& [x, y] : at) { LightSource l; l.x = x; l.y = y; f.lights->push_back(l); }
		return draw(320, 180, d, f, fin);
	};
	const Image a = with({ { 80, 60 } }), b = with({ { 230, 100 } }), both = with({ { 80, 60 }, { 230, 100 } });
	float diff = 0;
	for (size_t i = 0; i < both.px.size(); i++) if (i % 4 != 3) diff = std::max(diff, std::fabs(both.px[i] - std::min(a.px[i] + b.px[i], both.px[i] > 0.9f ? both.px[i] : 9.0f)) * (a.px[i] < 0.003f || b.px[i] < 0.003f ? 1.0f : 0.0f));
	std::printf("  光源2つと、1つずつの差: %.4f\n", diff);
	CHECK(diff < 0.06f && both.at(80, 60)[0] > 0.9f && both.at(230, 100)[0] > 0.9f);
	f.lights->clear();
	CHECK(draw(320, 180, d, f, fin).at(160, 90)[0] == 0);
}

// ブルームは中心がずれず、強さ0なら結果が変わらない。奇数の大きさでも同じ
void test_bloom() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	FlareDef d = single(ElementType::Glow);
	d.elements[0].size = 0.1f;
	for (int w : { 257, 256, 333 }) {
		const int h = 201;
		const FrameParams f = frame_for(w, h, 0.5f, 0.5f);
		fin.bloom = 1;
		fin.bloom_radius = 0.8f;
		const Image im = draw(w, h, d, f, fin);
		CHECK(all_finite(im));
		float asym = 0;
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) asym = std::max(asym, std::fabs(im.at(x, y)[0] - im.at(w - 1 - x, h - 1 - y)[0]));
		std::printf("  ブルームの左右上下の差 %dx%d: %.4f\n", w, h, asym);
		CHECK(asym < 0.03f);
		CHECK(im.at(w / 2 + 40, h / 2)[0] > 0.0f); // 要素の外まで光が広がる
		fin.bloom = 0;
		CHECK(draw(w, h, d, f, fin).at(w / 2 + 40, h / 2)[0] == 0.0f);
	}
}

// CS と PS、フォーマットの違いで結果が変わらない
void test_paths() {
	FinishParams fin;
	fin.bloom = 0.3f;
	fin.dither = false;
	fin.output = OutputMode::OverSource;
	const float fill[4] = { 0.2f, 0.3f, 0.4f, 1 };
	const FlareDef d = preset(0);
	const FrameParams f = frame_for(320, 180);
	const wchar_t *p1 = L"", *p2 = L"";
	const Image a = draw(320, 180, d, f, fin, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind, fill, &p1);
	const Image b = draw(320, 180, d, f, fin, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, fill, &p2);
	std::printf("  合成の方式: %ls / %ls  差 %.4f\n", p1, p2, max_diff(a, b));
	CHECK(std::wstring(p1) == L"CS/UAV(unorm)" && std::wstring(p2) == L"PS/RTV");
	CHECK(max_diff(a, b) <= 1.01f / 255);
}

// 大きく描いた画像から、まん中の w x h を切り出す
Image crop(const Image& a, int w, int h) {
	Image im;
	im.w = w; im.h = h;
	const int left = (a.w - w) / 2, top = (a.h - h) / 2;
	for (int y = 0; y < h; y++) for (int x = 0; x < w * 4; x++) im.px.push_back(a.px[static_cast<size_t>((y + top) * a.w + left) * 4 + static_cast<size_t>(x)]);
	return im;
}

// レンズ全体の色収差: 画面の端でも、画面の外まで描いたときと同じ色になる(端に色の帯が出ない)
void test_chroma_edge() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	FlareDef d = single(ElementType::Shimmer);
	d.elements[0].size = 4;
	d.elements[0].brightness = 0.5f;
	for (float chroma : { 0.1f, 1.0f }) {
		d.global.chroma = chroma;
		for (Quality q : { Quality::Standard, Quality::Light }) {
			fin.quality = q;
			const Image small = draw(320, 180, d, frame_for(320, 180, 0.05f, 0.5f), fin);
			FrameParams f = frame_for(320, 180, 0.05f, 0.5f);
			for (int k = 0; k < 2; k++) { f.light[k] += 60; f.center[k] += 60; }
			const float diff = max_diff(small, crop(draw(440, 300, d, f, fin), 320, 180));
			std::printf("  色収差 %.1f の画面の端: 外まで描いたときとの差 %.4f\n", chroma, diff);
			CHECK(diff < 0.01f);
		}
	}
	// 大きくずれても、細い線が何本にも分かれない(なめらかにした値とのずれを見る)
	d = single(ElementType::Ring);
	d.elements[0].size = 1.6f;
	d.elements[0].position = 1;
	d.elements[0].params[ring::Thickness] = d.elements[0].params[ring::SoftIn] = d.elements[0].params[ring::SoftOut] = 0;
	d.global.chroma = 0.4f;
	fin.quality = Quality::Standard;
	const Image im = draw(1280, 720, d, frame_for(1280, 720), fin);
	float top = 0, wave = 0;
	for (int x = 640; x < 1280; x++) top = std::max(top, im.at(x, 360)[1]);
	for (int x = 648; x < 1272; x++) {
		float mean = 0;
		for (int k = -6; k <= 6; k++) mean += im.at(x + k, 360)[1] * (k == -6 || k == 6 ? 0.5f : 1.0f) / 12;
		if (mean > top * 0.3f) wave = std::max(wave, std::fabs(im.at(x, 360)[1] - mean));
	}
	std::printf("  色収差で広がった細い輪: 明るさ %.3f、むら %.3f\n", top, wave);
	CHECK(top > 0.1f && wave < 0.05f);
}

// 細い線や小さい光が少しずつ動いても、全体の明るさがゆれない
void test_flicker() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	struct Case { ElementType type; float size; } cases[] = {
		{ ElementType::Streak, 0.6f }, { ElementType::Glint, 0.3f }, { ElementType::Glow, 0.02f }, { ElementType::Glint, 0.03f }, { ElementType::Iris, 0.02f }, { ElementType::Caustic, 0.02f },
	};
	for (Quality q : { Quality::Standard, Quality::Light }) for (const Case& c : cases) {
		FlareDef d = single(c.type);
		d.elements[0].size = c.size;
		d.elements[0].brightness = 0.6f;
		fin.quality = q;
		double lo = 1e30, hi = 0;
		for (int i = 0; i < 9; i++) {
			FrameParams f = frame_for(320, 180, 0.5f, 0.5f);
			f.light[0] += static_cast<float>(i) * 0.125f;
			f.light[1] += static_cast<float>(i) * 0.09f;
			const Image im = draw(320, 180, d, f, fin);
			double sum = 0;
			for (size_t k = 1; k < im.px.size(); k += 4) sum += srgb_to_linear(im.px[k]);
			lo = std::min(lo, sum);
			hi = std::max(hi, sum);
		}
		std::printf("  %s %.2f(%s): 明るさのゆれ %.2f%%\n", type_desc(c.type).label, c.size, q == Quality::Light ? "軽い" : "標準", (hi - lo) / hi * 100);
		CHECK(hi > 0 && (hi - lo) / hi < (q == Quality::Light ? 0.03 : 0.01));
	}
}

// 「軽い」は、細かい所が少しやわらかくなるだけで、光の量と位置は変わらない
void test_quality() {
	FinishParams fin;
	fin.dither = false;
	fin.bloom = 0.15f;
	for (const auto& [w, h] : { std::pair{ 640, 360 }, std::pair{ 641, 359 } }) for (size_t i : { size_t(0), size_t(10), size_t(30) }) {
		FrameParams f = frame_for(w, h);
		LightSource l;
		l.x = f.light[0]; l.y = f.light[1];
		f.lights = std::vector<LightSource>{ l };
		fin.quality = Quality::Standard;
		const Image a = draw(w, h, preset(i), f, fin);
		fin.quality = Quality::Light;
		const Image b = draw(w, h, preset(i), f, fin);
		double sum = 0, total = 0;
		for (size_t k = 0; k < a.px.size(); k++) if (k % 4 != 3) { sum += std::fabs(a.px[k] - b.px[k]); total += a.px[k]; }
		std::printf("  軽く描いたときの差 %dx%d %s: 明るさの %.2f%%\n", w, h, builtin_presets()[i].name.c_str(), sum / total * 100);
		CHECK(sum / total < 0.03);
	}
}

// レンズの汚れは、焼いておいた模様を使っても、その場で計算したときと同じ
void test_baked_dirt() {
	FinishParams fin;
	fin.dither = false;
	FlareDef d = single(ElementType::LensTexture);
	d.elements[0].brightness = 1.5f;
	for (int k = 0; k < 2; k++) {
		if (k == 1) {
			d.global.chroma = 0.5f; // 画面の外の分だけずれた所に焼く
			Element e = d.elements[0];
			e.seed = 77;
			for (int i = 0; i < 5; i++) { e.seed++; d.elements.push_back(e); } // 取っておける数より多い
		}
		const FrameParams f = frame_for(320, 180);
		const Image first = draw(320, 180, d, f, fin); // 1回目はその場で計算
		draw(320, 180, d, frame_for(320, 180, 0.7f, 0.6f), fin); // 光を動かして焼く
		const float diff = max_diff(first, draw(320, 180, d, f, fin));
		std::printf("  焼いた模様との差(%zu 枚): %.4f\n", d.elements.size(), diff);
		CHECK(diff < 1.0f / 255 && first.at(96, 54)[0] > 0);
	}
}

// 大きさの違う画像へ交互に描いても、1つずつ描いたときと同じ
void test_sizes() {
	FinishParams fin;
	fin.dither = false;
	fin.bloom = 0.3f;
	const std::pair<int, int> sizes[] = { { 320, 180 }, { 100, 200 }, { 64, 64 }, { 200, 100 }, { 333, 77 }, { 16, 9 } };
	std::vector<Image> first;
	for (int turn = 0; turn < 3; turn++) for (size_t i = 0; i < std::size(sizes); i++) {
		const auto [w, h] = sizes[i];
		const float fill[4] = { 0.1f, 0.2f, 0.1f * static_cast<float>(i), 1 };
		fin.output = i % 2 ? OutputMode::OverSource : OutputMode::Black;
		const Image im = draw(w, h, preset(0), frame_for(w, h), fin, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind, fill);
		if (turn == 0) first.push_back(im);
		else CHECK(max_diff(first[i], im) == 0);
	}
}

// 重さの計測は、待って正の値を返す。描けなければ負の値
void test_meter() {
	GpuMeter meter;
	CHECK(meter.measure(ctx.Get(), [] { return true; }, 1) < 0); // 準備の前
	CHECK(meter.init(dev.Get()));
	auto t = texture(256, 256, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind);
	const double ms = meter.measure(ctx.Get(), [&] { return renderer.render(ctx.Get(), t.Get(), preset(0), frame_for(256, 256), FinishParams{}, nullptr, nullptr); }, 20);
	std::printf("  256x256 の重さ: %.3f ms\n", ms);
	CHECK(ms > 0 && meter.measure(ctx.Get(), [] { return false; }, 1) < 0);
}

// 計算の色空間を変えても、色かぶりや壊れた値が出ない
void test_spaces() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	FlareDef d = single(ElementType::Glow); // 白い光
	d.elements[0].brightness = 0.5f;
	const FrameParams f = frame_for(160, 90);
	Image first;
	for (int i = 0; i < 4; i++) for (int w = 0; w < 3; w++) {
		fin.input_space = static_cast<InputSpace>(i);
		fin.work_space = static_cast<WorkSpace>(w);
		const Image im = draw(160, 90, d, f, fin);
		CHECK(all_finite(im));
		const float* c = im.at(48, 27);
		CHECK_NEAR(c[0], c[1], 3e-3);
		CHECK_NEAR(c[1], c[2], 3e-3);
		CHECK(all_finite(draw(160, 90, preset(3), f, fin)));
	}
}

void test_extremes() {
	FinishParams fin;
	fin.bloom = 2;
	FrameParams f = frame_for(200, 113);
	for (int t = 0; t < static_cast<int>(ElementType::Count); t++) {
		const auto type = static_cast<ElementType>(t);
		const auto& desc = type_desc(type).params;
		for (int mode = 0; mode < 2; mode++) {
			FlareDef d = single(type);
			for (size_t i = 0; i < desc.size(); i++) d.elements[0].params[i] = mode ? desc[i].max : desc[i].min;
			d.elements[0].chroma = 1;
			d.elements[0].brightness = 1000;
			for (float size : { 0.0f, 0.001f, 1.0f, 20.0f }) {
				d.elements[0].size = size;
				const Image im = draw(200, 113, d, f, fin);
				if (!all_finite(im)) std::printf("  type=%d mode=%d size=%g\n", t, mode, size);
				CHECK(all_finite(im));
			}
		}
	}
	for (int s : { 1, 7, 9, 17 }) CHECK(all_finite(draw(s, s, preset(0), frame_for(s, s), fin))); // とても小さい画像
}

// スクリーンは 1 を超えず、下の光を暗くしない
void test_screen() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	const FrameParams f = frame_for(160, 90);
	FlareDef d = single(ElementType::Glow);
	const Image base = draw(160, 90, d, f, fin);
	Element e = make_element(ElementType::Ring);
	e.blend = BlendMode::Screen;
	d.elements.push_back(e);
	const Image both = draw(160, 90, d, f, fin);
	float lowest = 1;
	for (size_t i = 0; i < base.px.size(); i++) lowest = std::min(lowest, both.px[i] - base.px[i]);
	CHECK(lowest > -2e-3f);
	CHECK(max_diff(base, both) > 0.1f);
}

// 本体のステートを元に戻す
void test_state_guard() {
	ctx->ClearState();
	auto t = texture(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind);
	auto mine = texture(16, 16, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind);
	ComPtr<ID3D11RenderTargetView> rtv;
	dev->CreateRenderTargetView(mine.Get(), nullptr, &rtv);
	ctx->OMSetRenderTargets(1, rtv.GetAddressOf(), nullptr);
	const D3D11_VIEWPORT vp = { 1, 2, 3, 4, 0, 1 };
	ctx->RSSetViewports(1, &vp);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
	{
		StateGuard guard(ctx.Get());
		FinishParams fin;
		fin.bloom = 1;
		CHECK(renderer.render(ctx.Get(), t.Get(), preset(0), frame_for(64, 64), fin, nullptr, nullptr));
	}
	ComPtr<ID3D11RenderTargetView> got;
	ctx->OMGetRenderTargets(1, &got, nullptr);
	UINT n = 1;
	D3D11_VIEWPORT v = {};
	ctx->RSGetViewports(&n, &v);
	D3D11_PRIMITIVE_TOPOLOGY topo;
	ctx->IAGetPrimitiveTopology(&topo);
	ComPtr<ID3D11InputLayout> il;
	ctx->IAGetInputLayout(&il);
	ComPtr<ID3D11VertexShader> vs;
	ctx->VSGetShader(&vs, nullptr, nullptr);
	ComPtr<ID3D11ComputeShader> cs;
	ctx->CSGetShader(&cs, nullptr, nullptr);
	ComPtr<ID3D11SamplerState> smp;
	ctx->CSGetSamplers(0, 1, &smp);
	ComPtr<ID3D11Buffer> vb;
	UINT stride = 0, offset = 0;
	ctx->IAGetVertexBuffers(0, 1, &vb, &stride, &offset);
	CHECK(got.Get() == rtv.Get());
	CHECK(v.TopLeftX == 1 && v.Height == 4);
	CHECK(topo == D3D11_PRIMITIVE_TOPOLOGY_LINELIST);
	CHECK(!il && !vs && !cs && !smp && !vb);
	ctx->ClearState();
}

// 画像・動画の読み込み元の代わり。名前で中身を変える
class FakeMedia : public MediaSource {
public:
	int reads = 0;
	double last_time = 0;
	ComPtr<ID3D11Texture2D> object; // 「layer:3」の絵
	bool copy = false;
	int copy_w = 0, copy_h = 0;
	std::vector<uint8_t> copied; // 写しの左上の1ピクセル
	ID3D11Texture2D* object_texture(const std::string& file) override { return file == "layer:3" ? object.Get() : nullptr; }
	bool wants_copy(const std::string&) override { return copy; }
	void take_copy(const std::string&, const MediaFrame& f) override {
		copy_w = f.width; copy_h = f.height;
		CHECK(f.premultiplied);
		copied.assign(static_cast<const uint8_t*>(f.data), static_cast<const uint8_t*>(f.data) + 4);
	}
	bool read(const std::string& file, double time, int64_t have, const std::function<bool(const MediaFrame&)>& use) override {
		last_time = time;
		if (file == "missing" || file.compare(0, 6, "layer:") == 0) return false;
		const int64_t index = file == "video" ? static_cast<int64_t>(time * 10) % 2 : 0;
		if (index == have) return true;
		reads++;
		constexpr int w = 16, h = 8;
		if (file == "yuy2") {
			std::vector<uint8_t> px(w * h * 2);
			for (size_t i = 0; i < px.size(); i += 4) { px[i] = px[i + 2] = 81; px[i + 1] = 90; px[i + 3] = 240; } // BT.601 の赤
			return use({ px.data(), w, h, w * 2, DXGI_FORMAT_YUY2, index });
		}
		std::vector<uint8_t> px(w * h * 4);
		for (size_t i = 0; i < px.size(); i += 4) {
			px[i] = index ? 0 : 255; px[i + 1] = index ? 255 : 0; px[i + 2] = 0;
			px[i + 3] = file == "clear" ? 0 : 255;
		}
		return use({ px.data(), w, h, w * 4, DXGI_FORMAT_R8G8B8A8_UNORM, index });
	}
};

void test_media() {
	FakeMedia fake;
	media = &fake;
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	FrameParams f = frame_for(160, 90, 0.5f, 0.5f);
	FlareDef d = single(ElementType::Image);
	Element& e = d.elements[0];
	const auto center = [&]() {
		const Image im = draw(160, 90, d, f, fin);
		CHECK(all_finite(im));
		return std::vector<float>(im.at(80, 45), im.at(80, 45) + 4);
	};
	e.file = "image";
	auto c = center();
	CHECK(c[0] > 0.9f && c[1] < 0.05f);
	center();
	CHECK(fake.reads == 1); // 絵が同じなら送り直さない
	e.file = "video";
	c = center();
	CHECK(c[0] > 0.9f);
	f.time = 0.15;
	c = center();
	CHECK(c[1] > 0.9f && c[0] < 0.05f); // 時間で絵が進む
	e.params[image::Start] = 2;
	e.params[image::Speed] = 3;
	center();
	CHECK_NEAR(fake.last_time, 0.15 * 3 + 2, 1e-6);
	e.file = "yuy2";
	c = center();
	CHECK(c[0] > 0.9f && c[1] < 0.05f && c[2] < 0.05f);
	e.file = "clear";
	CHECK(center()[0] == 0); // 透明な画像は光らない
	e.file = "missing";
	CHECK(center()[0] == 0); // 読めなくても描画は続く
	d = single(ElementType::Iris);
	d.elements[0].file = "image"; // 形の代わりに画像を使う
	c = center();
	CHECK(c[0] > 0.3f && c[1] < 0.05f);

	// ほかのオブジェクトの絵。色には不透明度が掛けてあるので、二重に掛けない
	d = single(ElementType::Image);
	d.elements[0].file = "image";
	const float full = center()[0];
	const float half[4] = { 0.5f, 0, 0, 0.5f }, solid[4] = { 1, 0, 0, 1 };
	d.elements[0].file = "layer:3";
	fake.object = texture(1200, 600, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, solid);
	const float opaque = center()[0];
	fake.object = texture(1200, 600, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, half);
	fake.copy = true;
	c = center();
	std::printf("  オブジェクトの絵: 画像 %.3f、不透明 %.3f、半透明 %.3f(写し %dx%d)\n", full, opaque, c[0], fake.copy_w, fake.copy_h);
	CHECK_NEAR(opaque, full, 0.01);
	// 半分の不透明度は、リニアで半分の明るさ
	const auto linear = [](float v) { return srgb_to_linear(v); };
	CHECK_NEAR(linear(c[0]) / linear(full), 0.5, 0.03);
	CHECK(c[1] < 0.05f && fake.copy_w == 300 && fake.copy_h == 150);
	CHECK(fake.copied.size() == 4 && std::abs(fake.copied[0] - 128) <= 2 && std::abs(fake.copied[3] - 128) <= 2);
	fake.object = nullptr;
	CHECK(center()[0] == 0); // そのフレームに無くても描画は続く

	// レンズテクスチャに画像を使うと、画面全体に敷かれて、光源の近くだけ明るい
	d = single(ElementType::LensTexture);
	d.elements[0].file = "image";
	d.elements[0].params[lens_texture::Reach] = 0.3f;
	f = frame_for(320, 180, 0.1f, 0.5f);
	const Image lens = draw(320, 180, d, f, fin);
	CHECK(all_finite(lens) && lens.at(32, 90)[0] > lens.at(200, 90)[0] * 2 && lens.at(200, 90)[0] > lens.at(315, 5)[0] && lens.at(32, 90)[1] < 0.05f);
	media = nullptr;
}

// ゴーストの自動配置
void test_lens_ghosts() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	const auto sum = [](const Image& im) { double v = 0; for (size_t i = 0; i < im.px.size(); i += 4) v += im.px[i] + im.px[i + 1] + im.px[i + 2]; return v; };
	const FrameParams f = frame_for(480, 270, 0.1f, 0.15f);
	for (int l = 0; l < lens::kLensCount; l++) {
		FlareDef d = single(ElementType::LensGhosts);
		Element& e = d.elements[0];
		e.brightness = 0.05f;
		e.params[lens_ghosts::Lens] = static_cast<float>(l);
		e.params[iris::Texture] = 0;
		const Image clipped = draw(480, 270, d, f, fin);
		e.params[lens_ghosts::Vignette] = 0;
		const Image whole = draw(480, 270, d, f, fin);
		CHECK(all_finite(clipped) && all_finite(whole));
		CHECK(sum(clipped) > 0 && sum(clipped) < sum(whole)); // 縁で欠けた分だけ暗い
		// 1つずつの Iris に分けても、同じ絵になる
		FlareDef split;
		split.elements = lens::split(e);
		const float diff = max_diff(whole, draw(480, 270, split, f, fin));
		std::printf("  レンズ %d: 欠けで %.0f%% に、分けたときの差 %.4f\n", l, sum(clipped) / sum(whole) * 100, diff);
		CHECK(diff < 0.01f);
	}
	// 縁の影で欠けた所は真っ暗で、残った所は光る。1つだけ描いて調べる
	FlareDef d = single(ElementType::LensGhosts);
	Element& e = d.elements[0];
	e.params[lens_ghosts::Count] = 1;
	e.params[iris::Texture] = 0;
	e.params[iris::Roundness] = 1;
	e.params[iris::Softness] = 0.01f;
	int checked = 0;
	for (int l = 0; l < lens::kLensCount; l++) for (uint32_t seed = 1; seed < 12; seed++) for (int i = 1; i < 9; i++) {
		e.params[lens_ghosts::Lens] = static_cast<float>(l);
		e.params[lens_ghosts::Stop] = 2.8f;
		e.seed = seed;
		const FrameParams g = frame_for(480, 270, 0.5f - 0.055f * static_cast<float>(i), 0.5f);
		const float apart = (g.center[0] - g.light[0]) / g.unit;
		const auto list = lens::solve(lens::settings_of(e, apart));
		if (checked >= 4 || list.empty() || !(list[0].clip_radius > 0) || list[0].radius < 0.05f || list[0].radius > 0.4f) continue;
		const float x = g.center[0] - list[0].position * apart * g.unit, r = list[0].radius * g.unit; // 光源は左にある
		// 光軸の上で、影の縁から像の中へ 0.3 入った所と、外へ 0.3 出た所(光源の向きが正)
		const float side = list[0].clip_center > 0 ? -1.0f : 1.0f, rim = list[0].clip_center + side * list[0].clip_radius;
		const float in = rim - side * 0.3f, out = rim + side * 0.3f;
		if (std::fabs(in) > 0.8f || std::fabs(out) > 0.8f || x - r < 1 || x + r > 479) continue;
		const Image im = draw(480, 270, d, g, fin);
		const auto light = [&](float u) { const auto p = im.at(static_cast<int>(x - u * r), 135); return p[0] + p[1] + p[2]; };
		CHECK(light(in) > 0.05f && light(out) < 0.002f);
		checked++;
	}
	std::printf("  縁の影: %d 個を調べた\n", checked);
	CHECK(checked >= 2);
}

// レンズテクスチャの新しい項目
void test_lens_texture() {
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	const auto sum = [](const Image& im) { double v = 0; for (size_t i = 0; i < im.px.size(); i += 4) v += im.px[i]; return v; };
	FlareDef d = single(ElementType::LensTexture);
	Element& e = d.elements[0];
	FrameParams f = frame_for(480, 270, 0.4f, 0.5f);
	const auto only = [&](int which) {
		for (int i : { lens_texture::Dust, lens_texture::Scratch, lens_texture::Smudge, lens_texture::Fiber, lens_texture::Rays }) e.params[static_cast<size_t>(i)] = i == which ? 2.0f : 0.0f;
	};
	only(-1);
	CHECK(sum(draw(480, 270, d, f, fin)) == 0);
	for (int which : { static_cast<int>(lens_texture::Fiber), static_cast<int>(lens_texture::Rays) }) {
		only(which);
		const Image im = draw(480, 270, d, f, fin);
		CHECK(all_finite(im) && sum(im) > 100);
	}
	// 筋は光源を中心に広がり、光源が動くと付いてくる
	only(lens_texture::Rays);
	const Image a = draw(480, 270, d, f, fin);
	FrameParams g = frame_for(480, 270, 0.6f, 0.5f);
	CHECK(a.at(192, 135)[0] < 0.02f && max_diff(a, draw(480, 270, d, g, fin)) > 0.2f);
	// 減衰を強くすると、離れた所だけ暗くなる
	only(lens_texture::Dust);
	e.params[lens_texture::Falloff] = 0.5f;
	const double wide = sum(draw(480, 270, d, f, fin));
	e.params[lens_texture::Falloff] = 6;
	CHECK(sum(draw(480, 270, d, f, fin)) < wide * 0.6);
	// 光源の方へ回すと、光源の向きで模様が回る
	e.params[lens_texture::Falloff] = 1;
	f = frame_for(480, 270, 0.2f, 0.5f);
	const Image level = draw(480, 270, d, f, fin);
	e.align = true;
	CHECK(max_diff(level, draw(480, 270, d, f, fin)) < 0.02f); // 光源が真左なら、元の向きのまま
	f = frame_for(480, 270, 0.3f, 0.8f);
	const Image turned = draw(480, 270, d, f, fin);
	e.align = false;
	CHECK(max_diff(turned, draw(480, 270, d, f, fin)) > 0.1f);
}

// きらめき: 量 0 なら時刻を変えても同じ。シェーダーで描く筋も、なめらかに変わる
void test_twinkle() {
	FinishParams fin;
	fin.dither = false;
	for (ElementType t : { ElementType::Glint, ElementType::Hoop, ElementType::Sparkle, ElementType::Shimmer, ElementType::SpikeBall }) {
		const FlareDef d = single(t);
		FrameParams f = frame_for(320, 180, 0.5f, 0.5f);
		f.twinkle_phase = 5.2;
		const Image plain = draw(320, 180, d, f, fin);
		f.twinkle_phase = 9.4;
		CHECK(max_diff(plain, draw(320, 180, d, f, fin)) == 0);
		f.twinkle = 0.8f;
		const Image a = draw(320, 180, d, f, fin);
		f.twinkle_phase += 0.01;
		const float step = max_diff(a, draw(320, 180, d, f, fin));
		f.twinkle_phase += 1.3;
		const float far_diff = max_diff(a, draw(320, 180, d, f, fin));
		std::printf("  きらめき %s: 0.01 で %.3f / 1.3 で %.3f\n", type_desc(t).key, step, far_diff);
		CHECK(all_finite(a) && step < 0.06f && far_diff > step * 2 && far_diff > 0.05f);
	}
}

// 進行を変えると模様が変わる要素
void test_evolution() {
	FinishParams fin;
	fin.dither = false;
	for (ElementType t : { ElementType::Glint, ElementType::Hoop, ElementType::Sparkle, ElementType::Shimmer, ElementType::SpikeBall, ElementType::Caustic }) {
		FlareDef d = single(t);
		FrameParams f = frame_for(320, 180, 0.5f, 0.5f);
		const Image a = draw(320, 180, d, f, fin);
		f.evolution = 0.002f;
		const float near_diff = max_diff(a, draw(320, 180, d, f, fin));
		f.evolution = 1;
		const float far_diff = max_diff(a, draw(320, 180, d, f, fin));
		std::printf("  進行 %s: 0.002 で %.3f / 1 で %.3f\n", type_desc(t).key, near_diff, far_diff);
		CHECK(near_diff < 0.1f && far_diff > near_diff * 2 && far_diff > 0.02f);
	}
}

} // namespace

// モーションブラー: 少しずつ動かした絵をたくさん重ねた正解と比べる
void test_blur() {
	constexpr int W = 192, H = 108, N = 40;
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	FakeMedia fake;
	media = &fake;
	// リニアで平均する
	const auto linear = [](const Image& im) { std::vector<float> v(im.px.size()); for (size_t i = 0; i < v.size(); i++) v[i] = srgb_to_linear(im.px[i]); return v; };
	const auto blurred = [&](const FlareDef& d, const std::function<FrameParams(float)>& at, size_t keys) {
		Shutter s;
		const auto shared = std::make_shared<const FlareDef>(d);
		for (size_t i = 0; i < keys; i++) s.push_back({ shared, at(static_cast<float>(i) / static_cast<float>(keys - 1) - 0.5f) });
		auto t = texture(W, H, DXGI_FORMAT_R16G16B16A16_FLOAT, kUavBind);
		CHECK(renderer.render(ctx.Get(), t.Get(), d, at(0), fin, media, nullptr, &s));
		return read(t.Get());
	};
	const auto truth = [&](const FlareDef& d, const std::function<FrameParams(float)>& at) {
		std::vector<float> sum;
		for (int i = 0; i < N; i++) {
			const auto v = linear(draw(W, H, d, at((static_cast<float>(i) + 0.5f) / N - 0.5f), fin));
			sum.resize(v.size());
			for (size_t k = 0; k < v.size(); k++) sum[k] += v[k] / N;
		}
		return sum;
	};
	const auto slide = [&](float t) { FrameParams f = frame_for(W, H, 0.35f, 0.4f); f.light[0] += 20 * t; f.light[1] += 9 * t; return f; };
	const auto turn = [&](float t) { FrameParams f = frame_for(W, H, 0.4f, 0.45f); f.rotation = 10 * t; f.scale = 1 + 0.1f * t; return f; };
	for (int type = 0; type < static_cast<int>(ElementType::Count); type++) {
		FlareDef d = single(static_cast<ElementType>(type));
		Element& e = d.elements[0];
		if (e.type == ElementType::Image) e.file = "image";
		if (e.type == ElementType::Iris || e.type == ElementType::Ring) e.chroma = 0.3f;
		const auto compare = [&](const std::function<FrameParams(float)>& at, const char* name) {
			const Image image = blurred(d, at, 5);
			CHECK(all_finite(image));
			const auto a = linear(image), b = truth(d, at), still = linear(draw(W, H, d, at(0), fin));
			double total = 0, exact = 0, off = 0, moved = 0;
			for (size_t i = 0; i < a.size(); i++) {
				if (i % 4 == 3) continue;
				total += a[i];
				exact += b[i];
				off += std::fabs(a[i] - b[i]);
				moved += std::fabs(still[i] - b[i]);
			}
			std::printf("  ぶれ 種類%d %s: 正解との差 %.1f%%(ぼかさないと %.1f%%)、明るさの合計 %.3f\n", type, name, 100 * off / exact, 100 * moved / exact, total / exact);
			CHECK(exact > 0 && std::fabs(total / exact - 1) < 0.05);
			CHECK(off < exact * 0.2 && off <= std::max(moved * 0.5, exact * 0.08));
		};
		compare(slide, "移動");
		if (e.type != ElementType::LensTexture) compare(turn, "回転と拡大"); // レンズの模様そのものの回転はぼかさない
	}
	// 止まっていれば、ふつうに描くのと同じ
	FlareDef d = preset(0);
	CHECK(max_diff(blurred(d, [&](float) { return slide(0); }, 5), draw(W, H, d, slide(0), fin)) < 2e-3f);
	CHECK(renderer.blur_length() == 0);
	blurred(d, slide, 5);
	CHECK(renderer.blur_length() > 15 && renderer.blur_length() < 80);
	// 軽い品質でも、同じようにぼける
	const Image fine = blurred(d, slide, 5);
	const float length = renderer.blur_length();
	fin.quality = Quality::Light;
	const Image light = blurred(d, slide, 5);
	CHECK_NEAR(renderer.blur_length(), length, length * 0.05);
	double off = 0, total = 0;
	for (size_t i = 0; i < fine.px.size(); i++) if (i % 4 != 3) off += std::fabs(fine.px[i] - light.px[i]), total += fine.px[i];
	std::printf("  ぶれ 軽い品質との差 %.1f%%\n", 100 * off / total);
	CHECK(off < total * 0.08);
	fin.quality = Quality::Standard;
	// スクリーンで重ねる要素も、分けて描いて暗くならない
	d = single(ElementType::Iris);
	d.elements[0].blend = BlendMode::Screen;
	d.elements[0].brightness = 0.5f;
	const auto arc = [&](float t) { FrameParams f = frame_for(W, H); f.light[0] = 90 + 30 * std::cos(3 * t); f.light[1] = 50 + 30 * std::sin(3 * t); return f; };
	const auto a = linear(blurred(d, arc, 9));
	const size_t parts = renderer.instance_count();
	const auto b = truth(d, arc);
	double sum = 0, exact = 0;
	for (size_t i = 0; i < a.size(); i++) if (i % 4 != 3) sum += a[i], exact += b[i];
	std::printf("  ぶれ スクリーン: 明るさの合計 %.3f(四角形 %zu 個)\n", sum / exact, parts);
	CHECK(std::fabs(sum / exact - 1) < 0.12 && parts >= 4);
	media = nullptr;
}

// 光の筋と照り返し。160x90 の絵の、中央から少し右に 20x20 の四角を置き、その左に光源を置く
void test_scene() {
	constexpr int W = 320, H = 180;
	media = nullptr;
	FinishParams fin;
	fin.dither = false;
	fin.tonemap = ToneMap::None;
	FlareDef dark = single(ElementType::Glow); // フレア自体は見えないくらい暗くして、筋と照り返しだけを見る
	dark.elements[0].brightness = 0;
	const auto picture = [&](const std::function<std::array<float, 4>(int, int)>& at, UINT samples = 1) {
		D3D11_TEXTURE2D_DESC d = {};
		d.Width = W; d.Height = H; d.MipLevels = d.ArraySize = 1;
		d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		d.SampleDesc.Count = samples;
		d.BindFlags = samples > 1 ? UINT{ D3D11_BIND_RENDER_TARGET } : kUavBind;
		std::vector<uint8_t> px(static_cast<size_t>(W * H) * 4);
		for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
			const auto c = at(x, y);
			for (size_t k = 0; k < 4; k++) px[static_cast<size_t>(y * W + x) * 4 + k] = static_cast<uint8_t>(std::lround(c[k] * 255));
		}
		D3D11_SUBRESOURCE_DATA init = { px.data(), W * 4, 0 };
		ComPtr<ID3D11Texture2D> t;
		dev->CreateTexture2D(&d, samples > 1 ? nullptr : &init, &t);
		return t;
	};
	const auto block = picture([](int x, int y) -> std::array<float, 4> { if (x >= 180 && x < 200 && y >= 80 && y < 100) return { 0.5f, 0.5f, 0.5f, 1 }; return { 0, 0, 0, 0 }; });
	SceneParams none;
	const auto scene_of = [&](ID3D11Texture2D* t, float x, float y) {
		SceneParams s;
		s.shaft_picture.texture = s.surface_picture.texture = t;
		s.shaft_picture.to_picture = s.surface_picture.to_picture = Transform2D::place(0, 0, 0, 1.0f / W, 1.0f / H);
		LightSource l;
		l.x = x; l.y = y; l.brightness = 1;
		s.lights = { l };
		return s;
	};
	const auto shot = [&](const SceneParams& s, const FlareDef& d, DXGI_FORMAT fmt = DXGI_FORMAT_R16G16B16A16_FLOAT, UINT bind = kUavBind, const float* fill = nullptr) {
		auto t = texture(W, H, fmt, bind, fill);
		CHECK(renderer.render(ctx.Get(), t.Get(), d, frame_for(W, H, 0.45f, 0.5f), fin, nullptr, nullptr, nullptr, &s));
		return read(t.Get());
	};
	const float lx = 144, ly = 90;
	SceneParams s = scene_of(block.Get(), lx, ly);

	// 使わないときは、1ビットも変わらない
	const FlareDef lit = preset(0);
	const Image plain = shot(none, lit);
	CHECK(max_diff(plain, draw(W, H, lit, frame_for(W, H, 0.45f, 0.5f), fin)) == 0);
	CHECK(max_diff(plain, shot(s, lit)) == 0); // 絵はあるが、種類が「なし」
	s.shafts.kind = ShaftKind::AlphaShadow;
	s.shaft_picture.texture = nullptr;
	CHECK(max_diff(plain, shot(s, lit)) == 0); // 絵が無い
	s.shaft_picture.texture = block.Get();

	// 不透明な所の影: 四角の右側(光源の反対)は暗く、左右対称の左側と、上下は明るい
	const Image shadow = shot(s, dark);
	CHECK(all_finite(shadow));
	const float behind = shadow.at(230, 90)[0], open = shadow.at(58, 90)[0], side = shadow.at(144, 4)[0];
	std::printf("  光の筋: 四角の後ろ %.3f、反対側 %.3f、上 %.3f\n", behind, open, side);
	CHECK(open > 0.15f && behind < open * 0.8f && side > 0.15f);
	CHECK(shadow.at(300, 90)[0] < 0.01f || shadow.at(300, 90)[0] < shadow.at(230, 40)[0] + 0.05f);
	for (int x = 20; x < 130; x += 5) CHECK(shadow.at(x, 90)[0] <= shadow.at(x + 5, 90)[0] + 0.01f); // 離れるほど暗い
	{
		SceneParams more = s;
		more.shafts.contrast = 1;
		CHECK(shot(more, dark).at(230, 90)[0] < behind - 0.01f);
		more.in_front = { true }; // 絵より手前の光源は、影を作らない
		const Image front = shot(more, dark);
		CHECK_NEAR(front.at(230, 90)[0], front.at(58, 90)[0], 0.02);
		more = s;
		more.shafts.strength = 0;
		CHECK(max_diff(shot(more, dark), shot(none, dark)) == 0);
		more = s;
		more.shafts.reach = 0.3f; // 54 ピクセルより先には届かない
		CHECK(shot(more, dark).at(60, 90)[0] < 0.01f && shot(more, dark).at(120, 90)[0] > 0.05f);
		more = s;
		more.lights[0].brightness = 0;
		CHECK(max_diff(shot(more, dark), shot(none, dark)) == 0);
		more = s;
		more.shaft_picture.alpha = 0; // 見えない絵は影を作らない
		CHECK_NEAR(shot(more, dark).at(230, 90)[0], open, 0.02);
	}
	// 種類が違っても、向きは同じ。どの品質・書き込み方でも壊れない
	s.shafts.kind = ShaftKind::Alpha;
	const Image out = shot(s, dark);
	std::printf("  不透明な所から: 後ろ %.3f、反対側 %.3f\n", out.at(215, 90)[0], out.at(58, 90)[0]);
	CHECK(out.at(215, 90)[0] > 0.05f && out.at(58, 90)[0] < 0.01f && out.at(215, 30)[0] < 0.01f);
	const auto red = picture([](int x, int y) -> std::array<float, 4> { if (x >= 180 && x < 200 && y >= 80 && y < 100) return { 1, 0.1f, 0.1f, 1 }; return { 0.1f, 0.1f, 0.1f, 1 }; });
	s = scene_of(red.Get(), lx, ly);
	s.shafts.kind = ShaftKind::Bright;
	s.shafts.threshold = 0.2f;
	const Image tail = shot(s, dark);
	std::printf("  明るい所から: %.3f %.3f %.3f\n", tail.at(215, 90)[0], tail.at(215, 90)[1], tail.at(215, 90)[2]);
	CHECK(tail.at(215, 90)[0] > 0.05f && tail.at(215, 90)[0] > tail.at(215, 90)[1] * 2 && tail.at(58, 90)[0] < 0.01f); // 絵の色が伸びる
	s.shafts.kind = ShaftKind::DarkShadow;
	const Image flipped = shot(s, dark); // 明るい四角の方向だけ、光が通る
	CHECK(flipped.at(230, 90)[0] > flipped.at(58, 90)[0] + 0.01f);

	// 照り返し: 光源の近くだけ明るくなり、絵の無い所には何も足さない
	const auto wide = picture([](int x, int y) -> std::array<float, 4> { if (x >= 40 && x < 280 && y >= 110 && y < 170) return { 0.5f, 0.25f, 0.5f, 1 }; return { 0, 0, 0, 0 }; });
	s = scene_of(wide.Get(), 100, 60);
	s.surface.kind = SurfaceKind::Whole;
	s.surface.rim = 0;
	const Image on = shot(s, dark);
	std::printf("  照り返し: 近く %.3f(緑 %.3f)、遠く %.3f、外 %.3f\n", on.at(100, 140)[0], on.at(100, 140)[1], on.at(270, 140)[0], on.at(100, 80)[0]);
	CHECK(on.at(100, 140)[0] > 0.1f && on.at(100, 140)[1] < on.at(100, 140)[0] && on.at(270, 140)[0] < 0.02f && on.at(100, 80)[0] < 0.004f && on.at(100, 175)[0] < 0.004f);
	// 輪郭だけ: 光源のほうを向いた上の縁だけが光る
	s.surface.kind = SurfaceKind::Rim;
	s.surface.rim = 1;
	s.surface.rim_width = 0.02f;
	const Image rim = shot(s, dark);
	std::printf("  輪郭: 上 %.3f、中 %.3f、下 %.3f\n", rim.at(100, 111)[0], rim.at(100, 140)[0], rim.at(100, 168)[0]);
	CHECK(rim.at(100, 111)[0] > 0.1f && rim.at(100, 140)[0] < 0.01f && rim.at(100, 168)[0] < 0.01f);
	const auto full = picture([](int, int) -> std::array<float, 4> { return { 0.5f, 0.5f, 0.5f, 1 }; });
	s.surface_picture.texture = full.Get(); // 画面いっぱいの絵の端は、輪郭とみなさない
	s.surface_picture.opaque = true;
	const Image edge = shot(s, dark);
	CHECK(edge.at(100, 0)[0] < 0.01f && edge.at(0, 60)[0] < 0.01f);

	// 両方を、いろいろな書式・書き込み方・大きさ・品質で
	const float mid[4] = { 0.4f, 0.4f, 0.4f, 1 };
	s = scene_of(wide.Get(), 100, 60);
	s.surface.kind = SurfaceKind::Whole;
	s.shafts.kind = ShaftKind::AlphaShadow;
	const Image base = shot(none, dark, DXGI_FORMAT_R8G8B8A8_UNORM, kUavBind, mid);
	for (const UINT bind : { kUavBind, static_cast<UINT>(D3D11_BIND_RENDER_TARGET) }) {
		const Image both = shot(s, dark, DXGI_FORMAT_R8G8B8A8_UNORM, bind, mid);
		CHECK(both.at(100, 140)[0] > base.at(100, 140)[0] + 0.05f && both.at(100, 20)[0] > base.at(100, 20)[0] + 0.05f && both.at(100, 20)[3] == 1);
	}
	// 光源が 40 個あっても、画面の外にあっても、おかしな値にならない
	for (int i = 0; i < 40; i++) { LightSource l = s.lights[0]; l.x = -200.0f + 20.0f * static_cast<float>(i); l.y = i % 3 ? -50.0f : 90.0f; l.brightness = i % 5 ? 0.3f : 100.0f; s.lights.push_back(l); }
	s.shafts.length = 4; s.shafts.soft = 1; s.surface.rim_width = 0.2f; s.shafts.reach = 10;
	CHECK(all_finite(shot(s, lit)));
	s.lights = { s.lights[0] };
	s.shafts.reach = s.surface.reach = 0; s.shafts.length = 0; s.shafts.soft = 0;
	CHECK(all_finite(shot(s, lit)));
	// 読めない絵(マルチサンプル)でも、フレアは描く
	if (const auto multi = picture([](int, int) -> std::array<float, 4> { return {}; }, 4)) {
		s = scene_of(multi.Get(), lx, ly);
		s.shafts.kind = ShaftKind::Alpha; s.surface.kind = SurfaceKind::Whole;
		CHECK(max_diff(plain, shot(s, lit)) == 0);
	}
}

int main(int argc, char** argv) {
	static LOG_HANDLE logger;
	logger.log = logger.info = logger.warn = logger.error = logger.verbose = [](LOG_HANDLE*, LPCWSTR m) { std::printf("%s\n", wide_to_utf8(m).c_str()); };
	log_set_handle(&logger);
	const D3D_FEATURE_LEVEL want = D3D_FEATURE_LEVEL_11_0;
	HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &want, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	if (FAILED(hr)) hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &want, 1, D3D11_SDK_VERSION, &dev, nullptr, &ctx);
	CHECK(SUCCEEDED(hr) && renderer.init(dev.Get()));
	if (g_failed) return finish("render_tests");

	if (argc > 1) {
		FinishParams fin;
		fin.bloom = 0.15f;
		for (size_t i = 0; i < builtin_presets().size(); i++)
			save_ppm(draw(960, 540, preset(i), frame_for(960, 540), fin, DXGI_FORMAT_R8G8B8A8_UNORM), std::string(argv[1]) + "/preset" + std::to_string(i) + ".ppm");
		for (int t = 0; t < static_cast<int>(ElementType::Count); t++) {
			FlareDef d = single(static_cast<ElementType>(t));
			d.elements[0].chroma = 0.3f;
			if (t == static_cast<int>(ElementType::Ring)) d.elements[0].arc = 200;
			save_ppm(draw(480, 270, d, frame_for(480, 270, 0.5f, 0.5f), FinishParams{}, DXGI_FORMAT_R8G8B8A8_UNORM), std::string(argv[1]) + "/type" + std::to_string(t) + ".ppm");
		}
		return finish("render_tests(画像の書き出し)");
	}
	test_passthrough();
	test_alpha();
	test_resolution();
	test_aspect();
	test_grid();
	test_two_lights();
	test_bloom();
	test_paths();
	test_chroma_edge();
	test_flicker();
	test_quality();
	test_baked_dirt();
	test_sizes();
	test_meter();
	test_spaces();
	test_extremes();
	test_screen();
	test_media();
	test_lens_ghosts();
	test_lens_texture();
	test_evolution();
	test_twinkle();
	test_blur();
	test_scene();
	test_state_guard();
	return finish("render_tests");
}
