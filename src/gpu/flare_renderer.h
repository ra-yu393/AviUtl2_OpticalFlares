#pragma once
#include <d3d11.h>
#include <d3dcommon.h>
#include <wrl/client.h>
#include <vector>

#include "../flare/color.h"
#include "../flare/layout.h"
#include "../flare/model.h"
#include "media.h"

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

enum class OutputMode : int { Black = 0, Transparent = 1, OverSource = 2 };
enum class ToneMap : int { None = 0, Soft = 1, Filmic = 2, Cinema = 3 };

// 仕上げの設定(要素のデータとは別に、オブジェクトの項目で持つ)
struct FinishParams {
	OutputMode output = OutputMode::Black;
	ToneMap tonemap = ToneMap::Cinema;
	float bloom = 0.0f;        // 強さ。0 なら計算しない
	float bloom_radius = 0.6f; // 広がり 0〜1
	bool dither = true;
	InputSpace input_space = InputSpace::sRGB;
	WorkSpace work_space = WorkSpace::SameAsInput;
};

// フレアのレンダラー(共通コア)。タイムライン・プレビュー・サムネイルで同じものを使う。
//  1) 要素を四角形のインスタンス描画で RGBA16F へ足す
//  2) ブルーム(13タップの縮小 → 3次Bスプラインの拡大)
//  3) 合成:トーンマッピング・色空間・ディザ。出力先が UAV を持てば CS、無ければ PS
// コンテキストのステートは戻さない。本体のコンテキストで使うときは StateGuard で囲む
class FlareRenderer {
public:
	// シェーダーのコンパイルなど。機能レベル 11_0 未満なら false
	bool init(ID3D11Device* device);
	bool ready() const { return ready_; }

	// dst に描く。media は画像・動画の読み込み元(無ければ nullptr)。path には合成の方式("CS/UAV" など)が入る
	bool render(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const FlareDef& def, const FrameParams& frame, const FinishParams& finish, MediaSource* media, const wchar_t** path);

	GpuTimer& timer() { return timer_; }
	size_t instance_count() const { return instances_.size(); }

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	struct Target {
		int w = 0, h = 0;
		ComPtr<ID3D11Texture2D> tex;
		ComPtr<ID3D11ShaderResourceView> srv;
		ComPtr<ID3D11RenderTargetView> rtv;
		ComPtr<ID3D11UnorderedAccessView> uav;
	};
	static constexpr int kMaxLevels = 8;

	bool make_target(Target* t, int w, int h, UINT bind);
	bool plan(int width, int height);
	bool plan_bloom();
	bool draw_elements(ID3D11DeviceContext* ctx, const ColorSetup& color);
	bool run_bloom(ID3D11DeviceContext* ctx, const FinishParams& finish);
	bool composite(ID3D11DeviceContext* ctx, ID3D11Texture2D* dst, const D3D11_TEXTURE2D_DESC& desc, const FinishParams& finish, const Global& global, const ColorSetup& color, bool bloom, const wchar_t** path);
	bool ensure_source_copy(const D3D11_TEXTURE2D_DESC& desc);
	void set_output(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, int w, int h);
	void dispatch(ID3D11DeviceContext* ctx, ID3D11ComputeShader* cs, ID3D11UnorderedAccessView* uav, ID3D11ShaderResourceView* const (&srvs)[3], int w, int h);
	static bool upload(ID3D11DeviceContext* ctx, ID3D11Buffer* buffer, const void* data, size_t size);

	ComPtr<ID3D11Device> device_;
	bool ready_ = false;

	ComPtr<ID3D11VertexShader> vs_element_, vs_fullscreen_;
	ComPtr<ID3D11PixelShader> ps_element_[static_cast<int>(Family::Count)], ps_composite_;
	ComPtr<ID3D11ComputeShader> cs_down_, cs_up_, cs_composite_, cs_composite_unorm_;
	ComPtr<ID3D11InputLayout> layout_;
	ComPtr<ID3D11Buffer> view_cb_, post_cb_, instance_vb_;
	size_t instance_capacity_ = 0;
	ComPtr<ID3D11SamplerState> sampler_, mirror_sampler_;
	ComPtr<ID3D11BlendState> blend_add_, blend_screen_, blend_copy_;
	ComPtr<ID3D11RasterizerState> raster_;
	ComPtr<ID3D11DepthStencilState> depth_off_;

	Target light_;
	Target down_[kMaxLevels], up_[kMaxLevels];
	int levels_ = 0;

	D3D11_TEXTURE2D_DESC source_desc_ = {};
	ComPtr<ID3D11Texture2D> source_copy_;
	ComPtr<ID3D11ShaderResourceView> source_srv_;

	std::vector<Instance> instances_;
	MediaTextures media_;
	GpuTimer timer_;
};

// 埋め込みのシェーダーをコンパイルする(同じものは1回だけ)。失敗したら理由をログに出して nullptr
Microsoft::WRL::ComPtr<ID3DBlob> compile_shader(const char* source, size_t length, const char* entry, const char* target, const D3D_SHADER_MACRO* defines = nullptr);
// TYPELESS をビュー用の型に直す
DXGI_FORMAT view_format(DXGI_FORMAT format);
// フォーマットの表示名(ログ用)
const wchar_t* dxgi_format_name(DXGI_FORMAT format);

} // namespace flare
