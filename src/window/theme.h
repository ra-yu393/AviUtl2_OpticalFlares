#pragma once
#include <windows.h>
#include <imgui.h>

// 色・余白・文字の大きさはここにまとめる(ほかのファイルに直接数値を書かない)
namespace flare::ui {

struct Theme {
	// 色は本体の style.conf から取る。取れなければこの値を使う
	COLORREF background = RGB(0x1c, 0x1d, 0x20); // 窓の地の色
	COLORREF text = RGB(0xe6, 0xe6, 0xe6);
	COLORREF text_dim = RGB(0x8a, 0x8c, 0x93);
	COLORREF button = RGB(0x2e, 0x30, 0x36);
	COLORREF button_hover = RGB(0x40, 0x43, 0x4b);
	COLORREF button_press = RGB(0x52, 0x56, 0x60);
	COLORREF separator = RGB(0x10, 0x10, 0x12);
	// 自分で決める色
	COLORREF accent = RGB(0xff, 0xb0, 0x4a);     // 選択・光源
	COLORREF warn = RGB(0xff, 0x8a, 0x6a);
	COLORREF trigger = RGB(0xff, 0x48, 0x48);    // トリガーの印と範囲

	// 大きさ(96dpi 基準)
	float font = 16;
	float padding = 8;
	float gap = 6;
	float rounding = 4;
	float splitter = 5;
	float thumb_w = 128, thumb_h = 72;   // 要素と見本の一覧
	float row_h = 30;                    // 重ね順の1行
	float label_ratio = 0.40f;           // 項目名の幅の割合
	float category_w = 132;              // プリセットの分類の列
	float knob_w = 110;                  // プレビューの上のつまみの幅
	float handle = 7;                    // プレビューのつまみの半径
	float gradient_h = 22;
	float curve_rows = 2.5f;             // 登場と退場のグラフの高さ(項目の行の数)
	float lens_rows = 5;                 // レンズの断面図の高さ(項目の行の数)
	float trigger_cell = 12;             // トリガーの範囲を塗る升目
	float min_panel_w = 220, min_panel_h = 90;
};
extern Theme g_theme;

ImVec4 color(COLORREF c, float alpha = 1.0f);
ImU32 color32(COLORREF c, float alpha = 1.0f);
// 2つの色を混ぜる(t=1 で b)
COLORREF mix(COLORREF a, COLORREF b, float t);

// 本体の設定を読んで、ImGui の見た目に反映する
void apply_theme(float dpi);
// 日本語のフォントを読む
void load_font();

} // namespace flare::ui
