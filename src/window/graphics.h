#pragma once
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <map>
#include <string>

#include "../gpu/flare_renderer.h"
#include "../host/host.h"

namespace flare::ui {

template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

// 窓の側の D3D11。本体のデバイスはマルチスレッド保護が無効(S0 で確認)なので、同じアダプターに別のデバイスを作る
struct Graphics {
	ComPtr<ID3D11Device> device;
	ComPtr<ID3D11DeviceContext> ctx;
	bool init();
	ComPtr<IDXGISwapChain1> make_swapchain(HWND hwnd) const;
};

// 1枚のプレビューに要るもの
struct View {
	const FlareDef* flare = nullptr;
	host::FlareSettings settings;
	int scene_w = 1920, scene_h = 1080;
	const host::Picture* background = nullptr; // 無ければ黒
	uint64_t background_version = 0;           // 中身を替えたら変える
};

// フレアを描いた画像。ImGui の画面と別ウィンドウで使う
class Canvas {
public:
	bool init(const Graphics& gfx);
	void release();
	// w x h の画像(シーン全体がちょうど入る)に描く
	bool render(const View& view, int w, int h);
	ID3D11Texture2D* texture() const { return tex_.Get(); }
	ID3D11ShaderResourceView* srv() const { return srv_.Get(); }
	double gpu_ms() const { return gpu_ms_; }

private:
	bool prepare_background(const View& view, int w, int h);
	Graphics gfx_;
	FlareRenderer renderer_;
	ComPtr<ID3D11Texture2D> tex_, background_;
	ComPtr<ID3D11ShaderResourceView> srv_;
	int w_ = 0, h_ = 0;
	const host::Picture* background_source_ = nullptr;
	uint64_t background_version_ = 0;
	double gpu_ms_ = -1.0;
};

// 小さな見本の画像。同じ名前のものは1回だけ描く
class Thumbnails {
public:
	static constexpr int kWidth = 224, kHeight = 126;
	bool init(const Graphics& gfx);
	void release();
	// 1回の描画で作る数を抑えるため、まだ無ければ nullptr を返すことがある
	ID3D11ShaderResourceView* get(const std::string& key, const FlareDef& flare, bool center);
	// マウスを載せている見本を動かす。seconds は載せてからの秒
	ID3D11ShaderResourceView* live(const FlareDef& flare, bool center, double seconds);
	void begin_frame() { budget_ = 4; pending_ = false; }
	bool pending() const { return pending_; } // まだ作っていないものがある
	void forget(const std::string& prefix);

private:
	bool draw(ID3D11Texture2D* tex, const FlareDef& flare, bool center, double seconds);
	Graphics gfx_;
	FlareRenderer renderer_;
	ComPtr<ID3D11Texture2D> live_tex_;
	ComPtr<ID3D11ShaderResourceView> live_srv_;
	std::map<std::string, ComPtr<ID3D11ShaderResourceView>> items_;
	int budget_ = 0;
	bool pending_ = false;
};

// 別ウィンドウの大きなプレビュー
class Popout {
public:
	bool open(const Graphics& gfx, HWND owner, HINSTANCE inst);
	void close();
	bool is_open() const { return hwnd_ != nullptr; }
	void render(const View& view);
	// つまみを動かした(シーンの中心からのずれ)。done は離したとき
	void (*on_light)(double x, double y, bool done) = nullptr;

private:
	static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
	LRESULT handle(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
	void move_light(LPARAM lp, bool done);
	void draw();
	HWND hwnd_ = nullptr;
	Graphics gfx_;
	ComPtr<IDXGISwapChain1> swapchain_;
	Canvas canvas_;
	View view_;
	FlareDef flare_;
	host::Picture background_;
	uint64_t background_version_ = 0;
	RECT image_ = {};
	bool dragging_ = false;
};

// 枠の中に、縦横比を保って収まる大きさ
void fit_size(int scene_w, int scene_h, float max_w, float max_h, int* w, int* h);

} // namespace flare::ui
