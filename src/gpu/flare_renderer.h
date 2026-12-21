#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include <vector>

namespace flare {

// GPU時間の計測(タイムスタンプクエリ)。結果は数フレーム遅れで受け取り、平均を出す
class GpuTimer {
public:
	bool init(ID3D11Device* device);
	void begin(ID3D11DeviceContext* ctx);
	void end(ID3D11DeviceContext* ctx);
	// 終わった計測を回収する(待たない)
	void collect(ID3D11DeviceContext* ctx);
	// 直近 kAverage 回の平均(ミリ秒)。まだ無ければ負の値
	double average_ms() const;

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	static constexpr int kSlots = 4;
	static constexpr int kAverage = 30;
	struct Slot {
		ComPtr<ID3D11Query> disjoint, start, stop;
		bool pending = false;
	};
	Slot slots_[kSlots];
	int next_ = 0;
	bool active_ = false;
	double samples_[kAverage] = {};
	int sample_count_ = 0;
	int sample_pos_ = 0;
};

// フレアを描くときの値(画面のピクセル座標、左上が原点)
struct FlareParams {
	float light_x = 0, light_y = 0;   // 光源の位置
	float center_x = 0, center_y = 0; // 光軸の中心(ふつうは画面の中央)
	float intensity = 1.0f;           // 明るさ
	float scale = 1.0f;               // 大きさ
	float color[3] = {1, 1, 1};       // 色(sRGB の値。中でリニアにする)
	float time = 0.0f;
};

enum class CompositeMode : unsigned { Black = 0, Transparent = 1, AddOverSource = 2 };

struct CompositeParams {
	CompositeMode mode = CompositeMode::Black;
	float exposure = 1.0f;
	float dither = 1.0f;
};

// S0 の試験用レンダラー。S1 でフレアのデータモデルとつなぐ共通コアの土台。
//  1) 要素ごとの四角形をインスタンス描画(VS/PS)して RGBA16F の作業用テクスチャへ加算
//  2) 合成:出力先が UAV を持てばコンピュートシェーダー、無ければピクセルシェーダーで書き出す
class FlareRenderer {
public:
	// シェーダーのコンパイルなど。機能レベル 11_0 未満なら false
	bool init(ID3D11Device* device);
	bool ready() const { return ready_; }
	ID3D11Device* device() const { return device_.Get(); }

	// 作業用テクスチャの計画と確保。大きさが変わったときだけ作り直す
	bool plan(int width, int height);

	// 光を作業用テクスチャへ描く
	bool render_light(ID3D11DeviceContext* ctx, const FlareParams& params);

	// 出力先へ合成する。path には使った方式("CS/UAV" など)が入る
	bool composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const CompositeParams& params, const wchar_t** path);

	GpuTimer& timer() { return timer_; }
	int width() const { return width_; }
	int height() const { return height_; }

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;

	struct GpuElement {
		float pos[2];
		float size[2];
		float color[4];
		float type;
		float param0;
		float rotation;
		float param1;
	};
	static_assert(sizeof(GpuElement) == 48, "HLSL の Element と合わせる");
	static constexpr UINT kMaxElements = 256;

	void build_test_elements(const FlareParams& p, std::vector<GpuElement>& out) const;
	bool ensure_source_copy(const D3D11_TEXTURE2D_DESC& desc);

	ComPtr<ID3D11Device> device_;
	bool ready_ = false;

	ComPtr<ID3D11VertexShader> vs_element_;
	ComPtr<ID3D11PixelShader> ps_element_;
	ComPtr<ID3D11VertexShader> vs_fullscreen_;
	ComPtr<ID3D11PixelShader> ps_composite_;
	ComPtr<ID3D11ComputeShader> cs_composite_;
	ComPtr<ID3D11ComputeShader> cs_composite_unorm_;

	ComPtr<ID3D11Buffer> frame_cb_;
	ComPtr<ID3D11Buffer> composite_cb_;
	ComPtr<ID3D11Buffer> element_buffer_;
	ComPtr<ID3D11ShaderResourceView> element_srv_;
	ComPtr<ID3D11BlendState> blend_add_;
	ComPtr<ID3D11BlendState> blend_copy_;
	ComPtr<ID3D11RasterizerState> raster_;
	ComPtr<ID3D11DepthStencilState> depth_off_;

	int width_ = 0, height_ = 0;
	ComPtr<ID3D11Texture2D> light_tex_;
	ComPtr<ID3D11RenderTargetView> light_rtv_;
	ComPtr<ID3D11ShaderResourceView> light_srv_;

	D3D11_TEXTURE2D_DESC source_desc_ = {};
	ComPtr<ID3D11Texture2D> source_copy_;
	ComPtr<ID3D11ShaderResourceView> source_srv_;

	std::vector<GpuElement> elements_;
	GpuTimer timer_;
};

// フォーマットの表示名(ログ用)
const wchar_t* dxgi_format_name(DXGI_FORMAT format);

} // namespace flare
