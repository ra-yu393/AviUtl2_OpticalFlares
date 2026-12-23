#include "lens_view.h"
#include "theme.h"
#include "../flare/lens.h"

#include <algorithm>
#include <cmath>

namespace flare::ui {

namespace {

constexpr float kField = 0.35f;  // 描く光の来る向き。画面の中心からこれだけ離れた光源(1 = 画面の短い辺)
constexpr float kSensor = 24.0f; // センサーの短い辺(mm)

// 面の形。光軸からの高さ y での、面の頂点からのずれ
float sag(const lens::Surface& s, float y) {
	if (s.radius == 0) return 0;
	const float r = std::fabs(s.radius), h = std::min(std::fabs(y), r * 0.98f);
	return (r - std::sqrt(r * r - h * h)) * (s.radius > 0 ? 1.0f : -1.0f);
}

ImVec4 light_color(const Vec3& tint) {
	// 暗い色でも線が見えるように、白を少し混ぜる
	const auto c = [&](size_t k) { return 0.25f + 0.75f * linear_to_srgb(std::clamp(tint[k], 0.0f, 1.0f)); };
	return { c(0), c(1), c(2), 0.85f };
}

} // namespace

void lens_view(const Element& e) {
	const lens::Settings set = lens::settings_of(e, 0);
	const lens::Lens& lens = lens::lens_of(set.lens);
	const auto& s = lens.surfaces;
	std::vector<float> z{ 0 };
	for (const lens::Surface& f : s) z.push_back(z.back() + f.gap);

	const auto main = [&](float h) { return lens::trace(set, kField, h, nullptr); };
	const float end = main(0).back().z, half_sensor = 0.5f * kSensor / lens.focal;
	const float tall = std::max(*std::max_element(lens.rims.begin(), lens.rims.end()), half_sensor) * 1.12f;
	const float left = 0.22f * end;

	const ImVec2 a = ImGui::GetCursorScreenPos(), size{ ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() * g_theme.lens_rows };
	ImGui::InvisibleButton("##lens_view", { std::max(size.x, 1.0f), size.y });
	const ImVec2 b{ a.x + size.x, a.y + size.y };
	const float unit = std::min(size.x / (left + end * 1.04f), size.y * 0.5f / tall), ox = a.x + (size.x - (end - left) * unit) * 0.5f, oy = (a.y + b.y) * 0.5f;
	const auto at = [&](float px, float py) { return ImVec2(ox + px * unit, oy - py * unit); };

	ImDrawList* dl = ImGui::GetWindowDrawList();
	const float line = std::max(1.0f, ImGui::GetFontSize() / 16.0f);
	dl->PushClipRect(a, b, true);
	dl->AddRectFilled(a, b, color32(g_theme.separator), g_theme.rounding);
	dl->AddLine({ a.x, oy }, { b.x, oy }, color32(g_theme.text_dim, 0.25f), line);

	// ガラス
	for (size_t k = 0; k + 1 < s.size(); k++) {
		if (!(s[k].index > 1)) continue;
		constexpr int kSteps = 12;
		std::vector<ImVec2> p;
		for (int i = -kSteps; i <= kSteps; i++) { const float y = lens.rims[k] * static_cast<float>(i) / kSteps; p.push_back(at(z[k] + sag(s[k], y), y)); }
		for (int i = kSteps; i >= -kSteps; i--) { const float y = lens.rims[k + 1] * static_cast<float>(i) / kSteps; p.push_back(at(z[k + 1] + sag(s[k + 1], y), y)); }
		dl->AddConcavePolyFilled(p.data(), static_cast<int>(p.size()), color32(g_theme.text, 0.13f));
		dl->AddPolyline(p.data(), static_cast<int>(p.size()), color32(g_theme.text, 0.55f), line, ImDrawFlags_Closed);
	}
	// 像を作る光
	const auto rays = [&](const std::vector<lens::PathPoint>& path, ImU32 col) {
		std::vector<ImVec2> p;
		for (const auto& q : path) p.push_back(at(q.z, q.y));
		// 図の左の端から入ってくるように伸ばす
		const float slope = (path[1].y - path[0].y) / (path[1].z - path[0].z), from = (a.x - ox) / unit;
		p[0] = at(from, path[1].y - (path[1].z - from) * slope);
		dl->AddPolyline(p.data(), static_cast<int>(p.size()), col, line);
	};
	for (float h : { -1.0f, 0.0f, 1.0f }) rays(main(h), color32(g_theme.text_dim, 0.7f));
	// 目立つゴーストを作る光
	const std::vector<lens::Ghost> ghosts = lens::solve(set);
	for (size_t i = 0; i < std::min<size_t>(ghosts.size(), 3); i++) rays(lens::trace(set, kField, 0, &ghosts[i]), ImGui::ColorConvertFloat4ToU32(light_color(ghosts[i].tint)));

	// 絞りとセンサー
	const auto stop = static_cast<size_t>(lens.stop);
	const float sz = (z[stop] + z[stop + 1]) * 0.5f, rim = std::max(lens.rims[stop], lens.rims[stop + 1]), open = std::min(lens::stop_radius(set), rim);
	for (float side : { -1.0f, 1.0f }) dl->AddLine(at(sz, side * open), at(sz, side * rim * 1.1f), color32(g_theme.accent), line * 2);
	dl->AddLine(at(end, -half_sensor), at(end, half_sensor), color32(g_theme.text), line * 2);
	dl->PopClipRect();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
		ImGui::SetTooltip("%s(%d枚の面)の断面。左から光が入り、右の線がセンサー、色の付いた線が絞り\n灰色の線は像を作る光、ほかの線は目立つゴーストを作る光(2回はね返る)\n今の項目で、ゴーストは%d個", lens.label, static_cast<int>(s.size()), static_cast<int>(ghosts.size()));
	}
}

} // namespace flare::ui
