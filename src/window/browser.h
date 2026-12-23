#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

#include "graphics.h"
#include "widgets.h"
#include "../editor/library.h"

namespace flare::ui {

// 一覧から選んだこと。実際に行うのは Editor
struct BrowserAction {
	enum class Kind { None, Preview, StopPreview, Apply, Append, Create, Drag, AddElement };
	Kind kind = Kind::None;
	std::string id;   // プリセット
	std::string name;
	std::string json;
	FlareDef flare;
	ElementType type = ElementType::Glow;
};

// 左下の一覧: レンズ要素とプリセット
class Browser {
public:
	using Defer = std::function<void(std::function<void()>)>;
	void init(Thumbnails* thumbs, HWND hwnd, Defer defer);

	BrowserAction elements();
	BrowserAction presets();
	// 保存と編集の小窓。毎回、一番外側の窓の中で呼ぶ
	void dialogs();

	// 保存の小窓を開く
	void ask_save(const FlareDef& flare);
	// プリセットを使った(「最近使ったもの」に入れる)
	void used(const std::string& id) { if (!id.empty()) library_.touch(id); }
	void clear_selection() { selected_.clear(); }
	// マウスを載せた見本を動かしている
	bool animating() const { return hover_live_; }
	void begin_frame() { hover_live_ = false; }

private:
	struct Cell { bool pressed = false, twice = false, drag = false; };
	Cell cell(const std::string& key, const FlareDef& flare, bool center, const std::string& label, const char* tip, bool selected, const std::string* favorite_id);
	void categories(bool combo);
	void category(const char* label, editor::PresetFilter::Scope scope, const std::string& folder, float indent);
	void preset_menu(const editor::Preset& p, BrowserAction* action);
	void refresh();
	void reload();
	void import_files();
	void export_shown();
	void store(bool overwrite);

	Thumbnails* thumbs_ = nullptr;
	HWND hwnd_ = nullptr;
	Defer defer_;
	editor::Library library_;
	editor::PresetFilter filter_;
	char search_[128] = {};
	std::vector<const editor::Preset*> shown_;
	std::string selected_;
	std::string hover_;       // 動かしている見本
	double hover_start_ = 0;
	bool hover_live_ = false;

	//--- 保存と編集の小窓 ---
	bool open_form_ = false, conflict_ = false;
	std::string form_id_;     // 空なら新しく保存する
	FlareDef form_flare_;
	char form_name_[256] = {}, form_folder_[256] = {}, form_tags_[512] = {};
	std::string trash_id_;    // ごみ箱へ移すか確かめているもの
	bool open_trash_ = false;
};

// 一覧や重ね順に出す、要素1つだけのフレア
const FlareDef& element_sample(ElementType type);
inline std::string element_key(ElementType type) { return std::string("type/") + type_desc(type).key; }
inline bool element_centered(ElementType type) { return type != ElementType::MultiIris && type != ElementType::LensGhosts; }
ImTextureRef texture_ref(ID3D11ShaderResourceView* srv);

} // namespace flare::ui
