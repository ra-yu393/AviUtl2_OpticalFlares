#include "theme.h"
#include "../core/log.h"
#include "../host/host.h"

#include <string>

namespace flare::ui {

Theme g_theme;

ImVec4 color(COLORREF c, float alpha) {
	return { GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, alpha };
}
ImU32 color32(COLORREF c, float alpha) { return ImGui::ColorConvertFloat4ToU32(color(c, alpha)); }

COLORREF mix(COLORREF a, COLORREF b, float t) {
	const auto m = [t](int x, int y) { return static_cast<int>(static_cast<float>(x) + static_cast<float>(y - x) * t + 0.5f); };
	return RGB(m(GetRValue(a), GetRValue(b)), m(GetGValue(a), GetGValue(b)), m(GetBValue(a), GetBValue(b)));
}

void apply_theme(float dpi) {
	Theme& t = g_theme;
	t = Theme{};
	t.background = host::config_color("Background", t.background);
	t.text = host::config_color("Text", t.text);
	t.text_dim = host::config_color("TextDisable", t.text_dim);
	t.button = host::config_color("ButtonBody", t.button);
	t.button_hover = host::config_color("ButtonBodyHover", t.button_hover);
	t.button_press = host::config_color("ButtonBodyPress", t.button_press);
	t.separator = host::config_color("WindowSeparator", t.separator);

	const COLORREF panel = mix(t.background, t.text, 0.03f), frame = mix(t.background, t.text, 0.09f);
	ImGuiStyle s;
	s.FontSizeBase = t.font;
	s.WindowPadding = { t.padding, t.padding };
	s.FramePadding = { t.gap, 3 };
	s.ItemSpacing = { t.gap, t.gap };
	s.ItemInnerSpacing = { 4, 4 };
	s.ScrollbarSize = 12;
	s.WindowRounding = 0;
	s.ChildRounding = s.FrameRounding = s.PopupRounding = s.GrabRounding = s.TabRounding = t.rounding;
	s.WindowBorderSize = 0;
	s.ChildBorderSize = 0;
	s.PopupBorderSize = 1;
	s.DisabledAlpha = 0.45f;

	ImVec4* c = s.Colors;
	c[ImGuiCol_Text] = color(t.text);
	c[ImGuiCol_TextDisabled] = color(t.text_dim);
	c[ImGuiCol_WindowBg] = color(t.background);
	c[ImGuiCol_ChildBg] = color(panel);
	c[ImGuiCol_PopupBg] = color(mix(t.background, t.text, 0.06f));
	c[ImGuiCol_Border] = color(mix(t.background, t.text, 0.22f));
	c[ImGuiCol_FrameBg] = color(frame);
	c[ImGuiCol_FrameBgHovered] = color(mix(frame, t.text, 0.07f));
	c[ImGuiCol_FrameBgActive] = color(mix(frame, t.text, 0.12f));
	c[ImGuiCol_Button] = color(t.button);
	c[ImGuiCol_ButtonHovered] = color(t.button_hover);
	c[ImGuiCol_ButtonActive] = color(t.button_press);
	c[ImGuiCol_Header] = color(t.accent, 0.22f);
	c[ImGuiCol_HeaderHovered] = color(t.text, 0.10f);
	c[ImGuiCol_HeaderActive] = color(t.accent, 0.30f);
	c[ImGuiCol_Separator] = color(t.separator);
	c[ImGuiCol_SeparatorHovered] = c[ImGuiCol_SeparatorActive] = color(t.accent, 0.6f);
	c[ImGuiCol_CheckMark] = c[ImGuiCol_PlotHistogram] = color(t.accent);
	c[ImGuiCol_SliderGrab] = color(t.accent, 0.75f);
	c[ImGuiCol_SliderGrabActive] = color(t.accent);
	c[ImGuiCol_ScrollbarBg] = color(t.background, 0.0f);
	c[ImGuiCol_ScrollbarGrab] = color(t.button);
	c[ImGuiCol_ScrollbarGrabHovered] = color(t.button_hover);
	c[ImGuiCol_ScrollbarGrabActive] = color(t.button_press);
	c[ImGuiCol_Tab] = color(panel);
	c[ImGuiCol_TabHovered] = color(t.button_hover);
	c[ImGuiCol_TabSelected] = color(t.button);
	c[ImGuiCol_TabSelectedOverline] = color(t.accent);
	c[ImGuiCol_TextSelectedBg] = color(t.accent, 0.35f);
	c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] = c[ImGuiCol_TitleBgCollapsed] = color(t.button);
	c[ImGuiCol_ModalWindowDimBg] = { 0, 0, 0, 0.5f };
	c[ImGuiCol_NavCursor] = color(t.accent, 0.8f);

	s.ScaleAllSizes(dpi);
	s.FontScaleDpi = dpi;
	ImGui::GetStyle() = s;
	for (float* v : { &t.padding, &t.gap, &t.rounding, &t.splitter, &t.thumb_w, &t.thumb_h, &t.row_h, &t.category_w, &t.handle, &t.knob_w, &t.gradient_h, &t.min_panel_w, &t.min_panel_h }) *v *= dpi;
}

void load_font() {
	wchar_t windows[MAX_PATH] = L"";
	GetWindowsDirectoryW(windows, MAX_PATH);
	// YuGothM.ttc の2番目が Yu Gothic UI
	struct Candidate { const wchar_t* file; ImU32 index; };
	for (const Candidate& f : { Candidate{ L"YuGothM.ttc", 1 }, Candidate{ L"meiryo.ttc", 2 }, Candidate{ L"msgothic.ttc", 1 } }) {
		const std::wstring path = std::wstring(windows) + L"\\Fonts\\" + f.file;
		if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) continue;
		ImFontConfig config;
		config.FontNo = f.index;
		if (ImGui::GetIO().Fonts->AddFontFromFileTTF(wide_to_utf8(path.c_str()).c_str(), 0.0f, &config)) return;
	}
	FWARN(L"日本語のフォントが見つかりません。文字が正しく出ない可能性があります");
	ImGui::GetIO().Fonts->AddFontDefault();
}

} // namespace flare::ui
