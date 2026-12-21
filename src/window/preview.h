#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <mutex>
#include "../gpu/flare_renderer.h"

namespace flare::ui {

// 窓の中のリアルタイムプレビュー(スワップチェーン)。
// デバイスは「本体と共有」か「同じアダプターに別に作る」を選べる(S0 の比較項目)
class Preview {
public:
	bool create(HWND parent, HINSTANCE inst);
	HWND hwnd() const { return hwnd_; }
	// share_host: 本体のデバイスを使う。保護が無いときは別デバイスに切り替える
	bool init_device(bool share_host);
	void resize();
	void render();
	void set_light_offset(float x, float y, int scene_w, int scene_h);
	void set_look(float brightness, float scale);
	bool using_host_device() const { return using_host_; }
	double gpu_ms() const { return renderer_.ready() ? last_gpu_ms_ : -1.0; }

	// マウスで光源を動かし終えたとき(シーン座標のオフセット)に呼ばれる
	void (*on_light_committed)(float x, float y) = nullptr;

private:
	static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
	LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);
	void release_device();
	void client_to_scene(int cx, int cy, float* sx, float* sy) const;

	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	HWND hwnd_ = nullptr;
	ComPtr<ID3D11Device> device_;
	ComPtr<ID3D11DeviceContext> ctx_;
	ComPtr<IDXGISwapChain1> swapchain_;
	FlareRenderer renderer_;
	bool using_host_ = false;
	bool dragging_ = false;
	float light_x_ = -300, light_y_ = -200; // シーン座標(中心からのオフセット)
	int scene_w_ = 1920, scene_h_ = 1080;
	float brightness_ = 1.0f, scale_ = 1.0f;
	double last_gpu_ms_ = -1.0;
};

} // namespace flare::ui
