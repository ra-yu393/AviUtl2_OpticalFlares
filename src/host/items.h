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
inline constexpr const wchar_t* kKnob[4] = { L"つまみ::A", L"つまみ::B", L"つまみ::C", L"つまみ::D" };
inline constexpr const wchar_t* kSource = L"光源::種類";
inline constexpr const wchar_t* kOnly = L"光源::描く光源";
inline constexpr const wchar_t* kExtraCount = L"光源::追加の数";
inline constexpr int kExtraMax = 5;
inline constexpr const wchar_t* kExtraX[kExtraMax] = { L"光源::X2", L"光源::X3", L"光源::X4", L"光源::X5", L"光源::X6" };
inline constexpr const wchar_t* kExtraY[kExtraMax] = { L"光源::Y2", L"光源::Y3", L"光源::Y4", L"光源::Y5", L"光源::Y6" };
inline constexpr const wchar_t* kLightZ = L"光源::Z";
inline constexpr const wchar_t* kExtraZ[kExtraMax] = { L"光源::Z2", L"光源::Z3", L"光源::Z4", L"光源::Z5", L"光源::Z6" };
inline constexpr const wchar_t* kFacingX = L"光源::向きX";
inline constexpr const wchar_t* kFacingY = L"光源::向きY";
inline constexpr const wchar_t* kExtraBrightness[kExtraMax] = { L"光源::明るさ2", L"光源::明るさ3", L"光源::明るさ4", L"光源::明るさ5", L"光源::明るさ6" };
inline constexpr const wchar_t* kLayer = L"光源::レイヤー";
inline constexpr const wchar_t* kOffsetX = L"光源::Xのずれ";
inline constexpr const wchar_t* kOffsetY = L"光源::Yのずれ";
inline constexpr const wchar_t* kDelay = L"光源::遅れ(秒)";
inline constexpr const wchar_t* kSmooth = L"光源::なめらかさ(秒)";
inline constexpr const wchar_t* kObjectSize = L"光源::拡大率に合わせる";
inline constexpr const wchar_t* kObjectAlpha = L"光源::透明度に合わせる";
inline constexpr const wchar_t* kThreshold = L"光源::しきい値";
inline constexpr const wchar_t* kMaxSpots = L"光源::最大数";
inline constexpr const wchar_t* kSpacing = L"光源::まとめる距離";
inline constexpr const wchar_t* kSpotColor = L"光源::絵の色を付ける";
inline constexpr const wchar_t* kSpotSize = L"光源::広さに合わせる";
inline constexpr const wchar_t* kOutlineBy = L"光源::形の見分け方";
inline constexpr const wchar_t* kOutlineThreshold = L"光源::形のしきい値";
inline constexpr const wchar_t* kOutlineRange = L"光源::使う輪郭";
inline constexpr const wchar_t* kOutlinePosition = L"光源::輪郭の位置";
inline constexpr const wchar_t* kOutlineCount = L"光源::並べる数";
inline constexpr const wchar_t* kResolution = L"光源::細かさ";
inline constexpr const wchar_t* kEdgeFade = L"画面外::消えるまでの距離";
inline constexpr const wchar_t* kEdgeWeaken = L"画面外::端で弱める";
inline constexpr const wchar_t* kEdgeWidth = L"画面外::端の幅";
inline constexpr const wchar_t* kOcclusion = L"遮蔽::隠し方";
inline constexpr const wchar_t* kOcclusionLayer = L"遮蔽::レイヤー";
inline constexpr const wchar_t* kOcclusionRadius = L"遮蔽::光源の大きさ";
inline constexpr const wchar_t* kOcclusionThreshold = L"遮蔽::しきい値";
inline constexpr const wchar_t* kOcclusionSoft = L"遮蔽::なだらかさ";
inline constexpr const wchar_t* kOcclusionStrength = L"遮蔽::弱め方";
inline constexpr const wchar_t* kOcclusionShrink = L"遮蔽::大きさも変える";
inline constexpr const wchar_t* kOcclusionDepth = L"遮蔽::手前のものだけに隠れる";
// 2つめから後の隠すもの。数の一覧は光源の「追加の数」と同じ
inline constexpr int kOccluderMax = 5;
inline constexpr const wchar_t* kOccluderCount = L"遮蔽::追加の数";
struct OccluderNames { const wchar_t *kind, *layer, *threshold, *soft; };
inline constexpr OccluderNames kOccluder[kOccluderMax] = {
	{ L"遮蔽::隠し方2", L"遮蔽::レイヤー2", L"遮蔽::しきい値2", L"遮蔽::なだらかさ2" },
	{ L"遮蔽::隠し方3", L"遮蔽::レイヤー3", L"遮蔽::しきい値3", L"遮蔽::なだらかさ3" },
	{ L"遮蔽::隠し方4", L"遮蔽::レイヤー4", L"遮蔽::しきい値4", L"遮蔽::なだらかさ4" },
	{ L"遮蔽::隠し方5", L"遮蔽::レイヤー5", L"遮蔽::しきい値5", L"遮蔽::なだらかさ5" },
	{ L"遮蔽::隠し方6", L"遮蔽::レイヤー6", L"遮蔽::しきい値6", L"遮蔽::なだらかさ6" },
};
inline constexpr const wchar_t* kFlicker = L"ちらつき::種類";
inline constexpr const wchar_t* kFlickerSpeed = L"ちらつき::速さ";
inline constexpr const wchar_t* kFlickerAmount = L"ちらつき::量";
inline constexpr const wchar_t* kFlickerIrregular = L"ちらつき::不規則さ";
inline constexpr const wchar_t* kFlickerSize = L"ちらつき::大きさも変える";
inline constexpr const wchar_t* kFlickerEach = L"ちらつき::光源ごとに変える";
inline constexpr const wchar_t* kFlickerSeed = L"ちらつき::シード";
inline constexpr const wchar_t* kTwinkle = L"ちらつき::きらめきの量";
inline constexpr const wchar_t* kTwinkleSpeed = L"ちらつき::きらめきの速さ";
inline constexpr const wchar_t* kRhythm = L"リズム::動き";
inline constexpr const wchar_t* kRhythmStep = L"リズム::間隔";
inline constexpr const wchar_t* kRhythmBpm = L"リズム::BPM";
inline constexpr const wchar_t* kRhythmShift = L"リズム::ずれ";
inline constexpr const wchar_t* kRhythmTail = L"リズム::光る長さ";
inline constexpr const wchar_t* kRhythmAccent = L"リズム::1拍目のほかを弱める";
inline constexpr const wchar_t* kRhythmChain = L"リズム::光源を順番に光らせる";
inline constexpr const wchar_t* kRhythmBrightness = L"リズム::明るさ";
inline constexpr const wchar_t* kRhythmScale = L"リズム::大きさ";
inline constexpr const wchar_t* kRhythmKnob[4] = { L"リズム::つまみA", L"リズム::つまみB", L"リズム::つまみC", L"リズム::つまみD" };
inline constexpr const wchar_t* kSound = L"音::聞く音";
inline constexpr const wchar_t* kSoundLayer = L"音::レイヤー";
inline constexpr const wchar_t* kSoundFile = L"音::ファイル";
inline constexpr const wchar_t* kSoundBand = L"音::音域";
inline constexpr const wchar_t* kSoundLow = L"音::反応の始まり(dB)";
inline constexpr const wchar_t* kSoundHigh = L"音::反応の最大(dB)";
inline constexpr const wchar_t* kSoundRelease = L"音::余韻(秒)";
inline constexpr const wchar_t* kSoundShift = L"音::ずれ(秒)";
inline constexpr const wchar_t* kSoundFit = L"音::反応の範囲を自動で決める";
inline constexpr const wchar_t* kSoundBrightness = L"音::明るさ";
inline constexpr const wchar_t* kSoundScale = L"音::大きさ";
inline constexpr const wchar_t* kSoundKnob[4] = { L"音::つまみA", L"音::つまみB", L"音::つまみC", L"音::つまみD" };
// 登場と退場は同じ並びの項目を持つ
struct EntranceNames {
	const wchar_t *kind, *length, *strength, *ease, *spread, *order, *brightness, *scale, *rotation, *x, *y, *knob[4], *seed;
};
inline constexpr EntranceNames kEnter{ L"登場::動き", L"登場::長さ(秒)", L"登場::強さ", L"登場::加減速", L"登場::順番にずらす", L"登場::ずらす順番", L"登場::始まりの明るさ", L"登場::始まりの大きさ", L"登場::始まりの回転", L"登場::始まりのX", L"登場::始まりのY",
	{ L"登場::始まりのつまみA", L"登場::始まりのつまみB", L"登場::始まりのつまみC", L"登場::始まりのつまみD" }, L"登場::シード" };
inline constexpr EntranceNames kLeave{ L"退場::動き", L"退場::長さ(秒)", L"退場::強さ", L"退場::加減速", L"退場::順番にずらす", L"退場::ずらす順番", L"退場::終わりの明るさ", L"退場::終わりの大きさ", L"退場::終わりの回転", L"退場::終わりのX", L"退場::終わりのY",
	{ L"退場::終わりのつまみA", L"退場::終わりのつまみB", L"退場::終わりのつまみC", L"退場::終わりのつまみD" }, L"退場::シード" };
inline constexpr const wchar_t* kShafts = L"光の筋::種類";
inline constexpr const wchar_t* kShaftLayer = L"光の筋::レイヤー";
inline constexpr const wchar_t* kShaftStrength = L"光の筋::強さ";
inline constexpr const wchar_t* kShaftLength = L"光の筋::長さ";
inline constexpr const wchar_t* kShaftReach = L"光の筋::届く範囲";
inline constexpr const wchar_t* kShaftSoft = L"光の筋::やわらかさ";
inline constexpr const wchar_t* kShaftContrast = L"光の筋::影の濃さ";
inline constexpr const wchar_t* kShaftThreshold = L"光の筋::しきい値";
inline constexpr const wchar_t* kShaftFeather = L"光の筋::なだらかさ";
inline constexpr const wchar_t* kSurface = L"照り返し::種類";
inline constexpr const wchar_t* kSurfaceLayer = L"照り返し::レイヤー";
inline constexpr const wchar_t* kSurfaceStrength = L"照り返し::強さ";
inline constexpr const wchar_t* kSurfaceReach = L"照り返し::届く範囲";
inline constexpr const wchar_t* kSurfaceRelief = L"照り返し::凹凸";
inline constexpr const wchar_t* kSurfaceRim = L"照り返し::輪郭の光";
inline constexpr const wchar_t* kSurfaceRimWidth = L"照り返し::輪郭の太さ";
inline constexpr const wchar_t* kDepthSize = L"カメラ::距離で大きさを変える";
inline constexpr const wchar_t* kDepthBrightness = L"カメラ::距離で明るさを変える";
inline constexpr const wchar_t* kDepthReference = L"カメラ::基準の距離";
inline constexpr const wchar_t* kFacing = L"カメラ::向きで弱める";
inline constexpr const wchar_t* kSpread = L"カメラ::光の広がり";
inline constexpr const wchar_t* kPinned = L"カメラ::画面に固定する";
inline constexpr const wchar_t* kToneMap = L"仕上げ::トーンマッピング";
inline constexpr const wchar_t* kBloom = L"仕上げ::ブルーム強さ";
inline constexpr const wchar_t* kBloomRadius = L"仕上げ::ブルーム広がり";
inline constexpr const wchar_t* kDither = L"仕上げ::ディザ";
inline constexpr const wchar_t* kQuality = L"仕上げ::品質";
inline constexpr const wchar_t* kInputSpace = L"色空間::入力";
inline constexpr const wchar_t* kWorkSpace = L"色空間::計算";
inline constexpr const wchar_t* kData = L"フレア::データ";

// 値は gpu/flare_renderer.h と flare/color.h の enum と同じ
// 値は LightKind と同じ
inline FILTER_ITEM_SELECT::ITEM kSourceList[] = { { L"座標", 0 }, { L"3D座標", 4 }, { L"オブジェクトに付ける", 1 }, { L"明るい部分", 2 }, { L"形の輪郭", 3 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kExtraCountList[] = { { L"なし", 0 }, { L"1個", 1 }, { L"2個", 2 }, { L"3個", 3 }, { L"4個", 4 }, { L"5個", 5 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kOutlineByList[] = { { L"不透明度", 0 }, { L"明るさ", 1 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kOutlineRangeList[] = { { L"いちばん長い輪郭", 0 }, { L"すべての輪郭", 1 }, { nullptr, 0 } };
// 値は OcclusionKind と同じ
inline FILTER_ITEM_SELECT::ITEM kOcclusionList[] = { { L"隠さない", 0 }, { L"不透明な所", 1 }, { L"明るい所", 2 }, { L"暗い所", 3 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kOccluderList[] = { { L"不透明な所", 1 }, { L"明るい所", 2 }, { L"暗い所", 3 }, { nullptr, 0 } };
// 値は FlickerKind と同じ
inline FILTER_ITEM_SELECT::ITEM kFlickerList[] = { { L"なし", 0 }, { L"なめらか", 1 }, { L"ぴくぴく", 2 }, { L"点滅", 3 }, { nullptr, 0 } };
// 値は RhythmKind・RhythmStep・SoundFrom・SoundBand と同じ
inline FILTER_ITEM_SELECT::ITEM kRhythmList[] = { { L"なし", 0 }, { L"拍で光る", 1 }, { L"なめらかに上下", 2 }, { L"点滅", 3 }, { L"拍へ向けて強まる", 4 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kRhythmStepList[] = { { L"4小節", 0 }, { L"2小節", 1 }, { L"1小節", 2 }, { L"2拍", 3 }, { L"1拍", 4 }, { L"1/2拍", 5 }, { L"1/3拍(3連符)", 6 }, { L"1/4拍", 7 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kSoundList[] = { { L"なし", 0 }, { L"タイムラインの音声", 1 }, { L"音声ファイル", 2 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kSoundBandList[] = { { L"全体", 0 }, { L"低い音(キック・ベース)", 1 }, { L"中くらいの音(声・楽器)", 2 }, { L"高い音(ハイハット)", 3 }, { nullptr, 0 } };
// 値は EntranceKind・EntranceOrder と同じ
inline constexpr const wchar_t* kShutter = L"モーションブラー::シャッター角度";
inline FILTER_ITEM_SELECT::ITEM kEnterList[] = { { L"なし", 0 }, { L"ふわっと", 1 }, { L"フラッシュ", 2 }, { L"ちらついて点く", 3 }, { L"はずむ", 4 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kLeaveList[] = { { L"なし", 0 }, { L"ふわっと", 1 }, { L"フラッシュ", 2 }, { L"ちらついて消える", 3 }, { L"はずむ", 4 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kEntranceOrderList[] = { { L"光源に近い順", 0 }, { L"光源から遠い順", 1 }, { L"要素の一覧の上から", 2 }, { L"光源の番号順", 3 }, { nullptr, 0 } };
// 値は ShaftKind・SurfaceKind と同じ
inline FILTER_ITEM_SELECT::ITEM kShaftsList[] = { { L"なし", 0 }, { L"不透明な所の影", 1 }, { L"暗い所の影", 2 }, { L"明るい所から伸びる", 3 }, { L"不透明な所から伸びる", 4 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kSurfaceList[] = { { L"なし", 0 }, { L"全体と輪郭", 1 }, { L"輪郭だけ", 2 }, { nullptr, 0 } };
// 値は升目の短い辺の数
inline FILTER_ITEM_SELECT::ITEM kResolutionList[] = { { L"粗い(速い)", 64 }, { L"標準", 128 }, { L"細かい", 256 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kColorModeList[] = { { L"掛ける", 0 }, { L"置き換え", 1 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kObjectOutputList[] = { { L"黒背景", 0 }, { L"透明", 1 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kFilterOutputList[] = { { L"元画像に合成", 2 }, { L"光のみ(透明)", 1 }, { L"光のみ(黒背景)", 0 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kToneMapList[] = { { L"なし", 0 }, { L"ソフト", 1 }, { L"フィルミック", 2 }, { L"シネマ", 3 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kInputSpaceList[] = { { L"sRGB", 0 }, { L"Rec.709 (ガンマ 2.4)", 1 }, { L"Display P3", 2 }, { L"Rec.2020 (ガンマ 2.4)", 3 }, { nullptr, 0 } };
// 番号は filters.cpp の quality_of と同じ
inline FILTER_ITEM_SELECT::ITEM kQualityList[] = { { L"標準", 0 }, { L"編集中だけ軽く", 1 }, { L"いつも軽く", 2 }, { nullptr, 0 } };
inline FILTER_ITEM_SELECT::ITEM kWorkSpaceList[] = { { L"入力と同じ", 0 }, { L"Rec.2020 (リニア)", 1 }, { L"ACEScg (リニア)", 2 }, { nullptr, 0 } };

} // namespace flare::host::item
