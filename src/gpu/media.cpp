#include "media.h"
#include "../core/log.h"

#include <algorithm>

namespace flare {

namespace {

// YUY2 → RGBA。高さ 720 以上は BT.709、未満は BT.601、値の範囲は 16〜235 とみなす
void convert_yuy2(const MediaFrame& f, std::vector<uint8_t>* out) {
	const bool hd = f.height >= 720;
	const float rv = hd ? 1.793f : 1.596f, gu = hd ? 0.213f : 0.392f, gv = hd ? 0.533f : 0.813f, bu = hd ? 2.112f : 2.017f;
	out->resize(static_cast<size_t>(f.width) * static_cast<size_t>(f.height) * 4);
	uint8_t* dst = out->data();
	const auto byte = [](float v) { return static_cast<uint8_t>(std::clamp(v + 0.5f, 0.0f, 255.0f)); };
	for (int y = 0; y < f.height; y++) {
		const uint8_t* src = static_cast<const uint8_t*>(f.data) + static_cast<ptrdiff_t>(f.pitch) * y;
		for (int x = 0; x < f.width; x++, dst += 4) {
			const uint8_t* q = src + (x / 2) * 4;
			const float l = 1.164f * (static_cast<float>(q[(x & 1) * 2]) - 16.0f);
			const float u = static_cast<float>(q[1]) - 128.0f, v = static_cast<float>(q[3]) - 128.0f;
			dst[0] = byte(l + rv * v);
			dst[1] = byte(l - gu * u - gv * v);
			dst[2] = byte(l + bu * u);
			dst[3] = 255;
		}
	}
}

// 8bit は sRGB のビューで読む(補間と縮小がリニアで行われる)
DXGI_FORMAT texture_format(DXGI_FORMAT f) {
	switch (f) {
	case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_YUY2: return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
	case DXGI_FORMAT_B8G8R8A8_UNORM: return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
	case DXGI_FORMAT_B8G8R8X8_UNORM: return DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
	case DXGI_FORMAT_R16G16B16A16_UNORM: case DXGI_FORMAT_R16G16B16A16_FLOAT: return f;
	default: return DXGI_FORMAT_UNKNOWN;
	}
}

} // namespace

bool MediaTextures::upload(ID3D11DeviceContext* ctx, Entry& e, const MediaFrame& frame) {
	const DXGI_FORMAT format = texture_format(frame.format);
	const int max_size = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
	if (format == DXGI_FORMAT_UNKNOWN || !frame.data || frame.width <= 0 || frame.height <= 0 || frame.width > max_size || frame.height > max_size) {
		if (!e.reported) FERR(L"使えない画像です(%dx%d 形式%d): %ls", frame.width, frame.height, static_cast<int>(frame.format), utf8_to_wide(e.info.file.c_str()).c_str());
		e.reported = true;
		return false;
	}
	if (!e.tex || e.width != frame.width || e.height != frame.height || e.format != format) {
		e.tex.Reset();
		e.srv.Reset();
		D3D11_TEXTURE2D_DESC td = {};
		td.Width = static_cast<UINT>(frame.width);
		td.Height = static_cast<UINT>(frame.height);
		td.ArraySize = 1;
		td.Format = format;
		td.SampleDesc.Count = 1;
		td.Usage = D3D11_USAGE_DEFAULT;
		td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
		td.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS; // 小さく描いてもちらつかないように、縮小した段を作る
		if (FAILED(device_->CreateTexture2D(&td, nullptr, &e.tex)) || FAILED(device_->CreateShaderResourceView(e.tex.Get(), nullptr, &e.srv))) {
			if (!e.reported) FERR(L"画像のテクスチャ(%dx%d)を確保できません", frame.width, frame.height);
			e.reported = true;
			e.tex.Reset();
			return false;
		}
		e.width = frame.width;
		e.height = frame.height;
		e.format = format;
	}
	if (frame.format == DXGI_FORMAT_YUY2) {
		convert_yuy2(frame, &converted_);
		ctx->UpdateSubresource(e.tex.Get(), 0, nullptr, converted_.data(), static_cast<UINT>(frame.width * 4), 0);
	} else {
		ctx->UpdateSubresource(e.tex.Get(), 0, nullptr, frame.data, static_cast<UINT>(frame.pitch), 0);
	}
	ctx->GenerateMips(e.srv.Get());
	e.index = frame.index;
	e.info.aspect = static_cast<float>(frame.width) / static_cast<float>(frame.height);
	e.info.linear = format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || format == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB;
	return true;
}

const std::vector<MediaInfo>& MediaTextures::prepare(ID3D11DeviceContext* ctx, const FlareDef& def, double time, MediaSource* source) {
	infos_.clear();
	views_.clear();
	renders_++;
	for (const Element& el : def.elements) {
		if (el.file.empty() || !el.visible || !source || find_media(infos_, el) >= 0) continue;
		double start, speed;
		media_timing(el, &start, &speed);
		auto it = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) {
			return e.info.file == el.file && e.info.start == start && e.info.speed == speed;
		});
		if (it == entries_.end()) {
			Entry e;
			e.info.file = el.file;
			e.info.start = start;
			e.info.speed = speed;
			entries_.push_back(std::move(e));
			it = entries_.end() - 1;
		}
		Entry& e = *it;
		const uint64_t now = GetTickCount64();
		if (now < e.retry_at) continue;
		const bool ok = source->read(e.info.file, time * speed + start, e.srv ? e.index : -1, [&](const MediaFrame& f) { return upload(ctx, e, f); });
		if (!ok) {
			if (!e.reported) FERR(L"画像・動画を読めません: %ls", utf8_to_wide(e.info.file.c_str()).c_str());
			e.reported = true;
			e.retry_at = now + 2000; // 毎フレーム読みに行かない
			continue;
		}
		e.used = renders_;
		infos_.push_back(e.info);
		views_.push_back(e.srv);
	}
	// しばらく使っていないものを捨てる
	entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.srv && renders_ - e.used > 300; }), entries_.end());
	return infos_;
}

ID3D11ShaderResourceView* MediaTextures::view(int index) const {
	return index >= 0 && static_cast<size_t>(index) < views_.size() ? views_[static_cast<size_t>(index)].Get() : nullptr;
}

} // namespace flare
