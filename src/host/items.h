#pragma once
#include <windows.h>
#include <filter2.h>

// 設定項目の名前(エイリアスのキー名)とリストの中身。保存されるので変えない
namespace flare::host::item {

inline constexpr const wchar_t* kLightX = L"基本::光源X";
inline constexpr const wchar_t* kLightY = L"基本::光源Y";
inline constexpr const wchar_t* kCenterX = L"基本::中心X";
inline constexpr const wchar_t* kCenterY = L"基本::中心Y";
inline constexpr const wchar_t* kBrightness = L"基本::明るさ";
inline constexpr const wchar_t* kScale = L"基本::大きさ";
inline constexpr const wchar_t* kRotation = L"基本::回転";
inline constexpr const wchar_t* kEvolution = L"基本::進行";
inline constexpr const wchar_t* kEvolutionSpeed = L"基本::進行の速さ";
inline constexpr const wchar_t* kColor = L"基本::色";
inline constexpr const wchar_t* kColorMode = L"基本::カラーモード";
inline constexpr const wchar_t* kOutput = L"基本::出力";
inline constexpr const wchar_t* kToneMap = L"仕上げ::トーンマッピング";
inline constexpr const wchar_t* kBloom = L"仕上げ::ブルーム強さ";
inline constexpr const wchar_t* kBloomRadius = L"仕上げ::ブルーム広がり";
inline constexpr const wchar_t* kDither = L"仕上げ::ディザ";
inline constexpr const wchar_t* kInputSpace = L"色空間::入力";
inline constexpr const wchar_t* kWorkSpace = L"色空間::計算";
inline constexpr const wchar_t* kData = L"フレア::データ";

// 値は gpu/flare_renderer.h と flare/color.h の enum と同じ
inline FILTER_ITEM_SELECT::ITEM kColorModeList[] = { { L"掛ける", 0 }, { L"置き換え", 1 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kObjectOutputList[] = { { L"黒背景", 0 }, { L"透明", 1 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kFilterOutputList[] = { { L"元画像に合成", 2 }, { L"光のみ(透明)", 1 }, { L"光のみ(黒背景)", 0 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kToneMapList[] = { { L"なし", 0 }, { L"ソフト", 1 }, { L"フィルミック", 2 }, { L"シネマ", 3 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kInputSpaceList[] = { { L"sRGB", 0 }, { L"Rec.709 (ガンマ 2.4)", 1 }, { L"Display P3", 2 }, { L"Rec.2020 (ガンマ 2.4)", 3 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kWorkSpaceList[] = { { L"入力と同じ", 0 }, { L"Rec.2020 (リニア)", 1 }, { L"ACEScg (リニア)", 2 }, { nullptr, 0 } };

} // namespace flare::host::item
