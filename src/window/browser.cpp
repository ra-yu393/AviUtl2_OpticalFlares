#include "browser.h"
#include "dialogs.h"
#include "theme.h"
#include "../core/log.h"
#include "../core/names.h"
#include "../host/host.h"

#include <algorithm>
#include <cstdio>
#include <iterator>

namespace flare::ui {

using editor::Library;
using editor::Preset;
using editor::PresetFilter;
using Scope = editor::PresetFilter::Scope;

namespace {

// 見本に出す、要素1つだけのフレア
FlareDef sample_of(ElementType type) {
	FlareDef d;
	Element e = make_element(type);
	switch (type) { // 小さな絵でも形が分かる大きさにする
	case ElementType::Iris: case ElementType::Polygon: e.size = 0.7f; break;
	case ElementType::Caustic: e.size = 0.8f; break;
	case ElementType::MultiIris: e.size = 0.45f; e.brightness = 0.35f; break;
	case ElementType::LensGhosts: e.brightness = 0.5f; e.params[lens_ghosts::Lens] = 2; break;
	case ElementType::Orbs: e.params[orbs::OrbSize] = 0.14f; e.brightness = 1.5f; break;
	case ElementType::Ring: case ElementType::Hoop: e.size = 0.75f; break;
	case ElementType::Streak: e.size = 1.7f; e.params[streak::Thickness] = 0.02f; e.brightness = 1.5f; break;
	case ElementType::Sparkle: e.params[sparkle::Thickness] = 0.012f; e.params[sparkle::Length] = 0.12f; e.brightness = 3; break;
	case ElementType::Shimmer: case ElementType::SpikeBall: case ElementType::Glow: case ElementType::Glint: e.brightness = 1.6f; break;
	case ElementType::LensTexture: e.brightness = 1.5f; break;
	default: break;
	}
	d.elements.push_back(std::move(e));
	return d;
}

BrowserAction act(BrowserAction::Kind kind, const Preset& p) {
	BrowserAction a;
	a.kind = kind;
	a.id = p.id;
	a.name = p.name;
	a.json = p.json;
	a.flare = p.flare;
	return a;
}

template <size_t N> void copy_text(char (&to)[N], const std::string& text) { std::snprintf(to, N, "%s", text.c_str()); }

} // namespace

ImTextureRef texture_ref(ID3D11ShaderResourceView* srv) { return ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(srv))); }

const FlareDef& element_sample(ElementType type) {
	static const std::vector<FlareDef> list = [] {
		std::vector<FlareDef> v;
		for (int t = 0; t < static_cast<int>(ElementType::Count); t++) v.push_back(sample_of(static_cast<ElementType>(t)));
		return v;
	}();
	return list[static_cast<size_t>(type)];
}

void Browser::init(Thumbnails* thumbs, HWND hwnd, Defer defer) {
	thumbs_ = thumbs;
	hwnd_ = hwnd;
	defer_ = std::move(defer);
	library_.open(host::data_folder());
	refresh();
	if (library_.broken()) FWARN(L"読めないプリセットのファイルが%d個あります: %ls", library_.broken(), utf8_to_wide(library_.preset_dir().c_str()).c_str());
}

void Browser::refresh() {
	filter_.text = search_;
	shown_ = library_.filter(filter_);
}

void Browser::reload() {
	library_.reload();
	thumbs_->forget("preset/user/");
	refresh();
}

//---------------------------------------------------------------------
// 1つの見本
//---------------------------------------------------------------------
Browser::Cell Browser::cell(const std::string& key, const FlareDef& flare, bool center, const std::string& label, const char* tip, bool selected, const std::string* favorite_id) {
	const float w = g_theme.thumb_w, h = g_theme.thumb_h, text_h = ImGui::GetTextLineHeight();
	Cell c;
	ImGui::PushID(key.c_str());
	ImGui::BeginGroup(); // 上に星を重ねても、1つの部品として並べられるように
	ImGui::SetNextItemAllowOverlap();
	const bool pressed = ImGui::InvisibleButton("##cell", { w, h + text_h + 4 });
	const ImVec2 a = ImGui::GetItemRectMin(), b(a.x + w, a.y + h);
	const bool visible = ImGui::IsItemVisible(), over = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
	c.drag = active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6);
	c.twice = over && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
	// ドラッグしたあとと、ダブルクリックの2回目は、押したことにしない
	const ImGuiIO& io = ImGui::GetIO();
	c.pressed = pressed && io.MouseDragMaxDistanceSqr[0] < 36 && io.MouseClickedLastCount[0] < 2;

	ImDrawList* dl = ImGui::GetWindowDrawList();
	ID3D11ShaderResourceView* srv = visible ? thumbs_->get(key, flare, center) : nullptr;
	// マウスを載せている間は動かす
	if (over && srv && !active) {
		if (hover_ != key) { hover_ = key; hover_start_ = ImGui::GetTime(); }
		if (ID3D11ShaderResourceView* live = thumbs_->live(flare, center, ImGui::GetTime() - hover_start_)) srv = live;
		hover_live_ = true;
	} else if (hover_ == key) {
		hover_.clear();
	}
	if (srv) dl->AddImageRounded(texture_ref(srv), a, b, { 0, 0 }, { 1, 1 }, IM_COL32_WHITE, g_theme.rounding);
	else dl->AddRectFilled(a, b, IM_COL32_BLACK, g_theme.rounding);
	if (over || selected) dl->AddRect(a, b, color32(g_theme.accent, selected ? 1.0f : 0.6f), g_theme.rounding, 2);

	const float tw = ImGui::CalcTextSize(label.c_str()).x;
	dl->PushClipRect({ a.x, b.y }, { b.x, b.y + text_h + 4 }, true);
	dl->AddText({ a.x + std::max((w - tw) * 0.5f, 0.0f), b.y + 2 }, color32(over || selected ? g_theme.text : mix(g_theme.text, g_theme.text_dim, 0.4f)), label.c_str());
	dl->PopClipRect();
	tooltip(tw > w ? (label + "\n" + tip).c_str() : tip);

	// お気に入りの星。付いているか、マウスを載せているときだけ出す
	if (favorite_id && visible) {
		const float size = text_h * 1.4f;
		const bool on = library_.is_favorite(*favorite_id);
		if (on || ImGui::IsMouseHoveringRect(a, b)) {
			ImGui::SetCursorScreenPos({ b.x - size - 1, a.y + 1 });
			if (icon_button("##star", Icon::Star, on, on ? "お気に入りから外す" : "お気に入りに入れる", size)) {
				// 一覧の途中で中身が変わらないように、描き終わってから行う
				defer_([this, id = *favorite_id, on] { library_.set_favorite(id, !on); refresh(); });
			}
		}
	}
	ImGui::EndGroup();
	ImGui::PopID();
	return c;
}

//---------------------------------------------------------------------
// レンズ要素
//---------------------------------------------------------------------
BrowserAction Browser::elements() {
	BrowserAction action;
	ImGui::BeginChild("##elements");
	const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
	for (int t = 0; t < static_cast<int>(ElementType::Count); t++) {
		const auto type = static_cast<ElementType>(t);
		const Cell c = cell(element_key(type), element_sample(type), element_centered(type), type_desc(type).label, type == ElementType::Image ? "押すと、画像か動画を選んで足す" : "押すと、今のフレアに足す", false, nullptr);
		if (c.pressed) {
			action.kind = BrowserAction::Kind::AddElement;
			action.type = type;
		}
		if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + g_theme.thumb_w <= right) ImGui::SameLine();
	}
	ImGui::EndChild();
	return action;
}

//---------------------------------------------------------------------
// プリセット
//---------------------------------------------------------------------
void Browser::category(const char* label, Scope scope, const std::string& folder, float indent) {
	ImGui::PushID(static_cast<int>(scope));
	ImGui::PushID(folder.c_str());
	if (indent > 0) ImGui::Indent(indent);
	if (ImGui::Selectable(label, filter_.scope == scope && filter_.folder == folder)) {
		filter_.scope = scope;
		filter_.folder = folder;
		refresh();
	}
	if (indent > 0) ImGui::Unindent(indent);
	ImGui::PopID();
	ImGui::PopID();
}

void Browser::categories(bool combo) {
	const float step = g_theme.gap * 1.6f;
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, { ImGui::GetStyle().ItemSpacing.x, g_theme.gap }); // 色の帯は行の間の半分まで広がる
	if (!combo) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + g_theme.gap * 0.5f);
	category("すべて", Scope::All, "", 0);
	category("お気に入り", Scope::Favorite, "", 0);
	category("最近使ったもの", Scope::Recent, "", 0);
	if (!combo) ImGui::Spacing();
	category("内蔵", Scope::Builtin, "", 0);
	for (const std::string& c : library_.categories()) category(c.c_str(), Scope::Builtin, c, step);
	if (!combo) ImGui::Spacing();
	category("自分のプリセット", Scope::User, "", 0);
	for (const std::string& f : library_.folders()) {
		const size_t slash = f.rfind('/');
		category(f.substr(slash == std::string::npos ? 0 : slash + 1).c_str(), Scope::User, f, step * static_cast<float>(1 + std::count(f.begin(), f.end(), '/')));
	}
	ImGui::PopStyleVar();
}

void Browser::preset_menu(const Preset& p, BrowserAction* action) {
	using Kind = BrowserAction::Kind;
	if (!ImGui::BeginPopup("##menu")) return;
	if (ImGui::MenuItem("このフレアに置き換える", "ダブルクリック")) *action = act(Kind::Apply, p);
	if (ImGui::MenuItem("今のフレアに足す")) *action = act(Kind::Append, p);
	if (ImGui::MenuItem("カーソル位置に作成")) *action = act(Kind::Create, p);
	ImGui::Separator();
	const bool on = library_.is_favorite(p.id);
	if (ImGui::MenuItem("お気に入り", nullptr, on)) defer_([this, id = p.id, on] { library_.set_favorite(id, !on); refresh(); });
	if (ImGui::MenuItem("ファイルに書き出す…")) {
		defer_([this, name = p.name, json = p.json] {
			const std::wstring path = ui::ask_save(hwnd_, FLARE_PRESET_FILTER, name, FLARE_PRESET_EXT + 1);
			if (!path.empty() && !host::write_text_file(path.c_str(), json)) FERR(L"保存できません: %ls", path.c_str());
		});
	}
	if (p.builtin) {
		if (ImGui::MenuItem("自分のプリセットに複製…")) ask_save(p.flare);
	} else {
		if (ImGui::MenuItem("名前・フォルダー・タグを変える…")) {
			ask_save(p.flare);
			form_id_ = p.id;
			copy_text(form_folder_, p.folder);
		}
		if (ImGui::MenuItem("ごみ箱へ移す…")) {
			trash_id_ = p.id;
			open_trash_ = true;
		}
	}
	ImGui::EndPopup();
}

BrowserAction Browser::presets() {
	using Kind = BrowserAction::Kind;
	BrowserAction action;
	const float total = ImGui::GetContentRegionAvail().x;
	const bool narrow = total < g_theme.category_w + g_theme.thumb_w * 2 + g_theme.gap * 4;
	if (narrow) {
		const char* name = filter_.scope == Scope::All ? "すべて" : filter_.scope == Scope::Favorite ? "お気に入り" : filter_.scope == Scope::Recent ? "最近使ったもの" : !filter_.folder.empty() ? filter_.folder.c_str() : filter_.scope == Scope::Builtin ? "内蔵" : "自分のプリセット";
		ImGui::SetNextItemWidth(-1);
		if (ImGui::BeginCombo("##category", name)) {
			categories(true);
			ImGui::EndCombo();
		}
	} else {
		ImGui::BeginChild("##categories", { g_theme.category_w, 0 });
		categories(false);
		ImGui::EndChild();
		ImGui::SameLine();
	}
	ImGui::BeginGroup();

	// 検索・保存・その他
	const float buttons = button_width("その他") + ImGui::GetStyle().ItemSpacing.x;
	ImGui::SetNextItemWidth(std::max(ImGui::GetContentRegionAvail().x - buttons, 60.0f));
	if (ImGui::InputTextWithHint("##search", "検索(名前・タグ・要素)", search_, sizeof(search_))) refresh();
	ImGui::SameLine();
	if (ImGui::Button("その他")) ImGui::OpenPopup("##more");
	if (ImGui::BeginPopup("##more")) {
		if (ImGui::MenuItem("取り込む…")) defer_([this] { import_files(); });
		if (ImGui::MenuItem("表示中のプリセットを1つのファイルに書き出す…", nullptr, false, !shown_.empty())) defer_([this] { export_shown(); });
		ImGui::Separator();
		if (ImGui::MenuItem("プリセットのフォルダーを開く")) {
			defer_([this] {
				if (library_.make_dir("")) host::open_folder(library_.preset_dir());
				else FERR(L"フォルダーを作れません: %ls", utf8_to_wide(library_.preset_dir().c_str()).c_str());
			});
		}
		if (ImGui::MenuItem("フォルダーを読み直す")) defer_([this] { reload(); });
		ImGui::EndPopup();
	}

	ImGui::BeginChild("##grid");
	const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
	for (const Preset* p : shown_) {
		ImGui::PushID(p->id.c_str());
		const Cell c = cell("preset/" + p->id, p->flare, false, p->name, "押すと試し見、ダブルクリックで適用。タイムラインへドラッグで作成", selected_ == p->id, &p->id);
		const bool fits = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + g_theme.thumb_w <= right;
		if (c.drag) action = act(Kind::Drag, *p);
		else if (c.twice) { action = act(Kind::Apply, *p); selected_.clear(); }
		else if (c.pressed) {
			// もう一度押したら、試し見をやめる
			action = act(selected_ == p->id ? Kind::StopPreview : Kind::Preview, *p);
			selected_ = selected_ == p->id ? "" : p->id;
		}
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()) && ImGui::IsWindowHovered()) ImGui::OpenPopup("##menu");
		preset_menu(*p, &action);
		ImGui::PopID();
		if (fits) ImGui::SameLine();
	}
	if (shown_.empty()) {
		ImGui::NewLine();
		const char* text = search_[0] ? "見つかりません" : filter_.scope == Scope::User ? "「ファイル」の「プリセットに保存」で、作ったフレアをここに置けます" : filter_.scope == Scope::Favorite ? "見本の右上の星を押すと、ここに入ります" : filter_.scope == Scope::Recent ? "使ったプリセットが、新しい順に並びます" : "";
		ImGui::PushStyleColor(ImGuiCol_Text, color(g_theme.text_dim));
		ImGui::TextWrapped("%s", text);
		ImGui::PopStyleColor();
	}
	ImGui::EndChild();
	ImGui::EndGroup();
	return action;
}

//---------------------------------------------------------------------
// 取り込みと書き出し
//---------------------------------------------------------------------
void Browser::import_files() {
	int count = 0, failed = 0;
	const std::vector<std::wstring> files = ask_open_many(hwnd_, FLARE_IMPORT_FILTER);
	if (files.empty()) return;
	for (const std::wstring& f : files) {
		const int n = library_.import_file(wide_to_utf8(f.c_str()));
		if (n >= 0) count += n;
		else { failed++; FERR(L"取り込めません: %ls", f.c_str()); }
	}
	filter_ = PresetFilter{};
	filter_.scope = Scope::User;
	search_[0] = 0;
	reload();
	FINFO(L"プリセットを%d個取り込みました(読めないファイル%d個)", count, failed);
}

void Browser::export_shown() {
	const std::string name = filter_.folder.empty() ? "プリセット集" : filter_.folder.substr(filter_.folder.rfind('/') == std::string::npos ? 0 : filter_.folder.rfind('/') + 1);
	const std::wstring path = ui::ask_save(hwnd_, FLARE_PACK_FILTER, name, FLARE_PACK_EXT + 1);
	if (path.empty()) return;
	if (!Library::export_pack(shown_, name, wide_to_utf8(path.c_str()))) {
		FERR(L"保存できません: %ls", path.c_str());
		return;
	}
	FINFO(L"プリセットを%zu個書き出しました: %ls", shown_.size(), path.c_str());
	size_t media = 0;
	for (const Preset* p : shown_) media += std::any_of(p->flare.elements.begin(), p->flare.elements.end(), [](const Element& e) { return !e.file.empty(); });
	if (media) FWARN(L"%zu個のプリセットは画像か動画を使っています。画像と動画のファイルは入らないので、別に渡してください", media);
}

//---------------------------------------------------------------------
// 保存と編集の小窓
//---------------------------------------------------------------------
void Browser::ask_save(const FlareDef& flare) {
	form_flare_ = flare;
	form_id_.clear();
	copy_text(form_name_, flare.name);
	copy_text(form_tags_, editor::join_tags(flare.tags));
	copy_text(form_folder_, filter_.scope == Scope::User ? filter_.folder : "");
	open_form_ = true;
	conflict_ = false;
}

void Browser::store(bool overwrite) {
	form_flare_.name = form_name_;
	form_flare_.tags = editor::split_tags(form_tags_);
	std::string id;
	switch (library_.save(form_flare_, form_folder_, form_id_, overwrite, &id)) {
	case Library::Saved::Ok:
		// 保存したものが見えるようにする
		filter_.scope = Scope::User;
		if (const Preset* p = library_.find(id)) filter_.folder = p->folder;
		search_[0] = 0;
		thumbs_->forget("preset/user/");
		refresh();
		FINFO(L"プリセットを保存しました: %ls", utf8_to_wide(form_name_).c_str());
		form_id_.clear();
		break;
	case Library::Saved::Exists:
		conflict_ = open_form_ = true;
		break;
	case Library::Saved::Failed:
		FERR(L"プリセットを保存できません: %ls", utf8_to_wide(library_.preset_dir().c_str()).c_str());
		break;
	}
}

void Browser::dialogs() {
	constexpr const char *kForm = "プリセットの保存###form", *kTrash = "ごみ箱へ移す###trash";
	const auto begin = [](const char* name) {
		ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, { 0.5f, 0.5f });
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, g_theme.rounding);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { g_theme.padding * 1.5f, g_theme.padding * 1.5f });
		const bool open = ImGui::BeginPopupModal(name, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
		ImGui::PopStyleVar(3);
		return open;
	};
	if (open_form_) ImGui::OpenPopup(kForm);
	if (begin(kForm)) {
		const float width = std::min(g_theme.min_panel_w * 1.6f, ImGui::GetMainViewport()->Size.x * 0.8f);
		if (open_form_ && !conflict_) ImGui::SetKeyboardFocusHere();
		ImGui::TextUnformatted("名前");
		ImGui::SetNextItemWidth(width);
		bool edited = ImGui::InputText("##name", form_name_, sizeof(form_name_), ImGuiInputTextFlags_AutoSelectAll);
		ImGui::TextUnformatted("フォルダー(「/」で中に作る。空なら直下)");
		ImGui::SetNextItemWidth(width - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
		edited |= ImGui::InputText("##folder", form_folder_, sizeof(form_folder_));
		ImGui::SameLine();
		ImGui::BeginDisabled(library_.folders().empty());
		if (ImGui::BeginCombo("##folders", "", ImGuiComboFlags_NoPreview)) {
			for (const std::string& f : library_.folders()) if (ImGui::Selectable(f.c_str())) { copy_text(form_folder_, f); edited = true; }
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		ImGui::TextUnformatted("タグ(「、」か「,」で区切る)");
		ImGui::SetNextItemWidth(width);
		ImGui::InputText("##tags", form_tags_, sizeof(form_tags_));
		if (edited) conflict_ = false;
		if (conflict_) ImGui::TextColored(color(g_theme.warn), "同じ名前のプリセットがあります");
		ImGui::Spacing();
		ImGui::BeginDisabled(!form_name_[0]);
		// Enter でも保存する。上書きは、ボタンを押したときだけ
		const bool enter = !conflict_ && form_name_[0] && ImGui::IsKeyPressed(ImGuiKey_Enter, false);
		if (ImGui::Button(conflict_ ? "上書きする" : "保存") || enter) {
			ImGui::CloseCurrentPopup();
			defer_([this, overwrite = conflict_] { store(overwrite); });
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("やめる") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
	open_form_ = false;

	if (open_trash_) ImGui::OpenPopup(kTrash);
	open_trash_ = false;
	if (begin(kTrash)) {
		const Preset* p = library_.find(trash_id_);
		ImGui::Text("「%s」をごみ箱へ移しますか。", p ? p->name.c_str() : "");
		if (ImGui::Button("ごみ箱へ移す") && p) {
			ImGui::CloseCurrentPopup();
			defer_([this, path = library_.path_of(*p)] {
				if (!host::move_to_trash(path)) FERR(L"ごみ箱へ移せません: %ls", utf8_to_wide(path.c_str()).c_str());
				reload();
			});
		}
		ImGui::SameLine();
		if (ImGui::Button("やめる") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
}

} // namespace flare::ui
