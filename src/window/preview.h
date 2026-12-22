#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <string>
#include "../gpu/flare_renderer.h"
#include "../host/host.h"

namespace flare::ui {

// 窓の中のリアルタイムプレビュー(スワップチェーン)。
// 本体のデバイスはマルチスレッド保護が無効(S0 で確認)なので、同じアダプターに別のデバイスを作る
class Preview {
public:
	bool create(HWND parent, HINSTANCE inst);
	HWND hwnd() const { return hwnd_; }
	bool init_device();
	void resize();
	void render();
	void set_settings(const host::FlareSettings& settings, int scene_w, int scene_h);
	// JSON のフレアを表示する。読めなければ今の表示のまま
	void set_flare(const std::string& json);
	double gpu_ms() const { return renderer_.ready() ? last_gpu_ms_ : -1.0; }

	// マウスで光源を動かし終えたとき(シーンの中心からのずれ)に呼ばれる
	void (*on_light_committed)(double x, double y) = nullptr;

private:
	static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
	LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
	void release_device();
	float zoom(float width, float height) const;
	void client_to_scene(int cx, int cy, double* sx, double* sy) const;

	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	HWND hwnd_ = nullptr;
	ComPtr<ID3D11Device> device_;
	ComPtr<ID3D11DeviceContext> ctx_;
	ComPtr<IDXGISwapChain1> swapchain_;
	FlareRenderer renderer_;
	bool dragging_ = false;
	FlareDef flare_;
	host::FlareSettings settings_;
	int scene_w_ = 1920, scene_h_ = 1080;
	double last_gpu_ms_ = -1.0;
};

} // namespace flare::ui
