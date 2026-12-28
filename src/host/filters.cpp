// メディアオブジェクトとフィルタ効果。描画は FlareRenderer に任せ、ここでは項目の値を渡す
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <d3d11.h>
#include <d3d11_4.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <plugin2.h>
#include <filter2.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "host.h"
#include "items.h"
#include "lights.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../core/version.h"
#include "../flare/presets.h"
#include "../gpu/state_guard.h"

using Microsoft::WRL::ComPtr;

namespace flare::host {

EDIT_HANDLE* g_edit = nullptr;
DWORD g_host_version = 0;

//---------------------------------------------------------------------
// デバイスの情報
//---------------------------------------------------------------------
ID3D11Device* host_device() {
	if (!g_edit || !g_edit->get_direct3d_device) return nullptr;
	return g_edit->get_direct3d_device();
}

void log_device_info(ID3D11Device* device, const wchar_t* label) {
	if (!device) {
		FWARN(L"%ls: デバイスがありません(nullptr)", label);
		return;
	}
	const auto fl = device->GetFeatureLevel();
	std::wstring adapter_name = L"(不明)";
	ComPtr<IDXGIDevice> dxgi;
	ComPtr<IDXGIAdapter> adapter;
	DXGI_ADAPTER_DESC ad = {};
	if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) && SUCCEEDED(adapter->GetDesc(&ad))) {
		adapter_name = ad.Description;
	}
	ComPtr<ID3D11DeviceContext> ctx;
	device->GetImmediateContext(&ctx);
	ComPtr<ID3D11Multithread> mt;
	const bool protect = SUCCEEDED(ctx.As(&mt)) && mt->GetMultithreadProtected();
	FINFO(L"%ls: 機能レベル %d_%d / アダプター %ls / マルチスレッド保護=%ls / 作成フラグ=0x%X",
		label, (fl >> 12) & 0xf, (fl >> 8) & 0xf, adapter_name.c_str(), protect ? L"有効" : L"無効", device->GetCreationFlags());
}

//---------------------------------------------------------------------
// 設定項目
//---------------------------------------------------------------------
namespace {

const std::wstring& default_data() {
	static const std::wstring s = utf8_to_wide(builtin_presets().front().json.c_str());
	return s;
}

constexpr const wchar_t* kGroups[] = { L"基本", L"つまみ", L"光源", L"画面外", L"遮蔽", L"ちらつき", L"リズム", L"音", L"登場", L"退場", L"モーションブラー", L"光の筋", L"照り返し", L"カメラ", L"仕上げ", L"色空間", L"フレア", L"診断" };
enum { GroupBasic, GroupKnob, GroupSource, GroupEdge, GroupOcclusion, GroupFlicker, GroupRhythm, GroupSound, GroupEnter, GroupLeave, GroupMotion, GroupShaft, GroupSurface, GroupCamera, GroupFinish, GroupSpace, GroupFlare, GroupDiag };

template <int Group>
void on_reset(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item);
void on_dump(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR item);
void on_fit_sound(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) { fit_sound_items(edit, object, effect); }

// メディアオブジェクトとフィルタ効果で同じ並びの項目を持つ
struct FlareItems {
	explicit FlareItems(FILTER_ITEM_SELECT::ITEM* output_list) : output(item::kOutput, output_list[0].value, output_list) {}

	FILTER_ITEM_GROUP group_basic{ kGroups[GroupBasic] };
	FILTER_ITEM_TRACK light_x{ item::kLightX, -300.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK light_y{ item::kLightY, -200.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK center_x{ item::kCenterX, 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK center_y{ item::kCenterY, 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_TRACK brightness{ item::kBrightness, 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK scale{ item::kScale, 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK rotation{ item::kRotation, 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1 };
	FILTER_ITEM_TRACK evolution{ item::kEvolution, 0.0, -100000.0, 100000.0, 0.1, nullptr, 0.01 };
	FILTER_ITEM_TRACK evolution_speed{ item::kEvolutionSpeed, 0.0, -1000.0, 1000.0, 0.1, L"止める", 0.2 };
	FILTER_ITEM_COLOR color{ item::kColor, 0, PIXEL_RGBA::FROM_CODE(0xffffff) };
	FILTER_ITEM_SELECT color_mode{ item::kColorMode, 0, item::kColorModeList };
	FILTER_ITEM_SELECT output;
	FILTER_ITEM_BUTTON reset_basic{ L"基本::初期値に戻す", on_reset<GroupBasic> };

	// フレアのデータの中で項目をつないだときだけ効く。0 でそのまま、100 でつないだ値、マイナスは反対向き
	FILTER_ITEM_GROUP group_knob{ kGroups[GroupKnob], false };
	FILTER_ITEM_TRACK knob[kKnobs]{
		{ item::kKnob[0], 0.0, -100.0, 100.0, 0.01 }, { item::kKnob[1], 0.0, -100.0, 100.0, 0.01 }, { item::kKnob[2], 0.0, -100.0, 100.0, 0.01 }, { item::kKnob[3], 0.0, -100.0, 100.0, 0.01 },
	};
	FILTER_ITEM_BUTTON reset_knob{ L"つまみ::初期値に戻す", on_reset<GroupKnob> };

	FILTER_ITEM_GROUP group_source{ kGroups[GroupSource] };
	FILTER_ITEM_SELECT source{ item::kSource, 0, item::kSourceList };
	// 種類「座標」と「3D座標」: 1つめは「基本」の光源X・Y
	FILTER_ITEM_TRACK light_z{ item::kLightZ, 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 };
	FILTER_ITEM_SELECT extra_count{ item::kExtraCount, 0, item::kExtraCountList };
	struct Extra { FILTER_ITEM_TRACK x, y, z, brightness; } extra[item::kExtraMax]{
		{ { item::kExtraX[0], 300.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraY[0], -200.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraZ[0], 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraBrightness[0], 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 } },
		{ { item::kExtraX[1], -300.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraY[1], 200.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraZ[1], 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraBrightness[1], 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 } },
		{ { item::kExtraX[2], 300.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraY[2], 200.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraZ[2], 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraBrightness[2], 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 } },
		{ { item::kExtraX[3], 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraY[3], -300.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraZ[3], 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraBrightness[3], 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 } },
		{ { item::kExtraX[4], 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraY[4], 300.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraZ[4], 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.25 }, { item::kExtraBrightness[4], 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 } },
	};
	FILTER_ITEM_TRACK facing_x{ item::kFacingX, 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1 };
	FILTER_ITEM_TRACK facing_y{ item::kFacingY, 0.0, -3600.0, 3600.0, 0.1, nullptr, 0.1 };
	// ほかの種類
	FILTER_ITEM_TRACK layer{ item::kLayer, 0.0, 0.0, 1000.0, 1.0, L"自動", 0.1 };
	FILTER_ITEM_TRACK offset_x{ item::kOffsetX, 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.1 };
	FILTER_ITEM_TRACK offset_y{ item::kOffsetY, 0.0, -8000.0, 8000.0, 0.1, nullptr, 0.1 };
	FILTER_ITEM_TRACK delay{ item::kDelay, 0.0, -10.0, 10.0, 0.01, L"なし", 0.1 };
	FILTER_ITEM_TRACK smooth{ item::kSmooth, 0.0, 0.0, 10.0, 0.01, L"なし", 0.2 };
	FILTER_ITEM_TRACK object_size{ item::kObjectSize, 0.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_CHECK object_alpha{ item::kObjectAlpha, true };
	FILTER_ITEM_TRACK threshold{ item::kThreshold, 80.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK max_spots{ item::kMaxSpots, 8.0, 1.0, kMaxLights, 1.0 };
	FILTER_ITEM_TRACK spacing{ item::kSpacing, 5.0, 0.0, 100.0, 0.1, L"まとめない", 0.5 };
	FILTER_ITEM_TRACK spot_color{ item::kSpotColor, 0.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK spot_size{ item::kSpotSize, 0.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK outline_position{ item::kOutlinePosition, 0.0, -10000.0, 10000.0, 0.01, nullptr, 0.01 };
	FILTER_ITEM_TRACK outline_count{ item::kOutlineCount, 1.0, 1.0, kMaxLights, 1.0 };
	FILTER_ITEM_SELECT outline_range{ item::kOutlineRange, 0, item::kOutlineRangeList };
	FILTER_ITEM_SELECT outline_by{ item::kOutlineBy, 0, item::kOutlineByList };
	FILTER_ITEM_TRACK outline_threshold{ item::kOutlineThreshold, 50.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_SELECT resolution{ item::kResolution, 128, item::kResolutionList };
	FILTER_ITEM_TRACK only{ item::kOnly, 0.0, 0.0, kMaxLights, 1.0, L"すべて" };
	FILTER_ITEM_BUTTON reset_source{ L"光源::初期値に戻す", on_reset<GroupSource> };

	FILTER_ITEM_GROUP group_edge{ kGroups[GroupEdge], false };
	FILTER_ITEM_TRACK edge_fade{ item::kEdgeFade, 0.0, 0.0, 500.0, 0.1, L"消さない", 0.2 };
	FILTER_ITEM_TRACK edge_weaken{ item::kEdgeWeaken, 0.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK edge_width{ item::kEdgeWidth, 20.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_BUTTON reset_edge{ L"画面外::初期値に戻す", on_reset<GroupEdge> };

	FILTER_ITEM_GROUP group_occlusion{ kGroups[GroupOcclusion], false };
	FILTER_ITEM_SELECT occlusion{ item::kOcclusion, 0, item::kOcclusionList };
	FILTER_ITEM_TRACK occlusion_layer{ item::kOcclusionLayer, 0.0, 0.0, 1000.0, 1.0, L"自動", 0.1 };
	FILTER_ITEM_TRACK occlusion_radius{ item::kOcclusionRadius, 3.0, 0.0, 100.0, 0.1, L"点", 0.2 };
	FILTER_ITEM_TRACK occlusion_threshold{ item::kOcclusionThreshold, 50.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK occlusion_soft{ item::kOcclusionSoft, 20.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK occlusion_strength{ item::kOcclusionStrength, 100.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK occlusion_shrink{ item::kOcclusionShrink, 0.0, 0.0, 100.0, 0.1, L"変えない" };
	FILTER_ITEM_CHECK occlusion_depth{ item::kOcclusionDepth, true };
	FILTER_ITEM_SELECT occluder_count{ item::kOccluderCount, 0, item::kExtraCountList };
	struct OccluderItems {
		explicit OccluderItems(const item::OccluderNames& n) : kind(n.kind, 1, item::kOccluderList), layer(n.layer, 0.0, 0.0, 1000.0, 1.0, L"自動", 0.1), threshold(n.threshold, 50.0, 0.0, 100.0, 0.1), soft(n.soft, 20.0, 0.0, 100.0, 0.1) {}
		FILTER_ITEM_SELECT kind;
		FILTER_ITEM_TRACK layer, threshold, soft;
	} occluder[item::kOccluderMax]{ OccluderItems(item::kOccluder[0]), OccluderItems(item::kOccluder[1]), OccluderItems(item::kOccluder[2]), OccluderItems(item::kOccluder[3]), OccluderItems(item::kOccluder[4]) };
	FILTER_ITEM_BUTTON reset_occlusion{ L"遮蔽::初期値に戻す", on_reset<GroupOcclusion> };

	FILTER_ITEM_GROUP group_flicker{ kGroups[GroupFlicker], false };
	FILTER_ITEM_SELECT flicker{ item::kFlicker, 0, item::kFlickerList };
	FILTER_ITEM_TRACK flicker_speed{ item::kFlickerSpeed, 8.0, 0.0, 60.0, 0.01, L"止める", 0.3 };
	FILTER_ITEM_TRACK flicker_amount{ item::kFlickerAmount, 50.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK flicker_irregular{ item::kFlickerIrregular, 50.0, 0.0, 100.0, 0.1, L"同じ間隔" };
	FILTER_ITEM_TRACK flicker_size{ item::kFlickerSize, 0.0, 0.0, 100.0, 0.1, L"変えない" };
	FILTER_ITEM_CHECK flicker_each{ item::kFlickerEach, true };
	FILTER_ITEM_TRACK flicker_seed{ item::kFlickerSeed, 1.0, 0.0, 9999.0, 1.0 };
	FILTER_ITEM_TRACK twinkle{ item::kTwinkle, 0.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK twinkle_speed{ item::kTwinkleSpeed, 3.0, 0.0, 60.0, 0.01, L"止める", 0.3 };
	FILTER_ITEM_BUTTON reset_flicker{ L"ちらつき::初期値に戻す", on_reset<GroupFlicker> };

	// 強さが最大のときに足す量。明るさと大きさは 100 で2倍、つまみは 100 で「100 のとき」の値
	struct ResponseItems {
		FILTER_ITEM_TRACK brightness, scale, knob[kKnobs];
		static ResponseItems make(LPCWSTR brightness, LPCWSTR scale, const wchar_t* const (&k)[4]) {
			return { { brightness, 100.0, -100.0, 1000.0, 0.1, L"変えない", 0.3 }, { scale, 0.0, -100.0, 1000.0, 0.1, L"変えない", 0.3 },
				{ { k[0], 0.0, -100.0, 100.0, 0.1, L"変えない" }, { k[1], 0.0, -100.0, 100.0, 0.1, L"変えない" }, { k[2], 0.0, -100.0, 100.0, 0.1, L"変えない" }, { k[3], 0.0, -100.0, 100.0, 0.1, L"変えない" } } };
		}
	};
	FILTER_ITEM_GROUP group_rhythm{ kGroups[GroupRhythm], false };
	FILTER_ITEM_SELECT rhythm{ item::kRhythm, 0, item::kRhythmList };
	FILTER_ITEM_SELECT rhythm_step{ item::kRhythmStep, 4, item::kRhythmStepList };
	FILTER_ITEM_TRACK rhythm_bpm{ item::kRhythmBpm, 0.0, 0.0, 999.0, 0.01, L"グリッドに合わせる", 0.3 };
	FILTER_ITEM_TRACK rhythm_shift{ item::kRhythmShift, 0.0, -100.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK rhythm_tail{ item::kRhythmTail, 50.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK rhythm_accent{ item::kRhythmAccent, 0.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_CHECK rhythm_chain{ item::kRhythmChain, false };
	ResponseItems rhythm_to = ResponseItems::make(item::kRhythmBrightness, item::kRhythmScale, item::kRhythmKnob);
	FILTER_ITEM_BUTTON reset_rhythm{ L"リズム::初期値に戻す", on_reset<GroupRhythm> };

	FILTER_ITEM_GROUP group_sound{ kGroups[GroupSound], false };
	FILTER_ITEM_SELECT sound{ item::kSound, 0, item::kSoundList };
	FILTER_ITEM_TRACK sound_layer{ item::kSoundLayer, 0.0, 0.0, 1000.0, 1.0, L"自動", 0.1 };
	FILTER_ITEM_FILE sound_file{ item::kSoundFile, L"", L"音声・動画 (*.wav;*.mp3;*.m4a;*.aac;*.flac;*.ogg;*.mp4;*.mov;*.avi;*.mkv)\0*.wav;*.mp3;*.m4a;*.aac;*.flac;*.ogg;*.mp4;*.mov;*.avi;*.mkv\0すべてのファイル (*.*)\0*.*\0" };
	FILTER_ITEM_SELECT sound_band{ item::kSoundBand, 0, item::kSoundBandList };
	FILTER_ITEM_TRACK sound_low{ item::kSoundLow, -30.0, -80.0, 0.0, 0.1 };
	FILTER_ITEM_TRACK sound_high{ item::kSoundHigh, -6.0, -80.0, 0.0, 0.1 };
	FILTER_ITEM_BUTTON sound_fit{ item::kSoundFit, on_fit_sound };
	FILTER_ITEM_TRACK sound_release{ item::kSoundRelease, 0.15, 0.0, kMaxRelease, 0.01, L"なし", 0.4 };
	FILTER_ITEM_TRACK sound_shift{ item::kSoundShift, 0.0, -3600.0, 3600.0, 0.01, L"なし", 0.05 };
	ResponseItems sound_to = ResponseItems::make(item::kSoundBrightness, item::kSoundScale, item::kSoundKnob);
	FILTER_ITEM_BUTTON reset_sound{ L"音::初期値に戻す", on_reset<GroupSound> };

	// 登場と退場。明るさなどは、登場の最初(退場の最後)の値
	struct EntranceItems {
		FILTER_ITEM_SELECT kind;
		FILTER_ITEM_TRACK length, strength, ease, spread;
		FILTER_ITEM_SELECT order;
		FILTER_ITEM_TRACK brightness, scale, rotation, x, y, knob[kKnobs], seed;
		static EntranceItems make(const item::EntranceNames& n, FILTER_ITEM_SELECT::ITEM* kinds) {
			return { { n.kind, 0, kinds }, { n.length, 0.5, 0.0, 60.0, 0.01, L"なし", 0.2 }, { n.strength, 100.0, 0.0, 200.0, 0.1 }, { n.ease, 0.0, -100.0, 100.0, 0.1, L"なめらか" }, { n.spread, 0.0, 0.0, 100.0, 0.1, L"一緒に" },
				{ n.order, 0, item::kEntranceOrderList },
				{ n.brightness, 0.0, 0.0, 1000.0, 0.1, nullptr, 0.3 }, { n.scale, 50.0, 0.0, 1000.0, 0.1, nullptr, 0.3 }, { n.rotation, 0.0, -3600.0, 3600.0, 0.1, L"変えない", 0.1 }, { n.x, 0.0, -8000.0, 8000.0, 0.1, L"動かさない", 0.25 }, { n.y, 0.0, -8000.0, 8000.0, 0.1, L"動かさない", 0.25 },
				{ { n.knob[0], 0.0, -100.0, 100.0, 0.1, L"変えない" }, { n.knob[1], 0.0, -100.0, 100.0, 0.1, L"変えない" }, { n.knob[2], 0.0, -100.0, 100.0, 0.1, L"変えない" }, { n.knob[3], 0.0, -100.0, 100.0, 0.1, L"変えない" } },
				{ n.seed, 1.0, 0.0, 9999.0, 1.0 } };
		}
	};
	FILTER_ITEM_GROUP group_enter{ kGroups[GroupEnter], false };
	EntranceItems enter = EntranceItems::make(item::kEnter, item::kEnterList);
	FILTER_ITEM_BUTTON reset_enter{ L"登場::初期値に戻す", on_reset<GroupEnter> };
	FILTER_ITEM_GROUP group_leave{ kGroups[GroupLeave], false };
	EntranceItems leave = EntranceItems::make(item::kLeave, item::kLeaveList);
	FILTER_ITEM_BUTTON reset_leave{ L"退場::初期値に戻す", on_reset<GroupLeave> };

	// 360 で、1フレームの間ずっとシャッターが開いている
	FILTER_ITEM_GROUP group_motion{ kGroups[GroupMotion], false };
	FILTER_ITEM_TRACK shutter{ item::kShutter, 0.0, 0.0, kMaxShutterAngle, 0.1, L"ぼかさない", 0.5 };
	FILTER_ITEM_BUTTON reset_motion{ L"モーションブラー::初期値に戻す", on_reset<GroupMotion> };

	FILTER_ITEM_GROUP group_shaft{ kGroups[GroupShaft], false };
	FILTER_ITEM_SELECT shafts{ item::kShafts, 0, item::kShaftsList };
	FILTER_ITEM_TRACK shaft_layer{ item::kShaftLayer, 0.0, 0.0, 1000.0, 1.0, L"自動", 0.1 };
	FILTER_ITEM_TRACK shaft_strength{ item::kShaftStrength, 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK shaft_length{ item::kShaftLength, 100.0, 5.0, 400.0, 0.1, nullptr, 0.5 };
	FILTER_ITEM_TRACK shaft_reach{ item::kShaftReach, 100.0, 1.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK shaft_soft{ item::kShaftSoft, 10.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK shaft_contrast{ item::kShaftContrast, 50.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK shaft_threshold{ item::kShaftThreshold, 50.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK shaft_feather{ item::kShaftFeather, 20.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_BUTTON reset_shaft{ L"光の筋::初期値に戻す", on_reset<GroupShaft> };

	FILTER_ITEM_GROUP group_surface{ kGroups[GroupSurface], false };
	FILTER_ITEM_SELECT surface{ item::kSurface, 0, item::kSurfaceList };
	FILTER_ITEM_TRACK surface_layer{ item::kSurfaceLayer, 0.0, 0.0, 1000.0, 1.0, L"自動", 0.1 };
	FILTER_ITEM_TRACK surface_strength{ item::kSurfaceStrength, 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK surface_reach{ item::kSurfaceReach, 80.0, 1.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK surface_relief{ item::kSurfaceRelief, 30.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_TRACK surface_rim{ item::kSurfaceRim, 100.0, 0.0, 1000.0, 0.1, nullptr, 0.3 };
	FILTER_ITEM_TRACK surface_rim_width{ item::kSurfaceRimWidth, 1.0, 0.0, 20.0, 0.01, nullptr, 0.2 };
	FILTER_ITEM_BUTTON reset_surface{ L"照り返し::初期値に戻す", on_reset<GroupSurface> };

	FILTER_ITEM_GROUP group_camera{ kGroups[GroupCamera], false };
	FILTER_ITEM_TRACK depth_size{ item::kDepthSize, 50.0, 0.0, 100.0, 0.1, L"変えない" };
	FILTER_ITEM_TRACK depth_brightness{ item::kDepthBrightness, 50.0, 0.0, 100.0, 0.1, L"変えない" };
	FILTER_ITEM_TRACK depth_reference{ item::kDepthReference, 0.0, 0.0, 20000.0, 0.1, L"画面までの距離", 0.1 };
	FILTER_ITEM_TRACK facing{ item::kFacing, 0.0, 0.0, 100.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK spread{ item::kSpread, 120.0, 1.0, 360.0, 0.1 };
	FILTER_ITEM_CHECK pinned{ item::kPinned, true };
	FILTER_ITEM_BUTTON reset_camera{ L"カメラ::初期値に戻す", on_reset<GroupCamera> };

	FILTER_ITEM_GROUP group_finish{ kGroups[GroupFinish] };
	FILTER_ITEM_SELECT tonemap{ item::kToneMap, 3, item::kToneMapList };
	FILTER_ITEM_TRACK bloom{ item::kBloom, 15.0, 0.0, 200.0, 0.1, L"なし" };
	FILTER_ITEM_TRACK bloom_radius{ item::kBloomRadius, 60.0, 0.0, 100.0, 0.1 };
	FILTER_ITEM_CHECK dither{ item::kDither, true };
	FILTER_ITEM_SELECT quality{ item::kQuality, 0, item::kQualityList };
	FILTER_ITEM_BUTTON reset_finish{ L"仕上げ::初期値に戻す", on_reset<GroupFinish> };

	FILTER_ITEM_GROUP group_space{ kGroups[GroupSpace], false };
	FILTER_ITEM_SELECT input_space{ item::kInputSpace, 0, item::kInputSpaceList };
	FILTER_ITEM_SELECT work_space{ item::kWorkSpace, 0, item::kWorkSpaceList };
	FILTER_ITEM_BUTTON reset_space{ L"色空間::初期値に戻す", on_reset<GroupSpace> };

	FILTER_ITEM_GROUP group_flare{ kGroups[GroupFlare], false };
	FILTER_ITEM_STRING data{ item::kData, default_data().c_str() };
	FILTER_ITEM_BUTTON reset_flare{ L"フレア::初期値に戻す", on_reset<GroupFlare> };

	FILTER_ITEM_GROUP group_diag{ kGroups[GroupDiag], false };
	FILTER_ITEM_CHECK log_enable{ L"診断::ログ出力", false };
	FILTER_ITEM_CHECK log_camera{ L"診断::カメラ情報", true };
	FILTER_ITEM_CHECK gpu_time{ L"診断::GPU時間", true };
	FILTER_ITEM_BUTTON dump{ L"診断::設定をログに出す", on_dump };
	FILTER_ITEM_BUTTON reset_diag{ L"診断::初期値に戻す", on_reset<GroupDiag> };

	// 「ログ出力」が切れているときは、その下の細かい項目を隠す
	FILTER_ITEM_HIDE_RULE hide_camera{ L"診断::カメラ情報", L"診断::ログ出力", FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };
	FILTER_ITEM_HIDE_RULE hide_gpu{ L"診断::GPU時間", L"診断::ログ出力", FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };

	// 光源の種類で使わない項目を隠す(種類の番号は LightKind)
	FILTER_ITEM_HIDE_RULE hide_3{ item::kLayer, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };
	FILTER_ITEM_HIDE_RULE hide_4{ item::kOffsetX, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };
	FILTER_ITEM_HIDE_RULE hide_5{ item::kOffsetY, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };
	FILTER_ITEM_HIDE_RULE hide_6{ item::kDelay, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 1 };
	FILTER_ITEM_HIDE_RULE hide_7{ item::kSmooth, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 1 };
	FILTER_ITEM_HIDE_RULE hide_8{ item::kObjectSize, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 1 };
	FILTER_ITEM_HIDE_RULE hide_9{ item::kObjectAlpha, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 1 };
	FILTER_ITEM_HIDE_RULE hide_10{ item::kThreshold, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 2 };
	FILTER_ITEM_HIDE_RULE hide_11{ item::kMaxSpots, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 2 };
	FILTER_ITEM_HIDE_RULE hide_12{ item::kSpacing, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 2 };
	FILTER_ITEM_HIDE_RULE hide_13{ item::kSpotColor, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 2 };
	FILTER_ITEM_HIDE_RULE hide_14{ item::kSpotSize, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 2 };
	FILTER_ITEM_HIDE_RULE hide_15{ item::kOutlinePosition, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 3 };
	FILTER_ITEM_HIDE_RULE hide_16{ item::kOutlineCount, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 3 };
	FILTER_ITEM_HIDE_RULE hide_17{ item::kOutlineRange, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 3 };
	FILTER_ITEM_HIDE_RULE hide_18{ item::kOutlineBy, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 3 };
	FILTER_ITEM_HIDE_RULE hide_19{ item::kOutlineThreshold, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 3 };
	FILTER_ITEM_HIDE_RULE hide_20{ item::kResolution, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::LESS, 2 };
	FILTER_ITEM_HIDE_RULE hide_layer{ item::kLayer, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 4 };
	FILTER_ITEM_HIDE_RULE hide_offset_x{ item::kOffsetX, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 4 };
	FILTER_ITEM_HIDE_RULE hide_offset_y{ item::kOffsetY, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 4 };
	FILTER_ITEM_HIDE_RULE hide_resolution{ item::kResolution, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 4 };
	FILTER_ITEM_HIDE_RULE hide_z{ item::kLightZ, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 4 };
	FILTER_ITEM_HIDE_RULE hide_facing_x{ item::kFacingX, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 4 };
	FILTER_ITEM_HIDE_RULE hide_facing_y{ item::kFacingY, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 4 };
	// 遮蔽とちらつき: 使っていないときと、その種類に関係のない項目を隠す
	FILTER_ITEM_HIDE_RULE hide_occlusion[9]{
		{ item::kOcclusionLayer, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kOcclusionRadius, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kOcclusionThreshold, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::LESS, 2 },
		{ item::kOcclusionSoft, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::LESS, 2 },
		{ item::kOcclusionStrength, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kOcclusionShrink, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kOcclusionDepth, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		// 奥行きがあるのは、3D座標とオブジェクトに付いた光源だけ
		{ item::kOcclusionDepth, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kOcclusionDepth, item::kSource, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 2 },
	};
	FILTER_ITEM_HIDE_RULE hide_flicker[6]{
		{ item::kFlickerSpeed, item::kFlicker, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kFlickerAmount, item::kFlicker, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kFlickerIrregular, item::kFlicker, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 3 },
		{ item::kFlickerSize, item::kFlicker, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kFlickerEach, item::kFlicker, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
		{ item::kFlickerSeed, item::kFlicker, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 },
	};
	// リズムと音: 使っていないときは、最初の項目のほかを隠す
	static FILTER_ITEM_HIDE_RULE unused(LPCWSTR name, LPCWSTR by) { return { name, by, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 }; }
	FILTER_ITEM_HIDE_RULE hide_rhythm[13]{
		unused(item::kRhythmStep, item::kRhythm), unused(item::kRhythmBpm, item::kRhythm), unused(item::kRhythmShift, item::kRhythm), unused(item::kRhythmTail, item::kRhythm), unused(item::kRhythmAccent, item::kRhythm), unused(item::kRhythmChain, item::kRhythm), unused(item::kRhythmBrightness, item::kRhythm), unused(item::kRhythmScale, item::kRhythm),
		unused(item::kRhythmKnob[0], item::kRhythm), unused(item::kRhythmKnob[1], item::kRhythm), unused(item::kRhythmKnob[2], item::kRhythm), unused(item::kRhythmKnob[3], item::kRhythm),
		{ item::kRhythmTail, item::kRhythm, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 2 },
	};
	FILTER_ITEM_HIDE_RULE hide_sound[14]{
		unused(item::kSoundBand, item::kSound), unused(item::kSoundLow, item::kSound), unused(item::kSoundHigh, item::kSound), unused(item::kSoundFit, item::kSound), unused(item::kSoundRelease, item::kSound), unused(item::kSoundShift, item::kSound), unused(item::kSoundBrightness, item::kSound), unused(item::kSoundScale, item::kSound),
		unused(item::kSoundKnob[0], item::kSound), unused(item::kSoundKnob[1], item::kSound), unused(item::kSoundKnob[2], item::kSound), unused(item::kSoundKnob[3], item::kSound),
		{ item::kSoundLayer, item::kSound, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 1 },
		{ item::kSoundFile, item::kSound, FILTER_ITEM_HIDE_RULE::OPERATOR::NOT_EQUAL, 2 },
	};
	// 2つめから後の隠すもの: 遮蔽を使っていないとき、数より後ろの番号、その種類に関係のない項目を隠す
	FILTER_ITEM_HIDE_RULE hide_occluders{ item::kOccluderCount, item::kOcclusion, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 0 };
	struct OccluderRules { FILTER_ITEM_HIDE_RULE rule[10]; } hide_occluder[item::kOccluderMax]{ occluder_rules(0), occluder_rules(1), occluder_rules(2), occluder_rules(3), occluder_rules(4) };
	static OccluderRules occluder_rules(int i) {
		using Rule = FILTER_ITEM_HIDE_RULE;
		const item::OccluderNames& n = item::kOccluder[i];
		const auto count = [i](LPCWSTR name) { return Rule{ name, item::kOccluderCount, Rule::OPERATOR::LESS, i + 1 }; };
		return { { unused(n.kind, item::kOcclusion), unused(n.layer, item::kOcclusion), unused(n.threshold, item::kOcclusion), unused(n.soft, item::kOcclusion), count(n.kind), count(n.layer), count(n.threshold), count(n.soft),
			{ n.threshold, n.kind, Rule::OPERATOR::LESS, 2 }, { n.soft, n.kind, Rule::OPERATOR::LESS, 2 } } };
	}
	// 光の筋と照り返し: 使っていないときと、その種類に関係のない項目を隠す
	FILTER_ITEM_HIDE_RULE hide_shaft[14]{
		unused(item::kShaftLayer, item::kShafts),
		unused(item::kShaftStrength, item::kShafts),
		unused(item::kShaftLength, item::kShafts),
		unused(item::kShaftReach, item::kShafts),
		unused(item::kShaftSoft, item::kShafts),
		unused(item::kShaftContrast, item::kShafts),
		unused(item::kShaftThreshold, item::kShafts),
		unused(item::kShaftFeather, item::kShafts),
		{ item::kShaftContrast, item::kShafts, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 3 },
		{ item::kShaftContrast, item::kShafts, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 4 },
		{ item::kShaftThreshold, item::kShafts, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 1 },
		{ item::kShaftThreshold, item::kShafts, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 4 },
		{ item::kShaftFeather, item::kShafts, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 1 },
		{ item::kShaftFeather, item::kShafts, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 4 },
	};
	FILTER_ITEM_HIDE_RULE hide_surface[7]{
		unused(item::kSurfaceLayer, item::kSurface),
		unused(item::kSurfaceStrength, item::kSurface),
		unused(item::kSurfaceReach, item::kSurface),
		unused(item::kSurfaceRelief, item::kSurface),
		unused(item::kSurfaceRim, item::kSurface),
		unused(item::kSurfaceRimWidth, item::kSurface),
		{ item::kSurfaceRelief, item::kSurface, FILTER_ITEM_HIDE_RULE::OPERATOR::EQUAL, 2 },
	};
	// 登場と退場: 使っていないときと、その動きに関係のない項目を隠す
	struct EntranceRules { FILTER_ITEM_HIDE_RULE rule[15]; } hide_enter{ entrance_rules(item::kEnter) }, hide_leave{ entrance_rules(item::kLeave) };
	static EntranceRules entrance_rules(const item::EntranceNames& n) {
		using Rule = FILTER_ITEM_HIDE_RULE;
		return { { unused(n.length, n.kind), unused(n.spread, n.kind), unused(n.order, n.kind), unused(n.brightness, n.kind), unused(n.scale, n.kind), unused(n.rotation, n.kind), unused(n.x, n.kind), unused(n.y, n.kind),
			unused(n.knob[0], n.kind), unused(n.knob[1], n.kind), unused(n.knob[2], n.kind), unused(n.knob[3], n.kind),
			{ n.strength, n.kind, Rule::OPERATOR::LESS, 2 }, { n.ease, n.kind, Rule::OPERATOR::NOT_EQUAL, 1 }, { n.seed, n.kind, Rule::OPERATOR::NOT_EQUAL, 3 } } };
	}
	// 「座標」と「3D座標」だけで使うもの
	struct PointRules { FILTER_ITEM_HIDE_RULE kind[3]; } hide_point[3]{ point_rules(item::kLightX), point_rules(item::kLightY), point_rules(item::kExtraCount) };
	static PointRules point_rules(LPCWSTR name) {
		using Rule = FILTER_ITEM_HIDE_RULE;
		return { { { name, item::kSource, Rule::OPERATOR::EQUAL, 1 }, { name, item::kSource, Rule::OPERATOR::EQUAL, 2 }, { name, item::kSource, Rule::OPERATOR::EQUAL, 3 } } };
	}
	// 足した光源は、数より後ろの番号を隠す
	struct ExtraRules { PointRules x, y, brightness; FILTER_ITEM_HIDE_RULE z, count[4]; } hide_extra[item::kExtraMax]{ extra_rules(0), extra_rules(1), extra_rules(2), extra_rules(3), extra_rules(4) };
	static ExtraRules extra_rules(int i) {
		using Rule = FILTER_ITEM_HIDE_RULE;
		const auto count = [i](LPCWSTR name) { return Rule{ name, item::kExtraCount, Rule::OPERATOR::LESS, i + 1 }; };
		return { point_rules(item::kExtraX[i]), point_rules(item::kExtraY[i]), point_rules(item::kExtraBrightness[i]), Rule{ item::kExtraZ[i], item::kSource, Rule::OPERATOR::NOT_EQUAL, 4 },
			{ count(item::kExtraX[i]), count(item::kExtraY[i]), count(item::kExtraZ[i]), count(item::kExtraBrightness[i]) } };
	}

	void* items[600] = { // 残りは nullptr
		&group_basic, &light_x, &light_y, &center_x, &center_y, &brightness, &scale, &rotation, &evolution, &evolution_speed, &color, &color_mode, &output, &reset_basic,
		&group_knob, &knob[0], &knob[1], &knob[2], &knob[3], &reset_knob,
		&group_source, &source, &light_z, &facing_x, &facing_y, &extra_count,
		&extra[0].x, &extra[0].y, &extra[0].z, &extra[0].brightness, &extra[1].x, &extra[1].y, &extra[1].z, &extra[1].brightness, &extra[2].x, &extra[2].y, &extra[2].z, &extra[2].brightness, &extra[3].x, &extra[3].y, &extra[3].z, &extra[3].brightness, &extra[4].x, &extra[4].y, &extra[4].z, &extra[4].brightness,
		&layer, &offset_x, &offset_y, &delay, &smooth, &object_size, &object_alpha,
		&threshold, &max_spots, &spacing, &spot_color, &spot_size,
		&outline_position, &outline_count, &outline_range, &outline_by, &outline_threshold, &resolution, &only, &reset_source,
		&group_edge, &edge_fade, &edge_weaken, &edge_width, &reset_edge,
		&group_occlusion, &occlusion, &occlusion_layer, &occlusion_radius, &occlusion_threshold, &occlusion_soft, &occlusion_strength, &occlusion_shrink, &occlusion_depth,
		&occluder_count, &occluder[0].kind, &occluder[0].layer, &occluder[0].threshold, &occluder[0].soft, &occluder[1].kind, &occluder[1].layer, &occluder[1].threshold, &occluder[1].soft, &occluder[2].kind, &occluder[2].layer, &occluder[2].threshold, &occluder[2].soft, &occluder[3].kind, &occluder[3].layer, &occluder[3].threshold, &occluder[3].soft, &occluder[4].kind, &occluder[4].layer, &occluder[4].threshold, &occluder[4].soft,
		&reset_occlusion,
		&group_flicker, &flicker, &flicker_speed, &flicker_amount, &flicker_irregular, &flicker_size, &flicker_each, &flicker_seed, &twinkle, &twinkle_speed, &reset_flicker,
		&group_rhythm, &rhythm, &rhythm_step, &rhythm_bpm, &rhythm_shift, &rhythm_tail, &rhythm_accent, &rhythm_chain, &rhythm_to.brightness, &rhythm_to.scale, &rhythm_to.knob[0], &rhythm_to.knob[1], &rhythm_to.knob[2], &rhythm_to.knob[3], &reset_rhythm,
		&group_sound, &sound, &sound_layer, &sound_file, &sound_band, &sound_low, &sound_high, &sound_fit, &sound_release, &sound_shift, &sound_to.brightness, &sound_to.scale, &sound_to.knob[0], &sound_to.knob[1], &sound_to.knob[2], &sound_to.knob[3], &reset_sound,
		&group_enter, &enter.kind, &enter.length, &enter.strength, &enter.ease, &enter.spread, &enter.order, &enter.brightness, &enter.scale, &enter.rotation, &enter.x, &enter.y, &enter.knob[0], &enter.knob[1], &enter.knob[2], &enter.knob[3], &enter.seed, &reset_enter,
		&group_leave, &leave.kind, &leave.length, &leave.strength, &leave.ease, &leave.spread, &leave.order, &leave.brightness, &leave.scale, &leave.rotation, &leave.x, &leave.y, &leave.knob[0], &leave.knob[1], &leave.knob[2], &leave.knob[3], &leave.seed, &reset_leave,
		&group_motion, &shutter, &reset_motion,
		&group_shaft, &shafts, &shaft_layer, &shaft_strength, &shaft_length, &shaft_reach, &shaft_soft, &shaft_contrast, &shaft_threshold, &shaft_feather, &reset_shaft,
		&group_surface, &surface, &surface_layer, &surface_strength, &surface_reach, &surface_relief, &surface_rim, &surface_rim_width, &reset_surface,
		&group_camera, &depth_size, &depth_brightness, &depth_reference, &facing, &spread, &pinned, &reset_camera,
		&group_finish, &tonemap, &bloom, &bloom_radius, &dither, &quality, &reset_finish,
		&group_space, &input_space, &work_space, &reset_space,
		&group_flare, &data, &reset_flare,
		&group_diag, &log_enable, &log_camera, &gpu_time, &dump, &reset_diag,
		&hide_camera, &hide_gpu,
		&hide_3, &hide_4, &hide_5, &hide_6, &hide_7, &hide_8, &hide_9, &hide_10, &hide_11, &hide_12, &hide_13, &hide_14, &hide_15, &hide_16, &hide_17, &hide_18, &hide_19, &hide_20,
		&hide_layer, &hide_offset_x, &hide_offset_y, &hide_resolution, &hide_z, &hide_facing_x, &hide_facing_y,
		&hide_occlusion[0], &hide_occlusion[1], &hide_occlusion[2], &hide_occlusion[3], &hide_occlusion[4], &hide_occlusion[5], &hide_occlusion[6], &hide_occlusion[7], &hide_occlusion[8], &hide_occluders,
		&hide_shaft[0], &hide_shaft[1], &hide_shaft[2], &hide_shaft[3], &hide_shaft[4], &hide_shaft[5], &hide_shaft[6], &hide_shaft[7], &hide_shaft[8], &hide_shaft[9], &hide_shaft[10], &hide_shaft[11], &hide_shaft[12], &hide_shaft[13], &hide_surface[0], &hide_surface[1], &hide_surface[2], &hide_surface[3], &hide_surface[4], &hide_surface[5], &hide_surface[6],
		&hide_occluder[0].rule[0], &hide_occluder[0].rule[1], &hide_occluder[0].rule[2], &hide_occluder[0].rule[3], &hide_occluder[0].rule[4], &hide_occluder[0].rule[5], &hide_occluder[0].rule[6], &hide_occluder[0].rule[7], &hide_occluder[0].rule[8], &hide_occluder[0].rule[9],
		&hide_occluder[1].rule[0], &hide_occluder[1].rule[1], &hide_occluder[1].rule[2], &hide_occluder[1].rule[3], &hide_occluder[1].rule[4], &hide_occluder[1].rule[5], &hide_occluder[1].rule[6], &hide_occluder[1].rule[7], &hide_occluder[1].rule[8], &hide_occluder[1].rule[9],
		&hide_occluder[2].rule[0], &hide_occluder[2].rule[1], &hide_occluder[2].rule[2], &hide_occluder[2].rule[3], &hide_occluder[2].rule[4], &hide_occluder[2].rule[5], &hide_occluder[2].rule[6], &hide_occluder[2].rule[7], &hide_occluder[2].rule[8], &hide_occluder[2].rule[9],
		&hide_occluder[3].rule[0], &hide_occluder[3].rule[1], &hide_occluder[3].rule[2], &hide_occluder[3].rule[3], &hide_occluder[3].rule[4], &hide_occluder[3].rule[5], &hide_occluder[3].rule[6], &hide_occluder[3].rule[7], &hide_occluder[3].rule[8], &hide_occluder[3].rule[9],
		&hide_occluder[4].rule[0], &hide_occluder[4].rule[1], &hide_occluder[4].rule[2], &hide_occluder[4].rule[3], &hide_occluder[4].rule[4], &hide_occluder[4].rule[5], &hide_occluder[4].rule[6], &hide_occluder[4].rule[7], &hide_occluder[4].rule[8], &hide_occluder[4].rule[9],
		&hide_flicker[0], &hide_flicker[1], &hide_flicker[2], &hide_flicker[3], &hide_flicker[4], &hide_flicker[5],
		&hide_rhythm[0], &hide_rhythm[1], &hide_rhythm[2], &hide_rhythm[3], &hide_rhythm[4], &hide_rhythm[5], &hide_rhythm[6], &hide_rhythm[7], &hide_rhythm[8], &hide_rhythm[9], &hide_rhythm[10], &hide_rhythm[11], &hide_rhythm[12],
		&hide_sound[0], &hide_sound[1], &hide_sound[2], &hide_sound[3], &hide_sound[4], &hide_sound[5], &hide_sound[6], &hide_sound[7], &hide_sound[8], &hide_sound[9], &hide_sound[10], &hide_sound[11], &hide_sound[12], &hide_sound[13],
		&hide_enter.rule[0], &hide_enter.rule[1], &hide_enter.rule[2], &hide_enter.rule[3], &hide_enter.rule[4], &hide_enter.rule[5], &hide_enter.rule[6], &hide_enter.rule[7], &hide_enter.rule[8], &hide_enter.rule[9], &hide_enter.rule[10], &hide_enter.rule[11], &hide_enter.rule[12], &hide_enter.rule[13], &hide_enter.rule[14],
		&hide_leave.rule[0], &hide_leave.rule[1], &hide_leave.rule[2], &hide_leave.rule[3], &hide_leave.rule[4], &hide_leave.rule[5], &hide_leave.rule[6], &hide_leave.rule[7], &hide_leave.rule[8], &hide_leave.rule[9], &hide_leave.rule[10], &hide_leave.rule[11], &hide_leave.rule[12], &hide_leave.rule[13], &hide_leave.rule[14],
		&hide_point[0].kind[0], &hide_point[0].kind[1], &hide_point[0].kind[2],
		&hide_point[1].kind[0], &hide_point[1].kind[1], &hide_point[1].kind[2],
		&hide_point[2].kind[0], &hide_point[2].kind[1], &hide_point[2].kind[2],
		&hide_extra[0].x.kind[0], &hide_extra[0].x.kind[1], &hide_extra[0].x.kind[2], &hide_extra[0].y.kind[0], &hide_extra[0].y.kind[1], &hide_extra[0].y.kind[2], &hide_extra[0].brightness.kind[0], &hide_extra[0].brightness.kind[1], &hide_extra[0].brightness.kind[2], &hide_extra[0].z, &hide_extra[0].count[0], &hide_extra[0].count[1], &hide_extra[0].count[2], &hide_extra[0].count[3],
		&hide_extra[1].x.kind[0], &hide_extra[1].x.kind[1], &hide_extra[1].x.kind[2], &hide_extra[1].y.kind[0], &hide_extra[1].y.kind[1], &hide_extra[1].y.kind[2], &hide_extra[1].brightness.kind[0], &hide_extra[1].brightness.kind[1], &hide_extra[1].brightness.kind[2], &hide_extra[1].z, &hide_extra[1].count[0], &hide_extra[1].count[1], &hide_extra[1].count[2], &hide_extra[1].count[3],
		&hide_extra[2].x.kind[0], &hide_extra[2].x.kind[1], &hide_extra[2].x.kind[2], &hide_extra[2].y.kind[0], &hide_extra[2].y.kind[1], &hide_extra[2].y.kind[2], &hide_extra[2].brightness.kind[0], &hide_extra[2].brightness.kind[1], &hide_extra[2].brightness.kind[2], &hide_extra[2].z, &hide_extra[2].count[0], &hide_extra[2].count[1], &hide_extra[2].count[2], &hide_extra[2].count[3],
		&hide_extra[3].x.kind[0], &hide_extra[3].x.kind[1], &hide_extra[3].x.kind[2], &hide_extra[3].y.kind[0], &hide_extra[3].y.kind[1], &hide_extra[3].y.kind[2], &hide_extra[3].brightness.kind[0], &hide_extra[3].brightness.kind[1], &hide_extra[3].brightness.kind[2], &hide_extra[3].z, &hide_extra[3].count[0], &hide_extra[3].count[1], &hide_extra[3].count[2], &hide_extra[3].count[3],
		&hide_extra[4].x.kind[0], &hide_extra[4].x.kind[1], &hide_extra[4].x.kind[2], &hide_extra[4].y.kind[0], &hide_extra[4].y.kind[1], &hide_extra[4].y.kind[2], &hide_extra[4].brightness.kind[0], &hide_extra[4].brightness.kind[1], &hide_extra[4].brightness.kind[2], &hide_extra[4].z, &hide_extra[4].count[0], &hide_extra[4].count[1], &hide_extra[4].count[2], &hide_extra[4].count[3],
		nullptr,
	};
};

FlareItems g_object_items(item::kObjectOutputList);
FlareItems g_filter_items(item::kFilterOutputList);

FlareItems& items_for_effect(LPCWSTR effect) {
	// effect は "名前" か "名前:n"
	const size_t n = wcslen(FLARE_FILTER_NAME);
	return effect && wcsncmp(effect, FLARE_FILTER_NAME, n) == 0 ? g_filter_items : g_object_items;
}

//--- 「初期値に戻す」 ---
// 項目の初期値。value は描画のたびに書き換わるので、登録の前に写しておく
struct DefaultValue {
	std::wstring name;
	std::string value;     // エイリアスの値の書き方
	std::string fallback;  // リスト選択だけ: 名前で書けなかったときの番号
};
std::vector<DefaultValue> g_object_defaults, g_filter_defaults;

std::vector<DefaultValue> take_defaults(const FlareItems& it) {
	std::vector<DefaultValue> list;
	char buf[64];
	for (void* p : it.items) {
		if (!p) break;
		const LPCWSTR type = *static_cast<LPCWSTR*>(p); // どの項目も先頭が type
		if (wcscmp(type, L"track2") == 0) {
			const auto* t = static_cast<FILTER_ITEM_TRACK*>(p);
			std::snprintf(buf, sizeof(buf), "%.2f", t->value);
			list.push_back({ t->name, buf, "" });
		} else if (wcscmp(type, L"check") == 0) {
			const auto* c = static_cast<FILTER_ITEM_CHECK*>(p);
			list.push_back({ c->name, c->value ? "1" : "0", "" });
		} else if (wcscmp(type, L"color2") == 0) {
			const auto* c = static_cast<FILTER_ITEM_COLOR*>(p);
			std::snprintf(buf, sizeof(buf), "%02x%02x%02x", c->value.r, c->value.g, c->value.b);
			list.push_back({ c->name, buf, "" });
		} else if (wcscmp(type, L"select") == 0) {
			const auto* s = static_cast<FILTER_ITEM_SELECT*>(p);
			for (const auto* i = s->list; i->name; i++) {
				if (i->value == s->value) list.push_back({ s->name, wide_to_utf8(i->name), std::to_string(i->value) });
			}
		} else if (wcscmp(type, L"string") == 0) {
			const auto* s = static_cast<FILTER_ITEM_STRING*>(p);
			list.push_back({ s->name, wide_to_utf8(s->value), "" });
		} else if (wcscmp(type, L"file") == 0) {
			const auto* s = static_cast<FILTER_ITEM_FILE*>(p);
			list.push_back({ s->name, wide_to_utf8(s->value), "" });
		}
	}
	return list;
}

template <int Group>
void on_reset(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
	if (!edit || !object) return;
	const std::wstring prefix = std::wstring(kGroups[Group]) + L"::";
	const auto& defaults = &items_for_effect(effect) == &g_filter_items ? g_filter_defaults : g_object_defaults;
	int ok = 0, total = 0;
	for (const DefaultValue& d : defaults) {
		if (d.name.compare(0, prefix.size(), prefix) != 0) continue;
		total++;
		if (edit->set_object_item_value(object, effect, d.name.c_str(), d.value.c_str()) ||
			(!d.fallback.empty() && edit->set_object_item_value(object, effect, d.name.c_str(), d.fallback.c_str()))) {
			ok++;
		} else {
			FWARN(L"初期値に戻せない項目: %ls", d.name.c_str());
		}
	}
	FINFO(L"「%ls」を初期値に戻しました(%d/%d 項目)", kGroups[Group], ok, total);
}

void on_dump(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect, LPCWSTR) {
	if (!edit || !object) return;
	const auto& defaults = &items_for_effect(effect) == &g_filter_items ? g_filter_defaults : g_object_defaults;
	std::wstring line;
	for (const DefaultValue& d : defaults) {
		if (d.name == item::kData) continue;
		LPCSTR v = edit->get_object_item_value(object, effect, d.name.c_str());
		line += d.name + L"=" + (v ? utf8_to_wide(v) : L"(読めない)") + L"  ";
	}
	FINFO(L"設定(%ls): %ls", effect ? effect : L"?", line.c_str());
	LPCSTR data = edit->get_object_item_value(object, effect, item::kData);
	const std::wstring w = data ? utf8_to_wide(data) : L"";
	FINFO(L"フレア::データ(%zu文字)", w.size());
	for (size_t i = 0; i < w.size(); i += 800) FINFO(L"%ls", w.substr(i, 800).c_str()); // ログは1行 1024 文字まで
}

//---------------------------------------------------------------------
// フレアのデータ(JSON)の読み込み。同じ文字列は1回だけ読む
//---------------------------------------------------------------------
using FlarePtr = std::shared_ptr<const FlareDef>;

void log_report(const LoadReport& r, size_t elements) {
	if (!r.ok) {
		FERR(L"フレアのデータを読めません: %ls", utf8_to_wide(r.error.c_str()).c_str());
		return;
	}
	if (r.skipped || r.fixed || !r.notes.empty()) {
		FWARN(L"フレアのデータ: 要素 %zu個 / 飛ばした項目 %d / 直した項目 %d", elements, r.skipped, r.fixed);
		for (const auto& n : r.notes) FWARN(L"  %ls", utf8_to_wide(n.c_str()).c_str());
	}
}

class FlareCache {
public:
	FlarePtr get(const wchar_t* text) {
		if (!text) text = L"";
		std::lock_guard<std::mutex> lock(mutex_);
		for (size_t i = 0; i < entries_.size(); i++) {
			if (entries_[i].text == text) {
				std::rotate(entries_.begin(), entries_.begin() + static_cast<ptrdiff_t>(i), entries_.begin() + static_cast<ptrdiff_t>(i) + 1);
				return entries_.front().flare;
			}
		}
		auto def = std::make_shared<FlareDef>();
		const LoadReport r = load_flare(wide_to_utf8(text), def.get());
		log_report(r, def->elements.size());
		if (!r.ok) {
			// 壊れていても描画は止めない
			FWARN(L"既定のフレア「%ls」で描きます", utf8_to_wide(builtin_presets().front().name.c_str()).c_str());
			load_flare(builtin_presets().front().json, def.get());
		}
		entries_.insert(entries_.begin(), { text, def });
		if (entries_.size() > 32) entries_.pop_back();
		return def;
	}

private:
	struct Entry { std::wstring text; FlarePtr flare; };
	std::mutex mutex_;
	std::vector<Entry> entries_; // 使った順
};
FlareCache g_cache;

//---------------------------------------------------------------------
// 描画
//---------------------------------------------------------------------
// デバイスごとのレンダラー(ふつうは本体のデバイス1つだけ)
struct RendererEntry {
	ComPtr<ID3D11Device> device;
	FlareRenderer renderer;
	LightSamplers samplers;
	std::mutex mutex;
	bool failed = false;
};
std::mutex g_registry_mutex;
std::vector<std::unique_ptr<RendererEntry>> g_registry;
std::atomic<double> g_last_gpu_ms{ -1.0 };

RendererEntry* renderer_for(ID3D11Device* device) {
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	for (auto& e : g_registry) {
		if (e->device.Get() == device) return e->failed ? nullptr : e.get();
	}
	auto e = std::make_unique<RendererEntry>();
	e->device = device;
	log_device_info(device, L"描画デバイス");
	if (!e->renderer.init(device)) {
		FERR(L"レンダラーの初期化に失敗したため、このデバイスでは描きません");
		e->failed = true;
	}
	g_registry.push_back(std::move(e));
	return g_registry.back()->failed ? nullptr : g_registry.back().get();
}

// 最後の描画の情報。変わったときにログへ出し、「描画の情報」ボタンでも出す
struct RenderInfo {
	std::wstring texture, path, camera;
	size_t instances = 0;
	uint32_t frames = 0;
};
std::mutex g_info_mutex;
RenderInfo g_object_info, g_filter_info;

void update_camera_info(FILTER_PROC_VIDEO* video, RenderInfo& info) {
	wchar_t text[600];
	const CAMERA_MODE mode = video->get_camera_mode ? video->get_camera_mode() : CAMERA_MODE::OFF;
	const OBJECT_HANDLE cam = video->get_camera_control_object ? video->get_camera_control_object() : nullptr;
	CAMERA_PARAM cp = {};
	const bool has = video->get_camera_param && video->get_camera_param(&cp, sizeof(cp));
	_snwprintf_s(text, _countof(text), _TRUNCATE,
		L"カメラ: mode=%d 制御=%ls 対象=%d 値=%ls 位置=(%.1f,%.1f,%.1f) 目標=(%.1f,%.1f,%.1f) 上=(%.2f,%.2f,%.2f) 傾き=%.2f 距離=%.1f",
		static_cast<int>(mode), cam ? L"あり" : L"なし", video->object->is_camera_target() ? 1 : 0, has ? L"取得" : L"なし",
		cp.pos.x, cp.pos.y, cp.pos.z, cp.target.x, cp.target.y, cp.target.z, cp.up.x, cp.up.y, cp.up.z, cp.angle, cp.distance);
	if (info.camera != text) {
		info.camera = text;
		FINFO(L"%ls", text);
	}
}

// 本体のプレビュー上のアンカー。番号は FocusPoint と同じ(PointExtra + n は足した光源)
struct AnchorParam {
	Transform2D from_anchor; // アンカーの座標から、フレアを描く画像の中の位置へ
	Transform2D offset;      // 「ずれ」の値から、画像の中の位置へ
	Transform2D to_image;    // 画面の位置から、画像の中の位置へ
	Camera camera;
	Point3 at;               // つかんだときの3Dの位置
	bool space;
};

template <FlareItems* Items>
void on_anchor(ANCHOR_SECTION* anchor) {
	// 値の番号は、選択中の区間(中間点)に合わせる ※要確認
	int index = 0;
	if (anchor->edit && anchor->edit->get_focus_object_section) index = std::max(0, anchor->edit->get_focus_object_section());
	FILTER_ITEM_TRACK *tx = &Items->light_x, *ty = &Items->light_y, *tz = &Items->light_z;
	const bool extra = anchor->index >= PointExtra && anchor->index < PointExtra + item::kExtraMax;
	if (extra) {
		auto& e = Items->extra[anchor->index - PointExtra];
		tx = &e.x; ty = &e.y; tz = &e.z;
	}
	float x = anchor->x, y = anchor->y;
	const auto* p = static_cast<const AnchorParam*>(anchor->param);
	if (p && !p->from_anchor.apply(x, y, &x, &y)) return;
	if (anchor->index == PointCenter) {
		tx = &Items->center_x;
		ty = &Items->center_y;
	} else if (anchor->index == PointOffset) {
		// 位置から「ずれ」の値に戻す
		if (!p || !p->offset.inverse().apply(x, y, &x, &y)) return;
		tx = &Items->offset_x;
		ty = &Items->offset_y;
	} else if (p && p->space) {
		// 奥行きを変えずに動かす
		if (!p->to_image.inverse().apply(x, y, &x, &y)) return;
		const Point3 to = p->camera.at(x, y, p->camera.depth(p->at));
		x = static_cast<float>(to.x);
		y = static_cast<float>(to.y);
		if (std::fabs(to.z - p->at.z) > 0.05) anchor->set_filter_item_track_value(tz, index, static_cast<float>(to.z));
	}
	anchor->set_filter_item_track_value(tx, index, x);
	anchor->set_filter_item_track_value(ty, index, y);
}

// 面を画面に固定しているときは、画面の座標で置く
template <FlareItems* Items>
void set_anchors(ANCHOR_HANDLE* a, const FlareSettings& s, const LightSnapshot& lights, const PinnedPlane& plane) {
	if (!a->set_anchor_move_point_param) return;
	const int flag = plane.pinned ? ANCHOR_HANDLE::FLAG_SCREEN_POSITION : 0;
	AnchorParam param;
	if (plane.pinned) param.from_anchor = plane.own.inverse();
	param.offset = lights.offset;
	param.to_image = lights.to_image;
	param.camera = lights.camera;
	param.space = s.source.kind == LightKind::Space;
	const Transform2D to_anchor = param.from_anchor.inverse();
	const auto point = [&](int index, float x, float y, int more) {
		if (to_anchor.apply(x, y, &x, &y)) a->set_anchor_move_point_param(index, x, y, 0.0f, flag | more, &param, sizeof(param), on_anchor<Items>);
	};
	const float cx = static_cast<float>(s.center_x), cy = static_cast<float>(s.center_y);
	const auto axis = [&](float x, float y) {
		float ax, ay, bx, by;
		if (to_anchor.apply(x, y, &ax, &ay) && to_anchor.apply(cx * 2 - x, cy * 2 - y, &bx, &by)) a->set_anchor_line_color(ax, ay, 0.0f, bx, by, 0.0f, flag, PIXEL_RGBA::FROM_CODE(0xffcc66));
	};
	point(PointCenter, cx, cy, ANCHOR_HANDLE::FLAG_SMALL_POINT);
	const LightOptions& o = s.source;
	if (o.kind == LightKind::Point || o.kind == LightKind::Space) {
		const int n = std::clamp(o.extra_count, 0, item::kExtraMax);
		for (int i = -1; i < n; i++) {
			const int index = i < 0 ? static_cast<int>(PointLight) : PointExtra + i;
			param.at = i < 0 ? Point3{ s.light_x, s.light_y, s.light_z } : Point3{ o.extra[i].x, o.extra[i].y, o.extra[i].z };
			float x = static_cast<float>(param.at.x), y = static_cast<float>(param.at.y);
			if (param.space && !locate_point(s, lights, index, &x, &y)) continue;
			point(index, x, y, 0);
			if (i < 0) axis(x, y);
		}
	} else if (lights.has_offset) {
		float x, y;
		if (!lights.offset.apply(static_cast<float>(o.offset_x), static_cast<float>(o.offset_y), &x, &y)) return;
		point(PointOffset, x, y, 0);
		axis(x, y);
	}
}

// 「編集中だけ軽く」は、ファイルに出力するときだけ標準で描く
Quality quality_of(int choice) {
	if (choice == 1 && g_edit && g_edit->get_edit_state && g_edit->get_edit_state() == EDIT_HANDLE::EDIT_STATE_SAVE) return Quality::Standard;
	return choice == 0 ? Quality::Standard : Quality::Light;
}

// 項目の値から設定を作る。value は、トラックバーの値を読む関数
template <class Value>
FlareSettings settings_from(const FlareItems& it, const Value& value) {
	FlareSettings s;
	s.light_x = value(it.light_x);
	s.light_y = value(it.light_y);
	s.light_z = value(it.light_z);
	s.center_x = value(it.center_x);
	s.center_y = value(it.center_y);
	s.brightness = value(it.brightness);
	s.scale = value(it.scale);
	s.rotation = value(it.rotation);
	s.evolution = value(it.evolution);
	s.evolution_speed = value(it.evolution_speed);
	s.tint = { it.color.value.r / 255.0f, it.color.value.g / 255.0f, it.color.value.b / 255.0f };
	s.colorize = it.color_mode.value == 1;
	s.finish.output = static_cast<OutputMode>(it.output.value);
	s.finish.tonemap = static_cast<ToneMap>(it.tonemap.value);
	s.finish.bloom = static_cast<float>(value(it.bloom) / 100.0);
	s.finish.bloom_radius = static_cast<float>(value(it.bloom_radius) / 100.0);
	s.finish.dither = it.dither.value;
	s.finish.quality = quality_of(it.quality.value);
	s.finish.input_space = static_cast<InputSpace>(it.input_space.value);
	s.finish.work_space = static_cast<WorkSpace>(it.work_space.value);

	const auto ratio = [&](const FILTER_ITEM_TRACK& t) { return static_cast<float>(value(t) / 100.0); };
	LightOptions& o = s.source;
	o.kind = static_cast<LightKind>(it.source.value);
	o.only = static_cast<int>(value(it.only));
	o.extra_count = it.extra_count.value;
	for (int i = 0; i < item::kExtraMax; i++) o.extra[i] = { value(it.extra[i].x), value(it.extra[i].y), value(it.extra[i].z), value(it.extra[i].brightness) };
	o.facing_x = value(it.facing_x);
	o.facing_y = value(it.facing_y);
	o.layer = static_cast<int>(value(it.layer));
	o.offset_x = value(it.offset_x);
	o.offset_y = value(it.offset_y);
	o.delay = value(it.delay);
	o.smooth = value(it.smooth);
	o.object_size = value(it.object_size);
	o.object_alpha = it.object_alpha.value;
	o.spots = { ratio(it.threshold), static_cast<int>(value(it.max_spots)), ratio(it.spacing), ratio(it.spot_color), ratio(it.spot_size) };
	o.outline_alpha = it.outline_by.value == 0;
	o.outline = { ratio(it.outline_threshold), !o.outline_alpha, ratio(it.outline_position), static_cast<int>(value(it.outline_count)), it.outline_range.value == 1 };
	o.resolution = std::clamp(it.resolution.value, 16, 512);
	o.edge = { ratio(it.edge_fade), ratio(it.edge_weaken), ratio(it.edge_width) };
	o.depth = { ratio(it.depth_size), ratio(it.depth_brightness), static_cast<float>(value(it.depth_reference)), ratio(it.facing), static_cast<float>(value(it.spread)) };
	OcclusionOptions& q = s.occlusion;
	q.first = { static_cast<OcclusionKind>(it.occlusion.value), static_cast<int>(value(it.occlusion_layer)), ratio(it.occlusion_threshold), ratio(it.occlusion_soft) };
	q.extra_count = it.occluder_count.value;
	static_assert(std::tuple_size<decltype(q.extra)>::value == item::kOccluderMax);
	for (size_t i = 0; i < q.extra.size(); i++) q.extra[i] = { static_cast<OcclusionKind>(it.occluder[i].kind.value), static_cast<int>(value(it.occluder[i].layer)), ratio(it.occluder[i].threshold), ratio(it.occluder[i].soft) };
	q.radius = ratio(it.occlusion_radius);
	q.strength = ratio(it.occlusion_strength);
	q.shrink = ratio(it.occlusion_shrink);
	q.depth = it.occlusion_depth.value;
	s.shafts = { static_cast<ShaftKind>(it.shafts.value), ratio(it.shaft_strength), ratio(it.shaft_length), ratio(it.shaft_reach), ratio(it.shaft_soft), ratio(it.shaft_contrast), ratio(it.shaft_threshold), ratio(it.shaft_feather) };
	s.shaft_layer = static_cast<int>(value(it.shaft_layer));
	s.surface = { static_cast<SurfaceKind>(it.surface.value), ratio(it.surface_strength), ratio(it.surface_reach), ratio(it.surface_relief), ratio(it.surface_rim), ratio(it.surface_rim_width) };
	s.surface_layer = static_cast<int>(value(it.surface_layer));
	s.flicker = { static_cast<FlickerKind>(it.flicker.value), static_cast<float>(value(it.flicker_speed)), ratio(it.flicker_amount), ratio(it.flicker_size), ratio(it.flicker_irregular), it.flicker_each.value, static_cast<uint32_t>(value(it.flicker_seed)) };
	for (size_t i = 0; i < s.knobs.size(); i++) s.knobs[i] = static_cast<float>(value(it.knob[i]) / 100.0);
	const auto response = [&](const FlareItems::ResponseItems& r) {
		Response to{ ratio(r.brightness), ratio(r.scale), {} };
		for (size_t i = 0; i < to.knobs.size(); i++) to.knobs[i] = ratio(r.knob[i]);
		return to;
	};
	s.rhythm.params = { static_cast<RhythmKind>(it.rhythm.value), static_cast<RhythmStep>(it.rhythm_step.value), ratio(it.rhythm_shift), ratio(it.rhythm_tail), ratio(it.rhythm_accent), it.rhythm_chain.value };
	s.rhythm.bpm = value(it.rhythm_bpm);
	s.rhythm.to = response(it.rhythm_to);
	SoundOptions& a = s.sound;
	a.from = static_cast<SoundFrom>(it.sound.value);
	a.layer = static_cast<int>(value(it.sound_layer));
	if (a.from == SoundFrom::File && it.sound_file.value) a.file = wide_to_utf8(it.sound_file.value);
	a.params = { static_cast<SoundBand>(std::clamp(it.sound_band.value, 0, static_cast<int>(SoundBand::Count) - 1)), static_cast<float>(value(it.sound_low)), static_cast<float>(value(it.sound_high)), static_cast<float>(value(it.sound_release)), value(it.sound_shift) };
	a.to = response(it.sound_to);
	const auto entrance = [&](const FlareItems::EntranceItems& e) {
		EntranceParams p{ static_cast<EntranceKind>(e.kind.value), static_cast<float>(e.length.value), ratio(e.strength), ratio(e.ease), ratio(e.spread), static_cast<EntranceOrder>(e.order.value), static_cast<uint32_t>(e.seed.value),
			ratio(e.brightness), ratio(e.scale), static_cast<float>(e.rotation.value), static_cast<float>(e.x.value), static_cast<float>(e.y.value), {} };
		for (size_t i = 0; i < p.knobs.size(); i++) p.knobs[i] = ratio(e.knob[i]);
		return p;
	};
	s.enter = entrance(it.enter);
	s.leave = entrance(it.leave);
	s.twinkle = value(it.twinkle);
	s.twinkle_speed = value(it.twinkle_speed);
	s.shutter = value(it.shutter);
	return s;
}
FlareSettings settings_from(const FlareItems& it) {
	return settings_from(it, [](const FILTER_ITEM_TRACK& t) { return t.value; });
}

//--- モーションブラー ---
// 移動の付いた項目の値を、今の前後の時刻で読む
class TrackMotion {
public:
	TrackMotion(FILTER_PROC_VIDEO* video, const FlareItems& it) : edit_(video->edit), effect_(video->object->effect_handle) {
		if (!edit_ || !effect_ || !edit_->get_effect_track_info || !edit_->get_effect_track_value) return;
		const auto add = [&](const FILTER_ITEM_TRACK& t) {
			TRACK_INFO info = {};
			if (edit_->get_effect_track_info(effect_, t.name, &info, sizeof(info)) && info.mode) moves_.push_back({ &t, 0, 0 });
		};
		for (const FILTER_ITEM_TRACK* t : { &it.light_x, &it.light_y, &it.light_z, &it.center_x, &it.center_y, &it.brightness, &it.scale, &it.rotation, &it.facing_x, &it.facing_y, &it.offset_x, &it.offset_y, &it.object_size, &it.outline_position }) add(*t);
		for (const FILTER_ITEM_TRACK& t : it.knob) add(t);
		for (int i = 0; i < std::min(it.extra_count.value, item::kExtraMax); i++)
			for (const FILTER_ITEM_TRACK* t : { &it.extra[i].x, &it.extra[i].y, &it.extra[i].z, &it.extra[i].brightness }) add(*t);
		if (moves_.empty()) return;
		fps_ = video->scene->rate > 0 && video->scene->scale > 0 ? static_cast<double>(video->scene->rate) / video->scene->scale : 60.0;
		time_ = video->object->time;
		now_ = now_from(first_frame(video->object->frame_s));
		for (Move& m : moves_) m.now = read(m, now_, m.track->value);
	}
	bool any() const { return !moves_.empty(); }
	// 今から seconds だけ離れた時刻にする
	void seek(double seconds) {
		for (Move& m : moves_) m.moved = read(m, now_ + seconds * fps_, m.now) - m.now;
	}
	double operator()(const FILTER_ITEM_TRACK& t) const {
		for (const Move& m : moves_) if (m.track == &t) return t.value + m.moved;
		return t.value;
	}

private:
	struct Move { const FILTER_ITEM_TRACK* track; double now, moved; };

	double read(const Move& m, double frame, double fallback) const {
		double v = 0;
		return edit_->get_effect_track_value(effect_, m.track->name, frame, &v) && std::isfinite(v) ? v : fallback;
	}
	// 値を読むフレーム番号を、シーンの先頭とオブジェクトの先頭のどちらから数えるかは、SDK のヘッダに書かれていない。
	// 今の値と同じになるほうを使う
	int first_frame(int frame_s) const {
		static std::atomic<int> from_scene{ -1 };
		if (from_scene < 0 && frame_s > 0) {
			const double at = now_from(frame_s), local = now_from(0);
			for (const Move& m : moves_) {
				const double a = std::fabs(read(m, at, 1e9) - m.track->value), b = std::fabs(read(m, local, 1e9) - m.track->value);
				if (std::fabs(a - b) < 1 || std::min(a, b) > 0.2) continue; // どちらとも言えない
				from_scene = a < b ? 1 : 0;
				FINFO(L"トラックバーの値のフレーム番号は、%lsの先頭から数えます", from_scene ? L"シーン" : L"オブジェクト");
				break;
			}
		}
		return from_scene == 0 ? 0 : frame_s;
	}
	double now_from(int first) const { return first + time_ * fps_; }

	EDIT_SECTION* edit_;
	EFFECT_HANDLE effect_;
	std::vector<Move> moves_;
	double fps_ = 60, time_ = 0, now_ = 0;
};

// シャッターが開いている間の様子。動くものが無ければ空。
// raw は reacted を通す前、flare はつまみを効かせる前のもの。リズム・音・ちらつき・模様の進行・隠れ具合は、今の時刻のまま止めておく
Shutter open_shutter(FILTER_PROC_VIDEO* video, const FlareItems& it, const FlareSettings& raw, const FlarePtr& flare, const LightSnapshot& lights, const PictureLights& picture, int width, int height) {
	if (!(raw.shutter > 0)) return {};
	// 前後に半分ずつ開く。オブジェクトの始まりより前と、終わりより後には開かない
	const double half = std::min(raw.shutter, static_cast<double>(kMaxShutterAngle)) / 720 * raw.frame_time;
	const double from = std::max(-half, -raw.time), to = raw.time_total > 0 ? std::min(half, raw.time_total - raw.time) : half;
	if (!(to > from)) return {};
	TrackMotion tracks(video, it);
	const bool entering = raw.enter.kind != EntranceKind::None && raw.time + from < raw.enter.length;
	const bool leaving = raw.leave.kind != EntranceKind::None && raw.time_total > 0 && raw.time_total - raw.time - to < raw.leave.length + raw.frame_time;
	if (!tracks.any() && !entering && !leaving && raw.source.kind != LightKind::Object && !picture.target) return {};
	Shutter shutter(shutter_keys(static_cast<float>(raw.shutter)));
	for (size_t i = 0; i < shutter.size(); i++) {
		const double shift = from + (to - from) * static_cast<double>(i) / static_cast<double>(shutter.size() - 1);
		tracks.seek(shift);
		FlareSettings s = settings_from(it, tracks);
		s.time = raw.time;
		s.time_total = raw.time_total;
		s.frame_time = raw.frame_time;
		s.scene_start = raw.scene_start;
		s.shift = shift;
		s.rhythm.sections = raw.rhythm.sections;
		s.sound.clips = raw.sound.clips;
		s = reacted(std::move(s));
		shutter[i].flare = knobs_matter(*flare, s.knobs) ? std::make_shared<const FlareDef>(with_knobs(*flare, s.knobs)) : flare;
		s.lights = lights_at(video, s, lights, picture, width, height);
		shutter[i].frame = make_frame(s, width, height, width, height, 1.0f);
	}
	return shutter;
}

// 要素の画像の読み込み元。ほかのオブジェクトの絵は GPU の画像のまま渡し、それ以外は本体のキャッシュから読む
class ProcMedia : public MediaSource {
public:
	ProcMedia(const LayerImages& layers, int64_t object) : layers_(layers), files_(media_source()), object_(object) {}
	bool read(const std::string& file, double time, int64_t have, const std::function<bool(const MediaFrame&)>& use) override { return files_ && file_layer(file) == 0 && files_->read(file, time, have, use); }
	ID3D11Texture2D* object_texture(const std::string& file) override { return layers_.get(file_layer(file) - 1); }
	bool wants_copy(const std::string&) override { return wants_object_picture(object_); }
	void take_copy(const std::string& file, const MediaFrame& frame) override { remember_object_picture(file, frame); }

private:
	const LayerImages& layers_;
	MediaSource* files_;
	int64_t object_;
};

template <FlareItems* Items>
bool proc_video(FILTER_PROC_VIDEO* video) {
	if (!video || !video->object || !video->scene) return true;
	constexpr bool is_object = Items == &g_object_items;
	FlareItems& it = *Items;
	RenderInfo& info = is_object ? g_object_info : g_filter_info;
	const wchar_t* label = is_object ? L"メディアオブジェクト" : L"フィルタ効果";

	const int w = is_object ? video->scene->width : video->object->width;
	const int h = is_object ? video->scene->height : video->object->height;
	if (w <= 0 || h <= 0) return true;
	if (is_object) video->set_image_data(nullptr, w, h);
	ID3D11Texture2D* tex = video->get_image_texture2d();

	std::wstring texture = L"get_image_texture2d() が nullptr";
	D3D11_TEXTURE2D_DESC desc = {};
	if (tex) {
		tex->GetDesc(&desc);
		wchar_t note[200];
		_snwprintf_s(note, _countof(note), _TRUNCATE, L"%ux%u %ls bind=0x%X misc=0x%X usage=%d", desc.Width, desc.Height,
			dxgi_format_name(desc.Format), desc.BindFlags, desc.MiscFlags, static_cast<int>(desc.Usage));
		texture = note;
	}
	{
		std::lock_guard<std::mutex> lock(g_info_mutex);
		if (info.texture != texture) {
			info.texture = texture;
			if (tex) FINFO(L"%ls 画像: %ls", label, texture.c_str());
			else FWARN(L"%ls: %ls", label, texture.c_str());
		}
	}
	if (!tex) return true;

	ComPtr<ID3D11Device> device;
	tex->GetDevice(&device);
	RendererEntry* entry = renderer_for(device.Get());
	if (!entry) return true;

	FlareSettings settings = settings_from(it);
	settings.time = video->object->time;
	settings.time_total = video->object->time_total;
	const double fps = video->scene->rate > 0 && video->scene->scale > 0 ? static_cast<double>(video->scene->rate) / video->scene->scale : 60.0;
	settings.frame_time = 1 / fps;
	settings.scene_start = video->object->frame_s / fps;
	find_tempo_and_sound(video->edit, &settings, settings.scene_start + settings.time, 0);
	const FlareSettings raw = settings;
	settings = reacted(std::move(settings));
	const FlarePtr original = g_cache.get(it.data.value);
	FlarePtr flare = original;
	if (knobs_matter(*flare, settings.knobs)) flare = std::make_shared<const FlareDef>(with_knobs(*flare, settings.knobs));
	const PinnedPlane plane = is_object && it.pinned.value ? pin_to_screen(video) : PinnedPlane{};
	capture_background(video, tex, is_object);
	LayerImages layers;
	layers.collect(video, settings, *flare, !is_object);
	ProcMedia media(layers, object_id(video));
	const bool diag = it.log_enable.value;
	const bool measure = diag && it.gpu_time.value;
	const wchar_t* path = L"";
	size_t instances = 0;
	float blur = 0;
	LightSnapshot lights;
	PictureLights picture;
	{
		std::lock_guard<std::mutex> lock(entry->mutex);
		ComPtr<ID3D11DeviceContext> ctx;
		device->GetImmediateContext(&ctx);
		StateGuard guard(ctx.Get());
		FlareRenderer& r = entry->renderer;
		if (measure) r.timer().begin(ctx.Get());
		lights = resolve_lights(video, ctx.Get(), entry->samplers, settings, is_object ? nullptr : tex, layers, plane, w, h, &picture);
		settings.lights = lights.lights;
		const FrameParams frame = make_frame(settings, w, h, w, h, 1.0f);
		const Shutter shutter = open_shutter(video, it, raw, original, lights, picture, w, h);
		SceneParams scene;
		if (settings.shafts.kind != ShaftKind::None || settings.surface.kind != SurfaceKind::None) {
			FlareSettings open = settings;
			open.lights = lights.open;
			scene = resolve_scene(video, open, make_frame(open, w, h, w, h, 1.0f), is_object ? nullptr : tex, layers, w, h, &lights);
		}
		r.render(ctx.Get(), tex, *flare, frame, settings.finish, &media, &path, &shutter, &scene); // 失敗しても後ろの処理は止めない
		if (measure) {
			r.timer().end(ctx.Get());
			r.timer().collect(ctx.Get());
			g_last_gpu_ms = r.timer().average_ms();
		}
		instances = r.instance_count();
		blur = r.blur_length();
	}
	{
		std::lock_guard<std::mutex> lock(g_info_mutex);
		info.instances = instances;
		if (info.path != path) {
			info.path = path;
			FINFO(L"%ls 合成の方式: %ls", label, path);
		}
		if (diag && it.log_camera.value) update_camera_info(video, info);
		if (measure && ++info.frames % 60 == 0) FINFO(L"GPU時間(平均): %.3f ms (%dx%d 品質 %ls 四角形 %zu個 ぶれ %.1f px)", g_last_gpu_ms.load(), w, h, settings.finish.quality == Quality::Light ? L"軽い" : L"標準", instances, blur);
	}
	if (needs_snapshot(settings)) remember_lights(video, lights);
	if (video->anchor) set_anchors<Items>(video->anchor, settings, lights, plane);
	return true;
}

FILTER_PLUGIN_TABLE g_object_table = {
	FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_INPUT,
	FLARE_OBJECT_NAME,
	FLARE_LABEL,
	L"レンズフレア(メディアオブジェクト) " FLARE_VERSION_WSTR,
	g_object_items.items,
	proc_video<&g_object_items>,
	nullptr,
};

FILTER_PLUGIN_TABLE g_filter_table = {
	FILTER_PLUGIN_TABLE::FLAG_VIDEO | FILTER_PLUGIN_TABLE::FLAG_FILTER,
	FLARE_FILTER_NAME,
	FLARE_LABEL,
	L"レンズフレア(フィルタ効果) " FLARE_VERSION_WSTR,
	g_filter_items.items,
	proc_video<&g_filter_items>,
	nullptr,
};

} // namespace

FrameParams make_frame(const FlareSettings& s, int width, int height, int out_width, int out_height, float zoom) {
	FrameParams f;
	const float cx = out_width * 0.5f, cy = out_height * 0.5f;
	f.light[0] = cx + static_cast<float>(s.light_x) * zoom;
	f.light[1] = cy + static_cast<float>(s.light_y) * zoom;
	f.center[0] = cx + static_cast<float>(s.center_x) * zoom;
	f.center[1] = cy + static_cast<float>(s.center_y) * zoom;
	if (s.lights) {
		f.lights = s.lights;
		for (LightSource& l : *f.lights) {
			l.x = cx + l.x * zoom;
			l.y = cy + l.y * zoom;
		}
	}
	const bool chain = s.rhythm.params.kind != RhythmKind::None && s.rhythm.params.chain;
	if (!f.lights && (chain || s.flicker.kind != FlickerKind::None)) {
		// 光源ごとに明るさを変えるので、1つでも一覧にする
		LightSource l;
		l.x = f.light[0];
		l.y = f.light[1];
		f.lights = { l };
	}
	if (s.flicker.kind != FlickerKind::None) {
		const float unit = static_cast<float>(std::max(std::min(width, height), 1)) * zoom;
		for (LightSource& l : *f.lights) {
			// 明るい部分から作った光源は、番号がフレームごとに入れ替わるので、位置で動きを変える
			const bool spots = s.source.kind == LightKind::Spots;
			const float dark = 1 - flicker_level(s.flicker, s.time, spots ? 0 : l.id, spots ? (l.x + l.y * 1.7f) / unit * 13 : 0);
			l.brightness *= 1 - dark * std::clamp(s.flicker.amount, 0.0f, 1.0f);
			l.scale *= 1 - dark * std::clamp(s.flicker.size, 0.0f, 1.0f);
		}
	}
	if (chain) {
		// 順番に光らせる: 番の来ていない光源を暗く(小さく)する
		const BeatPosition at = beat_at(s.rhythm.sections, s.scene_start + s.time, s.frame_time, s.rhythm.params.step, s.rhythm.params.shift);
		const int count = static_cast<int>(f.lights->size());
		const auto gain = [](float amount, float level) { return amount > 1 ? amount * level : std::max(1 - std::fabs(amount) * (amount < 0 ? level : 1 - level), 0.0f); };
		for (int i = 0; i < count; i++) {
			LightSource& l = (*f.lights)[static_cast<size_t>(i)];
			const float level = chain_level(s.rhythm.params, at, i, count);
			l.brightness *= gain(s.rhythm.to.brightness, level);
			l.scale *= gain(s.rhythm.to.scale, level);
		}
	}
	f.entrance = { s.enter, s.leave, entrance_time(s.enter, s.leave, s.time + s.shift, s.time_total, s.frame_time) };
	f.twinkle = static_cast<float>(s.twinkle / 100.0);
	f.twinkle_phase = s.time * s.twinkle_speed;
	f.unit = static_cast<float>(std::min(width, height)) * zoom;
	f.brightness = static_cast<float>(s.brightness / 100.0);
	f.scale = static_cast<float>(s.scale / 100.0);
	f.rotation = static_cast<float>(s.rotation);
	f.evolution = static_cast<float>((s.evolution + s.evolution_speed * s.time) / 100.0);
	f.time = s.time;
	f.tint = s.tint;
	f.colorize = s.colorize;
	return f;
}

bool check_json(const std::string& json) {
	FlareDef def;
	const LoadReport r = load_flare(json, &def);
	log_report(r, def.elements.size());
	return r.ok;
}

void log_render_info() {
	log_device_info(host_device(), L"本体のデバイス");
	{
		std::lock_guard<std::mutex> lock(g_registry_mutex);
		for (const auto& e : g_registry) {
			ComPtr<IUnknown> a, b;
			e->device.As(&a);
			if (ID3D11Device* hd = host_device()) hd->QueryInterface(IID_PPV_ARGS(&b));
			FINFO(L"描画デバイス: 本体と%ls%ls", a.Get() == b.Get() ? L"同じ" : L"別", e->failed ? L"(初期化に失敗)" : L"");
		}
	}
	std::lock_guard<std::mutex> lock(g_info_mutex);
	for (const RenderInfo* i : { &g_object_info, &g_filter_info }) {
		const wchar_t* label = i == &g_object_info ? L"メディアオブジェクト" : L"フィルタ効果";
		if (i->texture.empty()) FINFO(L"%ls: まだ描いていません", label);
		else FINFO(L"%ls: 画像 %ls / 合成の方式 %ls / 四角形 %zu個", label, i->texture.c_str(), i->path.c_str(), i->instances);
	}
}

void register_filters(HOST_APP_TABLE* host) {
	g_object_defaults = take_defaults(g_object_items);
	g_filter_defaults = take_defaults(g_filter_items);
	host->register_filter_plugin(&g_object_table);
	host->register_filter_plugin(&g_filter_table);
	FINFO(L"登録しました: メディアオブジェクト「%ls」/ フィルタ効果「%ls」(ラベル「%ls」)", FLARE_OBJECT_NAME, FLARE_FILTER_NAME, FLARE_LABEL);
}

void release_filters() {
	std::lock_guard<std::mutex> lock(g_registry_mutex);
	g_registry.clear();
}

double filter_gpu_ms() { return g_last_gpu_ms.load(); }

} // namespace flare::host
