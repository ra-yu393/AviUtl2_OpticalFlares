#include "document.h"
#include "../flare/lens.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace flare::editor {

Document::Document() { reset(FlareDef{}); }

//---------------------------------------------------------------------
// 履歴
//---------------------------------------------------------------------
void Document::reset(FlareDef def) {
	def_ = std::move(def);
	history_.clear();
	at_ = 0;
	select(def_.elements.empty() ? kGlobal : 0);
	push("", save_flare(def_));
}

void Document::push(const std::string& label, std::string json) {
	if (!history_.empty()) history_.resize(at_ + 1); // やり直しの分を捨てる
	history_.push_back({ label, std::move(json), def_, selection_, current_ });
	if (history_.size() > kMaxHistory) history_.erase(history_.begin());
	at_ = history_.size() - 1;
	revision_++;
}

bool Document::commit(const std::string& label) {
	fix_selection();
	std::string json = save_flare(def_);
	if (json == history_[at_].json) return false;
	push(label, std::move(json));
	return true;
}

bool Document::replace(FlareDef def, const std::string& label) {
	def_ = std::move(def);
	selection_.clear();
	current_ = def_.elements.empty() ? kGlobal : 0;
	return commit(label);
}

void Document::restore(const Step& s) {
	def_ = s.def;
	selection_ = s.selection;
	current_ = s.current;
	fix_selection();
	revision_++;
}

bool Document::undo() {
	if (!can_undo()) return false;
	restore(history_[--at_]);
	return true;
}

bool Document::redo() {
	if (!can_redo()) return false;
	restore(history_[++at_]);
	return true;
}

//---------------------------------------------------------------------
// 選択
//---------------------------------------------------------------------
Element* Document::current_element() {
	return current_ >= 0 && current_ < count() ? &def_.elements[static_cast<size_t>(current_)] : nullptr;
}

void Document::fix_selection() {
	selection_.erase(selection_.lower_bound(count()), selection_.end());
	selection_.erase(selection_.begin(), selection_.lower_bound(0));
	if (current_ >= count()) current_ = selection_.empty() ? count() - 1 : *selection_.rbegin();
	if (current_ < 0) { current_ = kGlobal; selection_.clear(); }
	else selection_.insert(current_);
}

void Document::note_selection() {
	if (history_.empty()) return;
	history_[at_].selection = selection_;
	history_[at_].current = current_;
}

void Document::select(int index) {
	selection_.clear();
	current_ = index;
	fix_selection();
	note_selection();
}

void Document::toggle(int index) {
	if (index < 0 || index >= count()) return;
	if (!is_selected(index)) {
		current_ = index;
	} else {
		selection_.erase(index);
		if (current_ == index) current_ = selection_.empty() ? kGlobal : *selection_.rbegin();
	}
	fix_selection();
	note_selection();
}

void Document::select_range(int index) {
	if (current_ < 0) { select(index); return; }
	if (index < 0 || index >= count()) return;
	selection_.clear();
	for (int i = std::min(current_, index); i <= std::max(current_, index); i++) selection_.insert(i);
	note_selection();
}

void Document::group_range(int index, int* first, int* last) const {
	*first = *last = index;
	if (index < 0 || index >= count()) return;
	const auto name = [&](int i) -> const std::string& { return def_.elements[static_cast<size_t>(i)].group; };
	if (name(index).empty()) return;
	while (*first > 0 && name(*first - 1) == name(index)) (*first)--;
	while (*last + 1 < count() && name(*last + 1) == name(index)) (*last)++;
}

void Document::select_group(int index) {
	if (index < 0 || index >= count()) return;
	int first, last;
	group_range(index, &first, &last);
	select(first);
	for (int i = first; i <= last; i++) selection_.insert(i);
	note_selection();
}

void Document::select_all() {
	if (count() == 0) return;
	if (current_ < 0) current_ = 0;
	for (int i = 0; i < count(); i++) selection_.insert(i);
	note_selection();
}

//---------------------------------------------------------------------
// 要素の操作
//---------------------------------------------------------------------
bool Document::insert(int at, std::vector<Element> list, const std::string& label) {
	const size_t room = kMaxElements - std::min(def_.elements.size(), kMaxElements);
	if (list.size() > room) list.resize(room);
	if (list.empty()) return false;
	at = std::clamp(at, 0, count());
	const int n = static_cast<int>(list.size());
	def_.elements.insert(def_.elements.begin() + at, std::make_move_iterator(list.begin()), std::make_move_iterator(list.end()));
	selection_.clear();
	for (int i = at; i < at + n; i++) selection_.insert(i);
	current_ = at;
	return commit(label);
}

bool Document::add(Element e) {
	const std::string label = e.name + " を追加";
	return insert(count(), { std::move(e) }, label);
}

bool Document::append(const FlareDef& def, const std::string& label) {
	// まだ使っていないつまみなら、名前も一緒にもらう
	for (int i = 0; i < kKnobs; i++) if (!knob_used(def_, i) && knob_used(def, i)) def_.knob_names[static_cast<size_t>(i)] = def.knob_names[static_cast<size_t>(i)];
	return insert(count(), def.elements, label);
}

bool Document::remove_selected() {
	std::vector<Element> rest;
	for (int i = 0; i < count(); i++) {
		Element& e = def_.elements[static_cast<size_t>(i)];
		if (!is_selected(i) || e.locked) rest.push_back(e);
	}
	if (rest.size() == def_.elements.size()) return false;
	const int next = selection_.empty() ? kGlobal : *selection_.begin();
	def_.elements = std::move(rest);
	select(def_.elements.empty() ? kGlobal : std::min(next, count() - 1));
	return commit("削除");
}

bool Document::duplicate_selected() {
	if (selection_.empty()) return false;
	return insert(*selection_.rbegin() + 1, selected_flare("").elements, "複製");
}

bool Document::move_selected(int before) {
	before = std::clamp(before, 0, count());
	std::vector<Element> moved, front, back;
	for (int i = 0; i < count(); i++) {
		Element& e = def_.elements[static_cast<size_t>(i)];
		(is_selected(i) && !e.locked ? moved : i < before ? front : back).push_back(e);
	}
	if (moved.empty()) return false;
	// グループの中へ動かしたら同じグループに入れ、外へ動かしたら外す
	const std::string group = !front.empty() && !back.empty() && front.back().group == back.front().group ? front.back().group : "";
	const bool whole = std::all_of(moved.begin(), moved.end(), [&](const Element& e) { return !e.group.empty() && e.group == moved[0].group; }) &&
		std::none_of(front.begin(), front.end(), [&](const Element& e) { return e.group == moved[0].group; }) &&
		std::none_of(back.begin(), back.end(), [&](const Element& e) { return e.group == moved[0].group; });
	if (!group.empty() || !whole) for (Element& e : moved) e.group = group;
	const int at = static_cast<int>(front.size()), n = static_cast<int>(moved.size());
	def_.elements = std::move(front);
	def_.elements.insert(def_.elements.end(), moved.begin(), moved.end());
	def_.elements.insert(def_.elements.end(), back.begin(), back.end());
	selection_.clear();
	for (int i = at; i < at + n; i++) selection_.insert(i);
	current_ = at;
	return commit("並べ替え");
}

std::string Document::unused_group_name() const {
	for (int n = 1;; n++) {
		const std::string name = "グループ " + std::to_string(n);
		if (std::none_of(def_.elements.begin(), def_.elements.end(), [&](const Element& e) { return e.group == name; })) return name;
	}
}

bool Document::split_ghosts() {
	const Element* e = current_element();
	if (!e || e->type != ElementType::LensGhosts || e->locked) return false;
	std::vector<Element> list = lens::split(*e);
	if (list.empty()) return false;
	const std::string name = unused_group_name();
	for (Element& it : list) it.group = name;
	const int at = current_;
	def_.elements.erase(def_.elements.begin() + at);
	return insert(at, std::move(list), "Iris に分ける");
}

bool Document::group_selected() {
	if (selection_.empty()) return false;
	// 離れた要素は、最初に選んだ場所へ集める
	const std::string name = unused_group_name();
	const int first = *selection_.begin();
	std::vector<Element> front, members, back;
	for (int i = 0; i < count(); i++) {
		Element& e = def_.elements[static_cast<size_t>(i)];
		if (is_selected(i)) { e.group = name; members.push_back(e); }
		else (i < first ? front : back).push_back(e);
	}
	const int n = static_cast<int>(members.size());
	def_.elements = std::move(front);
	def_.elements.insert(def_.elements.end(), members.begin(), members.end());
	def_.elements.insert(def_.elements.end(), back.begin(), back.end());
	selection_.clear();
	for (int i = first; i < first + n; i++) selection_.insert(i);
	current_ = first;
	return commit("グループ化");
}

bool Document::ungroup_selected() {
	for (int i : std::set<int>(selection_)) {
		int first, last;
		group_range(i, &first, &last);
		for (int k = first; k <= last; k++) def_.elements[static_cast<size_t>(k)].group.clear();
	}
	return commit("グループの解除");
}

bool Document::rename(int index, const std::string& name) {
	if (index < 0 || index >= count()) return false;
	def_.elements[static_cast<size_t>(index)].name = name;
	return commit("名前の変更");
}

bool Document::rename_group(int index, const std::string& name) {
	if (index < 0 || index >= count() || name.empty()) return false;
	int first, last;
	group_range(index, &first, &last);
	for (int i = first; i <= last; i++) def_.elements[static_cast<size_t>(i)].group = name;
	return commit("名前の変更");
}

bool Document::clear() {
	const std::string name = def_.name;
	def_ = FlareDef{};
	def_.name = name;
	select(kGlobal);
	return commit("全部消す");
}

FlareDef Document::selected_flare(const std::string& name) const {
	FlareDef out;
	out.name = name;
	for (int i : selection_) out.elements.push_back(def_.elements[static_cast<size_t>(i)]);
	for (int i = 0; i < kKnobs; i++) if (knob_used(out, i)) out.knob_names[static_cast<size_t>(i)] = def_.knob_names[static_cast<size_t>(i)];
	return out;
}

//---------------------------------------------------------------------
// ランダム
//---------------------------------------------------------------------
namespace {

class Random {
public:
	explicit Random(uint32_t seed) : state_(seed * 747796405u + 2891336453u) {}
	uint32_t next() {
		state_ = state_ * 747796405u + 2891336453u;
		const uint32_t w = ((state_ >> ((state_ >> 28) + 4)) ^ state_) * 277803737u;
		return (w >> 22) ^ w;
	}
	float signed_unit() { return static_cast<float>(next() >> 8) / 8388608.0f - 1.0f; } // -1〜1
private:
	uint32_t state_;
};

std::array<float, 3> shift_hue(const std::array<float, 3>& c, float turn) {
	// 灰色の軸のまわりに回す
	const float a = turn * 6.2831853f, cs = std::cos(a), sn = std::sin(a) / 1.7320508f, k = (1.0f - cs) / 3.0f;
	const float r = c[0], g = c[1], b = c[2], sum = (r + g + b) * k;
	return { std::clamp(r * cs + sum + (b - g) * sn, 0.0f, 1.0f), std::clamp(g * cs + sum + (r - b) * sn, 0.0f, 1.0f), std::clamp(b * cs + sum + (g - r) * sn, 0.0f, 1.0f) };
}

void vary(Element* e, float amount, uint32_t seed, float hue) {
	Random rnd(seed);
	// 倍率で変えると、小さい値も大きい値も同じくらいの割合で変わる
	const auto scale = [&](float v, float strength, float min, float max) { return std::clamp(v * std::exp(rnd.signed_unit() * strength * amount), min, max); };
	e->seed = rnd.next() % static_cast<uint32_t>(kMaxSeed) + 1;
	e->brightness = scale(e->brightness, 0.7f, 0, 1000);
	e->size = scale(e->size, 0.6f, 0, 20);
	if (e->position != 0) e->position = std::clamp(e->position + rnd.signed_unit() * 0.6f * amount, -20.0f, 20.0f);
	const auto& params = type_desc(e->type).params;
	for (size_t i = 0; i < params.size(); i++) {
		const ParamDesc& d = params[i];
		if (d.choices) continue; // 番号の近さに意味が無い
		e->params[i] = scale(e->params[i], 0.8f, d.min, d.max);
		if (d.integer) e->params[i] = std::round(e->params[i]);
	}
	for (ColorStop& s : e->gradient) s.rgb = shift_hue(s.rgb, hue + rnd.signed_unit() * 0.06f * amount);
}

} // namespace

void vary_element(Element* e, float amount, uint32_t seed) { vary(e, amount, seed, Random(seed ^ 0x5bd1e995u).signed_unit() * 0.2f * amount); }

FlareDef make_variation(const FlareDef& def, float amount, uint32_t seed) {
	FlareDef out = def;
	Random rnd(seed);
	const float hue = rnd.signed_unit() * 0.35f * amount; // 全体の色はそろえて動かす
	for (Element& e : out.elements) {
		const uint32_t s = rnd.next();
		if (!e.locked) vary(&e, amount, s, hue);
	}
	return out;
}

} // namespace flare::editor
