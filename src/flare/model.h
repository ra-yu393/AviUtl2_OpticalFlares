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
inline constexpr size_t kMaxTypeParams = 8;   // 種類ごとの項目の数

enum class ElementType : int { Glow = 0, Glint, Streak, Ring, Count };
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
namespace ring { enum { Thickness, SoftIn, SoftOut, Arc, ArcFeather }; }

struct Element {
	ElementType type = ElementType::Glow;
	std::string name;
	bool visible = true, solo = false, locked = false;
	BlendMode blend = BlendMode::Add;

	float brightness = 1.0f;
	float size = 1.0f;       // 直径・全長。1 = 画面の短い辺
	float aspect = 1.0f;     // 縦横比(1 より大きいと横長)
	float rotation = 0.0f;   // 度
	bool align = false;      // 光軸の向きに合わせて回す
	float chroma = 0.0f;     // 色収差(0〜1)
	float position = 0.0f;   // 光軸上の位置。0=光源 1=中心 2=中心をはさんだ反対側
	std::array<float, 2> offset{ 0, 0 }; // 1 = 画面の短い辺
	std::array<float, 2> move{ 1, 1 };   // 軸ごとの移動の倍率(アナモルフィック用)
	uint32_t seed = 1;
	std::vector<ColorStop> gradient{ ColorStop{} }; // 1〜4色、位置の順
	std::array<float, kMaxTypeParams> params{};
};

// 種類の初期値で作る
Element make_element(ElementType type);

struct FlareDef {
	std::string name;
	std::vector<Element> elements;
};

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
