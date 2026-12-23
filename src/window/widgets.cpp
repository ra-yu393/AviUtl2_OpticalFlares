#include "widgets.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace flare::ui {

void tooltip(const char* text) {
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
}

float button_width(const char* label) { return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2; }

void same_line_if_fits(float width) {
	const float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
	if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right) ImGui::SameLine();
}

//---------------------------------------------------------------------
// 絵
//---------------------------------------------------------------------
void draw_icon(ImDrawList* dl, Icon icon, ImVec2 c, float size, ImU32 col, bool on) {
	const float r = size * 0.32f, line = std::max(1.0f, size * 0.07f);
	const auto at = [&](float x, float y) { return ImVec2(c.x + x * r, c.y + y * r); };
	switch (icon) {
	case Icon::Eye:
		dl->PathArcTo(at(0, 0.75f), r * 1.35f, 3.93f, 5.50f);
		dl->PathArcTo(at(0, -0.75f), r * 1.35f, 0.79f, 2.36f);
		dl->PathStroke(col, line, ImDrawFlags_Closed);
		if (on) dl->AddCircleFilled(c, r * 0.38f, col);
		else dl->AddLine(at(-0.9f, 0.9f), at(0.9f, -0.9f), col, line);
		break;
	case Icon::Solo:
		if (on) dl->AddCircleFilled(c, r * 0.85f, col);
		else dl->AddCircle(c, r * 0.85f, col, 0, line);
		break;
	case Icon::Lock:
		dl->AddRectFilled(at(-0.75f, -0.05f), at(0.75f, 0.95f), col, r * 0.2f);
		dl->PathArcTo(at(on ? 0.0f : 0.45f, -0.1f), r * 0.5f, 3.1416f, 6.2832f);
		dl->PathStroke(col, line);
		break;
	case Icon::Play:
		dl->AddTriangleFilled(at(-0.7f, -0.95f), at(-0.7f, 0.95f), at(1.0f, 0), col);
		break;
	case Icon::Stop:
		dl->AddRectFilled(at(-0.8f, -0.8f), at(0.8f, 0.8f), col);
		break;
	case Icon::Reset:
		dl->PathArcTo(c, r * 0.8f, -2.2f, 3.0f);
		dl->PathStroke(col, line);
		dl->AddTriangleFilled(at(-1.15f, -0.75f), at(-0.1f, -1.15f), at(-0.25f, -0.15f), col);
		break;
	case Icon::Star: {
		ImVec2 p[10];
		for (int i = 0; i < 10; i++) {
			const float a = static_cast<float>(i) * 0.6283185f - 1.5707963f, d = i % 2 ? 0.45f : 1.1f;
			p[i] = at(std::cos(a) * d, std::sin(a) * d);
		}
		if (on) dl->AddConcavePolyFilled(p, 10, col);
		else dl->AddPolyline(p, 10, col, line, ImDrawFlags_Closed);
		break;
	}
	case Icon::Flag:
		dl->AddLine(at(-0.6f, -1), at(-0.6f, 1.1f), col, line);
		dl->AddTriangleFilled(at(-0.6f, -1), at(0.9f, -0.4f), at(-0.6f, 0.25f), col);
		break;
	case Icon::Knob:
		dl->AddCircle(c, r * 0.9f, col, 0, line);
		dl->AddLine(c, at(0.6f, -0.65f), col, line * 1.5f);
		break;
	case Icon::Close:
		dl->AddLine(at(-0.6f, -0.6f), at(0.6f, 0.6f), col, line);
		dl->AddLine(at(-0.6f, 0.6f), at(0.6f, -0.6f), col, line);
		break;
	case Icon::Arrow:
		if (on) dl->AddTriangleFilled(at(-0.8f, -0.4f), at(0.8f, -0.4f), at(0, 0.7f), col);
		else dl->AddTriangleFilled(at(-0.4f, -0.8f), at(-0.4f, 0.8f), at(0.7f, 0), col);
		break;
	}
}

bool icon_button(const char* id, Icon icon, bool on, const char* tip, float size) {
	const bool pressed = ImGui::InvisibleButton(id, { size, size });
	const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
	ImDrawList* dl = ImGui::GetWindowDrawList();
	if (ImGui::IsItemHovered()) dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_HeaderHovered), g_theme.rounding);
	// 目は「見えている」がふつう、ソロ・ロック・お気に入りは「入っている」ときに目立たせる
	const bool toggle = icon == Icon::Solo || icon == Icon::Lock || icon == Icon::Star, strong = toggle && on;
	const ImU32 col = strong ? color32(g_theme.accent) : toggle || (icon == Icon::Eye && !on) ? color32(g_theme.text_dim, 0.6f) : color32(g_theme.text);
	draw_icon(dl, icon, { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f }, size, ImGui::IsItemHovered() && !strong ? color32(g_theme.text) : col, on);
	if (tip) tooltip(tip);
	return pressed;
}

//---------------------------------------------------------------------
// 項目
//---------------------------------------------------------------------
namespace {

float clean(const Row& r, float v) {
	v = std::clamp(v, r.min, r.max);
	return r.integer ? std::round(v) : v;
}

// 色は 0xrrggbb の数にする(float で正確に表せる)
float pack_color(const float* c) {
	const auto byte = [](float v) { return std::round(std::clamp(v, 0.0f, 1.0f) * 255); };
	return byte(c[0]) * 65536 + byte(c[1]) * 256 + byte(c[2]);
}

float row_value(const Row& r) { return r.check ? (*r.check ? 1.0f : 0.0f) : r.choice ? static_cast<float>(*r.choice) : r.rgb ? pack_color(r.rgb) : *r.number; }

bool set_row(const Row& r, float v) {
	if (r.check) {
		const bool b = v != 0;
		if (*r.check == b) return false;
		*r.check = b;
		return true;
	}
	if (r.choice) {
		const int n = static_cast<int>(std::clamp(std::round(v), r.min, r.max));
		if (*r.choice == n) return false;
		*r.choice = n;
		return true;
	}
	if (r.rgb) {
		const int code = static_cast<int>(std::clamp(v, 0.0f, 16777215.0f));
		if (static_cast<int>(row_value(r)) == code) return false;
		for (int i = 0; i < 3; i++) r.rgb[i] = static_cast<float>((code >> (16 - i * 8)) & 255) / 255.0f;
		return true;
	}
	v = clean(r, v);
	if (*r.number == v) return false;
	*r.number = v;
	return true;
}

// 小さい値の項目は桁を増やす
const char* format_for(const Row& r) {
	if (r.integer) return "%.0f";
	const float step = std::max(std::fabs(r.def), std::fabs(r.min));
	return step > 0 && step < 0.02f ? "%.4f" : r.max > 1000 ? "%.1f" : "%.3f";
}

// 数値の入力欄。変わったら true
bool number_input(const char* id, const Row& row, float* value) {
	float v = *value;
	const std::string format = std::string(format_for(row)) + row.unit;
	bool edited;
	if (row.max - row.min <= 1.0f && !row.integer) {
		edited = ImGui::SliderFloat(id, &v, row.min, row.max, format.c_str(), ImGuiSliderFlags_AlwaysClamp);
	} else {
		// 範囲の広い項目は、今の値に合わせた細かさで動かす(大きい値は速く、小さい値はゆっくり)
		const float speed = row.integer ? 0.15f + std::fabs(v) * 0.005f : std::max(std::fabs(v), std::max(std::fabs(row.def), 0.05f)) * 0.01f;
		edited = ImGui::DragFloat(id, &v, row.max >= 360 && row.def == 0 ? 0.5f : speed, row.min, row.max, format.c_str(), ImGuiSliderFlags_AlwaysClamp);
		if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
	}
	v = clean(row, v);
	if (!edited || *value == v) return false;
	*value = v;
	return true;
}

KnobLink* link_of(const Row& row) {
	if (!row.links) return nullptr;
	for (KnobLink& l : *row.links->links) if (l.item == row.key) return &l;
	return nullptr;
}

// つないだときの、最初の「100 のとき」の値。動きが見えるように、今の値から離す
float first_target(const Row& row) {
	const float v = *row.number;
	float to = row.unit[0] ? v + 90 : std::fabs(v) > 1e-6f ? v * 2 : 0.5f;
	if (clean(row, to) == clean(row, v)) to = std::fabs(v) > 1e-6f ? v * 0.5f : row.max;
	return clean(row, to);
}

bool knob_choices(const Row& row) {
	const RowLinks& to = *row.links;
	KnobLink* link = link_of(row);
	for (int i = 0; i < kKnobs; i++) {
		const std::string text = knob_label(*to.def, i) + (knob_used(*to.def, i) ? "" : "(空き)");
		if (!ImGui::MenuItem(text.c_str(), nullptr, link && link->knob == i) || (link && link->knob == i)) continue;
		const float target = link ? link->to : first_target(row);
		if (link) unlink_knob(to.def, to.links, row.key);
		std::string& name = to.def->knob_names[static_cast<size_t>(i)];
		if (name.empty()) name = to.owner.empty() ? row.label : to.owner + "の" + row.label;
		to.links->push_back({ i, row.key, target });
		return true;
	}
	ImGui::Separator();
	if (!ImGui::MenuItem("つながない", nullptr, false, link != nullptr)) return false;
	unlink_knob(to.def, to.links, row.key);
	return true;
}

} // namespace

std::string knob_label(const FlareDef& def, int knob) {
	const std::string& name = def.knob_names[static_cast<size_t>(knob)];
	return std::string(1, knob_letter(knob)) + (name.empty() ? "" : " " + name);
}

void unlink_knob(FlareDef* def, std::vector<KnobLink>* links, const std::string& item) {
	const auto it = std::find_if(links->begin(), links->end(), [&](const KnobLink& l) { return l.item == item; });
	if (it == links->end()) return;
	const int knob = it->knob;
	links->erase(it);
	if (!knob_used(*def, knob)) def->knob_names[static_cast<size_t>(knob)].clear();
}

bool draw_row(const Row& row, PropertyClipboard* clip) {
	if (row.hidden) return false;
	bool changed = false;
	ImGui::PushID(row.key.c_str());
	const float width = ImGui::GetContentRegionAvail().x, label_w = width * g_theme.label_ratio, reset_w = ImGui::GetFrameHeight();
	const ImVec2 start = ImGui::GetCursorScreenPos();

	// 項目名。長い名前は「…」で切って、載せたときに全部出す
	ImGui::InvisibleButton("##label", { label_w, ImGui::GetFrameHeight() });
	const bool over = ImGui::IsItemHovered();
	const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
	// 項目名の右端に、つまみの印を出す。つないでいればいつも、いなければマウスを載せたときだけ
	const KnobLink* linked = link_of(row);
	const float mark = row.links && (over || linked) ? ImGui::GetFrameHeight() * 0.8f + 4 : 0.0f;
	const bool on_mark = over && mark > 0 && ImGui::GetIO().MousePos.x > start.x + label_w - 4 - mark;
	const float text_w = ImGui::CalcTextSize(row.label.c_str()).x, pad = ImGui::GetStyle().FramePadding.y, room = label_w - 4 - mark;
	ImDrawList* dl = ImGui::GetWindowDrawList();
	dl->PushClipRect(start, { start.x + room, start.y + ImGui::GetFrameHeight() }, true);
	dl->AddText({ start.x, start.y + pad }, over ? color32(g_theme.text) : color32(mix(g_theme.text, g_theme.text_dim, 0.4f)), row.label.c_str());
	dl->PopClipRect();
	if (mark > 0) draw_icon(dl, Icon::Knob, { start.x + room + (mark - 4) * 0.5f, start.y + ImGui::GetFrameHeight() * 0.5f }, mark - 4, linked ? color32(g_theme.accent) : color32(g_theme.text_dim, on_mark ? 1.0f : 0.6f), true);
	if (on_mark) ImGui::SetTooltip("%s", linked ? ("つまみ " + knob_label(*row.links->def, linked->knob)).c_str() : "つまみにつなぐ(タイムラインで動かせるようになる)");
	else if (over && text_w > room) ImGui::SetTooltip("%s", row.label.c_str());
	if (on_mark && clicked) ImGui::OpenPopup("##knob");
	if (row.links && ImGui::BeginPopup("##knob")) {
		changed |= knob_choices(row);
		ImGui::EndPopup();
	}
	if (ImGui::BeginPopupContextItem("##menu")) {
		if (ImGui::MenuItem("値をコピー")) { clip->has_value = true; clip->value = row_value(row); }
		if (ImGui::MenuItem("値を貼り付け", nullptr, false, clip->has_value)) changed |= set_row(row, clip->value);
		if (ImGui::MenuItem("初期値に戻す")) changed |= set_row(row, row.def);
		if (row.links && ImGui::BeginMenu("つまみにつなぐ")) {
			changed |= knob_choices(row);
			ImGui::EndMenu();
		}
		ImGui::EndPopup();
	}

	ImGui::SameLine(label_w);
	const float input_w = std::max(width - label_w - reset_w, 20.0f);
	ImGui::SetNextItemWidth(input_w);
	if (row.check) {
		changed |= ImGui::Checkbox("##value", row.check);
	} else if (row.choice) {
		changed |= ImGui::Combo("##value", row.choice, row.choices);
	} else if (row.rgb) {
		changed |= ImGui::ColorEdit3("##value", row.rgb, ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_NoOptions);
	} else {
		changed |= number_input("##value", row, row.number);
		tooltip(linked ? "つまみが 0 のときの値。左右にドラッグで変更" : "左右にドラッグで変更。ダブルクリックか Ctrl+クリックで数値を入力");
	}
	if (std::fabs(row_value(row) - row.def) > 1e-6f) {
		ImGui::SameLine(width - reset_w + 2);
		if (icon_button("##reset", Icon::Reset, true, "初期値に戻す", reset_w - 2)) changed |= set_row(row, row.def);
	}
	// つないでいれば、つまみが 100 のときの値(メニューで変わったばかりかもしれないので、取り直す)
	if (KnobLink* link = link_of(row)) {
		const ImVec2 at = ImGui::GetCursorScreenPos();
		const std::string text = std::string(1, knob_letter(link->knob)) + " が 100 のとき";
		dl->AddText({ at.x + g_theme.gap * 2, at.y + pad }, color32(g_theme.accent), text.c_str());
		ImGui::Dummy({ label_w, ImGui::GetFrameHeight() });
		ImGui::SameLine(label_w);
		ImGui::SetNextItemWidth(input_w);
		changed |= number_input("##to", row, &link->to);
		tooltip("つまみを 100 にしたときの値。途中はなめらかに変わる");
		ImGui::SameLine(width - reset_w + 2);
		if (icon_button("##unlink", Icon::Close, true, "つまみから外す", reset_w - 2)) {
			unlink_knob(row.links->def, row.links->links, row.key);
			changed = true;
		}
	}
	ImGui::PopID();
	return changed;
}

bool plain_header(const char* label, bool default_open) {
	// 見出しは、選択の色(アクセント)と紛れないように地の色だけで描く
	ImGui::PushStyleColor(ImGuiCol_Header, ImGui::GetStyleColorVec4(ImGuiCol_Button));
	ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
	ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
	const bool open = ImGui::CollapsingHeader(label, default_open ? ImGuiTreeNodeFlags_DefaultOpen : 0);
	ImGui::PopStyleColor(3);
	return open;
}

bool section_header(const char* label, bool default_open, std::vector<Row>& rows, std::vector<ColorStop>* gradient, PropertyClipboard* clip, bool* changed) {
	const bool open = plain_header(label, default_open);
	if (ImGui::BeginPopupContextItem()) {
		if (ImGui::MenuItem("まとめてコピー")) {
			clip->section = label;
			clip->values.clear();
			for (const Row& r : rows) clip->values[r.key] = row_value(r);
			clip->gradient = gradient ? *gradient : std::vector<ColorStop>{};
		}
		if (ImGui::MenuItem("まとめて貼り付け", nullptr, false, clip->section == label)) {
			for (const Row& r : rows) {
				const auto it = clip->values.find(r.key);
				if (it != clip->values.end()) *changed |= set_row(r, it->second);
			}
			if (gradient && !clip->gradient.empty()) { *gradient = clip->gradient; *changed = true; }
		}
		if (ImGui::MenuItem("初期値に戻す")) {
			for (const Row& r : rows) *changed |= set_row(r, r.def);
			if (gradient) { *gradient = { ColorStop{} }; *changed = true; }
		}
		ImGui::EndPopup();
	}
	return open;
}

//---------------------------------------------------------------------
// グラデーション
//---------------------------------------------------------------------
bool gradient_editor(std::vector<ColorStop>* stops, int* selected) {
	bool changed = false;
	if (stops->empty()) stops->push_back(ColorStop{});
	*selected = std::clamp(*selected, 0, static_cast<int>(stops->size()) - 1);
	const auto rgb = [](const ColorStop& s) { return ImGui::ColorConvertFloat4ToU32({ s.rgb[0], s.rgb[1], s.rgb[2], 1 }); };
	const auto color_at = [&](float t) {
		ColorStop out = stops->front();
		for (size_t i = 0; i + 1 < stops->size(); i++) {
			const ColorStop &a = (*stops)[i], &b = (*stops)[i + 1];
			if (t < a.pos) break;
			const float k = std::clamp((t - a.pos) / std::max(b.pos - a.pos, 1e-4f), 0.0f, 1.0f);
			for (size_t c = 0; c < 3; c++) out.rgb[c] = a.rgb[c] + (b.rgb[c] - a.rgb[c]) * k;
		}
		return out;
	};

	const float h = g_theme.gradient_h, grip = h * 0.32f;
	const ImVec2 p = ImGui::GetCursorScreenPos();
	const float x0 = p.x + grip, w = std::max(ImGui::GetContentRegionAvail().x - grip * 2, 10.0f);
	ImGui::InvisibleButton("##gradient", { w + grip * 2, h + grip * 1.6f });
	const float t = std::clamp((ImGui::GetIO().MousePos.x - x0) / w, 0.0f, 1.0f);
	ImGuiStorage* store = ImGui::GetStateStorage();
	const ImGuiID drag_id = ImGui::GetID("##drag");
	if (ImGui::IsItemActivated()) {
		// 近くのつまみを選ぶ。何も無い所なら新しい色を足す
		int best = -1;
		for (int i = 0; i < static_cast<int>(stops->size()); i++) {
			const float d = std::fabs((*stops)[static_cast<size_t>(i)].pos - t) * w;
			if (d < grip * 1.6f && (best < 0 || d < std::fabs((*stops)[static_cast<size_t>(best)].pos - t) * w)) best = i;
		}
		if (best < 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && stops->size() < kMaxStops) {
			ColorStop s = color_at(t);
			s.pos = t;
			best = 0;
			while (best < static_cast<int>(stops->size()) && (*stops)[static_cast<size_t>(best)].pos < t) best++;
			stops->insert(stops->begin() + best, s);
			changed = true;
		}
		if (best >= 0) *selected = best;
		store->SetInt(drag_id, best >= 0);
	}
	if (ImGui::IsItemActive() && store->GetInt(drag_id) && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2) && stops->size() > 1) {
		// 隣の色は追い越さない
		const size_t i = static_cast<size_t>(*selected);
		const float lo = i > 0 ? (*stops)[i - 1].pos : 0.0f, hi = i + 1 < stops->size() ? (*stops)[i + 1].pos : 1.0f;
		const float v = std::clamp(t, lo, hi);
		if (v != (*stops)[i].pos) { (*stops)[i].pos = v; changed = true; }
	}
	tooltip("左が内側・根元、右が外側・先端。ダブルクリックで色を足す(4色まで)。つまみをドラッグで位置を変える");

	ImDrawList* dl = ImGui::GetWindowDrawList();
	constexpr int kSteps = 48;
	for (int i = 0; i < kSteps; i++) {
		const float a = static_cast<float>(i) / kSteps, b = static_cast<float>(i + 1) / kSteps;
		const ImU32 ca = rgb(color_at(a)), cb = rgb(color_at(b));
		dl->AddRectFilledMultiColor({ x0 + a * w, p.y }, { x0 + b * w, p.y + h }, ca, cb, cb, ca);
	}
	dl->AddRect({ x0, p.y }, { x0 + w, p.y + h }, ImGui::GetColorU32(ImGuiCol_Border));
	for (int i = 0; i < static_cast<int>(stops->size()); i++) {
		const ColorStop& s = (*stops)[static_cast<size_t>(i)];
		const ImVec2 c(x0 + s.pos * w, p.y + h + grip * 0.6f);
		dl->AddCircleFilled(c, grip, rgb(s));
		dl->AddCircle(c, grip, i == *selected ? color32(g_theme.accent) : color32(g_theme.text_dim), 0, i == *selected ? 2.5f : 1.0f);
	}

	ColorStop& s = (*stops)[static_cast<size_t>(*selected)];
	const float remove_w = button_width("この色を消す");
	ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - remove_w - ImGui::GetStyle().ItemSpacing.x, 60.0f));
	changed |= ImGui::ColorEdit3("##color", s.rgb.data(), ImGuiColorEditFlags_DisplayHex | ImGuiColorEditFlags_PickerHueWheel);
	ImGui::SameLine();
	ImGui::BeginDisabled(stops->size() <= 1);
	if (ImGui::Button("この色を消す")) {
		stops->erase(stops->begin() + *selected);
		*selected = std::max(0, *selected - 1);
		changed = true;
	}
	ImGui::EndDisabled();
	return changed;
}

} // namespace flare::ui
