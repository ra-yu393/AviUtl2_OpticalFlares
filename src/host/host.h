#pragma once
#include <windows.h>
#include <d3d11.h>
#include <string>

struct HOST_APP_TABLE;
struct EDIT_HANDLE;
struct CONFIG_HANDLE;
struct EDIT_SECTION;

namespace flare::host {

extern EDIT_HANDLE* g_edit;
extern CONFIG_HANDLE* g_config;
extern DWORD g_host_version;

// 本体のD3D11デバイス(EDIT_HANDLE::get_direct3d_device)。参照は増やさない
ID3D11Device* host_device();

// D3Dの情報をログに出す(機能レベル・アダプター名・マルチスレッド保護など)
void log_device_info(ID3D11Device* device, const wchar_t* label);
// デバイスコンテキストがマルチスレッド保護されているか
bool is_multithread_protected(ID3D11Device* device);
// 2つのデバイスが同じものか(IUnknownで比べる)
bool same_device(ID3D11Device* a, ID3D11Device* b);

// フィルタ(メディアオブジェクト・フィルタ効果)を登録する
void register_filters(HOST_APP_TABLE* host);
// フィルタ側のGPUリソースを捨てる(UninitializePlugin)
void release_filters();
// フィルタ側で最後に測ったGPU時間(ミリ秒、無ければ負)
double filter_gpu_ms();

// 窓から行う編集の試験(どれもメインスレッドから呼ぶ)
namespace tests {
void create_object_at_cursor();
void json_roundtrip();
void data_roundtrip();
void read_track_values();
void enum_effects();
void apply_preset_to_focus();
}

// D&D の試験
bool write_temp_preset(std::wstring* path);
bool write_temp_alias(std::wstring* path);
void create_preset_at_screen_pos(POINT screen_pos);
void on_file_drop(EDIT_SECTION* edit, LPCWSTR file);

// プレビュー用:選択中オブジェクトのフレア値
struct FocusValues {
	bool valid = false;
	bool is_object = false;     // メディアオブジェクト(true)/フィルタ効果(false)
	int layer = -1, frame = -1;
	double light_x = 0, light_y = 0, brightness = 100, scale = 100;
	int scene_w = 1920, scene_h = 1080;
};
bool read_focus_values(FocusValues* out);
bool write_focus_light(double x, double y);

} // namespace flare::host
