#pragma once
#include <windows.h>

// 色・余白・文字の大きさはここにまとめる(直接数値を書かない)。
// S0 では固定値。S3 で本体の style.conf(CONFIG_HANDLE::get_color_code など)から取る形にする
namespace flare::theme {

inline constexpr COLORREF kBackground = RGB(0x20, 0x21, 0x24);
inline constexpr COLORREF kPanel = RGB(0x2a, 0x2b, 0x2f);
inline constexpr COLORREF kBorder = RGB(0x45, 0x47, 0x4d);
inline constexpr COLORREF kText = RGB(0xe6, 0xe6, 0xe6);
inline constexpr COLORREF kTextDim = RGB(0x9a, 0x9c, 0xa3);
inline constexpr COLORREF kAccent = RGB(0xff, 0xb3, 0x47);
inline constexpr COLORREF kDropZone = RGB(0x33, 0x2d, 0x22);

inline constexpr int kPadding = 8;      // 外側の余白(96dpi 基準)
inline constexpr int kGap = 6;          // 部品の間
inline constexpr int kButtonW = 168;
inline constexpr int kButtonH = 26;
inline constexpr int kDropZoneH = 44;
inline constexpr int kStatusH = 20;
inline constexpr int kFontPt = 9;
inline constexpr const wchar_t* kFontFace = L"Yu Gothic UI";

} // namespace flare::theme
