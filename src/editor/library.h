#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "../flare/model.h"

// プリセットの一覧。内蔵のものと、フォルダーに置いたファイル(1つ1ファイル)をまとめて扱う。
// 文字列はすべて UTF-8、フォルダーの区切りは "/"。Windows にも D3D にも依存しない
namespace flare::editor {

struct Preset {
	std::string id;       // 内蔵は "builtin/名前"、ファイルは "user/フォルダー/ファイル名"
	std::string name;
	std::string folder;   // 内蔵は分類、ファイルは置いてあるフォルダー(直下なら空)
	bool builtin = false;
	FlareDef flare;
	std::string json;     // flare を1行にしたもの
	std::string search;   // 検索に使う、読みやすさを揃えた文字列
};

struct PresetFilter {
	enum class Scope { All, Favorite, Recent, Builtin, User };
	Scope scope = Scope::All;
	std::string folder;   // Builtin・User で、この中だけにする(下のフォルダーも含む)
	std::string text;     // 空白で区切った言葉を、すべて含むもの
};

class Library {
public:
	// root はこのプラグインのデータを置くフォルダー。無ければ、最初に保存するときに作る
	void open(const std::string& root);
	// ファイルを読み直す
	void reload();

	const std::vector<Preset>& presets() const { return presets_; }
	const Preset* find(const std::string& id) const;
	std::vector<const Preset*> filter(const PresetFilter& f) const;
	const std::vector<std::string>& categories() const { return categories_; } // 内蔵の分類
	const std::vector<std::string>& folders() const { return folders_; }       // ファイルのフォルダー
	std::string preset_dir() const;                      // プリセットのファイルを置く場所
	std::string path_of(const Preset& p) const;          // ファイルの場所。内蔵は空
	int broken() const { return broken_; }               // 読めなかったファイルの数

	bool is_favorite(const std::string& id) const { return favorites_.count(id) > 0; }
	void set_favorite(const std::string& id, bool on);
	void touch(const std::string& id);                   // 最近使ったものの先頭へ

	enum class Saved { Ok, Exists, Failed };
	// def.name の名前で保存する。old_id があれば、そのファイルを置き換える(名前やフォルダーの変更)。
	// 同じ場所に別のファイルがあるときは、overwrite でなければ Exists
	Saved save(const FlareDef& def, const std::string& folder, const std::string& old_id, bool overwrite, std::string* id);
	// プリセットのフォルダーを作る(エクスプローラーで開く前など)
	bool make_dir(const std::string& folder);

	// 1つのファイルにまとめる
	static bool export_pack(const std::vector<const Preset*>& list, const std::string& name, const std::string& path);
	// まとめたファイルか、1つだけのプリセットを取り込む。取り込んだ数を返す(読めなければ -1)
	int import_file(const std::string& path);

private:
	void add(Preset p);
	void load_state();
	void save_state() const;
	void renamed(const std::string& from, const std::string& to);

	std::string root_;
	std::vector<Preset> presets_;
	std::vector<std::string> categories_, folders_;
	std::set<std::string> favorites_;
	std::vector<std::string> recent_; // 新しい順
	int broken_ = 0;
};

inline constexpr size_t kMaxRecent = 30;

// 検索用に揃える: 英字は小文字、全角の英数字は半角、ひらがなはカタカナ
std::string search_key(std::string_view text);
// ファイル名に使えるようにする
std::string safe_file_name(std::string_view name);
// "a, b、c" を言葉に分ける
std::vector<std::string> split_tags(std::string_view text);
std::string join_tags(const std::vector<std::string>& tags);

} // namespace flare::editor
