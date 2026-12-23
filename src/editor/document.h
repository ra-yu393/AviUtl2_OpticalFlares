#pragma once
#include <set>
#include <string>
#include <vector>

#include "../flare/model.h"

// 編集中のフレア。選択・元に戻す・要素の操作を受け持つ。Windows にも D3D にも依存しない
namespace flare::editor {

inline constexpr int kGlobal = -1;       // current(): フレア全体の設定を選んでいる
inline constexpr size_t kMaxHistory = 200;

class Document {
public:
	Document();

	const FlareDef& flare() const { return def_; }
	// 直接書き換える。操作が終わったら commit() を呼ぶ(ドラッグの途中は呼ばない)
	FlareDef& edit() { return def_; }

	//--- 履歴 ---
	// 別のフレアにする。履歴も消す
	void reset(FlareDef def);
	// 変わっていれば履歴に積んで true
	bool commit(const std::string& label);
	// 別のフレアに置き換える(履歴に積む)
	bool replace(FlareDef def, const std::string& label);
	bool undo();
	bool redo();
	bool can_undo() const { return at_ > 0; }
	bool can_redo() const { return at_ + 1 < history_.size(); }
	std::string undo_label() const { return can_undo() ? history_[at_].label : ""; }
	std::string redo_label() const { return can_redo() ? history_[at_ + 1].label : ""; }
	// 確定済みの内容の JSON
	const std::string& json() const { return history_[at_].json; }
	// 確定するたびに変わる番号
	uint64_t revision() const { return revision_; }

	//--- 選択 ---
	int current() const { return current_; }
	Element* current_element();
	const std::set<int>& selection() const { return selection_; }
	bool is_selected(int index) const { return selection_.count(index) > 0; }
	void select(int index);         // 1つだけ選ぶ。kGlobal なら全体
	void toggle(int index);         // 選択に足す・外す
	void select_range(int index);   // 今の要素からそこまで
	void select_group(int index);   // その要素と同じまとまり
	void select_all();

	//--- 要素の操作(どれも履歴に積む)。ロックした要素は消さない・動かさない ---
	bool add(Element e);
	bool append(const FlareDef& def, const std::string& label); // 要素を後ろに足す
	bool remove_selected();
	bool duplicate_selected();
	// 選んだ要素を、before 番目の要素の前へ動かす(要素の数なら最後へ)
	bool move_selected(int before);
	// 今の要素が Lens Ghosts なら、ゴーストを1つずつの Iris に分けて、グループにする
	bool split_ghosts();
	bool group_selected();
	bool ungroup_selected();
	bool rename(int index, const std::string& name);
	bool rename_group(int index, const std::string& name);
	bool clear();

	// 選んだ要素だけのフレア。コピー・1つだけの保存に使う
	FlareDef selected_flare(const std::string& name) const;

	// index を含むまとまり [first, last]。グループでなければ自分だけ
	void group_range(int index, int* first, int* last) const;

private:
	struct Step {
		std::string label;
		std::string json;
		FlareDef def;
		std::set<int> selection;
		int current = kGlobal;
	};
	int count() const { return static_cast<int>(def_.elements.size()); }
	void push(const std::string& label, std::string json);
	void restore(const Step& s);
	void fix_selection();
	void note_selection(); // 元に戻したときのために、今の選択を履歴に書く
	// この場所に要素を入れて、入れた要素を選ぶ
	bool insert(int at, std::vector<Element> list, const std::string& label);
	std::string unused_group_name() const;

	FlareDef def_;
	std::set<int> selection_;
	int current_ = kGlobal;
	std::vector<Step> history_;
	size_t at_ = 0;
	uint64_t revision_ = 0;
};

// 値を少しずつ変えたフレア。amount 0〜1、ロックした要素は変えない
FlareDef make_variation(const FlareDef& def, float amount, uint32_t seed);
// 要素1つを変える(「この要素をランダムに」)
void vary_element(Element* e, float amount, uint32_t seed);

} // namespace flare::editor
