#pragma once
#include <windows.h>
#include <d3d11.h>
#include <string>
#include <vector>

#include "../gpu/flare_renderer.h"

struct CACHE_HANDLE;
struct CONFIG_HANDLE;
struct FILTER_PROC_VIDEO;
struct HOST_APP_TABLE;
struct EDIT_HANDLE;
struct EDIT_SECTION;

namespace flare::host {

extern EDIT_HANDLE* g_edit;
extern DWORD g_host_version;

// 本体のD3D11デバイス(EDIT_HANDLE::get_direct3d_device)。参照は増やさない
ID3D11Device* host_device();
// D3Dの情報をログに出す(機能レベル・アダプター名など)
void log_device_info(ID3D11Device* device, const wchar_t* label);
// 最後に描いたときの情報(画像のフォーマット・合成の方式・四角形の数など)をログに出す
void log_render_info();

// 画像・動画の要素の読み込み元(本体のキャッシュ)。ハンドルは InitializeCache で受け取る
void set_cache_handle(CACHE_HANDLE* handle);
MediaSource* media_source();

// 本体の設定(style.conf)。無い色は fallback を返す
void set_config_handle(CONFIG_HANDLE* handle);
COLORREF config_color(const char* key, COLORREF fallback);
// プリセットなどを置くフォルダー(UTF-8)。本体のデータのフォルダーの中
std::string data_folder();
// ファイルをごみ箱へ移す
bool move_to_trash(const std::string& path);
// エクスプローラーで開く
void open_folder(const std::string& path);

// CPU に置いた画像(sRGB の値、不透明)
struct Picture {
	int width = 0, height = 0;
	std::vector<uint8_t> rgba;
};
// 現在のフレームの、フレアより下の絵を取る。object が 0 ならシーン全体の絵。
// できあがったら notify に message を送る(wParam は取れたら 1)。中身は take_background で受け取る
bool request_background(int64_t object, HWND notify, UINT message);
bool take_background(Picture* out);
// フィルタの描画から呼ぶ。頼まれているフレアなら、描く前の絵を写す
void capture_background(FILTER_PROC_VIDEO* video, ID3D11Texture2D* image, bool is_object);
// 画像ファイルを読む
bool load_picture(const std::wstring& file, Picture* out);

// フィルタ(メディアオブジェクト・フィルタ効果)を登録する
void register_filters(HOST_APP_TABLE* host);
// フィルタ側のGPUリソースを捨てる(UninitializePlugin)
void release_filters();
// フィルタ側で最後に測ったGPU時間(ミリ秒、無ければ負)
double filter_gpu_ms();

// オブジェクトの項目の値(位置はシーンのピクセル、中心からのずれ)
struct FlareSettings {
	double light_x = -300, light_y = -200;
	double center_x = 0, center_y = 0;
	double brightness = 100, scale = 100, rotation = 0;
	std::array<float, 3> tint{ 1, 1, 1 };
	bool colorize = false;
	double evolution = 0, evolution_speed = 0; // 100 で模様が1回入れ替わる。速さは1秒あたり
	double time = 0;                           // オブジェクトの先頭からの秒
	FinishParams finish;
};
// width x height の画像に描くときの値。zoom は縮小プレビュー用の倍率
FrameParams make_frame(const FlareSettings& s, int width, int height, int out_width, int out_height, float zoom);

//--- 窓から行う編集(メインスレッドから呼ぶ) ---

// JSON を確かめて、読めなかった項目などをログに出す。読めなければ false
bool check_json(const std::string& json);
// JSON のフレアを、カーソル位置・ドラッグして離した位置に作る
void create_at_cursor(const std::string& json);
void create_at_screen_pos(POINT screen_pos, const std::string& json);
// レイヤー編集の中から(メニュー・ファイルのドロップ)
void create_from_menu(EDIT_SECTION* edit);
void on_file_drop(EDIT_SECTION* edit, LPCWSTR file);
// 選択中のフレアに JSON を入れる。選択中のものが object(オブジェクトID)でなければ何もしない
enum class ApplyResult { Done, Busy, Lost };
ApplyResult apply_to_focus(const std::string& json, int64_t object);
bool read_text_file(const wchar_t* path, std::string* out);
bool write_text_file(const wchar_t* path, const std::string& text);

// 選択中のオブジェクトのフレアの値
struct FocusValues {
	bool valid = false;
	bool is_object = false; // メディアオブジェクト(true)/フィルタ効果(false)
	int layer = -1;
	int64_t object = 0;     // オブジェクトID
	int scene_w = 1920, scene_h = 1080;
	FlareSettings settings;
	std::string json;
};
bool read_focus_values(FocusValues* out);
// 光源の位置(center なら光軸の中心)を書く
bool write_focus_point(bool center, double x, double y);

} // namespace flare::host
