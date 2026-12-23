#pragma once
#include <imgui.h>
#include <map>
#include <string>
#include <vector>

#include "../flare/model.h"

// 編集ウィンドウの部品
namespace flare::ui {

// 項目をつまみにつなぐときの相手
struct RowLinks {
	std::vector<KnobLink>* links = nullptr;
	FlareDef* def = nullptr; // つまみの名前と、ほかの使いみち
	std::string owner;       // 要素の名前。つまみに名前が無いときに使う
};

// 項目の1行。数値・オン/オフ・選択肢・色のどれか1つ
struct Row {
	std::string key;   // コピーと貼り付けで対応を取る名前
	std::string label;
	float* number = nullptr;
	bool* check = nullptr;
	int* choice = nullptr;           // min〜max の番号
	const char* choices = nullptr;   // 選択肢の名前("\0" 区切り、最後は "\0\0")
	float* rgb = nullptr;            // sRGB の値3つ
	float def = 0, min = 0, max = 1; // check は def だけ使う(0/1)。色の def は 0xrrggbb
	bool hidden = false;             // 描かない(まとめてコピー・貼り付けには含める)
	bool integer = false;
	const char* unit = "";
	const RowLinks* links = nullptr; // つまみにつなげる項目だけ
};

// 項目名を右クリックしたときのコピーと貼り付け
struct PropertyClipboard {
	bool has_value = false;
	float value = 0;
	std::string section;                 // コピーしたまとまりの名前
	std::map<std::string, float> values;
	std::vector<ColorStop> gradient;
};

// 項目名と入力欄を描く。値が変わったら true
bool draw_row(const Row& row, PropertyClipboard* clip);
// つまみの呼び方(「A 輪の大きさ」)
std::string knob_label(const FlareDef& def, int knob);
// つなぎを外す。使わなくなったつまみは名前も消す
void unlink_knob(FlareDef* def, std::vector<KnobLink>* links, const std::string& item);
// まとまりの見出し。開いていれば true
bool plain_header(const char* label, bool default_open);
// 項目のまとまりの見出し。右クリックで、まとめてコピー・貼り付け・初期値に戻す。開いていれば true
// gradient は色のまとまりだけ。値が変わったら changed が true
bool section_header(const char* label, bool default_open, std::vector<Row>& rows, std::vector<ColorStop>* gradient, PropertyClipboard* clip, bool* changed);
// 1〜4色のグラデーション。selected は選んでいる色の番号
bool gradient_editor(std::vector<ColorStop>* stops, int* selected);

//--- 絵のボタン(文字の無いフォントでも出るように、線で描く) ---
enum class Icon { Eye, Solo, Lock, Play, Stop, Reset, Arrow, Star, Flag, Knob, Close };
bool icon_button(const char* id, Icon icon, bool on, const char* tip, float size);
void draw_icon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 color, bool on);

// マウスを載せたときの説明
void tooltip(const char* text);
// 次の部品が右端に収まるなら同じ行に置く
void same_line_if_fits(float width);
float button_width(const char* label);

} // namespace flare::ui
