#include "editor.h"
#include "../host/items.h"
#include "dialogs.h"
#include "lens_view.h"
#include "theme.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../flare/presets.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

namespace flare::ui {

namespace {

bool can_use_image(ElementType t) {
	return t == ElementType::Image || t == ElementType::Iris || t == ElementType::Polygon || t == ElementType::MultiIris || t == ElementType::LensGhosts || t == ElementType::Orbs || t == ElementType::LensTexture;
}
bool uses_arc(ElementType t) {
	return t != ElementType::Streak && t != ElementType::Orbs && t != ElementType::Stripe && t != ElementType::LensTexture;
}

uint32_t next_seed(uint32_t seed) { return (seed * 7919u + 104729u) % static_cast<uint32_t>(kMaxSeed); }

std::string file_name(const std::string& path) {
	if (const int layer = file_layer(path)) return "レイヤー" + std::to_string(layer) + "のオブジェクト";
	const size_t p = path.find_last_of("\\/");
	return p == std::string::npos ? path : path.substr(p + 1);
}

const wchar_t* kMediaFilter = L"画像・動画\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff;*.mp4;*.mov;*.avi;*.mkv;*.webm;*.wmv;*.m2ts;*.mts\0すべてのファイル\0*.*\0";
const wchar_t* kImageFilter = L"画像\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp;*.tif;*.tiff\0すべてのファイル\0*.*\0";

// 次に開くメニューを、直前のボタンのすぐ下に出す
void place_popup() {
	ImGui::SetNextWindowPos({ ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + g_theme.gap * 0.5f }, ImGuiCond_Appearing);
}

Editor* g_popout_target = nullptr;

} // namespace

//---------------------------------------------------------------------
// 準備
//---------------------------------------------------------------------
bool Editor::init(const Graphics& gfx, HWND hwnd, HINSTANCE inst, UINT background_message) {
	gfx_ = gfx;
	hwnd_ = hwnd;
	inst_ = inst;
	background_message_ = background_message;
	focus_.settings.finish.bloom = 0.15f; // 何も選んでいないときは、項目の初期値で描く
	FlareDef def;
	load_flare(builtin_presets().front().json, &def);
	doc_.reset(std::move(def));
	seen_revision_ = doc_.revision();
	g_popout_target = this;
	popout_.on_light = [](double x, double y, bool done) {
		if (!g_popout_target) return;
		g_popout_target->set_point(false, x, y, done);
		InvalidateRect(g_popout_target->hwnd_, nullptr, FALSE); // この窓も描き直す
	};
	if (!canvas_.init(gfx) || !thumbs_.init(gfx)) return false;
	load_.init(gfx);
	browser_.init(&thumbs_, hwnd, [this](std::function<void()> f) { defer(std::move(f)); });
	return true;
}

void Editor::release() {
	g_popout_target = nullptr;
	popout_.close();
	canvas_.release();
	thumbs_.release();
	load_.release();
	gfx_ = Graphics{};
}

void Editor::add_log(const std::wstring& line) {
	log_.push_back(wide_to_utf8(line.c_str()));
	if (log_.size() > 500) log_.pop_front();
	log_scroll_ = true;
}

//---------------------------------------------------------------------
// オブジェクトとの読み書き
//---------------------------------------------------------------------
bool Editor::sync(bool frame_changed) {
	if (!host::g_edit) return true;
	if (!dirty_.empty() || drag_point_ >= 0 || dragging_rows_ || ImGui::IsAnyItemActive()) return false;
	host::FocusValues v;
	if (!host::read_focus_values(&v)) {
		if (linked_) documents_[focus_.object] = doc_;
		linked_ = false;
		pending_write_ = false;
		if (frame_changed) refresh_background();
		return true;
	}
	FlareDef def;
	if (!load_flare(v.json, &def).ok) load_flare(builtin_presets().front().json, &def); // 描画と同じで、既定のフレアを使う
	const std::string json = save_flare(def);
	const bool same = linked_ && v.object == focus_.object;
	if (!same) {
		if (linked_) {
			documents_[focus_.object] = doc_;
		} else if (doc_.can_undo()) {
			free_flare_ = doc_.flare();
			has_free_flare_ = true;
		}
		if (documents_.size() > 16) documents_.erase(documents_.begin());
		// 前に編集したときから変わっていなければ、履歴も引き継ぐ
		const auto it = documents_.find(v.object);
		if (it != documents_.end() && it->second.json() == json) doc_ = it->second;
		else doc_.reset(std::move(def));
		pending_write_ = false;
		show_compare_ = has_compare_ = false;
		rename_index_ = -2;
	} else if (json != host_json_ && json != doc_.json() && !pending_write_) {
		doc_.replace(std::move(def), "本体での変更"); // 本体の「元に戻す」など
	}
	host_json_ = json;
	seen_revision_ = doc_.revision();
	focus_ = std::move(v);
	linked_ = true;
	if (!same) layers_ = host::list_layers(); // 使っているオブジェクトの名前を出すため
	if (frame_changed || !same) refresh_background();
	return true;
}

void Editor::write_back(bool force) {
	if (!linked_ || (!force && !auto_apply_)) return;
	if (doc_.json() == host_json_) { pending_write_ = false; return; }
	switch (host::apply_to_focus(doc_.json(), focus_.object)) {
	case host::ApplyResult::Done:
		host_json_ = doc_.json();
		pending_write_ = false;
		break;
	case host::ApplyResult::Busy:
		pending_write_ = true; // 再生中など。あとでもう一度書く
		break;
	case host::ApplyResult::Lost:
		pending_write_ = false;
		FWARN(L"編集していたフレアが選択されていないので、反映できませんでした");
		break;
	}
}

void Editor::retry() {
	if (pending_write_) write_back(true);
}

Point3 Editor::focused_point(int point) const {
	const host::FlareSettings& s = focus_.settings;
	if (point < host::PointExtra) return { s.light_x, s.light_y, s.light_z };
	const auto& e = s.source.extra[point - host::PointExtra];
	return { e.x, e.y, e.z };
}

void Editor::set_point(int point, double x, double y, bool done) {
	host::FlareSettings& s = focus_.settings;
	const bool space = s.source.kind == host::LightKind::Space && point != host::PointCenter;
	if (space) {
		host::move_point(&s, focus_.snapshot, point, static_cast<float>(x), static_cast<float>(y));
	} else if (point == host::PointCenter) {
		s.center_x = x;
		s.center_y = y;
	} else if (point == host::PointOffset) {
		// 画面の位置から「ずれ」の値に戻す。本体が描き直すまでは、出ている光源を同じだけずらしておく
		float ox, oy, nx, ny;
		focus_.snapshot.offset.apply(static_cast<float>(s.source.offset_x), static_cast<float>(s.source.offset_y), &ox, &oy);
		focus_.snapshot.offset.inverse().apply(static_cast<float>(x), static_cast<float>(y), &nx, &ny);
		if (s.lights) for (LightSource& l : *s.lights) { l.x += static_cast<float>(x) - ox; l.y += static_cast<float>(y) - oy; }
		s.source.offset_x = x = nx;
		s.source.offset_y = y = ny;
	} else if (point >= host::PointExtra) {
		s.source.extra[point - host::PointExtra].x = x;
		s.source.extra[point - host::PointExtra].y = y;
	} else {
		s.light_x = x;
		s.light_y = y;
	}
	if (s.source.kind == host::LightKind::Point || s.source.kind == host::LightKind::Space) host::place_points(&s, focus_.snapshot, focus_.scene_w, focus_.scene_h);
	if (!done || !linked_) return;
	if (space) defer([point, p = focused_point(point)] { host::write_focus_point(point, p.x, p.y, &p.z); });
	else defer([point, x, y] { host::write_focus_point(point, x, y); });
}

void Editor::refresh_background() {
	if (background_ != Background::Frame) return;
	background_wanted_ = !host::request_background(linked_ ? focus_.object : 0, hwnd_, background_message_);
}

void Editor::on_background(bool ok) {
	if (background_wanted_) { refresh_background(); return; }
	if (background_ != Background::Frame) return;
	if (ok && host::take_background(&picture_)) picture_version_++;
	else FWARN(L"背景にする「現在のフレーム」を取れませんでした");
}

void Editor::load_json(const std::string& json, const std::string& label) {
	FlareDef def;
	if (host::check_json(json) && load_flare(json, &def).ok) doc_.replace(std::move(def), label);
}

void Editor::open_file(bool append) {
	const std::wstring path = ask_open(hwnd_, FLARE_PRESET_FILTER);
	if (path.empty()) return;
	std::string json;
	if (!host::read_text_file(path.c_str(), &json)) {
		FERR(L"ファイルを読めません: %ls", path.c_str());
		return;
	}
	FlareDef def;
	if (!host::check_json(json) || !load_flare(json, &def).ok) return;
	const std::string label = file_name(wide_to_utf8(path.c_str()));
	if (append) doc_.append(def, label + " を足す");
	else doc_.replace(std::move(def), label + " を開く");
}

void Editor::save_file(const FlareDef& def) {
	const std::wstring path = ask_save(hwnd_, FLARE_PRESET_FILTER, def.name.empty() ? "フレア" : def.name, FLARE_PRESET_EXT + 1);
	if (path.empty()) return;
	if (host::write_text_file(path.c_str(), save_flare(def))) FINFO(L"保存しました: %ls", path.c_str());
	else FERR(L"保存できません: %ls", path.c_str());
}

void Editor::choose_media(bool new_element) {
	const std::wstring path = ask_open(hwnd_, kMediaFilter);
	if (path.empty()) return;
	const std::string file = wide_to_utf8(path.c_str());
	if (new_element) {
		Element e = make_element(ElementType::Image);
		e.file = file;
		e.name = file_name(file);
		doc_.add(std::move(e));
	} else if (Element* e = doc_.current_element()) {
		e->file = file;
		doc_.commit("画像の変更");
	}
}

void Editor::choose_background() {
	const std::wstring path = ask_open(hwnd_, kImageFilter);
	if (path.empty()) return;
	host::Picture p;
	if (!host::load_picture(path, &p)) {
		FERR(L"背景の画像を読めません: %ls", path.c_str());
		return;
	}
	picture_ = std::move(p);
	picture_version_++;
	background_ = Background::Image;
}

void Editor::copy_selected() {
	if (!doc_.selection().empty()) ImGui::SetClipboardText(save_flare(doc_.selected_flare("要素")).c_str());
}

void Editor::paste() {
	const char* text = ImGui::GetClipboardText();
	FlareDef def;
	if (text && load_flare(text, &def).ok) doc_.append(def, "貼り付け");
	else FINFO(L"クリップボードに、フレアの要素がありません");
}

void Editor::drag_to_timeline(const std::string& json) {
	if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6)) dragging_out_ = json;
}

void Editor::run_deferred() {
	const auto list = std::move(deferred_);
	deferred_.clear();
	for (const auto& f : list) f();
	if (doc_.revision() != seen_revision_) {
		seen_revision_ = doc_.revision();
		write_back(false);
	}
	if (popout_.is_open()) popout_.render(make_view(shown_flare()));
}

const FlareDef& Editor::shown_flare() const {
	return trying_ ? trial_ : show_compare_ && has_compare_ ? compare_ : doc_.flare();
}

namespace {
constexpr double kWatchBefore = 0.4, kWatchAfter = 0.8; // 登場・退場だけを見るときの、前後の間(秒)
}

void Editor::play(Watch what) {
	playing_ = !playing_ || watch_ != what;
	watch_ = what;
	play_time_ = 0;
}

double Editor::play_moment() const {
	const host::FlareSettings& s = focus_.settings;
	const bool enter = s.enter.kind != EntranceKind::None, leave = s.leave.kind != EntranceKind::None && s.time_total > 0;
	if (watch_ == Watch::Enter && enter) return std::fmod(play_time_, s.enter.length + kWatchAfter);
	if (watch_ == Watch::Leave && leave) {
		const double before = std::min(s.leave.length + kWatchBefore, s.time_total);
		return s.time_total - before + std::fmod(play_time_, before + kWatchAfter);
	}
	const double t = s.time + play_time_;
	return (enter || leave) && s.time_total > 0 ? std::fmod(t, s.time_total) : t; // 終わりまで来たら、登場から繰り返す
}

View Editor::make_view(const FlareDef& flare) {
	View v;
	v.flare = &flare;
	v.settings = focus_.settings;
	if (playing_) {
		v.settings.time = play_moment();
		if (v.settings.evolution_speed == 0 && watch_ == Watch::Free) v.settings.evolution_speed = 30; // 止めてあるフレアも、動きを確かめられるようにする
	} else {
		// 止めているときは、登場が終わった姿を出す。オブジェクトの先頭でも、見ながら直せるように
		v.settings.enter.kind = v.settings.leave.kind = EntranceKind::None;
	}
	v.settings = host::reacted(std::move(v.settings));
	if (const auto& shift = v.settings.light_shift; shift[0] != 0 || shift[1] != 0) {
		if (v.settings.source.kind == host::LightKind::Point || v.settings.source.kind == host::LightKind::Space) host::place_points(&v.settings, focus_.snapshot, focus_.scene_w, focus_.scene_h);
		else if (v.settings.lights) for (LightSource& l : *v.settings.lights) { l.x += shift[0]; l.y += shift[1]; }
	}
	v.scene_w = focus_.scene_w;
	v.scene_h = focus_.scene_h;
	if (background_ != Background::Black && picture_.width > 0) {
		v.background = &picture_;
		v.background_version = picture_version_;
		// フィルタ効果の位置は、掛ける画像の中心からのずれ。画像の大きさが分かればそれに合わせる
		if (background_ == Background::Frame && linked_ && !focus_.is_object) {
			v.scene_w = picture_.width;
			v.scene_h = picture_.height;
		}
	}
	return v;
}

//---------------------------------------------------------------------
// 画面全体
//---------------------------------------------------------------------
bool Editor::splitter(const char* id, bool vertical, float* ratio, float total) {
	const float t = g_theme.splitter;
	ImGui::InvisibleButton(id, vertical ? ImVec2(t, -1) : ImVec2(-1, t));
	const bool active = ImGui::IsItemActive();
	if (active || ImGui::IsItemHovered()) {
		ImGui::SetMouseCursor(vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
		ImGui::GetWindowDrawList()->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), color32(g_theme.accent, active ? 0.8f : 0.4f));
	}
	if (active && total > 0) *ratio += (vertical ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y) / total;
	return active;
}

void Editor::draw(float width, float height) {
	thumbs_.begin_frame();
	browser_.begin_frame();
	// 編集したら(元に戻す・要素を選ぶなども)、試し見は終わり
	if (trying_ && (doc_.revision() != trial_revision_ || doc_.current() != trial_current_ || !dirty_.empty())) stop_trial();
	if (playing_) play_time_ += ImGui::GetIO().DeltaTime;
	ImGui::SetNextWindowPos({ 0, 0 });
	ImGui::SetNextWindowSize({ width, height });
	ImGui::Begin("##root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus);
	toolbar();

	const Theme& t = g_theme;
	const ImVec2 area = ImGui::GetContentRegionAvail();
	const auto fit = [&](float* ratio, float total, float min) {
		const float lo = std::min(min / std::max(total, 1.0f), 0.5f);
		*ratio = std::clamp(*ratio, lo, 1.0f - lo);
		return std::floor(std::max(total * *ratio, 1.0f));
	};
	const float cols = area.x - t.splitter, rows = area.y - t.splitter;
	const float left = fit(&split_main_, cols, t.min_panel_w), right = std::max(cols - left, 1.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
	ImGui::BeginGroup();
	{
		const float top = fit(&split_left_, rows, t.min_panel_h);
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(t.gap, t.gap));
		if (ImGui::BeginChild("##preview", { left, top }, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) preview_panel();
		ImGui::EndChild();
		ImGui::PopStyleVar();
		ImGui::PushID("left");
		ImGui::BeginChild("##bar", { left, t.splitter }, 0, ImGuiWindowFlags_NoBackground);
		splitter("##split", false, &split_left_, rows);
		ImGui::EndChild();
		ImGui::PopID();
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(t.gap, t.gap));
		if (ImGui::BeginChild("##browser", { left, std::max(rows - top, 1.0f) }, ImGuiChildFlags_AlwaysUseWindowPadding)) browser_panel();
		ImGui::EndChild();
		ImGui::PopStyleVar();
	}
	ImGui::EndGroup();
	ImGui::SameLine();
	splitter("##main", true, &split_main_, cols);
	ImGui::SameLine();
	ImGui::BeginGroup();
	{
		const float top = fit(&split_right_, rows, t.min_panel_h);
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(t.gap, t.gap));
		if (ImGui::BeginChild("##stack", { right, top }, ImGuiChildFlags_AlwaysUseWindowPadding)) stack_panel();
		ImGui::EndChild();
		ImGui::PopStyleVar();
		ImGui::PushID("right");
		ImGui::BeginChild("##bar", { right, t.splitter }, 0, ImGuiWindowFlags_NoBackground);
		splitter("##split", false, &split_right_, rows);
		ImGui::EndChild();
		ImGui::PopID();
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(t.gap, t.gap));
		if (ImGui::BeginChild("##property", { right, std::max(rows - top, 1.0f) }, ImGuiChildFlags_AlwaysUseWindowPadding)) property_panel();
		ImGui::EndChild();
		ImGui::PopStyleVar();
	}
	ImGui::EndGroup();
	ImGui::PopStyleVar();
	shortcuts();
	browser_.dialogs();
	ImGui::End();

	// 値の変更は、マウスを離したところで1回分の履歴にする
	if (!dirty_.empty() && !ImGui::IsAnyItemActive()) {
		doc_.commit(dirty_);
		dirty_.clear();
	}
	// 窓の外で離したら、タイムラインのその場所に作る
	if (!dragging_out_.empty()) {
		POINT pt;
		RECT rc;
		GetCursorPos(&pt);
		GetWindowRect(hwnd_, &rc);
		const bool outside = !PtInRect(&rc, pt);
		if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			ImGui::SetTooltip("%s", outside ? "ここで離すと作ります" : "タイムラインまでドラッグしてください");
		} else {
			if (outside) defer([this, pt, json = dragging_out_, id = dragging_id_] {
				host::create_at_screen_pos(pt, json);
				browser_.used(id);
			});
			dragging_out_.clear();
			dragging_id_.clear();
		}
	}
}

void Editor::shortcuts() {
	if (ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive() || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;
	const auto key = [](ImGuiKeyChord k) { return ImGui::IsKeyChordPressed(k); };
	if (key(ImGuiMod_Ctrl | ImGuiKey_Z)) doc_.undo();
	if (key(ImGuiMod_Ctrl | ImGuiKey_Y) || key(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) doc_.redo();
	if (key(ImGuiMod_Ctrl | ImGuiKey_S)) browser_.ask_save(doc_.flare());
	if (key(ImGuiMod_Ctrl | ImGuiKey_D)) doc_.duplicate_selected();
	if (key(ImGuiMod_Ctrl | ImGuiKey_C)) copy_selected();
	if (key(ImGuiMod_Ctrl | ImGuiKey_X)) { copy_selected(); doc_.remove_selected(); }
	if (key(ImGuiMod_Ctrl | ImGuiKey_V)) paste();
	if (key(ImGuiMod_Ctrl | ImGuiKey_A)) doc_.select_all();
	if (key(ImGuiMod_Ctrl | ImGuiKey_G)) doc_.group_selected();
	if (key(ImGuiKey_Escape)) stop_trial();
	if (key(ImGuiKey_Delete)) doc_.remove_selected();
	if (key(ImGuiKey_F2) && doc_.current() >= 0) begin_rename(doc_.current(), false);
}

//---------------------------------------------------------------------
// 上のボタン
//---------------------------------------------------------------------
void Editor::toolbar() {
	const auto next = [](const char* label) { same_line_if_fits(button_width(label)); };
	if (ImGui::Button("ファイル")) ImGui::OpenPopup("##file");
	place_popup();
	if (ImGui::BeginPopup("##file")) {
		if (ImGui::MenuItem("開く…")) defer([this] { open_file(false); });
		if (ImGui::MenuItem("今のフレアに足して開く…")) defer([this] { open_file(true); });
		const bool any = !doc_.selection().empty();
		const auto selected = [this] { return doc_.selected_flare(doc_.current_element() ? doc_.current_element()->name : "要素"); };
		ImGui::Separator();
		if (ImGui::MenuItem("プリセットに保存…", "Ctrl+S")) browser_.ask_save(doc_.flare());
		if (ImGui::MenuItem("選んだ要素だけをプリセットに保存…", nullptr, false, any)) browser_.ask_save(selected());
		if (ImGui::MenuItem("ファイルに書き出す…")) defer([this] { save_file(doc_.flare()); });
		if (ImGui::MenuItem("選んだ要素だけを書き出す…", nullptr, false, any)) defer([this, def = selected()] { save_file(def); });
		ImGui::Separator();
		if (ImGui::MenuItem("データ(JSON)をコピー")) ImGui::SetClipboardText(doc_.json().c_str());
		if (ImGui::MenuItem("データ(JSON)を貼り付けて置き換え")) if (const char* text = ImGui::GetClipboardText()) load_json(text, "データの貼り付け");
		if (has_free_flare_ && ImGui::MenuItem("選択する前に編集していたフレアを読み込む")) doc_.replace(free_flare_, "前のフレア");
		ImGui::Separator();
		if (ImGui::MenuItem("描画の情報をログに出す")) defer([] { host::log_render_info(); });
		ImGui::EndPopup();
	}
	next("元に戻す");
	ImGui::BeginDisabled(!doc_.can_undo());
	if (ImGui::Button("元に戻す")) doc_.undo();
	ImGui::EndDisabled();
	tooltip(doc_.can_undo() ? (doc_.undo_label() + "(Ctrl+Z)").c_str() : "Ctrl+Z");
	next("やり直す");
	ImGui::BeginDisabled(!doc_.can_redo());
	if (ImGui::Button("やり直す")) doc_.redo();
	ImGui::EndDisabled();
	tooltip(doc_.can_redo() ? (doc_.redo_label() + "(Ctrl+Y)").c_str() : "Ctrl+Y");
	next("全部消す");
	ImGui::BeginDisabled(doc_.flare().elements.empty());
	if (ImGui::Button("全部消す")) doc_.clear();
	ImGui::EndDisabled();
	next("バリエーション");
	if (ImGui::Button("バリエーション")) {
		thumbs_.forget("variation/");
		variation_seed_ += 8;
		ImGui::OpenPopup("##variation");
	}
	tooltip("今のフレアを少しずつ変えた案を8つ作る");
	place_popup();
	variation_popup();

	next("比べる");
	if (ImGui::Button("比べる")) ImGui::OpenPopup("##compare");
	tooltip("今の見た目を覚えておき、あとで見比べる(A/B)");
	place_popup();
	if (ImGui::BeginPopup("##compare")) {
		if (ImGui::MenuItem("今のフレアを覚える")) { compare_ = doc_.flare(); has_compare_ = true; show_compare_ = false; }
		if (ImGui::MenuItem("覚えたフレアを見る", nullptr, show_compare_, has_compare_)) show_compare_ = !show_compare_;
		if (ImGui::MenuItem("覚えたフレアと入れ替える", nullptr, false, has_compare_)) {
			FlareDef now = doc_.flare();
			doc_.replace(compare_, "入れ替え");
			compare_ = std::move(now);
			show_compare_ = false;
		}
		ImGui::EndPopup();
	}

	next("カーソル位置に作成");
	if (ImGui::Button("カーソル位置に作成")) defer([json = doc_.json()] { host::create_at_cursor(json); });
	tooltip("このフレアを、タイムラインの今のレイヤーとフレームに作る");
	next("タイムラインへドラッグ");
	ImGui::Button("タイムラインへドラッグ");
	drag_to_timeline(doc_.json());
	tooltip("このボタンをタイムラインまでドラッグして離すと、その場所に作る");

	const float check_w = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize("自動で反映").x;
	same_line_if_fits(check_w);
	if (ImGui::Checkbox("自動で反映", &auto_apply_) && auto_apply_) defer([this] { write_back(true); });
	tooltip("変えたらすぐ、選択中のフレアに書き込む");
	if (!auto_apply_) {
		next("反映");
		ImGui::BeginDisabled(!linked_ || doc_.json() == host_json_);
		if (ImGui::Button("反映")) defer([this] { write_back(true); });
		ImGui::EndDisabled();
	}

	std::string status = "フレアのオブジェクトを選ぶと、ここで編集できます";
	if (linked_) {
		status = "編集中: " + wide_to_utf8(focus_.is_object ? FLARE_OBJECT_NAME : FLARE_FILTER_NAME) + "(レイヤー" + std::to_string(focus_.layer + 1) + ")";
		if (pending_write_) status += "  再生などが終わったら反映します";
	}
	same_line_if_fits(ImGui::CalcTextSize(status.c_str()).x);
	ImGui::AlignTextToFramePadding();
	ImGui::TextColored(color(pending_write_ ? g_theme.warn : g_theme.text_dim), "%s", status.c_str());
}

void Editor::variation_popup() {
	if (!ImGui::BeginPopup("##variation")) return;
	ImGui::TextUnformatted("気に入った案を押すと置き換えます(元に戻せます)");
	const std::string prefix = "variation/";
	const float w = g_theme.thumb_w * 1.5f, h = g_theme.thumb_h * 1.5f;
	for (uint32_t i = 0; i < 8; i++) {
		if (i % 4) ImGui::SameLine();
		const FlareDef v = editor::make_variation(doc_.flare(), variation_amount_, variation_seed_ + i);
		ImGui::PushID(static_cast<int>(i));
		ID3D11ShaderResourceView* srv = thumbs_.get(prefix + std::to_string(i), v, false);
		if (ImGui::InvisibleButton("##v", { w, h })) {
			doc_.replace(v, "バリエーション");
			ImGui::CloseCurrentPopup();
		}
		const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
		if (srv) ImGui::GetWindowDrawList()->AddImageRounded(texture_ref(srv), a, b, { 0, 0 }, { 1, 1 }, IM_COL32_WHITE, g_theme.rounding);
		if (ImGui::IsItemHovered()) ImGui::GetWindowDrawList()->AddRect(a, b, color32(g_theme.accent), g_theme.rounding, 2);
		ImGui::PopID();
	}
	ImGui::SetNextItemWidth(w * 1.5f);
	ImGui::SliderFloat("変える強さ", &variation_amount_, 0.05f, 1.0f, "%.2f");
	const bool amount = ImGui::IsItemDeactivatedAfterEdit();
	ImGui::SameLine();
	const bool again = ImGui::Button("ほかの案");
	if (again) variation_seed_ += 8;
	if (again || amount) thumbs_.forget(prefix);
	ImGui::SameLine();
	ImGui::TextDisabled("ロックした要素は変わりません");
	ImGui::EndPopup();
}

//---------------------------------------------------------------------
// プレビュー
//---------------------------------------------------------------------
void Editor::preview_panel() {
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("プレビュー");
	const char* names[] = { "背景: 黒", "背景: 画像", "背景: 現在のフレーム" };
	const float combo_w = ImGui::CalcTextSize(names[2]).x + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2;
	same_line_if_fits(combo_w);
	ImGui::SetNextItemWidth(combo_w);
	if (ImGui::BeginCombo("##background", names[static_cast<int>(background_)])) {
		if (ImGui::Selectable("黒", background_ == Background::Black)) background_ = Background::Black;
		if (ImGui::Selectable("画像を選ぶ…", background_ == Background::Image)) defer([this] { choose_background(); });
		if (ImGui::Selectable("現在のフレーム", background_ == Background::Frame)) {
			if (background_ != Background::Frame) picture_ = host::Picture{};
			background_ = Background::Frame;
			defer([this] { refresh_background(); });
		}
		ImGui::EndCombo();
	}
	if (background_ == Background::Frame) {
		same_line_if_fits(button_width("取り直す"));
		if (ImGui::Button("取り直す")) defer([this] { refresh_background(); });
		tooltip("現在のフレームの、フレアより下の絵を取り直す");
	}
	ImGui::SameLine();
	if (icon_button("##play", playing_ ? Icon::Stop : Icon::Play, true, playing_ ? "止める" : "「進行」で動く様子を、プレビューの中だけで再生する", ImGui::GetFrameHeight())) {
		if (playing_) playing_ = false;
		else play(Watch::Free);
	}
	same_line_if_fits(button_width("別ウィンドウ"));
	if (ImGui::Button("別ウィンドウ")) defer([this] {
		if (popout_.is_open()) popout_.close();
		else popout_.open(gfx_, GetAncestor(hwnd_, GA_ROOT), inst_);
	});
	tooltip("大きなプレビューを別のウィンドウで開く・閉じる");
	char info[96];
	const double ms = canvas_.gpu_ms(), host_ms = host::filter_gpu_ms();
	std::snprintf(info, sizeof(info), ms < 0 ? "" : host_ms < 0 ? "GPU %.2fms" : "GPU %.2fms / 本体 %.2fms", ms, host_ms);
	same_line_if_fits(ImGui::CalcTextSize(info).x);
	ImGui::TextDisabled("%s", info);
	knob_bar(shown_flare());

	const ImVec2 area = ImGui::GetContentRegionAvail(), origin = ImGui::GetCursorScreenPos();
	if (area.x < 8 || area.y < 8) return;
	const View view = make_view(shown_flare());
	int w, h;
	fit_size(view.scene_w, view.scene_h, area.x, area.y, &w, &h);
	const ImVec2 a(std::floor(origin.x + (area.x - static_cast<float>(w)) * 0.5f), std::floor(origin.y + (area.y - static_cast<float>(h)) * 0.5f));
	const ImVec2 b(a.x + static_cast<float>(w), a.y + static_cast<float>(h));
	ImDrawList* dl = ImGui::GetWindowDrawList();
	if (canvas_.render(view, w, h)) dl->AddImage(texture_ref(canvas_.srv()), a, b);
	else dl->AddRectFilled(a, b, IM_COL32_BLACK);

	ImGui::SetCursorScreenPos(a);
	ImGui::InvisibleButton("##canvas", { static_cast<float>(w), static_cast<float>(h) });
	const float z = static_cast<float>(w) / static_cast<float>(view.scene_w);
	const host::FlareSettings& s = focus_.settings;
	const auto to_screen = [&](double x, double y) { return ImVec2((a.x + b.x) * 0.5f + static_cast<float>(x) * z, (a.y + b.y) * 0.5f + static_cast<float>(y) * z); };
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	const auto distance = [&](ImVec2 p) { return std::hypot(mouse.x - p.x, mouse.y - p.y); };
	// 動かせる点。先頭がおもな光源で、何も無い所を押したときはこれを動かす
	struct Handle { int point; ImVec2 at; };
	std::vector<Handle> handles;
	const ImVec2 center = to_screen(s.center_x, s.center_y);
	if (s.source.kind == host::LightKind::Point) {
		handles.push_back({ host::PointLight, to_screen(s.light_x, s.light_y) });
		for (int i = 0; i < s.source.extra_count; i++) handles.push_back({ host::PointExtra + i, to_screen(s.source.extra[i].x, s.source.extra[i].y) });
	} else if (s.source.kind == host::LightKind::Space) {
		// カメラより後ろの光源は動かせない
		float x, y;
		for (int i = -1; i < s.source.extra_count; i++) {
			const int point = i < 0 ? static_cast<int>(host::PointLight) : host::PointExtra + i;
			if (host::locate_point(s, focus_.snapshot, point, &x, &y)) handles.push_back({ point, to_screen(x, y) });
		}
	} else if (focus_.has_snapshot && focus_.snapshot.has_offset) {
		float x, y;
		if (focus_.snapshot.offset.apply(static_cast<float>(s.source.offset_x), static_cast<float>(s.source.offset_y), &x, &y)) handles.push_back({ host::PointOffset, to_screen(x, y) });
	}
	const bool has_light = !handles.empty();
	handles.push_back({ host::PointCenter, center });
	const ImVec2 light = handles[0].at;
	if (ImGui::IsItemActivated()) {
		drag_point_ = has_light ? handles[0].point : -1;
		float best = g_theme.handle * 1.8f;
		for (const Handle& p : handles) if (distance(p.at) < best) { best = distance(p.at); drag_point_ = p.point; }
	}
	if (drag_point_ >= 0) {
		const bool down = ImGui::IsItemActive();
		set_point(drag_point_, (mouse.x - (a.x + b.x) * 0.5) / z, (mouse.y - (a.y + b.y) * 0.5) / z, !down);
		if (!down) drag_point_ = -1;
	}
	// 選んでいる要素の、つまみを入れた今の値
	Element now;
	const bool chosen = doc_.current_element() != nullptr;
	if (chosen) {
		now = *doc_.current_element();
		apply_knobs(&now, s.knobs);
	}
	if (chosen && show_trigger_ && now.trigger.type != TriggerType::None && !trying_ && !show_compare_) {
		trigger_overlay(now, a, b, light, center, static_cast<float>(std::min(view.scene_w, view.scene_h)) * z);
	}
	// 光軸とつまみ。マウスを載せているときだけ出して、見た目の確認のじゃまをしない
	if (ImGui::IsItemHovered() || drag_point_ >= 0) {
		dl->PushClipRect(a, b, true);
		const auto axis = [&](ImVec2 p, float alpha) { dl->AddLine(p, { center.x * 2 - p.x, center.y * 2 - p.y }, color32(g_theme.accent, alpha)); };
		// 自動で決まった光源は、位置だけを小さく示す
		if (s.source.kind != host::LightKind::Point && s.source.kind != host::LightKind::Space && s.lights) for (const LightSource& l : *s.lights) {
			if (!(l.brightness > 0)) continue;
			const ImVec2 p = to_screen(l.x, l.y);
			axis(p, 0.2f);
			dl->AddCircle(p, g_theme.handle * 0.4f, color32(g_theme.accent, 0.9f), 0, 1.5f);
		}
		for (const Handle& p : handles) {
			if (p.point == host::PointCenter) continue;
			axis(p.at, p.point == handles[0].point ? 0.45f : 0.25f);
			dl->AddCircle(p.at, g_theme.handle, IM_COL32_BLACK, 0, 4);
			dl->AddCircle(p.at, g_theme.handle, color32(g_theme.accent), 0, 2);
			if (p.point >= host::PointExtra) {
				const std::string number = std::to_string(p.point - host::PointExtra + 2);
				const ImVec2 size = ImGui::CalcTextSize(number.c_str());
				dl->AddText({ p.at.x - size.x * 0.5f, p.at.y - g_theme.handle - size.y }, color32(g_theme.accent), number.c_str());
			}
		}
		dl->AddCircleFilled(center, g_theme.handle * 0.55f, IM_COL32(0, 0, 0, 160));
		dl->AddCircle(center, g_theme.handle * 0.55f, color32(g_theme.text), 0, 1.5f);
		if (chosen && has_light) {
			const Element* e = &now;
			// 選んでいる要素の、光軸上の位置(おもな光源のもの)
			const float unit = static_cast<float>(std::min(view.scene_w, view.scene_h)) * z;
			const ImVec2 p(light.x + (center.x - light.x) * e->position * e->move[0] + e->offset[0] * unit, light.y + (center.y - light.y) * e->position * e->move[1] + e->offset[1] * unit);
			const float r = g_theme.handle * 0.8f;
			dl->AddQuad({ p.x, p.y - r }, { p.x + r, p.y }, { p.x, p.y + r }, { p.x - r, p.y }, color32(g_theme.text, 0.9f), 1.5f);
		}
		dl->PopClipRect();
	}
	const std::string note = trying_ ? "試し見: " + trial_.name + "(ダブルクリックで適用、Esc でやめる)" : show_compare_ && has_compare_ ? "覚えたフレアを表示中(「比べる」から戻す)" : "";
	if (!note.empty()) {
		const ImVec2 at(a.x + g_theme.gap, a.y + g_theme.gap);
		dl->AddRectFilled({ at.x - 3, at.y - 2 }, { at.x + ImGui::CalcTextSize(note.c_str()).x + 3, at.y + ImGui::GetTextLineHeight() + 2 }, IM_COL32(0, 0, 0, 170), g_theme.rounding);
		dl->AddText(at, color32(g_theme.accent), note.c_str());
	}
}

// つまみの値。オブジェクトを選んでいれば、離したときに設定項目へ書く
bool Editor::knob_slider(int knob, float width) {
	float v = focus_.settings.knobs[static_cast<size_t>(knob)] * 100;
	ImGui::PushID(knob);
	ImGui::SetNextItemWidth(width);
	const bool edited = ImGui::SliderFloat("##knob", &v, -100, 100, "%.0f", ImGuiSliderFlags_AlwaysClamp);
	if (edited) focus_.settings.knobs[static_cast<size_t>(knob)] = v / 100;
	if (ImGui::IsItemDeactivatedAfterEdit() && linked_) defer([knob, v] { host::write_focus_track(host::item::kKnob[knob], v); });
	ImGui::PopID();
	return edited;
}

void Editor::knob_bar(const FlareDef& flare) {
	bool first = true;
	for (int i = 0; i < kKnobs; i++) {
		if (!knob_used(flare, i)) continue;
		const std::string label = knob_label(flare, i);
		const float text_w = std::min(ImGui::CalcTextSize(label.c_str()).x, g_theme.knob_w * 1.3f), gap = ImGui::GetStyle().ItemSpacing.x;
		if (!first) same_line_if_fits(text_w + gap + g_theme.knob_w);
		first = false;
		// 長い名前は切って、載せたときに全部出す
		const ImVec2 p = ImGui::GetCursorScreenPos();
		ImGui::PushClipRect(p, { p.x + text_w, p.y + ImGui::GetFrameHeight() }, true);
		ImGui::GetWindowDrawList()->AddText({ p.x, p.y + ImGui::GetStyle().FramePadding.y }, color32(g_theme.accent), label.c_str());
		ImGui::PopClipRect();
		ImGui::Dummy({ text_w, ImGui::GetFrameHeight() });
		tooltip(label.c_str());
		ImGui::SameLine();
		knob_slider(i, g_theme.knob_w);
		tooltip(linked_ ? "つまみの値。設定項目の「つまみ」と同じで、キーフレームはそちらで付ける" : "つまみの値。ここでは試すだけ。フレアのオブジェクトを選ぶと、設定項目と同じ値になる");
	}
}

// 4つのつまみの名前・値・つながっている項目
void Editor::knob_properties(FlareDef& def) {
	bool any = false;
	for (int i = 0; i < kKnobs; i++) any = any || knob_used(def, i);
	if (!plain_header("つまみ", any)) return;
	ImGui::PushID("knobs");
	item_note("要素の値を、タイムラインのトラックバーで動かします。項目名の右端の印を押して、つまみにつなぎます。");
	ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, { 0, 0.5f });
	for (int i = 0; i < kKnobs; i++) {
		if (!knob_used(def, i)) continue;
		ImGui::PushID(i);
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(color(g_theme.accent), "%c", knob_letter(i));
		ImGui::SameLine();
		char name[256];
		std::string& saved = def.knob_names[static_cast<size_t>(i)];
		std::snprintf(name, sizeof(name), "%s", saved.c_str());
		const float w = ImGui::GetContentRegionAvail().x;
		ImGui::SetNextItemWidth(w * 0.55f);
		if (ImGui::InputTextWithHint("##name", "つまみの名前", name, sizeof(name))) { saved = name; changed("つまみの名前の変更"); }
		ImGui::SameLine();
		knob_slider(i, -1);
		std::function<void()> action; // 一覧を描き終わってから行う
		int row = 0;
		const auto list = [&](std::vector<KnobLink>& links, const std::string& owner, int index, bool locked, auto& target) {
			for (const KnobLink& l : links) {
				if (l.knob != i) continue;
				const Slot s = find_slot(target, l.item);
				if (!s.value) continue;
				char text[320];
				std::snprintf(text, sizeof(text), s.integer ? "%s: %s  %.0f → %.0f" : "%s: %s  %.3g → %.3g", owner.c_str(), s.label, *s.value, l.to);
				ImGui::PushID(row++);
				const float size = ImGui::GetFrameHeight();
				if (ImGui::Selectable(text, false, 0, { std::max(ImGui::GetContentRegionAvail().x - size, 20.0f), size }) && index >= 0) action = [this, index] { doc_.select(index); };
				ImGui::SameLine();
				ImGui::BeginDisabled(locked);
				if (icon_button("##unlink", Icon::Close, true, "つまみから外す", size - 2)) action = [this, &def, &links, item = l.item] { unlink_knob(&def, &links, item); changed("つまみから外す"); };
				ImGui::EndDisabled();
				ImGui::PopID();
			}
		};
		list(def.global.links, "全体", -1, false, def.global);
		for (size_t k = 0; k < def.elements.size(); k++) list(def.elements[k].links, def.elements[k].name, static_cast<int>(k), def.elements[k].locked, def.elements[k]);
		ImGui::PopID();
		if (action) action();
	}
	ImGui::PopStyleVar();
	ImGui::PopID();
	ImGui::Spacing();
}

// 選んでいる要素のトリガーの範囲を赤く塗る。測る点(要素か光源)が赤い所に入ると効く
void Editor::trigger_overlay(const Element& e, ImVec2 a, ImVec2 b, ImVec2 light, ImVec2 center, float unit) {
	const Trigger& t = e.trigger;
	const TriggerSpace space{ b.x - a.x, b.y - a.y, unit, { light.x - a.x, light.y - a.y }, { center.x - a.x, center.y - a.y } };
	ImDrawList* dl = ImGui::GetWindowDrawList();
	dl->PushClipRect(a, b, true);
	const int nx = std::max(static_cast<int>(space.width / g_theme.trigger_cell), 1), ny = std::max(static_cast<int>(space.height / g_theme.trigger_cell), 1);
	const float w = space.width / static_cast<float>(nx), h = space.height / static_cast<float>(ny);
	const auto shade = [&](int x, int y) { return color32(g_theme.trigger, 0.4f * trigger_level(t, static_cast<float>(x) * w, static_cast<float>(y) * h, space)); };
	std::vector<ImU32> above(static_cast<size_t>(nx) + 1), below(above.size());
	for (int x = 0; x <= nx; x++) above[static_cast<size_t>(x)] = shade(x, 0);
	for (int y = 0; y < ny; y++) {
		for (int x = 0; x <= nx; x++) below[static_cast<size_t>(x)] = shade(x, y + 1);
		for (int x = 0; x < nx; x++) {
			const size_t i = static_cast<size_t>(x);
			const ImU32 c[4] = { above[i], above[i + 1], below[i + 1], below[i] };
			if (((c[0] | c[1] | c[2] | c[3]) >> IM_COL32_A_SHIFT) == 0) continue;
			const ImVec2 p(a.x + static_cast<float>(x) * w, a.y + static_cast<float>(y) * h);
			dl->AddRectFilledMultiColor(p, { p.x + w, p.y + h }, c[0], c[1], c[2], c[3]);
		}
		std::swap(above, below);
	}
	// いまの効き(おもな光源のもの)
	const float ex = light.x + (center.x - light.x) * e.position * e.move[0] + e.offset[0] * unit - a.x, ey = light.y + (center.y - light.y) * e.position * e.move[1] + e.offset[1] * unit - a.y;
	const std::string text = "トリガー " + std::to_string(std::lround(trigger_amount(t, ex, ey, space) * 100)) + "%";
	const ImVec2 size = ImGui::CalcTextSize(text.c_str()), at(b.x - size.x - g_theme.gap, a.y + g_theme.gap);
	dl->AddRectFilled({ at.x - 3, at.y - 2 }, { at.x + size.x + 3, at.y + size.y + 2 }, IM_COL32(0, 0, 0, 170), g_theme.rounding);
	dl->AddText(at, color32(g_theme.trigger), text.c_str());
	dl->PopClipRect();
}

//---------------------------------------------------------------------
// 一覧
//---------------------------------------------------------------------
void Editor::stop_trial() {
	if (trying_) browser_.clear_selection();
	trying_ = false;
}

void Editor::browser_action(const BrowserAction& a) {
	using Kind = BrowserAction::Kind;
	switch (a.kind) {
	case Kind::None:
		break;
	case Kind::Preview:
		trial_ = a.flare;
		trying_ = true;
		trial_revision_ = doc_.revision();
		trial_current_ = doc_.current();
		break;
	case Kind::StopPreview:
		stop_trial();
		break;
	case Kind::Apply:
		stop_trial();
		doc_.replace(a.flare, a.name);
		defer([this, id = a.id] { browser_.used(id); });
		break;
	case Kind::Append:
		doc_.append(a.flare, a.name + " を足す");
		defer([this, id = a.id] { browser_.used(id); });
		break;
	case Kind::Create:
		defer([this, id = a.id, json = a.json] {
			host::create_at_cursor(json);
			browser_.used(id);
		});
		break;
	case Kind::Drag:
		dragging_out_ = a.json;
		dragging_id_ = a.id;
		break;
	case Kind::AddElement:
		if (a.type == ElementType::Image) defer([this] { choose_media(true); });
		else doc_.add(make_element(a.type));
		break;
	}
}

void Editor::browser_panel() {
	load_.run(); // ほかのタブを見ていても進める
	if (!ImGui::BeginTabBar("##tabs")) return;
	if (ImGui::BeginTabItem("レンズ要素")) {
		browser_action(browser_.elements());
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem("プリセット")) {
		browser_action(browser_.presets());
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem("ログ")) {
		if (ImGui::Button("消す")) log_.clear();
		ImGui::SameLine();
		if (ImGui::Button("全部コピー")) {
			std::string all;
			for (const auto& l : log_) all += l + "\r\n";
			ImGui::SetClipboardText(all.c_str());
		}
		ImGui::BeginChild("##log");
		for (const auto& l : log_) ImGui::TextWrapped("%s", l.c_str());
		if (log_scroll_) ImGui::SetScrollHereY(1.0f);
		log_scroll_ = false;
		ImGui::EndChild();
		ImGui::EndTabItem();
	}
	if (ImGui::BeginTabItem("重さ")) {
		load_.draw(doc_.flare(), focus_.settings);
		ImGui::EndTabItem();
	}
	ImGui::EndTabBar();
}

//---------------------------------------------------------------------
// 重ね順
//---------------------------------------------------------------------
void Editor::begin_rename(int index, bool group) {
	const Element& e = doc_.flare().elements[static_cast<size_t>(index)];
	rename_index_ = index;
	rename_group_ = group;
	rename_focus_ = true;
	std::snprintf(rename_text_, sizeof(rename_text_), "%s", (group ? e.group : e.name).c_str());
}

void Editor::name_input(const char* id, float width) {
	if (rename_focus_) ImGui::SetKeyboardFocusHere();
	ImGui::SetNextItemWidth(width);
	ImGui::InputText(id, rename_text_, sizeof(rename_text_), ImGuiInputTextFlags_AutoSelectAll);
	if (!rename_focus_ && ImGui::IsItemDeactivated()) {
		if (!ImGui::IsKeyPressed(ImGuiKey_Escape)) {
			if (rename_group_) doc_.rename_group(rename_index_, rename_text_);
			else doc_.rename(rename_index_, rename_text_);
		}
		rename_index_ = -2;
	}
	rename_focus_ = false;
}

void Editor::stack_panel() {
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("重ね順");
	const bool any = !doc_.selection().empty();
	ImGui::BeginDisabled(!any);
	const auto button = [](const char* label, const char* tip) {
		same_line_if_fits(button_width(label));
		const bool pressed = ImGui::Button(label);
		tooltip(tip);
		return pressed;
	};
	if (button("複製", "Ctrl+D")) doc_.duplicate_selected();
	if (button("削除", "Delete")) doc_.remove_selected();
	if (button("グループ化", "Ctrl+G")) doc_.group_selected();
	ImGui::EndDisabled();

	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 1));
	ImGui::BeginChild("##rows");
	const float h = g_theme.row_h;
	if (ImGui::Selectable("##global", doc_.current() == editor::kGlobal, 0, { 0, h })) doc_.select(editor::kGlobal);
	const ImVec2 p = ImGui::GetItemRectMin();
	ImGui::GetWindowDrawList()->AddText({ p.x + g_theme.gap, p.y + (h - ImGui::GetTextLineHeight()) * 0.5f }, color32(g_theme.accent), "フレア全体の設定");
	stack_rows();
	// 何も無い所を押したら選択を外す
	const ImVec2 rest = ImGui::GetContentRegionAvail();
	if (rest.y > 4) {
		if (ImGui::InvisibleButton("##empty", { std::max(rest.x, 1.0f), rest.y })) doc_.select(editor::kGlobal);
		if (ImGui::BeginPopupContextItem("##empty_menu")) {
			if (ImGui::MenuItem("貼り付け", "Ctrl+V")) paste();
			ImGui::EndPopup();
		}
	}
	ImGui::EndChild();
	ImGui::PopStyleVar();
}

void Editor::stack_rows() {
	std::vector<Element>& list = doc_.edit().elements;
	const float h = g_theme.row_h, icon = h * 0.8f, gap = g_theme.gap;
	const ImGuiIO& io = ImGui::GetIO();
	std::function<void()> action; // 一覧を描き終わってから行う
	int drop = 0;
	float drop_y = ImGui::GetCursorScreenPos().y;
	const auto note_drop = [&](int before, float y) { drop = before; drop_y = y; };

	// 行の入力。index は選ぶ要素、group ならまとまり全体
	const auto row_input = [&](int index, bool group) {
		const bool selected = doc_.is_selected(index);
		if (ImGui::IsItemActivated()) {
			if (group) { if (!selected || doc_.selection().size() < 2) action = [this, index] { doc_.select_group(index); }; }
			else if (io.KeyCtrl) action = [this, index] { doc_.toggle(index); };
			else if (io.KeyShift) action = [this, index] { doc_.select_range(index); };
			else if (!selected) action = [this, index] { doc_.select(index); };
		}
		if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 5)) dragging_rows_ = true;
		if (ImGui::IsItemDeactivated() && !dragging_rows_ && !io.KeyCtrl && !io.KeyShift && selected) action = [this, index, group] { if (group) doc_.select_group(index); else doc_.select(index); };
		if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) action = [this, index, group] { begin_rename(index, group); };
		if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !selected) action = [this, index, group] { if (group) doc_.select_group(index); else doc_.select(index); };
	};
	const auto background = [&](bool selected, bool current) {
		const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
		ImDrawList* dl = ImGui::GetWindowDrawList();
		if (selected) dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_Header, current ? 1.0f : 0.6f), g_theme.rounding);
		else if (ImGui::IsItemHovered()) dl->AddRectFilled(a, b, ImGui::GetColorU32(ImGuiCol_HeaderHovered), g_theme.rounding);
	};

	const auto begin_menu = [&] {
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap)); // 行の間は詰めてあるので、メニューの中だけ戻す
		const bool open = ImGui::BeginPopupContextItem("##menu");
		if (!open) ImGui::PopStyleVar();
		return open;
	};
	const auto end_menu = [] { ImGui::EndPopup(); ImGui::PopStyleVar(); };

	for (int i = 0; i < static_cast<int>(list.size()); i++) {
		int first, last;
		doc_.group_range(i, &first, &last);
		const std::string& group = list[static_cast<size_t>(i)].group;
		const bool grouped = !group.empty();
		ImGui::PushID(i);

		if (grouped && i == first) {
			ImGui::PushID("group");
			const ImVec2 pos = ImGui::GetCursorScreenPos();
			ImGui::SetNextItemAllowOverlap();
			ImGui::InvisibleButton("##row", { std::max(ImGui::GetContentRegionAvail().x, 1.0f), h });
			bool all = true, shown = false, solo = false;
			for (int k = first; k <= last; k++) {
				const Element& m = list[static_cast<size_t>(k)];
				all = all && doc_.is_selected(k);
				shown = shown || m.visible;
				solo = solo || m.solo;
			}
			row_input(i, true);
			background(all, false);
			if (begin_menu()) {
				if (ImGui::MenuItem("グループの名前を変える")) action = [this, i] { begin_rename(i, true); };
				if (ImGui::MenuItem("グループを解除")) action = [this, i] { doc_.select_group(i); doc_.ungroup_selected(); };
				if (ImGui::MenuItem("グループをプリセットに保存…")) action = [this, i, group] { doc_.select_group(i); browser_.ask_save(doc_.selected_flare(group)); };
				if (ImGui::MenuItem("グループごと削除")) action = [this, i] { doc_.select_group(i); doc_.remove_selected(); };
				end_menu();
			}
			if (io.MousePos.y > pos.y + h * 0.5f) note_drop(i, pos.y + h);
			const bool closed = closed_groups_.count(group) > 0;
			float x = pos.x;
			const float y = pos.y + (h - icon) * 0.5f;
			ImGui::SetCursorScreenPos({ x, y });
			if (icon_button("##fold", Icon::Arrow, !closed, nullptr, icon)) action = [this, group, closed] { if (closed) closed_groups_.erase(group); else closed_groups_.insert(group); };
			ImGui::SetCursorScreenPos({ x += icon, y });
			if (icon_button("##eye", Icon::Eye, shown, "グループの表示", icon)) { for (int k = first; k <= last; k++) list[static_cast<size_t>(k)].visible = !shown; changed("表示の切り替え"); }
			ImGui::SetCursorScreenPos({ x += icon, y });
			if (icon_button("##solo", Icon::Solo, solo, "グループだけ表示(ソロ)", icon)) { for (int k = first; k <= last; k++) list[static_cast<size_t>(k)].solo = !solo; changed("ソロの切り替え"); }
			x += icon + gap;
			if (rename_index_ == i && rename_group_) {
				ImGui::SetCursorScreenPos({ x, pos.y + (h - ImGui::GetFrameHeight()) * 0.5f });
				name_input("##name", std::max(ImGui::GetContentRegionAvail().x, 40.0f));
			} else {
				const std::string text = group + "(" + std::to_string(last - first + 1) + ")";
				ImGui::GetWindowDrawList()->AddText({ x, pos.y + (h - ImGui::GetTextLineHeight()) * 0.5f }, color32(g_theme.text), text.c_str());
			}
			ImGui::SetCursorScreenPos({ pos.x, pos.y + h + 1 });
			ImGui::Dummy({ 0, 0 });
			ImGui::PopID();
		}
		if (grouped && closed_groups_.count(group)) {
			if (i == last && io.MousePos.y > ImGui::GetCursorScreenPos().y - h * 0.5f) note_drop(last + 1, ImGui::GetCursorScreenPos().y);
			ImGui::PopID();
			continue;
		}

		Element& e = list[static_cast<size_t>(i)];
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const float indent = grouped ? icon * 0.7f : 0.0f;
		ImGui::SetNextItemAllowOverlap();
		ImGui::InvisibleButton("##row", { std::max(ImGui::GetContentRegionAvail().x, 1.0f), h });
		row_input(i, false);
		background(doc_.is_selected(i), doc_.current() == i);
		if (begin_menu()) {
			if (ImGui::MenuItem("名前を変える", "F2")) action = [this, i] { begin_rename(i, false); };
			if (ImGui::MenuItem("複製", "Ctrl+D")) action = [this] { doc_.duplicate_selected(); };
			if (ImGui::MenuItem("コピー", "Ctrl+C")) action = [this] { copy_selected(); };
			if (ImGui::MenuItem("貼り付け", "Ctrl+V")) action = [this] { paste(); };
			ImGui::Separator();
			if (ImGui::MenuItem("グループ化", "Ctrl+G")) action = [this] { doc_.group_selected(); };
			if (ImGui::MenuItem("グループから外す", nullptr, false, grouped)) action = [this] { for (int k : doc_.selection()) doc_.edit().elements[static_cast<size_t>(k)].group.clear(); doc_.commit("グループから外す"); };
			if (ImGui::MenuItem("この要素をランダムに変える", nullptr, false, !e.locked)) action = [this, i] {
				editor::vary_element(&doc_.edit().elements[static_cast<size_t>(i)], variation_amount_, ++variation_seed_);
				doc_.commit("ランダム");
			};
			if (ImGui::MenuItem("プリセットに保存…")) action = [this] { browser_.ask_save(doc_.selected_flare(doc_.current_element() ? doc_.current_element()->name : "要素")); };
			ImGui::Separator();
			if (ImGui::MenuItem("削除", "Delete")) action = [this] { doc_.remove_selected(); };
			end_menu();
		}
		if (io.MousePos.y > pos.y + h * 0.5f) note_drop(i + 1, pos.y + h);

		float x = pos.x + indent;
		const float y = pos.y + (h - icon) * 0.5f;
		ImGui::SetCursorScreenPos({ x, y });
		if (icon_button("##eye", Icon::Eye, e.visible, "表示", icon)) { e.visible = !e.visible; changed("表示の切り替え"); }
		ImGui::SetCursorScreenPos({ x += icon, y });
		if (icon_button("##solo", Icon::Solo, e.solo, "これだけ表示(ソロ)", icon)) { e.solo = !e.solo; changed("ソロの切り替え"); }
		ImGui::SetCursorScreenPos({ x += icon, y });
		if (icon_button("##lock", Icon::Lock, e.locked, "ロック(変更・移動・削除をしない)", icon)) { e.locked = !e.locked; changed("ロックの切り替え"); }
		x += icon + gap;

		ImDrawList* dl = ImGui::GetWindowDrawList();
		const float thumb_h = h - 6, thumb_w = thumb_h * 16 / 9;
		const TypeDesc& desc = type_desc(e.type);
		if (ID3D11ShaderResourceView* srv = thumbs_.get(element_key(e.type), element_sample(e.type), element_centered(e.type))) {
			// 代表の色を掛けて、要素の見分けを付けやすくする
			const auto& c = e.gradient.back().rgb;
			dl->AddImageRounded(texture_ref(srv), { x, pos.y + 3 }, { x + thumb_w, pos.y + 3 + thumb_h }, { 0, 0 }, { 1, 1 }, ImGui::ColorConvertFloat4ToU32({ c[0], c[1], c[2], 1 }), g_theme.rounding * 0.5f);
		}
		x += thumb_w + gap;
		if (rename_index_ == i && !rename_group_) {
			ImGui::SetCursorScreenPos({ x, pos.y + (h - ImGui::GetFrameHeight()) * 0.5f });
			name_input("##name", std::max(ImGui::GetContentRegionAvail().x, 40.0f));
		} else {
			const bool any_solo = std::any_of(list.begin(), list.end(), [](const Element& m) { return m.solo; });
			const bool dim = !e.visible || (any_solo && !e.solo);
			const float right = pos.x + ImGui::GetWindowWidth() - ImGui::GetStyle().ScrollbarSize, ty = pos.y + (h - ImGui::GetTextLineHeight()) * 0.5f;
			if (e.trigger.type != TriggerType::None) {
				draw_icon(dl, Icon::Flag, { x + icon * 0.35f, pos.y + h * 0.5f }, icon * 0.8f, color32(g_theme.trigger, dim ? 0.5f : 1.0f), true);
				x += icon * 0.7f;
			}
			if (!e.links.empty()) {
				draw_icon(dl, Icon::Knob, { x + icon * 0.35f, pos.y + h * 0.5f }, icon * 0.8f, color32(g_theme.accent, dim ? 0.5f : 1.0f), true);
				x += icon * 0.8f;
			}
			const float type_w = ImGui::CalcTextSize(desc.label).x, name_w = ImGui::CalcTextSize(e.name.c_str()).x;
			const bool show_type = e.name != desc.label && x + name_w + gap * 2 + type_w < right;
			dl->PushClipRect({ x, pos.y }, { right, pos.y + h }, true);
			dl->AddText({ x, ty }, color32(dim ? g_theme.text_dim : g_theme.text), e.name.c_str());
			if (show_type) dl->AddText({ right - type_w - gap, ty }, color32(g_theme.text_dim), desc.label);
			dl->PopClipRect();
		}
		ImGui::SetCursorScreenPos({ pos.x, pos.y + h + 1 });
		ImGui::Dummy({ 0, 0 });
		ImGui::PopID();
	}

	if (dragging_rows_) {
		const ImVec2 a = ImGui::GetWindowPos();
		ImGui::GetWindowDrawList()->AddLine({ a.x, drop_y }, { a.x + ImGui::GetWindowWidth(), drop_y }, color32(g_theme.accent), 2);
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
			dragging_rows_ = false;
			action = [this, drop] { doc_.move_selected(drop); };
		}
	}
	if (action) action();
}

//---------------------------------------------------------------------
// 項目
//---------------------------------------------------------------------
void Editor::property_panel() {
	if (Element* e = doc_.current_element()) element_properties(*e);
	else global_properties();
}

void Editor::global_properties() {
	FlareDef& def = doc_.edit();
	ImGui::TextUnformatted("フレア全体の設定");
	char name[256];
	std::snprintf(name, sizeof(name), "%s", def.name.c_str());
	ImGui::SetNextItemWidth(-1);
	if (ImGui::InputTextWithHint("##name", "フレアの名前", name, sizeof(name))) { def.name = name; changed("名前の変更"); }

	if (linked_) source_properties();
	knob_properties(def);
	if (linked_) {
		occlusion_properties();
		flicker_properties();
		rhythm_properties();
		sound_properties();
		entrance_properties(false);
		entrance_properties(true);
		motion_properties();
		shaft_properties();
		surface_properties();
	}
	const Global base;
	const RowLinks links{ &def.global.links, &def, "" };
	const auto rows_of = [&](std::initializer_list<float Global::*> fields) {
		std::vector<Row> rows;
		for (const auto& d : global_fields()) {
			if (std::find(fields.begin(), fields.end(), d.field) == fields.end()) continue;
			Row r;
			r.key = d.key;
			r.label = d.label;
			r.number = &(def.global.*(d.field));
			r.def = base.*(d.field);
			r.min = d.min;
			r.max = d.max;
			r.links = &links;
			rows.push_back(r);
		}
		return rows;
	};
	const auto section = [&](const char* label, std::vector<Row> rows) {
		bool edited = false;
		if (section_header(label, true, rows, nullptr, &clip_, &edited)) for (const Row& r : rows) if (draw_row(r, &clip_)) { edited = true; changed(r.label); }
		if (edited && dirty_.empty()) changed(label);
	};
	ImGui::PushID("global");
	section("基本", rows_of({ &Global::brightness, &Global::scale, &Global::aspect }));
	section("レンズ全体の色収差", rows_of({ &Global::chroma }));
	section("色の調整", rows_of({ &Global::contrast, &Global::saturation }));
	ImGui::PopID();
	ImGui::Spacing();
	ImGui::PushStyleColor(ImGuiCol_Text, color(g_theme.text_dim));
	ImGui::TextWrapped("光源の位置・明るさ・大きさ・色・進行など、時間で動かす値と、光源の細かい設定は、AviUtl2 の設定項目にあります。");
	ImGui::PopStyleColor();
}

//--- オブジェクトの設定項目の1行 ---
void Editor::item_label(const char* label) {
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(label);
	ImGui::SameLine(ImGui::GetContentRegionAvail().x * g_theme.label_ratio);
	ImGui::SetNextItemWidth(-1);
}

void Editor::item_note(const char* text) {
	ImGui::PushStyleColor(ImGuiCol_Text, color(g_theme.text_dim));
	ImGui::TextWrapped("%s", text);
	ImGui::PopStyleColor();
}

int Editor::item_select(const char* label, const wchar_t* name, const FILTER_ITEM_SELECT::ITEM* list, int now) {
	item_label(label);
	std::string shown;
	for (const auto* i = list; i->name; i++) if (i->value == now) shown = wide_to_utf8(i->name);
	if (!ImGui::BeginCombo((std::string("##") + label).c_str(), shown.c_str())) return now;
	int picked = now;
	for (const auto* i = list; i->name; i++) {
		const std::string text = wide_to_utf8(i->name);
		if (ImGui::Selectable(text.c_str(), i->value == now) && i->value != now) {
			picked = i->value;
			defer([name, text, value = std::to_string(i->value)] { host::write_focus_item(name, text, value); });
		}
	}
	ImGui::EndCombo();
	return picked;
}

// zero は、値が 0 のときに数値の代わりに出す言葉
bool Editor::item_track(const char* label, const wchar_t* name, double* value, double min, double max, const char* format, const char* zero) {
	item_label(label);
	float v = static_cast<float>(*value);
	const float speed = max > 100 ? 1.0f : static_cast<float>(max - min) / 400;
	const bool edited = ImGui::DragFloat((std::string("##") + label).c_str(), &v, speed, static_cast<float>(min), static_cast<float>(max), zero && v == 0 ? zero : format, ImGuiSliderFlags_AlwaysClamp);
	if (edited) *value = v;
	if (ImGui::IsItemHovered() && !ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
	if (ImGui::IsItemDeactivatedAfterEdit()) defer([name, v] { host::write_focus_track(name, v); });
	return edited;
}

bool Editor::item_percent(const char* label, const wchar_t* name, float* value, float max, const char* zero) {
	double v = *value * 100.0;
	if (!item_track(label, name, &v, 0, max * 100.0, "%.1f%%", zero)) return false;
	*value = static_cast<float>(v / 100);
	return true;
}

bool Editor::item_check(const char* label, const wchar_t* name, bool* value) {
	item_label(label);
	if (!ImGui::Checkbox((std::string("##") + label).c_str(), value)) return false;
	defer([name, on = *value] { host::write_focus_item(name, on ? "1" : "0", ""); });
	return true;
}

std::string Editor::layer_label(int layer) const {
	const std::string number = "レイヤー" + std::to_string(layer);
	for (const host::LayerEntry& e : layers_) if (e.layer + 1 == layer && !e.name.empty()) return number + ": " + e.name;
	return number;
}

int Editor::layer_choices(int now) {
	int picked = -1;
	if (ImGui::IsWindowAppearing()) defer([this] { layers_ = host::list_layers(); });
	for (const host::LayerEntry& e : layers_) if (ImGui::Selectable(layer_label(e.layer + 1).c_str(), e.layer + 1 == now)) picked = e.layer + 1;
	return picked;
}

bool Editor::item_layer(const char* label, const wchar_t* name, int* layer, const char* automatic) {
	item_label(label);
	if (!ImGui::BeginCombo((std::string("##") + label).c_str(), *layer > 0 ? layer_label(*layer).c_str() : automatic)) return false;
	int picked = ImGui::Selectable(automatic, *layer == 0) ? 0 : -1;
	picked = std::max(picked, layer_choices(*layer));
	ImGui::EndCombo();
	if (picked < 0 || picked == *layer) return false;
	*layer = picked;
	defer([name, picked] { host::write_focus_track(name, picked); });
	return true;
}

// 光源の決め方。フレアのデータではなく、オブジェクトの設定項目に書く
void Editor::source_properties() {
	using host::LightKind;
	namespace item = host::item;
	if (!plain_header("光源", true)) return;
	host::LightOptions& o = focus_.settings.source;
	ImGui::PushID("source");
	const LightKind before = o.kind;
	o.kind = static_cast<LightKind>(item_select("種類", item::kSource, item::kSourceList, static_cast<int>(o.kind)));
	if (o.kind != before) {
		focus_.has_snapshot = false; // 本体が描き直すまで、前の種類の光源を出しておく
		focus_.snapshot = host::LightSnapshot{};
	}
	if (o.kind == LightKind::Point || o.kind == LightKind::Space) {
		const int count = item_select("追加の数", item::kExtraCount, item::kExtraCountList, o.extra_count);
		const bool changed = count != o.extra_count || o.kind != before;
		o.extra_count = count;
		if (o.kind == LightKind::Space) {
			for (int i = -1; i < o.extra_count; i++) {
				const int point = i < 0 ? static_cast<int>(host::PointLight) : host::PointExtra + i;
				double& z = i < 0 ? focus_.settings.light_z : o.extra[i].z;
				item_label(i < 0 ? "奥行き Z" : ("奥行き Z" + std::to_string(i + 2)).c_str());
				float value = static_cast<float>(z);
				ImGui::PushID(point);
				if (ImGui::DragFloat("##z", &value, 4.0f, -8000.0f, 8000.0f, "%.1f")) {
					z = value;
					host::place_points(&focus_.settings, focus_.snapshot, focus_.scene_w, focus_.scene_h);
				}
				if (ImGui::IsItemDeactivatedAfterEdit()) defer([point, p = focused_point(point)] { host::write_focus_point(point, p.x, p.y, &p.z); });
				ImGui::PopID();
				tooltip("プラスで奥、マイナスで手前。カメラからの距離で、大きさと明るさが変わる(「カメラ」の設定項目)");
			}
		}
		if (changed) host::place_points(&focus_.settings, focus_.snapshot, focus_.scene_w, focus_.scene_h);
	} else {
		const char* automatic = o.kind == LightKind::Object || (o.kind == LightKind::Outline && focus_.is_object) ? "自動(すぐ上のオブジェクト)" : focus_.is_object ? "自動(下の絵の全体)" : "自動(掛けている画像)";
		item_layer("対象", item::kLayer, &o.layer, automatic);
		std::string state;
		if (focus_.has_snapshot) {
			const size_t n = focus_.snapshot.lights.size();
			state = !focus_.snapshot.found ? "対象がこのフレームにありません" : n ? "光源 " + std::to_string(n) + "個" : o.kind == LightKind::Spots ? "明るい部分が見つかりません。「しきい値」を下げてください" : "光源がありません";
		} else {
			state = "本体の画面に描かれると、ここに反映されます";
		}
		item_note(state.c_str());
	}
	if (focus_.has_snapshot && (o.kind == LightKind::Space || o.kind == LightKind::Object)) {
		using View = host::LightSnapshot::View;
		const View v = focus_.snapshot.view;
		item_note(v == View::Camera ? "視点: カメラ制御" : v == View::Edit ? "視点: 編集用の視点" : "視点: 標準(このフレアはカメラ制御の対象になっていません)");
	}
	ImGui::PopID();
	ImGui::Spacing();
}

// もののすき間から差す光
void Editor::shaft_properties() {
	namespace item = host::item;
	ShaftParams& s = focus_.settings.shafts;
	if (!plain_header("光の筋", s.kind != ShaftKind::None)) return;
	ImGui::PushID("shafts");
	s.kind = static_cast<ShaftKind>(item_select("種類", item::kShafts, item::kShaftsList, static_cast<int>(s.kind)));
	const bool shadow = s.kind == ShaftKind::AlphaShadow || s.kind == ShaftKind::DarkShadow, by_alpha = s.kind == ShaftKind::AlphaShadow || s.kind == ShaftKind::Alpha;
	if (s.kind == ShaftKind::None) {
		item_note("文字や木のすき間から、光が差しているように見せます");
	} else {
		item_layer("使う絵", item::kShaftLayer, &focus_.settings.shaft_layer, !focus_.is_object ? "自動(掛けている画像)" : by_alpha ? "自動(すぐ上のオブジェクト)" : "自動(下の絵の全体)");
		item_percent("強さ", item::kShaftStrength, &s.strength, 10);
		item_percent("長さ", item::kShaftLength, &s.length, 4);
		tooltip(shadow ? "影が伸びる長さ" : "光が伸びる長さ");
		item_percent("届く範囲", item::kShaftReach, &s.reach, 10);
		tooltip("光源から、光が見えなくなる所まで。100% で画面の短い辺と同じ");
		item_percent("やわらかさ", item::kShaftSoft, &s.soft);
		if (shadow) item_percent("影の濃さ", item::kShaftContrast, &s.contrast);
		if (!by_alpha) {
			item_percent("しきい値", item::kShaftThreshold, &s.threshold);
			item_percent("なだらかさ", item::kShaftFeather, &s.feather);
		}
		item_note(focus_.has_snapshot && !focus_.snapshot.shaft_picture ? "使う絵がこのフレームにありません" : "本体の画面に出ます。このプレビューには出ません");
	}
	ImGui::PopID();
	ImGui::Spacing();
}

// 下の絵や輪郭に当たる光
void Editor::surface_properties() {
	namespace item = host::item;
	SurfaceParams& s = focus_.settings.surface;
	if (!plain_header("照り返し", s.kind != SurfaceKind::None)) return;
	ImGui::PushID("surface");
	s.kind = static_cast<SurfaceKind>(item_select("種類", item::kSurface, item::kSurfaceList, static_cast<int>(s.kind)));
	if (s.kind == SurfaceKind::None) {
		item_note("下の絵や文字に、フレアの光が当たっているように見せます");
	} else {
		item_layer("当てる絵", item::kSurfaceLayer, &focus_.settings.surface_layer, !focus_.is_object ? "自動(掛けている画像)" : s.kind == SurfaceKind::Rim ? "自動(すぐ上のオブジェクト)" : "自動(下の絵の全体)");
		item_percent("強さ", item::kSurfaceStrength, &s.strength, 10);
		item_percent("届く範囲", item::kSurfaceReach, &s.reach, 10);
		tooltip("光源から、光が届かなくなる所まで。100% で画面の短い辺と同じ");
		if (s.kind == SurfaceKind::Whole) {
			item_percent("凹凸", item::kSurfaceRelief, &s.relief);
			tooltip("絵の明るい所を高いとみなして、光源のほうを向いた面を明るくする");
		}
		item_percent("輪郭の光", item::kSurfaceRim, &s.rim, 10);
		item_percent("輪郭の太さ", item::kSurfaceRimWidth, &s.rim_width, 0.2f);
		tooltip("オブジェクトの絵に当てるときだけ、光源のほうを向いた縁が光る");
		item_note(focus_.has_snapshot && !focus_.snapshot.surface_picture ? "当てる絵がこのフレームにありません" : "本体の画面に出ます。このプレビューには出ません");
	}
	ImGui::PopID();
	ImGui::Spacing();
}

// 光源をものの後ろに隠す
void Editor::occlusion_properties() {
	using host::OcclusionKind;
	using host::LightKind;
	namespace item = host::item;
	host::OcclusionOptions& q = focus_.settings.occlusion;
	if (!plain_header("遮蔽(ものの後ろに隠す)", q.used())) return;
	ImGui::PushID("occlusion");
	bool image_left = !focus_.is_object, first_above = true; // 「自動」の説明を、選ばれる順番に合わせる
	bool on_layer = false;                                   // レイヤーのオブジェクトに隠れることがあるか
	const auto occluder = [&](host::OccluderOptions& o, const item::OccluderNames& n) {
		const bool by_alpha = o.kind == OcclusionKind::Alpha;
		const bool own = !focus_.is_object && (!by_alpha || image_left);
		item_layer("隠すもの", n.layer, &o.layer, own ? "自動(掛けている画像)" : !by_alpha ? "自動(下の絵の全体)" : first_above ? "自動(すぐ上のオブジェクト)" : "自動(その上のオブジェクト)");
		on_layer |= o.layer > 0 || (by_alpha && !own);
		if (o.layer == 0 && by_alpha) (own ? image_left : first_above) = false;
		if (by_alpha) return;
		item_percent("しきい値", n.threshold, &o.threshold);
		item_percent("なだらかさ", n.soft, &o.soft);
	};
	q.first.kind = static_cast<OcclusionKind>(item_select("隠し方", item::kOcclusion, item::kOcclusionList, static_cast<int>(q.first.kind)));
	if (q.used()) {
		occluder(q.first, { item::kOcclusion, item::kOcclusionLayer, item::kOcclusionThreshold, item::kOcclusionSoft });
		q.extra_count = item_select("追加の数", item::kOccluderCount, item::kExtraCountList, q.extra_count);
		tooltip("隠すものを増やす。重なっている所は二重に数えない");
		for (int i = 0; i + 1 < q.count(); i++) {
			host::OccluderOptions& o = q.extra[static_cast<size_t>(i)];
			ImGui::PushID(i);
			ImGui::Separator();
			o.kind = static_cast<OcclusionKind>(item_select(("隠し方" + std::to_string(i + 2)).c_str(), item::kOccluder[i].kind, item::kOccluderList, static_cast<int>(o.kind)));
			occluder(o, item::kOccluder[i]);
			ImGui::PopID();
		}
		if (q.count() > 1) ImGui::Separator();
		item_percent("光源の大きさ", item::kOcclusionRadius, &q.radius, 1, "点");
		tooltip("大きいほど、ゆっくり隠れる。100% で画面の短い辺と同じ半径");
		item_percent("弱め方", item::kOcclusionStrength, &q.strength);
		tooltip("完全に隠れたときに、フレアの明るさを減らす割合");
		item_percent("大きさも変える", item::kOcclusionShrink, &q.shrink, 1, "変えない");
		const LightKind kind = focus_.settings.source.kind;
		if (kind != LightKind::Point && on_layer) {
			item_check("手前のものだけに隠れる", item::kOcclusionDepth, &q.depth);
			tooltip("切ると、光源より奥にあるオブジェクトにも隠れる");
		}
		// 隠れ具合は本体が描いたときに決まる
		const std::vector<float>& hidden = focus_.snapshot.hidden;
		const std::vector<bool>& there = focus_.snapshot.occluders;
		const auto missing = std::count(there.begin(), there.end(), false);
		if (!focus_.has_snapshot) item_note("本体の画面に描かれると、ここに反映されます");
		else if (missing && missing == static_cast<ptrdiff_t>(there.size())) item_note("隠すものがこのフレームにありません");
		else if (hidden.size() == 1) item_note(("いまの隠れ具合: " + std::to_string(std::lround(hidden[0] * 100)) + "%").c_str());
		else if (!hidden.empty()) item_note(("隠れている光源: " + std::to_string(std::count_if(hidden.begin(), hidden.end(), [](float h) { return h > 0.5f; })) + " / " + std::to_string(hidden.size()) + "個").c_str());
		if (focus_.has_snapshot && missing && missing < static_cast<ptrdiff_t>(there.size())) {
			std::string which;
			for (size_t i = 0; i < there.size(); i++) if (!there[i]) which += (which.empty() ? "" : "・") + std::to_string(i + 1);
			item_note(("隠すもの " + which + " は、このフレームにありません").c_str());
		}
	}
	ImGui::PopID();
	ImGui::Spacing();
}

void Editor::flicker_properties() {
	namespace item = host::item;
	host::FlareSettings& s = focus_.settings;
	FlickerParams& k = s.flicker;
	if (!plain_header("ちらつき・きらめき", k.kind != FlickerKind::None || s.twinkle > 0)) return;
	ImGui::PushID("flicker");
	k.kind = static_cast<FlickerKind>(item_select("種類", item::kFlicker, item::kFlickerList, static_cast<int>(k.kind)));
	if (k.kind != FlickerKind::None) {
		double speed = k.speed, seed = k.seed;
		if (item_track("速さ", item::kFlickerSpeed, &speed, 0, 60, "%.2f 回/秒", "止める")) k.speed = static_cast<float>(speed);
		item_percent("量", item::kFlickerAmount, &k.amount);
		if (k.kind == FlickerKind::Blink) item_percent("不規則さ", item::kFlickerIrregular, &k.irregular, 1, "同じ間隔");
		item_percent("大きさも変える", item::kFlickerSize, &k.size, 1, "変えない");
		if (item_track("シード", item::kFlickerSeed, &seed, 0, 9999, "%.0f")) k.seed = static_cast<uint32_t>(std::lround(seed));
		item_check("光源ごとに変える", item::kFlickerEach, &k.each);
	}
	item_track("きらめきの量", item::kTwinkle, &s.twinkle, 0, 100, "%.1f%%", "なし");
	tooltip("Glint・Multi-Glint・Spike Ball・Sparkle・Shimmer・Hoop の筋や粒を、1つずつゆらす");
	if (s.twinkle > 0) item_track("きらめきの速さ", item::kTwinkleSpeed, &s.twinkle_speed, 0, 60, "%.2f 回/秒", "止める");
	if (!playing_) item_note("動きは、プレビューの上の ▶ で確かめられます");
	ImGui::PopID();
	ImGui::Spacing();
}

// 強さが最大のときに、何をどれだけ変えるか
void Editor::response_rows(Response* to, const wchar_t* brightness, const wchar_t* scale, const wchar_t* const (&knobs)[4]) {
	const auto row = [&](const char* label, const wchar_t* name, float* value, double max, const char* help) {
		double v = *value * 100.0;
		if (item_track(label, name, &v, -100, max, "%+.0f%%", "変えない")) *value = static_cast<float>(v / 100);
		tooltip(help);
	};
	row("明るさ", brightness, &to->brightness, 1000, "強さが最大のときに足す明るさ。100% で2倍、-100% で消える");
	row("大きさ", scale, &to->scale, 1000, "強さが最大のときに足す大きさ。100% で2倍");
	const FlareDef& def = doc_.flare();
	bool any = false;
	for (int i = 0; i < kKnobs; i++) {
		const auto k = static_cast<size_t>(i);
		if (!knob_used(def, i) && to->knobs[k] == 0) continue;
		any = true;
		row(knob_label(def, i).c_str(), knobs[i], &to->knobs[k], 100, "強さが最大のときに、つまみを動かす量。100% で、つまみを 100 にしたのと同じ");
	}
	if (!any) item_note("要素ごとの値を動かすには、先にその項目をつまみにつなぎます");
}

void Editor::rhythm_properties() {
	namespace item = host::item;
	host::RhythmOptions& o = focus_.settings.rhythm;
	RhythmParams& r = o.params;
	if (!plain_header("リズム(BPM に合わせる)", r.kind != RhythmKind::None)) return;
	ImGui::PushID("rhythm");
	r.kind = static_cast<RhythmKind>(item_select("動き", item::kRhythm, item::kRhythmList, static_cast<int>(r.kind)));
	if (r.kind != RhythmKind::None) {
		r.step = static_cast<RhythmStep>(item_select("間隔", item::kRhythmStep, item::kRhythmStepList, static_cast<int>(r.step)));
		item_track("BPM", item::kRhythmBpm, &o.bpm, 0, 999, "%.2f", "グリッドに合わせる");
		tooltip("0 なら、タイムラインのグリッド(BPM)に合わせる。数字を入れると、このオブジェクトの先頭を1拍目にする");
		double shift = r.shift * 100.0;
		if (item_track("ずれ", item::kRhythmShift, &shift, -100, 100, "%+.1f%%", "なし")) r.shift = static_cast<float>(shift / 100);
		tooltip("間隔に対する割合。プラスで遅らせる");
		if (r.kind != RhythmKind::Wave) item_percent("光る長さ", item::kRhythmTail, &r.tail);
		item_percent("1拍目のほかを弱める", item::kRhythmAccent, &r.accent, 1, "なし");
		item_check("光源を順番に光らせる", item::kRhythmChain, &r.chain);
		tooltip("光源が2つ以上あるときに、1つずつ順番に光らせる。番の来ていない光源は暗くなる");
		response_rows(&o.to, item::kRhythmBrightness, item::kRhythmScale, item::kRhythmKnob);
		if (o.bpm <= 0) {
			const TempoSection* now = o.sections.empty() ? nullptr : &o.sections.front();
			for (const TempoSection& t : o.sections) if (t.start <= focus_.settings.scene_start + focus_.settings.time) now = &t;
			char text[96] = "グリッド(BPM)を読めないので、120 BPM で動かします";
			if (now) std::snprintf(text, sizeof(text), "いまのグリッド: %.2f BPM、%d拍子", now->tempo, now->beat);
			item_note(text);
		}
		if (!playing_) item_note("動きは、プレビューの上の ▶ で確かめられます");
	}
	ImGui::PopID();
	ImGui::Spacing();
}

void Editor::sound_properties() {
	namespace item = host::item;
	using host::SoundFrom;
	host::SoundOptions& o = focus_.settings.sound;
	if (!plain_header("音に反応", o.from != SoundFrom::None)) return;
	ImGui::PushID("sound");
	o.from = static_cast<SoundFrom>(item_select("聞く音", item::kSound, item::kSoundList, static_cast<int>(o.from)));
	if (o.from != SoundFrom::None) {
		if (o.from == SoundFrom::Timeline) {
			item_layer("レイヤー", item::kSoundLayer, &o.layer, "自動(鳴っている長い音声)");
		} else {
			item_label("ファイル");
			const size_t cut = o.file.find_last_of("\\/");
			const std::string name = o.file.empty() ? "選ぶ…" : cut == std::string::npos ? o.file : o.file.substr(cut + 1);
			if (ImGui::Button((name + "##file").c_str(), { -1, 0 })) defer([this] {
				const std::wstring path = ask_open(hwnd_, L"音声・動画\0*.wav;*.mp3;*.m4a;*.aac;*.flac;*.ogg;*.mp4;*.mov;*.avi;*.mkv\0すべてのファイル\0*.*\0");
				if (!path.empty()) host::write_focus_item(item::kSoundFile, wide_to_utf8(path.c_str()), "");
			});
			tooltip(o.file.empty() ? "このオブジェクトの先頭から鳴るものとして調べる" : o.file.c_str());
		}
		SoundParams& p = o.params;
		p.band = static_cast<SoundBand>(item_select("音域", item::kSoundBand, item::kSoundBandList, static_cast<int>(p.band)));
		// 今の音の大きさ。明るい部分が、反応する範囲
		host::FlareSettings now = focus_.settings;
		if (playing_) now.time = play_moment();
		const host::SoundMeter m = host::measure_sound(now);
		item_label("いまの音");
		const ImVec2 at = ImGui::GetCursorScreenPos(), size(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight());
		const auto x = [&](float db) { return at.x + size.x * std::clamp((db + 60) / 60, 0.0f, 1.0f); };
		ImDrawList* dl = ImGui::GetWindowDrawList();
		dl->AddRectFilled(at, { at.x + size.x, at.y + size.y }, ImGui::GetColorU32(ImGuiCol_FrameBg), g_theme.rounding);
		dl->AddRectFilled({ x(p.low), at.y }, { std::max(x(p.high), x(p.low) + 1), at.y + size.y }, color32(g_theme.accent, 0.18f));
		if (m.db > -60) dl->AddRectFilled({ at.x, at.y + size.y * 0.3f }, { x(m.db), at.y + size.y * 0.7f }, color32(g_theme.accent, 0.35f + 0.65f * m.level), g_theme.rounding * 0.5f);
		char text[64];
		if (m.db <= Loudness::kSilence) std::snprintf(text, sizeof(text), "無音");
		else std::snprintf(text, sizeof(text), "%.0f dB / 反応 %.0f%%", m.db, m.level * 100);
		dl->AddText({ at.x + (size.x - ImGui::CalcTextSize(text).x) * 0.5f, at.y + ImGui::GetStyle().FramePadding.y }, color32(g_theme.text), text);
		ImGui::Dummy(size);
		tooltip("左端が -60 dB、右端が 0 dB。色の付いた所が、反応する範囲");
		double low = p.low, high = p.high, release = p.release;
		if (item_track("反応の始まり", item::kSoundLow, &low, -80, 0, "%.1f dB")) p.low = static_cast<float>(low);
		if (item_track("反応の最大", item::kSoundHigh, &high, -80, 0, "%.1f dB")) p.high = static_cast<float>(high);
		if (ImGui::Button("反応の範囲を自動で決める", { -1, 0 })) defer([] { host::fit_focus_sound(); });
		tooltip("フレアの長さの間に鳴る音を調べて、上の2つを決める");
		if (item_track("余韻", item::kSoundRelease, &release, 0, kMaxRelease, "%.2f 秒", "なし")) p.release = static_cast<float>(release);
		item_track("ずれ", item::kSoundShift, &p.shift, -3600, 3600, "%+.2f 秒", "なし");
		tooltip("プラスで、先の音に反応する");
		response_rows(&o.to, item::kSoundBrightness, item::kSoundScale, item::kSoundKnob);
		if (o.clips.empty()) item_note(o.from == SoundFrom::File ? "ファイルを選んでください" : "このフレームの近くに、音声ファイルのオブジェクトがありません");
	}
	ImGui::PopID();
	ImGui::Spacing();
}

// 明るさの移り変わり。順番にずらすときは、最初・真ん中・最後の3つを重ねる
void Editor::entrance_curve(const EntranceParams& p, bool leaving) {
	const ImVec2 at = ImGui::GetCursorScreenPos(), size(std::max(ImGui::GetContentRegionAvail().x, 8.0f), ImGui::GetFrameHeight() * g_theme.curve_rows);
	ImDrawList* dl = ImGui::GetWindowDrawList();
	dl->AddRectFilled(at, { at.x + size.x, at.y + size.y }, ImGui::GetColorU32(ImGuiCol_FrameBg), g_theme.rounding);
	const int steps = std::clamp(static_cast<int>(size.x / 2), 16, 400), lines = p.spread > 0 ? 3 : 1;
	const auto level = [&](float x, float place) {
		EntranceState s;
		(leaving ? s.leave : s.enter) = p;
		(leaving ? s.at.leave : s.at.enter) = leaving ? 1 - x : x;
		return entrance_gain(s, { p.order == EntranceOrder::Distant ? 1 - place : place, place, place }).brightness;
	};
	float top = 1;
	for (int i = 0; i <= steps; i++) top = std::max(top, level(static_cast<float>(i) / static_cast<float>(steps), 0));
	const float pad = g_theme.gap * 0.5f;
	const auto y = [&](float v) { return at.y + size.y - pad - (size.y - pad * 2) * std::min(v / top, 1.0f); };
	dl->AddLine({ at.x, y(1) }, { at.x + size.x, y(1) }, color32(g_theme.text_dim, 0.35f));
	for (int k = lines - 1; k >= 0; k--) {
		std::vector<ImVec2> points;
		for (int i = 0; i <= steps; i++) {
			const float x = static_cast<float>(i) / static_cast<float>(steps);
			points.push_back({ at.x + size.x * x, y(level(x, static_cast<float>(k) * 0.5f)) });
		}
		dl->AddPolyline(points.data(), static_cast<int>(points.size()), color32(g_theme.accent, 1 - 0.32f * static_cast<float>(k)), 1.5f);
	}
	if (playing_) {
		const host::FlareSettings& s = focus_.settings;
		const EntranceTime now = entrance_time(s.enter, s.leave, play_moment(), s.time_total, 0);
		const float x = leaving ? 1 - now.leave : now.enter;
		if (x > 0 && x < 1) dl->AddLine({ at.x + size.x * x, at.y }, { at.x + size.x * x, at.y + size.y }, color32(g_theme.text, 0.8f));
	}
	ImGui::Dummy(size);
	tooltip(lines > 1 ? "明るさの移り変わり。濃い線が最初の要素、薄い線が最後の要素。横の線が元の明るさ" : "明るさの移り変わり。横の線が元の明るさ");
}

void Editor::entrance_properties(bool leaving) {
	namespace item = host::item;
	EntranceParams& p = leaving ? focus_.settings.leave : focus_.settings.enter;
	const item::EntranceNames& n = leaving ? item::kLeave : item::kEnter;
	if (!plain_header(leaving ? "退場" : "登場", p.kind != EntranceKind::None)) return;
	ImGui::PushID(leaving ? "leave" : "enter");
	p.kind = static_cast<EntranceKind>(item_select("動き", n.kind, leaving ? item::kLeaveList : item::kEnterList, static_cast<int>(p.kind)));
	if (p.kind != EntranceKind::None) {
		const Watch mine = leaving ? Watch::Leave : Watch::Enter;
		const auto track = [&](const char* label, const wchar_t* name, float* value, double unit, double min, double max, const char* format, const char* zero, const char* help) {
			double v = *value * unit;
			if (item_track(label, name, &v, min, max, format, zero)) *value = static_cast<float>(v / unit);
			if (help) tooltip(help);
		};
		entrance_curve(p, leaving);
		const bool on = playing_ && watch_ == mine;
		if (ImGui::Button(on ? "止める" : leaving ? "退場を見る" : "登場を見る", { -1, 0 })) play(mine);
		tooltip("プレビューの中だけで、繰り返し再生する");
		track("長さ", n.length, &p.length, 1, 0, 60, "%.2f 秒", "なし", "登場と退場を足してオブジェクトより長いときは、同じ割合で縮める");
		if (p.kind == EntranceKind::Fade) track("加減速", n.ease, &p.ease, 100, -100, 100, "%+.0f%%", "なめらか", leaving ? "プラスで終わりに速く、マイナスではじめに速く変わる" : "プラスではじめに速く、マイナスであとから速く変わる");
		else track(p.kind == EntranceKind::Flash ? "光の強さ" : p.kind == EntranceKind::Flicker ? "ちらつきの強さ" : "はずむ強さ", n.strength, &p.strength, 100, 0, 200, "%.0f%%", nullptr, nullptr);
		if (p.kind == EntranceKind::Flicker) {
			double seed = p.seed;
			if (item_track("シード", n.seed, &seed, 0, 9999, "%.0f")) p.seed = static_cast<uint32_t>(std::lround(seed));
		}
		track("順番にずらす", n.spread, &p.spread, 100, 0, 100, "%.0f%%", "一緒に", leaving ? "要素を1つずつ順番に消す。全体の長さは変わらない" : "要素を1つずつ順番に出す。全体の長さは変わらない");
		if (p.spread > 0) {
			p.order = static_cast<EntranceOrder>(item_select("ずらす順番", n.order, item::kEntranceOrderList, static_cast<int>(p.order)));
			if (p.order == EntranceOrder::Lights && (!focus_.settings.lights || focus_.settings.lights->size() < 2)) item_note("光源が1つなので、一緒に動きます");
		}
		item_note(leaving ? "終わりの値" : "始まりの値");
		track("明るさ", n.brightness, &p.brightness, 100, 0, 1000, "%.0f%%", nullptr, "100% で、明るさを変えない");
		track("大きさ", n.scale, &p.scale, 100, 0, 1000, "%.0f%%", nullptr, "100% で、大きさを変えない");
		track("回転", n.rotation, &p.rotation, 1, -3600, 3600, "%+.1f 度", "変えない", nullptr);
		track("X", n.x, &p.x, 1, -8000, 8000, "%+.0f", "動かさない", "光源を、この分だけ横にずらした所から動かす(退場では、そこへ動かす)");
		track("Y", n.y, &p.y, 1, -8000, 8000, "%+.0f", "動かさない", "光源を、この分だけ縦にずらした所から動かす(退場では、そこへ動かす)");
		const FlareDef& def = doc_.flare();
		for (int i = 0; i < kKnobs; i++) {
			const auto k = static_cast<size_t>(i);
			if (knob_used(def, i) || p.knobs[k] != 0) track(knob_label(def, i).c_str(), n.knob[k], &p.knobs[k], 100, -100, 100, "%+.0f", "変えない", "つまみを、この分だけ動かした所から始める(退場では、そこで終わる)");
		}
		if (!playing_) item_note("止めているときのプレビューは、登場が終わった姿です");
	}
	ImGui::PopID();
	ImGui::Spacing();
}

void Editor::motion_properties() {
	double& angle = focus_.settings.shutter;
	if (!plain_header("モーションブラー", angle > 0)) return;
	ImGui::PushID("motion");
	item_track("シャッター角度", host::item::kShutter, &angle, 0, kMaxShutterAngle, "%.0f 度", "ぼかさない");
	tooltip("シャッターを開けておく長さ。180 度で1フレームの半分、360 度で1フレームの間ずっと");
	const auto choose = [&](const char* label, double value) {
		if (ImGui::Button(label) && host::write_focus_track(host::item::kShutter, value)) angle = value;
		ImGui::SameLine();
	};
	choose("なし", 0);
	choose("映画 (180 度)", 180);
	choose("長め (360 度)", 360);
	ImGui::NewLine();
	item_note(angle > 0 ? "本体の画面で、速く動いた光がぼけます。このプレビューは、ぼかさずに出します" : "速く動く光を、動いた向きにぼかします");
	ImGui::PopID();
	ImGui::Spacing();
}

void Editor::element_properties(Element& e) {
	const Element base = make_element(e.type);
	const TypeDesc& desc = type_desc(e.type);
	ImGui::PushID(doc_.current());
	ImGui::TextColored(color(g_theme.accent), "%s", desc.label);
	if (e.name != desc.label) {
		ImGui::SameLine();
		ImGui::TextUnformatted(e.name.c_str());
	}
	if (doc_.selection().size() > 1) {
		ImGui::SameLine();
		ImGui::TextDisabled("(ほか%d個を選択中。項目が変わるのはこの要素だけ)", static_cast<int>(doc_.selection().size()) - 1);
	}
	if (e.locked) ImGui::TextDisabled("ロック中なので変更できません");
	ImGui::BeginDisabled(e.locked);

	const auto common = [&](std::vector<Row>& rows, float Element::*field, const char* unit = "") {
		for (const auto& d : common_fields()) {
			if (d.field != field) continue;
			Row r;
			r.key = d.key;
			r.label = d.label;
			r.number = &(e.*field);
			r.def = base.*field;
			r.min = d.min;
			r.max = d.max;
			r.unit = unit;
			rows.push_back(r);
		}
	};
	const auto pair = [&](std::vector<Row>& rows, const char* key, const char* label, float* v, float def) {
		Row r;
		r.key = key;
		r.label = label;
		r.number = v;
		r.def = def;
		r.min = -kMaxOffset;
		r.max = kMaxOffset;
		rows.push_back(r);
	};
	const auto check = [&](std::vector<Row>& rows, const char* key, const char* label, bool* v, bool def) {
		Row r;
		r.key = key;
		r.label = label;
		r.check = v;
		r.def = def ? 1.0f : 0.0f;
		rows.push_back(r);
	};
	const RowLinks links{ &e.links, &doc_.edit(), e.name };
	// extra は、行のほかに描くもの(変わったら true)
	const auto section = [&](const char* label, bool open, std::vector<Row> rows, std::vector<ColorStop>* gradient = nullptr, const std::function<bool()>& extra = nullptr) {
		bool edited = false;
		for (Row& r : rows) if (r.number && find_slot(e, r.key).value) r.links = &links;
		if (section_header(label, open, rows, gradient, &clip_, &edited)) {
			ImGui::PushID(label);
			if (extra && extra()) edited = true;
			for (const Row& r : rows) if (draw_row(r, &clip_)) { edited = true; changed(r.label); }
			ImGui::PopID();
		}
		if (edited && dirty_.empty()) changed(label);
	};
	const auto label_cell = [&](const char* label) {
		ImGui::AlignTextToFramePadding();
		const float w = ImGui::GetContentRegionAvail().x;
		ImGui::TextColored(color(mix(g_theme.text, g_theme.text_dim, 0.4f)), "%s", label);
		ImGui::SameLine(w * g_theme.label_ratio);
	};

	std::vector<Row> rows;
	const auto param_row = [&](size_t i) {
		const ParamDesc& d = desc.params[i];
		Row r;
		r.key = std::string("params.") + d.key;
		r.label = d.label;
		r.number = &e.params[i];
		r.def = d.def;
		r.min = d.min;
		r.max = d.max;
		r.integer = d.integer;
		return r;
	};
	size_t last = desc.params.size();
	if (e.type == ElementType::LensGhosts) {
		// レンズの項目は、形の項目と分けていちばん上に出す
		last = iris::Own;
		rows.clear();
		int kind = static_cast<int>(e.params[lens_ghosts::Lens]);
		for (size_t i = iris::Own; i < desc.params.size(); i++) rows.push_back(param_row(i));
		Row& r = rows[lens_ghosts::Lens - iris::Own];
		r.choice = &kind;
		r.choices = desc.params[lens_ghosts::Lens].choices;
		section("レンズ", true, rows, nullptr, [&] { lens_view(e); return false; });
		e.params[lens_ghosts::Lens] = static_cast<float>(kind);
		if (ImGui::Button("色を変える")) { e.seed = next_seed(e.seed); changed("色を変える"); }
		tooltip("反射を減らすコーティングの組み合わせを変える。並びと大きさは変わらない(「動きとばらつき」のシードと同じ)");
		same_line_if_fits(button_width("Iris に分ける"));
		if (ImGui::Button("Iris に分ける")) defer([this] { doc_.split_ghosts(); });
		tooltip("今の並びを、1つずつ直せる Iris にして、1つのグループにまとめる。見た目はほぼ同じ(レンズの縁での欠けは無くなる)。Ctrl+Z で戻せる");
	}

	rows.clear();
	common(rows, &Element::brightness);
	common(rows, &Element::size);
	common(rows, &Element::aspect);
	common(rows, &Element::rotation, "°");
	if (e.type != ElementType::LensTexture) common(rows, &Element::position);
	section("基本", true, rows, nullptr, [&] {
		label_cell("合成");
		ImGui::SetNextItemWidth(-1);
		int blend = static_cast<int>(e.blend);
		if (!ImGui::Combo("##blend", &blend, "加算\0スクリーン\0")) return false;
		e.blend = static_cast<BlendMode>(blend);
		return true;
	});

	rows.clear();
	common(rows, &Element::spectrum);
	if (e.type != ElementType::LensTexture) common(rows, &Element::chroma);
	section("色", true, rows, &e.gradient, [&] { return gradient_editor(&e.gradient, &gradient_stop_); });

	if (can_use_image(e.type)) {
		section("画像・動画・オブジェクト", e.type == ElementType::Image || !e.file.empty(), {}, nullptr, [&] {
			const int layer = file_layer(e.file);
			ImGui::TextWrapped("%s", layer ? layer_label(layer).c_str() : !e.file.empty() ? file_name(e.file).c_str() : e.type == ElementType::Image ? "ファイルかオブジェクトを選んでください" : e.type == ElementType::LensTexture ? "選ぶと、作り付けの模様の代わりに使います" : "選ぶと、形の代わりに使います");
			if (!e.file.empty() && !layer) tooltip(e.file.c_str());
			if (layer && linked_ && !focus_.is_object && layer == focus_.layer + 1) item_note("このフレアが付いているオブジェクト自身は使えません");
			if (ImGui::Button("ファイルを選ぶ…")) defer([this] { choose_media(false); });
			same_line_if_fits(button_width("オブジェクトを選ぶ"));
			if (ImGui::Button("オブジェクトを選ぶ")) ImGui::OpenPopup("##object");
			tooltip("ほかのレイヤーのオブジェクト(文字・図形・動画など)の絵を使う。フレアを選んだ状態で、本体の画面に描かれるとプレビューにも出る");
			place_popup();
			if (ImGui::BeginPopup("##object")) {
				const int picked = layer_choices(layer);
				if (layers_.empty()) ImGui::TextDisabled("今のフレームに、ほかのオブジェクトがありません");
				ImGui::EndPopup();
				if (picked > 0) { e.file = layer_file(picked); return true; }
			}
			if (e.file.empty()) return false;
			same_line_if_fits(button_width("外す"));
			if (!ImGui::Button("外す")) return false;
			e.file.clear();
			return true;
		});
	}

	// 形: 種類ごとの項目。画像を使うときは、画像に効かない形の項目を隠す
	rows.clear();
	const bool shaped = e.type != ElementType::Image && e.type != ElementType::LensTexture && can_use_image(e.type);
	if (e.type == ElementType::LensTexture) check(rows, "align", "光源の方へ回す", &e.align, false);
	for (size_t i = shaped && !e.file.empty() ? static_cast<size_t>(iris::Own) : 0; i < last; i++) {
		const auto pattern = [i] { return i <= lens_texture::Smudge || i == lens_texture::Fiber || i == lens_texture::Rays; };
		if (e.type == ElementType::LensTexture && !e.file.empty() && pattern()) continue; // 作り付けの模様の項目
		rows.push_back(param_row(i));
	}
	if (!rows.empty()) section(e.type == ElementType::LensGhosts ? "ゴーストの形###shape" : (std::string(desc.label) + " の項目###shape").c_str(), true, rows);

	if (e.type != ElementType::LensTexture) {
		rows.clear();
		pair(rows, "offset.x", "ずれ X", &e.offset[0], 0);
		pair(rows, "offset.y", "ずれ Y", &e.offset[1], 0);
		pair(rows, "move.x", "移動の倍率 X", &e.move[0], 1);
		pair(rows, "move.y", "移動の倍率 Y", &e.move[1], 1);
		check(rows, "align", "光軸の向きに回す", &e.align, false);
		section("位置と向き", false, rows);
	}
	if (uses_arc(e.type)) {
		rows.clear();
		common(rows, &Element::arc, "°");
		common(rows, &Element::arc_feather, "°");
		common(rows, &Element::arc_rotation, "°");
		section("円の欠け", e.arc < 360, rows);
	}
	rows.clear();
	common(rows, &Element::speed);
	section("動きとばらつき", false, rows, nullptr, [&] {
		label_cell("シード");
		int seed = static_cast<int>(e.seed);
		const float w = button_width("変える") + ImGui::GetStyle().ItemSpacing.x;
		ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - w, 40.0f));
		bool edited = ImGui::InputInt("##seed", &seed, 0);
		ImGui::SameLine();
		if (ImGui::Button("変える")) { seed = static_cast<int>(next_seed(e.seed)); edited = true; }
		if (edited) e.seed = static_cast<uint32_t>(std::clamp(seed, 0, static_cast<int>(kMaxSeed)));
		return edited;
	});
	rows.clear();
	check(rows, "follow_brightness", "全体の明るさ", &e.follow_brightness, true);
	check(rows, "follow_scale", "全体の大きさ", &e.follow_scale, true);
	check(rows, "follow_color", "全体の色", &e.follow_color, true);
	section("全体の設定に従う", false, rows);

	// トリガー: 種類で使わない項目は、隠すだけで一緒にコピーできるようにする
	rows.clear();
	Trigger& t = e.trigger;
	const Trigger none;
	int type = static_cast<int>(t.type);
	std::string types;
	for (int i = 0; i < static_cast<int>(TriggerType::Count); i++) types += std::string(trigger_desc(static_cast<TriggerType>(i)).label) + '\0';
	Row kind;
	kind.key = "trigger.type";
	kind.label = "種類";
	kind.choice = &type;
	kind.choices = types.c_str();
	kind.max = static_cast<float>(TriggerType::Count) - 1;
	rows.push_back(kind);
	check(rows, "trigger.from", "光源の位置で測る", &t.by_light, none.by_light);
	rows.back().hidden = t.type == TriggerType::Light;
	for (const auto& d : trigger_fields()) {
		Row r;
		r.key = std::string("trigger.") + d.key;
		r.label = d.label;
		r.number = &(t.*(d.field));
		r.def = none.*(d.field);
		r.min = d.min;
		r.max = d.max;
		if (d.field == &Trigger::rotation) r.unit = "°";
		r.hidden = d.field == &Trigger::inner && t.type != TriggerType::Border;
		if (d.field == &Trigger::outer && t.type != TriggerType::Border) r.label = "離れて消える距離";
		rows.push_back(r);
	}
	Row tint;
	tint.key = "trigger.color";
	tint.label = "掛ける色";
	tint.rgb = t.color.data();
	tint.def = 0xffffff;
	rows.push_back(tint);
	check(rows, "trigger.invert", "範囲の外で効かせる", &t.invert, none.invert);
	if (t.type == TriggerType::None) for (Row& r : rows) r.hidden = r.key != "trigger.type";
	section("トリガー", t.type != TriggerType::None, rows);
	t.type = static_cast<TriggerType>(type);
	if (t.type != TriggerType::None) {
		ImGui::Checkbox("範囲をプレビューに出す", &show_trigger_);
		tooltip("赤い所ほど強く効く。プレビューに出すだけで、フレアの絵には出ない");
	}

	ImGui::EndDisabled();
	ImGui::PopID();
}

} // namespace flare::ui
