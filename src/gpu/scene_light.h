#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <vector>

#include "../flare/color.h"
#include "../flare/source.h"

namespace flare {

// 光の筋の作り方。値は host/items.h の kShaftsList と同じ
enum class ShaftKind : int {
	None = 0,
	AlphaShadow, // 光源のまわりのもやに、不透明な所の影ができる
	DarkShadow,  // 同じく、暗い所の影ができる
	Bright,      // 明るい所の色が、光源と反対のほうへ伸びる
	Alpha,       // 不透明な所が、光の色で光源と反対のほうへ伸びる
};
struct ShaftParams {
	ShaftKind kind = ShaftKind::None;
	float strength = 1;
	float length = 1;    // 影や光が伸びる長さ。1 で標準
	float reach = 1;     // 光が届く範囲。1 = 画面の短い辺
	float soft = 0.1f;   // 0〜1。縁のやわらかさ
	float contrast = 0.5f; // 0〜1。影の濃さ(影を作る種類だけ)
	float threshold = 0.5f, feather = 0.2f; // 明るい所・暗い所の分かれ目(sRGB の値)と、そのなだらかさ
};
// 下の絵に当たる光。値は host/items.h の kSurfaceList と同じ
enum class SurfaceKind : int { None = 0, Whole, Rim };
struct SurfaceParams {
	SurfaceKind kind = SurfaceKind::None;
	float strength = 1;
	float reach = 0.8f;  // 1 = 画面の短い辺
	float relief = 0.3f; // 絵の明るさを凹凸とみなす量
	float rim = 1;       // 光のほうを向いた輪郭の明るさ
	float rim_width = 0.01f; // 1 = 画面の短い辺
};

// 光を当てる(筋を作る)絵。to_picture は、描く画像の位置(ピクセル、左上が 0, 0)から絵の中の位置(0〜1)への変換
struct ScenePicture {
	ID3D11Texture2D* texture = nullptr; // 無ければ何もしない
	Transform2D to_picture;
	float alpha = 1;
	bool opaque = false; // 絵の不透明度を無視して、全体を不透明とみなす(下の絵の全体)
};
// 光源のまわりの絵との関わり。どれも使わないときは、描き方も重さも変わらない
struct SceneParams {
	ShaftParams shafts;
	SurfaceParams surface;
	ScenePicture shaft_picture, surface_picture;
	// 光源(描く画像のピクセル)。ものに隠れた分の弱め方は入れない(影は絵から決まる)
	std::vector<LightSource> lights;
	std::vector<bool> in_front; // 光源ごとに、筋を作る絵より手前にあるか(影を作らない)
	bool used() const { return !lights.empty() && ((shafts.kind != ShaftKind::None && shaft_picture.texture) || (surface.kind != SurfaceKind::None && surface_picture.texture)); }
};

// 光の筋と照り返し。描く画像と同じ大きさの、計算のリニアの光を作る。
//  筋は、光源を中心に縮めながら重ねる処理を3段くり返して、512 か所を調べたのと同じ結果にする。
//  粗い絵で済ませるので、画面が大きくなっても重さはほとんど変わらない
class SceneLight {
public:
	static constexpr int kMaxShafts = 4;    // 筋を作る光源の数の上限(明るい順)
	static constexpr int kMaxSurface = 16;  // 照り返しの光源の数の上限(明るい順)

	// hue は光の色(計算のリニア)。失敗したら理由をログに出して nullptr。unit は画面の短い辺
	ID3D11ShaderResourceView* render(ID3D11DeviceContext* ctx, const SceneParams& scene, const ColorSetup& color, const Vec3& hue, int width, int height, bool light_quality);

private:
	template <class T> using ComPtr = Microsoft::WRL::ComPtr<T>;
	struct Target {
		int w = 0, h = 0;
		ComPtr<ID3D11Texture2D> tex;
		ComPtr<ID3D11ShaderResourceView> srv;
		ComPtr<ID3D11UnorderedAccessView> uav;
	};
	struct Copy {
		D3D11_TEXTURE2D_DESC desc = {};
		ComPtr<ID3D11Texture2D> tex;
		ComPtr<ID3D11ShaderResourceView> srv;
	};
	static constexpr int kSrvs = 2 + kMaxShafts;
	bool init(ID3D11Device* device);
	bool make(Target* t, int w, int h);
	bool copy(ID3D11DeviceContext* ctx, ID3D11Texture2D* from, Copy* to);
	void run(ID3D11DeviceContext* ctx, ID3D11ComputeShader* cs, const Target& out, const std::array<ID3D11ShaderResourceView*, kSrvs>& srvs);

	ComPtr<ID3D11Device> device_;
	bool failed_ = false, warned_ = false;
	ComPtr<ID3D11ComputeShader> mask_cs_, sweep_cs_, light_cs_;
	ComPtr<ID3D11Buffer> cb_;
	ComPtr<ID3D11SamplerState> border_;
	Copy copies_[2];
	Target mask_, temp_, rays_[kMaxShafts], out_;
};

} // namespace flare
