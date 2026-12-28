#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <filter2.h>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "browser.h"
#include "graphics.h"
#include "load_panel.h"
#include "widgets.h"
#include "../editor/document.h"
#include "../host/host.h"

namespace flare::ui {

// 編集ウィンドウの中身。左にプレビューと一覧、右に重ね順と項目を置く
class Editor {
public:
	bool init(const Graphics& gfx, HWND hwnd, HINSTANCE inst, UINT background_message);
	void release();

	// ImGui の NewFrame と Render の間で呼ぶ
	void draw(float width, float height);
	// 描画が終わったあとに呼ぶ。ダイアログを開く・タイムラインへ書くなど、描画の途中でできないこと
	void run_deferred();
	// しばらく描き続ける必要があるか(再生中・見本の画像を作っている途中・重さを測っている途中)
	bool animating() const { return playing_ || thumbs_.pending() || browser_.animating() || load_.running(); }

	// 選択中のオブジェクトの値を読み直す。frame_changed は再生位置・選択・シーンが変わったとき
	// 操作の途中なら何もせず false(あとでもう一度呼ぶ)
	bool sync(bool frame_changed);
	// 書き込めなかった分をもう一度試す
	void retry();
	void on_background(bool ok);
	void add_log(const std::wstring& line);

private:
	enum class Background : int { Black, Image, Frame };
	enum class Watch : int { Free, Enter, Leave }; // ▶ で見る所: 今の位置から・登場・退場

	//--- 画面 ---
	void toolbar();
	void preview_panel();
	void browser_panel();
	void stack_panel();
	void stack_rows();
	void property_panel();
	void global_properties();
	void element_properties(Element& e);
	void variation_popup();
	void shortcuts();
	bool splitter(const char* id, bool vertical, float* ratio, float total);
	void name_input(const char* id, float width);
	void begin_rename(int index, bool group);
	// 値を変えた。マウスを離すなど操作が終わったところで履歴に積む
	void changed(const std::string& label) { dirty_ = label; }

	//--- 一覧 ---
	void browser_action(const BrowserAction& a);
	void stop_trial();
	// プレビューに出すもの: 試し見・覚えたフレア・編集中のフレアの順
	const FlareDef& shown_flare() const;

	//--- 操作 ---
	void defer(std::function<void()> f) { deferred_.push_back(std::move(f)); }
	void write_back(bool force);
	void load_json(const std::string& json, const std::string& label);
	void open_file(bool append);
	void save_file(const FlareDef& def);
	void choose_media(bool new_element);
	void choose_background();
	void refresh_background();
	void copy_selected();
	void paste();
	void drag_to_timeline(const std::string& json);
	Point3 focused_point(int point) const; // 「3D座標」の光源の、項目の値
	void set_point(int point, double x, double y, bool done);
	// プレビューの上の、使っているつまみの並び
	void knob_bar(const FlareDef& flare);
	bool knob_slider(int knob, float width);
	void knob_properties(FlareDef& def);
	void source_properties();
	void occlusion_properties();
	void flicker_properties();
	void rhythm_properties();
	void sound_properties();
	void entrance_properties(bool leaving);
	void motion_properties();
	void shaft_properties();
	void surface_properties();
	void entrance_curve(const EntranceParams& p, bool leaving);
	void response_rows(Response* to, const wchar_t* brightness, const wchar_t* scale, const wchar_t* const (&knobs)[4]);
	void trigger_overlay(const Element& e, ImVec2 a, ImVec2 b, ImVec2 light, ImVec2 center, float unit);
	// オブジェクトの設定項目の1行。変えたら、画面を描き終わってから本体に書く
	void item_label(const char* label);
	void item_note(const char* text);
	int item_select(const char* label, const wchar_t* name, const FILTER_ITEM_SELECT::ITEM* list, int now);
	bool item_track(const char* label, const wchar_t* name, double* value, double min, double max, const char* format, const char* zero = nullptr);
	bool item_percent(const char* label, const wchar_t* name, float* value, float max = 1, const char* zero = nullptr);
	bool item_check(const char* label, const wchar_t* name, bool* value);
	bool item_layer(const char* label, const wchar_t* name, int* layer, const char* automatic);
	// レイヤーの一覧を開く。選んだら番号(1 から)、選ばなければ -1
	int layer_choices(int now);
	std::string layer_label(int layer) const;
	View make_view(const FlareDef& flare);
	void play(Watch what);
	// ▶ で動かしているときの、オブジェクトの先頭からの秒
	double play_moment() const;

	Graphics gfx_;
	HWND hwnd_ = nullptr;
	HINSTANCE inst_ = nullptr;
	UINT background_message_ = 0;
	Canvas canvas_;
	Thumbnails thumbs_;
	Popout popout_;
	Browser browser_;
	LoadPanel load_;

	editor::Document doc_;
	uint64_t seen_revision_ = 0;
	std::string dirty_;
	std::vector<std::function<void()>> deferred_;

	//--- 選択中のオブジェクト ---
	bool linked_ = false;
	host::FocusValues focus_;
	bool auto_apply_ = true;
	bool pending_write_ = false;
	std::string host_json_;   // オブジェクトに入っている内容(最後に読んだか書いたもの)
	std::map<int64_t, editor::Document> documents_; // オブジェクトごとの履歴
	FlareDef free_flare_;                           // どれも選んでいないときに編集していたフレア
	bool has_free_flare_ = false;

	//--- プレビュー ---
	Background background_ = Background::Black;
	host::Picture picture_;
	uint64_t picture_version_ = 1;
	bool background_wanted_ = false; // 取っている途中に、もう一度頼まれた
	bool playing_ = false;
	double play_time_ = 0;
	Watch watch_ = Watch::Free;
	int drag_point_ = -1;  // 動かしている点(host::FocusPoint)。無ければ -1
	std::vector<host::LayerEntry> layers_; // 光源を付ける相手・隠すもの・画像にするオブジェクトの候補
	bool show_trigger_ = true;             // トリガーの範囲をプレビューに出す
	FlareDef trial_;       // 試し見しているプリセット
	bool trying_ = false;
	uint64_t trial_revision_ = 0;
	int trial_current_ = 0;
	FlareDef compare_;
	bool has_compare_ = false, show_compare_ = false;

	//--- 画面の状態 ---
	float split_main_ = 0.58f, split_left_ = 0.55f, split_right_ = 0.40f;
	PropertyClipboard clip_;
	int gradient_stop_ = 0;
	int rename_index_ = -2;
	bool rename_group_ = false, rename_focus_ = false;
	char rename_text_[256] = {};
	std::set<std::string> closed_groups_;
	bool dragging_rows_ = false;
	std::string dragging_out_, dragging_id_; // タイムラインへ運んでいるデータと、元のプリセット
	float variation_amount_ = 0.4f;
	uint32_t variation_seed_ = 1;
	std::deque<std::string> log_;
	bool log_scroll_ = false;
};

} // namespace flare::ui
