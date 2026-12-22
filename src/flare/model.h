#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// フレアのデータ構造。タイムラインの描画・プレビュー・サムネイルで同じものを使う。
// Windows にも D3D にも依存しない。
namespace flare {

inline constexpr int kSchemaVersion = 1;
inline constexpr size_t kMaxElements = 256;   // 1つのフレアの要素の数
inline constexpr size_t kMaxStops = 4;        // グラデーションの色の数
inline constexpr size_t kMaxTypeParams = 20;  // 種類ごとの項目の数

enum class ElementType : int {
	Glow = 0, Glint, Streak, Ring,
	MultiGlint, Hoop, Iris, MultiIris, Orbs, Sparkle, Shimmer, SpikeBall, Caustic, Stripe, Polygon, LensTexture, Image,
	Count
};
enum class BlendMode : int { Add = 0, Screen };

struct ColorStop {
	float pos = 0;                      // 0=内側・根元 〜 1=外側・先端
	std::array<float, 3> rgb{ 1, 1, 1 }; // sRGB の値
};

// 種類ごとの項目の説明。読み書き・範囲の制限に使う(S3 の編集ウィンドウもここから作る)
struct ParamDesc {
	const char* key;   // JSON の名前
	const char* label; // 表示名(日本語)
	float def, min, max;
	bool integer = false;
};
struct TypeDesc {
	const char* key;
	const char* label;
	std::vector<ParamDesc> params; // kMaxTypeParams 以下
};
const TypeDesc& type_desc(ElementType type);

// 種類ごとの項目の番号(TypeDesc::params の並びと同じ)
namespace glow { enum { Core, Falloff }; }
namespace glint { enum { Count, Thickness, Taper, Falloff, LengthRandom, BrightRandom, AngleRandom }; }
namespace streak { enum { Count, Thickness, Taper, Falloff, Spread, LengthRandom, BrightRandom }; }
namespace ring { enum { Thickness, SoftIn, SoftOut }; }
namespace multi_glint { enum { Points, Spread, Count, Thickness, Taper, Falloff, SizeRandom, BrightRandom, LengthRandom, HueRandom }; }
namespace hoop { enum { WidthIn, WidthOut, Density, Contrast, LengthRandom }; }
// Iris と Polygon は同じ並び。MultiIris と Orbs は、形の項目(Sides〜Texture)の後ろに自分の項目を持つ
namespace iris { enum { Sides, Roundness, Star, Softness, Fill, Edge, Outline, OutlineWidth, Texture, Own }; }
namespace multi_iris { enum { Count = iris::Own, Range, Scatter, SizeRandom, BrightRandom, RotationRandom, HueRandom }; }
namespace orbs { enum { Count = iris::Own, OrbSize, SizeRandom, BrightRandom, HueRandom, Reach, OnLens }; }
namespace sparkle { enum { Count, Inner, Length, Thickness, Falloff, LengthRandom, BrightRandom }; }
namespace shimmer { enum { Core, Falloff, Density, Contrast, Detail, LengthRandom }; }
namespace spike_ball { enum { Count, Inner, Thickness, Taper, Falloff, LengthRandom, BrightRandom }; }
namespace caustic { enum { Curve, Focus, Sharpness, Spread, Detail }; }
namespace stripe { enum { Count, Thickness, Spacing, SoftEnd, SoftSide, WidthRandom, BrightRandom }; }
namespace lens_texture { enum { Dust, Scratch, Smudge, Scale, Reach }; }
namespace image { enum { Black, Speed, Start }; }

struct Element {
	ElementType type = ElementType::Glow;
	std::string name;
	std::string group; // 同じ名前が続く要素を、一覧で1つのまとまりとして扱う(空ならグループなし)
	bool visible = true, solo = false, locked = false;
	BlendMode blend = BlendMode::Add;

	float brightness = 1.0f;
	float size = 1.0f;       // 直径・全長。1 = 画面の短い辺
	float aspect = 1.0f;     // 縦横比(1 より大きいと横長)
	float rotation = 0.0f;   // 度
	bool align = false;      // 光軸の向きに合わせて回す
	float chroma = 0.0f;     // 色収差(0〜1)
	float spectrum = 0.0f;   // 虹色の量(0〜1)。グラデーションの位置に沿って色が変わる
	float arc = 360.0f;      // 円のうち描く範囲(度)
	float arc_feather = 40.0f;
	float arc_rotation = 0.0f;
	float speed = 1.0f;      // 全体の「進行」に対する速さ
	float position = 0.0f;   // 光軸上の位置。0=光源 1=中心 2=中心をはさんだ反対側
	std::array<float, 2> offset{ 0, 0 }; // 1 = 画面の短い辺
	std::array<float, 2> move{ 1, 1 };   // 軸ごとの移動の倍率(アナモルフィック用)
	// 全体の設定に従うか
	bool follow_brightness = true, follow_scale = true, follow_color = true;
	uint32_t seed = 1;
	std::string file; // 画像・動画のパス。Image のほか、Iris・Polygon・MultiIris・Orbs でも形の代わりに使う
	std::vector<ColorStop> gradient{ ColorStop{} }; // 1〜4色、位置の順
	std::array<float, kMaxTypeParams> params{};
};

// 種類の初期値で作る
Element make_element(ElementType type);

// フレア全体の設定
struct Global {
	float brightness = 1.0f;
	float scale = 1.0f;
	float aspect = 1.0f;
	float contrast = 1.0f;
	float saturation = 1.0f;
	float chroma = 0.0f; // レンズ全体の色収差(画面の端ほど強い)
};

struct FlareDef {
	std::string name;
	std::vector<std::string> tags; // 探すための言葉。見た目には関係しない
	Global global;
	std::vector<Element> elements;
};

// 数値の項目の説明(要素に共通の項目・全体の設定)。初期値は make_element と Global{}
template <class T> struct FieldDesc {
	const char* key;
	const char* label;
	float T::*field;
	float min, max;
};
const std::vector<FieldDesc<Element>>& common_fields();
const std::vector<FieldDesc<Global>>& global_fields();
inline constexpr size_t kMaxTags = 16;
inline constexpr float kMaxSeed = 999999;
inline constexpr float kMaxOffset = 20; // offset・move の範囲(±)

struct LoadReport {
	bool ok = false;
	std::string error;              // ok=false の理由
	int skipped = 0;                // この版に無くて飛ばした項目の数
	int fixed = 0;                  // 範囲外・型違いで直した項目の数
	std::vector<std::string> notes; // 何を飛ばした・直したか(先頭の数件)
};

// JSON から読む。壊れていれば ok=false(out は変えない)
LoadReport load_flare(std::string_view json, FlareDef* out);
// 1行の JSON にする
std::string save_flare(const FlareDef& def);

} // namespace flare
