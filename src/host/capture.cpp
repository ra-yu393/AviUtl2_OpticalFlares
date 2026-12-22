// 編集ウィンドウのプレビューの背景に使う「現在のフレーム」を取る。
// シーンをもう一度描かせ、その途中(フレアを描く直前)の画像を写す。だから背景にフレア自身は入らない
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <d3d11.h>
#include <wrl/client.h>
#include <plugin2.h>
#include <filter2.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include "host.h"
#include "../core/log.h"

using Microsoft::WRL::ComPtr;

namespace flare::host {

namespace {

struct Capture {
	std::mutex mutex;
	int64_t object = 0;  // 背景を取るフレア。0 ならシーン全体の絵を使う
	HWND notify = nullptr;
	UINT message = 0;
	Picture picture;
	bool taken = false;
};
Capture g_capture;
std::atomic<bool> g_waiting{ false };

float half_to_float(uint16_t h) {
	const int e = (h >> 10) & 31, m = h & 1023;
	const float v = e == 31 ? 1.0f : e ? std::ldexp(1.0f + static_cast<float>(m) / 1024.0f, e - 15) : std::ldexp(static_cast<float>(m) / 1024.0f, -14);
	return h & 0x8000 ? -v : v;
}

uint8_t to_byte(float v) { return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// 背景は黒の上に置いた色で持つ(本体の画像は乗算済みαなので、色をそのまま使えばよい)
bool to_picture(const uint8_t* data, int w, int h, size_t pitch, DXGI_FORMAT format, Picture* out) {
	out->width = w;
	out->height = h;
	out->rgba.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
	for (int y = 0; y < h; y++) {
		const uint8_t* src = data + pitch * static_cast<size_t>(y);
		uint8_t* dst = &out->rgba[static_cast<size_t>(y) * static_cast<size_t>(w) * 4];
		for (int x = 0; x < w; x++, dst += 4) {
			switch (format) {
			case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
				std::memcpy(dst, src + x * 4, 3);
				break;
			case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8X8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
				dst[0] = src[x * 4 + 2]; dst[1] = src[x * 4 + 1]; dst[2] = src[x * 4];
				break;
			case DXGI_FORMAT_R16G16B16A16_FLOAT: case DXGI_FORMAT_R16G16B16A16_TYPELESS:
				for (int k = 0; k < 3; k++) { uint16_t v; std::memcpy(&v, src + x * 8 + k * 2, 2); dst[k] = to_byte(half_to_float(v)); }
				break;
			case DXGI_FORMAT_R16G16B16A16_UNORM:
				for (int k = 0; k < 3; k++) { uint16_t v; std::memcpy(&v, src + x * 8 + k * 2, 2); dst[k] = static_cast<uint8_t>(v >> 8); }
				break;
			case DXGI_FORMAT_R32G32B32A32_FLOAT:
				for (int k = 0; k < 3; k++) { float v; std::memcpy(&v, src + x * 16 + k * 4, 4); dst[k] = to_byte(v); }
				break;
			default:
				return false;
			}
			dst[3] = 255;
		}
	}
	return true;
}

// 本体のデバイスの画像を CPU へ写す
bool read_texture(ID3D11Texture2D* tex, Picture* out) {
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> ctx;
	tex->GetDevice(&device);
	device->GetImmediateContext(&ctx);
	D3D11_TEXTURE2D_DESC d;
	tex->GetDesc(&d);
	if (d.SampleDesc.Count != 1) return false;
	const DXGI_FORMAT format = d.Format;
	d.MipLevels = d.ArraySize = 1;
	d.BindFlags = d.MiscFlags = 0;
	d.Usage = D3D11_USAGE_STAGING;
	d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	ComPtr<ID3D11Texture2D> staging;
	if (FAILED(device->CreateTexture2D(&d, nullptr, &staging))) return false;
	ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, tex, 0, nullptr);
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return false;
	const bool ok = to_picture(static_cast<const uint8_t*>(m.pData), static_cast<int>(d.Width), static_cast<int>(d.Height), m.RowPitch, format, out);
	ctx->Unmap(staging.Get(), 0);
	if (!ok) FWARN(L"背景: 画像の形式(%ls)を読めません", dxgi_format_name(format));
	return ok;
}

void on_rendered(void*, int, const void* buffer, int width, int height, int pitch) {
	std::lock_guard<std::mutex> lock(g_capture.mutex);
	g_waiting = false;
	if (!g_capture.taken && g_capture.object == 0 && buffer && width > 0 && height > 0) {
		g_capture.taken = to_picture(static_cast<const uint8_t*>(buffer), width, height, static_cast<size_t>(pitch), DXGI_FORMAT_R8G8B8A8_UNORM, &g_capture.picture);
	}
	if (g_capture.notify) PostMessageW(g_capture.notify, g_capture.message, g_capture.taken ? 1 : 0, 0);
}

} // namespace

bool request_background(int64_t object, HWND notify, UINT message) {
	if (!g_edit || !g_edit->rendering_scene_video || g_waiting) return false;
	EDIT_INFO info = {};
	g_edit->get_edit_info(&info, sizeof(info));
	{
		std::lock_guard<std::mutex> lock(g_capture.mutex);
		g_capture.object = object;
		g_capture.notify = notify;
		g_capture.message = message;
		g_capture.taken = false;
	}
	g_waiting = true;
	if (g_edit->rendering_scene_video(info.frame, nullptr, on_rendered)) return true;
	g_waiting = false;
	return false;
}

bool take_background(Picture* out) {
	std::lock_guard<std::mutex> lock(g_capture.mutex);
	if (!g_capture.taken) return false;
	*out = std::move(g_capture.picture);
	g_capture.picture = Picture{};
	g_capture.taken = false;
	return true;
}

void capture_background(FILTER_PROC_VIDEO* video, ID3D11Texture2D* image, bool is_object) {
	if (!g_waiting) return;
	std::lock_guard<std::mutex> lock(g_capture.mutex);
	if (g_capture.taken || g_capture.object == 0) return;
	const bool same = video->object->id == g_capture.object ||
		(video->edit && video->edit->get_object_id && video->edit->get_object_id(video->object->handle) == g_capture.object);
	if (!same) return;
	// メディアオブジェクトは下のレイヤーまでを描いた画面、フィルタ効果は掛ける前の画像
	ID3D11Texture2D* source = is_object ? (video->get_framebuffer_texture2d ? video->get_framebuffer_texture2d() : nullptr) : image;
	if (source) g_capture.taken = read_texture(source, &g_capture.picture);
}

} // namespace flare::host
