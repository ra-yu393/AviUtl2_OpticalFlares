#pragma once
#include <windows.h>
#include <d3d11.h>
#include <algorithm>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../flare/animate.h"
#include "../flare/camera.h"
#include "../flare/entrance.h"
#include "../flare/react.h"
#include "../flare/sound.h"
#include "../gpu/flare_renderer.h"

struct CACHE_HANDLE;
struct CONFIG_HANDLE;
struct FILTER_PROC_VIDEO;
struct HOST_APP_TABLE;
struct EDIT_HANDLE;
struct EDIT_SECTION;
typedef void* OBJECT_HANDLE;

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

// 光源の決め方。値は items.h の kSourceList と同じ
enum class LightKind : int { Point = 0, Object, Spots, Outline, Space };
struct LightOptions {
	LightKind kind = LightKind::Point;
	int only = 0;            // 1 から数えた番号の光源だけを描く。0 ならすべて
	int extra_count = 0;     // 座標のときに足す光源
	struct Extra { double x = 0, y = 0, z = 0, brightness = 100; } extra[5];
	double facing_x = 0, facing_y = 0; // 3D座標の光の向き(度)。0 で手前
	int layer = 0;           // 1 から数えたレイヤー。0 なら自動
	double offset_x = 0, offset_y = 0;
	double delay = 0, smooth = 0; // 秒
	double object_size = 0;  // 0〜100
	bool object_alpha = true;
	SpotParams spots;
	bool outline_alpha = true;
	OutlineParams outline;
	int resolution = 128;
	EdgeParams edge;
	DepthParams depth;
};

// 光源をものの後ろに隠す。値は items.h の kOcclusionList と同じ
enum class OcclusionKind : int { None = 0, Alpha, Bright, Dark };
struct OccluderOptions {
	OcclusionKind kind = OcclusionKind::Alpha;
	int layer = 0;                       // 1 から数えたレイヤー。0 なら自動
	float threshold = 0.5f, soft = 0.2f; // 明るい所・暗い所の分かれ目
};
struct OcclusionOptions {
	OccluderOptions first{ OcclusionKind::None, 0, 0.5f, 0.2f }; // 1つめ。None なら、全体を使わない
	int extra_count = 0;
	std::array<OccluderOptions, 5> extra;                        // 2つめから後
	float radius = 0.03f;  // 光源の半径。1 = 画面の短い辺
	float strength = 1;    // 0〜1。隠れたときの弱め方
	float shrink = 0;      // 0〜1。隠れたときの縮め方
	bool depth = true;     // 3D の光源は、手前にあるものだけに隠れる
	bool used() const { return first.kind != OcclusionKind::None; }
	int count() const { return used() ? 1 + std::clamp(extra_count, 0, static_cast<int>(extra.size())) : 0; }
	const OccluderOptions& at(int i) const { return i == 0 ? first : extra[static_cast<size_t>(i - 1)]; }
};

// 曲のテンポに合わせて動かす
struct RhythmOptions {
	RhythmParams params;
	double bpm = 0;                      // 0 ならタイムラインのグリッド(BPM)に合わせる
	Response to;
	std::vector<TempoSection> sections;  // 決まったテンポ
};
// 音の大きさに合わせて動かす。値は items.h の kSoundList と同じ
enum class SoundFrom : int { None = 0, Timeline, File };
struct SoundOptions {
	SoundFrom from = SoundFrom::None;
	int layer = 0;                       // 1 から数えたレイヤー。0 なら自動
	std::string file;                    // UTF-8
	SoundParams params;
	Response to;
	std::vector<SoundClip> clips;        // 決まった音声。空なら、鳴っているものが無い
};

// オブジェクトの項目の値(位置はシーンのピクセル、中心からのずれ)
struct FlareSettings {
	double light_x = -300, light_y = -200, light_z = 0; // light_z は種類が「3D座標」のときだけ使う
	double center_x = 0, center_y = 0;
	double brightness = 100, scale = 100, rotation = 0;
	std::array<float, 3> tint{ 1, 1, 1 };
	bool colorize = false;
	double evolution = 0, evolution_speed = 0; // 100 で模様が1回入れ替わる。速さは1秒あたり
	double time = 0;                           // オブジェクトの先頭からの秒
	double time_total = 0;                     // オブジェクトの長さの秒。0 なら分からない
	double scene_start = 0;                    // シーンの先頭から、オブジェクトの先頭までの秒
	double frame_time = 1 / 60.0;              // 1フレームの秒
	double shutter = 0;                        // シャッター角度(度)。0 ならモーションブラーなし
	double shift = 0;                          // モーションブラーで、登場・退場と光源の動きだけを前後させる秒
	FinishParams finish;
	LightOptions source;
	OcclusionOptions occlusion;
	ShaftParams shafts;                        // 光の筋
	SurfaceParams surface;                     // 照り返し
	int shaft_layer = 0, surface_layer = 0;    // 光の筋と照り返しに使う絵。1 から数えたレイヤー。0 なら自動
	FlickerParams flicker;
	RhythmOptions rhythm;
	SoundOptions sound;
	EntranceParams enter, leave;               // 登場と退場
	std::array<float, 2> light_shift{ 0, 0 };  // 登場と退場で光源を動かす量(ピクセル)。reacted が決める
	KnobValues knobs{};                        // つまみ A〜D。1 = 項目で 100
	double twinkle = 0, twinkle_speed = 3;     // きらめきの量(0〜100)と、1秒あたりに変わる回数
	std::optional<std::vector<LightSource>> lights; // 決まった光源(中心からのずれ)。無ければ light_x, light_y の1つ
};
// 曲と音、登場と退場に合わせて、明るさ・大きさ・つまみなどを変えた値。描く前に一度だけ通す
FlareSettings reacted(FlareSettings settings);
// width x height の画像に描くときの値。zoom は縮小プレビュー用の倍率
FrameParams make_frame(const FlareSettings& s, int width, int height, int out_width, int out_height, float zoom);

//--- 曲と音(audio.cpp) ---
// シーンの秒で now に使うテンポと音声を、タイムラインから探して settings に入れる。
// ahead は、now より先の何秒分の音声まで探すか
void find_tempo_and_sound(EDIT_SECTION* edit, FlareSettings* settings, double now, double ahead);
// 今の音の大きさ(dB)と反応 0〜1。編集ウィンドウに出す
struct SoundMeter { float db = Loudness::kSilence, level = 0; };
SoundMeter measure_sound(const FlareSettings& settings);
// object の長さの間に鳴る音に合わせて、「反応の始まり」と「反応の最大」を書く
bool fit_sound_items(EDIT_SECTION* edit, OBJECT_HANDLE object, LPCWSTR effect);
bool fit_focus_sound();
// 音のファイルを本体のキャッシュから読む(media_cache.cpp)
SoundReader* sound_reader();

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

//--- 自動で決まった光源(描画のたびに更新する) ---
struct LightSnapshot {
	int width = 0, height = 0;
	std::vector<LightSource> lights;
	std::array<float, 2> shift{ 0, 0 }; // lights に入っている、登場と退場で動いた分
	Transform2D offset;      // 「ずれ」の値から位置への変換(1つめの光源)
	bool has_offset = false;
	bool found = true;       // 対象のオブジェクトや画像があったか
	enum class View { Plain, Camera, Edit } view = View::Plain; // 標準の視点・カメラ制御・編集用の視点
	Camera camera;
	Transform2D to_image;    // 画面の位置から、フレアを描く画像の中の位置への変換
	std::vector<Point3> points; // 3D での光源の位置(2D の光源なら空)。「描く光源」で選ぶ前の並び
	std::vector<float> hidden;  // 光源ごとの隠れ具合 0〜1(調べていなければ空)。並びは points と同じ
	std::vector<LightSource> open; // ものに隠れた分を弱めていない光源(光の筋と照り返しで使う)
	bool shaft_picture = true, surface_picture = true; // 光の筋・照り返しに使う絵があったか
	std::vector<bool> occluders; // 隠すものごとに、オブジェクトや画像があったか(調べていなければ空)
};
// 光源の決め方や隠れ具合が、描いてみないと決まらないか(描いたときの LightSnapshot を編集ウィンドウで使うか)
inline bool needs_snapshot(const FlareSettings& s) { return s.source.kind != LightKind::Point || s.occlusion.used() || s.shafts.kind != ShaftKind::None || s.surface.kind != SurfaceKind::None; }
// 種類が「座標」「3D座標」のときの光源を決めて settings.lights に入れる。カメラは最後に描いたときのもの
void place_points(FlareSettings* settings, const LightSnapshot& last, int width, int height);
// 「3D座標」の光源の点(PointLight か PointExtra + n)の、画像の中の位置。カメラより後ろなら false
bool locate_point(const FlareSettings& settings, const LightSnapshot& last, int point, float* x, float* y);
// 画像の中の位置へ、奥行きを変えずに動かす
void move_point(FlareSettings* settings, const LightSnapshot& last, int point, float x, float y);

// 選択中のオブジェクトのフレアの値
struct FocusValues {
	bool valid = false;
	bool is_object = false; // メディアオブジェクト(true)/フィルタ効果(false)
	int layer = -1;
	int64_t object = 0;     // オブジェクトID
	int scene_w = 1920, scene_h = 1080;
	FlareSettings settings;
	LightSnapshot snapshot; // 種類が「座標」以外のとき、最後に描いたときの光源とカメラ
	bool has_snapshot = false;
	std::string json;
};
bool read_focus_values(FocusValues* out);
// 項目の値のうち、リズム・音・登場・退場の分。track と text は、項目の名前から値を読む関数
void read_reaction(FlareSettings* settings, const std::function<void(const wchar_t*, double*)>& track, const std::function<std::string(const wchar_t*)>& text);
// プレビューの上で動かせる点。Extra + n は足した光源の n 番目
enum FocusPoint : int { PointLight = 0, PointCenter, PointOffset, PointExtra };
// z は「3D座標」の光源だけ
bool write_focus_point(int point, double x, double y, const double* z = nullptr);
// 項目に値を書く。fallback は、リスト選択を名前で書けなかったときの番号
bool write_focus_item(const wchar_t* name, const std::string& value, const std::string& fallback);
// トラックバーの項目に値を書く。移動が付いていたら書かない
bool write_focus_track(const wchar_t* name, double value);
// 今のフレームで、各レイヤーにあるオブジェクト(選択中のフレア自身を除く)
struct LayerEntry { int layer = 0; std::string name; };
std::vector<LayerEntry> list_layers();

// ほかのオブジェクトの絵の写し(要素の画像に使っているもの)。選択中のフレアが描かれるたびに取り直す
bool wants_object_picture(int64_t object);
void remember_object_picture(const std::string& file, const MediaFrame& frame);
// watch_lights で頼まれた窓に、描き直すように伝える
void notify_drawn();

// 最後に描いたときの光源。まだ描いていなければ false
bool last_lights(int64_t object, LightSnapshot* out);
// 光源が変わったら notify に message を送る(wParam は 0)。描画のスレッドから呼ばれる
void watch_lights(HWND notify, UINT message);

} // namespace flare::host
