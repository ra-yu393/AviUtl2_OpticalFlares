#include "library.h"
#include "../flare/json.h"
#include "../flare/presets.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace fs = std::filesystem;

namespace flare::editor {

namespace {

using json::Value;

constexpr const char* kPresetExt = ".lfpreset";
constexpr int kSchema = 1;
constexpr uintmax_t kMaxPresetBytes = 4u * 1024 * 1024, kMaxPackBytes = 256u * 1024 * 1024;
constexpr int kMaxDepth = 8;          // フォルダーの深さ
constexpr size_t kMaxPresets = 10000;

fs::path to_path(const std::string& s) { return fs::u8path(s); }
std::string to_text(const fs::path& p) { return p.generic_u8string(); }

bool read_file(const fs::path& path, uintmax_t max, std::string* out) {
	std::error_code ec;
	const uintmax_t size = fs::file_size(path, ec);
	if (ec || size == 0 || size > max) return false;
	std::ifstream f(path, std::ios::binary);
	out->assign(std::istreambuf_iterator<char>(f), {});
	return !f.bad() && out->size() == size;
}

// 書いている途中で止まっても前の中身が残るように、別の名前で書いてから入れ替える
bool write_file(const fs::path& path, const std::string& text) {
	std::error_code ec;
	fs::create_directories(path.parent_path(), ec);
	fs::path temp = path;
	temp += ".tmp";
	{
		std::ofstream f(temp, std::ios::binary | std::ios::trunc);
		f.write(text.data(), static_cast<std::streamsize>(text.size()));
		f.close();
		if (f.fail()) {
			fs::remove(temp, ec);
			return false;
		}
	}
	fs::rename(temp, path, ec);
	if (!ec) return true;
	std::error_code ignored;
	fs::remove(temp, ignored);
	return false;
}

constexpr uint32_t kBadCode = 0xfffd;

// 次の1文字。壊れた UTF-8 は1バイトずつ進めて、代わりの文字にする
uint32_t next_code(std::string_view s, size_t* i) {
	const auto at = [&](size_t k) { return k < s.size() ? static_cast<uint8_t>(s[k]) : 0u; };
	const uint32_t c = at(*i);
	const int extra = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
	uint32_t code = extra == 3 ? c & 7 : extra == 2 ? c & 15 : extra == 1 ? c & 31 : c;
	for (int k = 1; k <= extra; k++) {
		if ((at(*i + static_cast<size_t>(k)) & 0xc0) != 0x80) { (*i)++; return kBadCode; }
		code = code << 6 | (at(*i + static_cast<size_t>(k)) & 63);
	}
	*i += static_cast<size_t>(extra) + 1;
	const bool bad = (c >= 0x80 && c < 0xc0) || (code >= 0xd800 && code < 0xe000) || code > 0x10ffff;
	return bad ? kBadCode : code;
}

void put_code(uint32_t c, std::string* out) {
	if (c < 0x80) *out += static_cast<char>(c);
	else if (c < 0x800) { *out += static_cast<char>(0xc0 | c >> 6); *out += static_cast<char>(0x80 | (c & 63)); }
	else if (c < 0x10000) { *out += static_cast<char>(0xe0 | c >> 12); *out += static_cast<char>(0x80 | (c >> 6 & 63)); *out += static_cast<char>(0x80 | (c & 63)); }
	else { *out += static_cast<char>(0xf0 | c >> 18); *out += static_cast<char>(0x80 | (c >> 12 & 63)); *out += static_cast<char>(0x80 | (c >> 6 & 63)); *out += static_cast<char>(0x80 | (c & 63)); }
}

// フォルダーの名前を1つずつ使える形に直す。上のフォルダーへは出られない
std::string safe_folder(std::string_view folder) {
	std::string out;
	int depth = 0;
	for (size_t p = 0; p <= folder.size() && depth < kMaxDepth;) {
		const size_t e = std::min(folder.find_first_of("/\\", p), folder.size());
		const std::string_view part = folder.substr(p, e - p);
		p = e + 1;
		if (part.find_first_not_of(" .") == std::string_view::npos) continue;
		if (!out.empty()) out += '/';
		out += safe_file_name(part);
		depth++;
	}
	return out;
}

bool inside(const std::string& folder, const std::string& parent) {
	return parent.empty() || folder == parent || (folder.size() > parent.size() && folder.compare(0, parent.size(), parent) == 0 && folder[parent.size()] == '/');
}

std::string make_search(const Preset& p) {
	std::string s = p.name + "\n" + p.folder;
	for (const std::string& t : p.flare.tags) s += "\n" + t;
	std::set<ElementType> types;
	for (const Element& e : p.flare.elements) if (types.insert(e.type).second) s += std::string("\n") + type_desc(e.type).label;
	return search_key(s);
}

} // namespace

//---------------------------------------------------------------------
// 文字列
//---------------------------------------------------------------------
std::string search_key(std::string_view text) {
	std::string out;
	for (size_t i = 0; i < text.size();) {
		uint32_t c = next_code(text, &i);
		if (c >= 0xff01 && c <= 0xff5e) c -= 0xfee0;        // 全角の英数字と記号
		else if (c == 0x3000) c = ' ';
		else if (c >= 0x3041 && c <= 0x3096) c += 0x60;     // ひらがな
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
		put_code(c, &out);
	}
	return out;
}

std::string safe_file_name(std::string_view name) {
	std::string s;
	for (size_t i = 0; i < name.size();) {
		const uint32_t c = next_code(name, &i);
		const bool ng = c < 0x20 || (c < 0x80 && std::string_view("\\/:*?\"<>|").find(static_cast<char>(c)) != std::string_view::npos);
		put_code(ng ? '_' : c, &s);
	}
	// 長すぎる名前は、文字の途中で切らないように縮める
	if (s.size() > 150) {
		size_t n = 150;
		while (n > 0 && (static_cast<uint8_t>(s[n]) & 0xc0) == 0x80) n--;
		s.resize(n);
	}
	const size_t first = s.find_first_not_of(' '), last = s.find_last_not_of(" .");
	s = first == std::string::npos || last == std::string::npos || last < first ? "" : s.substr(first, last - first + 1);
	if (s.empty()) return "名前なし";
	// Windows で特別な意味を持つ名前
	const std::string stem = search_key(s.substr(0, s.find('.')));
	const bool numbered = stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '0' && stem[3] <= '9';
	return stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || numbered ? "_" + s : s;
}

std::vector<std::string> split_tags(std::string_view text) {
	std::vector<std::string> out;
	std::string word;
	const auto flush = [&] {
		const size_t a = word.find_first_not_of(' '), b = word.find_last_not_of(' ');
		if (a != std::string::npos) {
			word = word.substr(a, b - a + 1);
			if (out.size() < kMaxTags && std::find(out.begin(), out.end(), word) == out.end()) out.push_back(word);
		}
		word.clear();
	};
	for (size_t i = 0; i < text.size();) {
		const uint32_t c = next_code(text, &i);
		if (c == ',' || c == 0x3001 || c == 0xff0c || c == '\n') flush();
		else put_code(c == 0x3000 ? ' ' : c, &word);
	}
	flush();
	return out;
}

std::string join_tags(const std::vector<std::string>& tags) {
	std::string s;
	for (const std::string& t : tags) s += (s.empty() ? "" : ", ") + t;
	return s;
}

//---------------------------------------------------------------------
// 読み込み
//---------------------------------------------------------------------
void Library::open(const std::string& root) {
	root_ = root;
	load_state();
	reload();
}

std::string Library::preset_dir() const { return root_ + "/Presets"; }

std::string Library::path_of(const Preset& p) const {
	return p.builtin ? "" : preset_dir() + p.id.substr(4); // "user" の後ろは "/" から始まる
}

void Library::add(Preset p) {
	p.json = save_flare(p.flare);
	p.search = make_search(p);
	presets_.push_back(std::move(p));
}

void Library::reload() {
	presets_.clear();
	categories_.clear();
	folders_.clear();
	broken_ = 0;
	for (const BuiltinPreset& b : builtin_presets()) {
		Preset p;
		p.id = "builtin/" + b.name;
		p.name = b.name;
		p.folder = b.category;
		p.builtin = true;
		load_flare(b.json, &p.flare);
		if (std::find(categories_.begin(), categories_.end(), b.category) == categories_.end()) categories_.push_back(b.category);
		add(std::move(p));
	}
	if (root_.empty()) return;

	const size_t first = presets_.size();
	try { // 文字にできない名前のファイルがあると、パスの変換が例外を出す
		const fs::path dir = to_path(preset_dir());
		std::error_code ec;
		fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end;
		for (; !ec && it != end && presets_.size() < kMaxPresets; it.increment(ec)) {
			std::error_code type_error;
			const std::string relative = to_text(it->path().lexically_relative(dir));
			if (it->is_directory(type_error)) {
				if (it.depth() + 1 >= kMaxDepth) it.disable_recursion_pending();
				folders_.push_back(relative);
				continue;
			}
			if (search_key(it->path().extension().u8string()) != kPresetExt) continue;
			Preset p;
			std::string text;
			if (!read_file(it->path(), kMaxPresetBytes, &text) || !load_flare(text, &p.flare).ok) {
				broken_++;
				continue;
			}
			p.id = "user/" + relative;
			// エクスプローラーで名前を変えたときは、ファイル名の方を使う
			const std::string stem = it->path().stem().u8string();
			if (safe_file_name(p.flare.name) != stem) p.flare.name = stem;
			p.name = p.flare.name;
			const size_t slash = relative.rfind('/');
			if (slash != std::string::npos) p.folder = relative.substr(0, slash);
			add(std::move(p));
		}
	} catch (const std::exception&) {
		broken_++;
	}
	std::sort(folders_.begin(), folders_.end());
	std::sort(presets_.begin() + static_cast<std::ptrdiff_t>(first), presets_.end(), [](const Preset& a, const Preset& b) { return a.folder != b.folder ? a.folder < b.folder : a.name < b.name; });
}

const Preset* Library::find(const std::string& id) const {
	for (const Preset& p : presets_) if (p.id == id) return &p;
	return nullptr;
}

std::vector<const Preset*> Library::filter(const PresetFilter& f) const {
	std::vector<std::string> words;
	const std::string key = search_key(f.text);
	for (size_t p = 0; p < key.size();) {
		const size_t e = std::min(key.find(' ', p), key.size());
		if (e > p) words.push_back(key.substr(p, e - p));
		p = e + 1;
	}
	std::vector<const Preset*> out;
	const auto test = [&](const Preset& p) {
		for (const std::string& w : words) if (p.search.find(w) == std::string::npos) return;
		out.push_back(&p);
	};
	if (f.scope == PresetFilter::Scope::Recent) {
		for (const std::string& id : recent_) if (const Preset* p = find(id)) test(*p);
		return out;
	}
	for (const Preset& p : presets_) {
		switch (f.scope) {
		case PresetFilter::Scope::Favorite: if (!is_favorite(p.id)) continue; break;
		case PresetFilter::Scope::Builtin: if (!p.builtin || !inside(p.folder, f.folder)) continue; break;
		case PresetFilter::Scope::User: if (p.builtin || !inside(p.folder, f.folder)) continue; break;
		default: break;
		}
		test(p);
	}
	return out;
}

//---------------------------------------------------------------------
// お気に入りと、最近使ったもの
//---------------------------------------------------------------------
void Library::load_state() {
	favorites_.clear();
	recent_.clear();
	std::string text, error;
	Value v;
	if (root_.empty() || !read_file(to_path(root_ + "/library.json"), kMaxPresetBytes, &text) || !json::parse(text, &v, &error)) return;
	if (const Value* list = v.find("favorites")) for (const Value& id : list->items()) if (id.is_string()) favorites_.insert(id.string());
	if (const Value* list = v.find("recent")) for (const Value& id : list->items()) if (id.is_string() && recent_.size() < kMaxRecent) recent_.push_back(id.string());
}

void Library::save_state() const {
	if (root_.empty()) return;
	Value v = Value::object(), favorites = Value::array(), recent = Value::array();
	for (const std::string& id : favorites_) favorites.push(id);
	for (const std::string& id : recent_) recent.push(id);
	v.set("schema", kSchema);
	v.set("favorites", std::move(favorites));
	v.set("recent", std::move(recent));
	write_file(to_path(root_ + "/library.json"), v.dump());
}

void Library::set_favorite(const std::string& id, bool on) {
	if (on) favorites_.insert(id);
	else favorites_.erase(id);
	save_state();
}

void Library::touch(const std::string& id) {
	if (!recent_.empty() && recent_.front() == id) return;
	recent_.erase(std::remove(recent_.begin(), recent_.end(), id), recent_.end());
	recent_.insert(recent_.begin(), id);
	if (recent_.size() > kMaxRecent) recent_.resize(kMaxRecent);
	save_state();
}

void Library::renamed(const std::string& from, const std::string& to) {
	if (favorites_.erase(from)) favorites_.insert(to);
	recent_.erase(std::remove(recent_.begin(), recent_.end(), to), recent_.end());
	std::replace(recent_.begin(), recent_.end(), from, to);
	save_state();
}

//---------------------------------------------------------------------
// 保存・まとめて書き出し・取り込み
//---------------------------------------------------------------------
bool Library::make_dir(const std::string& folder) {
	if (root_.empty()) return false;
	std::error_code ec;
	const std::string safe = safe_folder(folder);
	const fs::path dir = to_path(preset_dir() + (safe.empty() ? "" : "/" + safe));
	fs::create_directories(dir, ec);
	return fs::is_directory(dir, ec);
}

Library::Saved Library::save(const FlareDef& def, const std::string& folder, const std::string& old_id, bool overwrite, std::string* id) {
	if (root_.empty()) return Saved::Failed;
	const std::string dir = safe_folder(folder);
	const std::string new_id = "user/" + (dir.empty() ? "" : dir + "/") + safe_file_name(def.name) + kPresetExt;
	const Preset* old = old_id.empty() ? nullptr : find(old_id);
	std::error_code ec;
	const fs::path to = to_path(preset_dir() + new_id.substr(4));
	const fs::path from = old && !old->builtin ? to_path(path_of(*old)) : fs::path();
	// 大文字と小文字だけを変えたときは、同じファイルを指す
	const bool same = !from.empty() && fs::equivalent(from, to, ec);
	if (!same && !overwrite && fs::exists(to, ec)) return Saved::Exists;
	if (!make_dir(dir) || !write_file(to, save_flare(def))) return Saved::Failed;
	if (!from.empty() && new_id != old_id) {
		if (same) fs::rename(from, to, ec);
		else fs::remove(from, ec);
		renamed(old_id, new_id);
	}
	if (id) *id = new_id;
	reload();
	return Saved::Ok;
}

bool Library::export_pack(const std::vector<const Preset*>& list, const std::string& name, const std::string& path) {
	Value root = Value::object(), presets = Value::array();
	for (const Preset* p : list) {
		Value item = Value::object(), flare;
		std::string error;
		if (!json::parse(p->json, &flare, &error)) continue;
		item.set("folder", p->folder);
		item.set("flare", std::move(flare));
		presets.push(std::move(item));
	}
	root.set("schema", kSchema);
	root.set("pack", name);
	root.set("presets", std::move(presets));
	return write_file(to_path(path), root.dump());
}

int Library::import_file(const std::string& path) {
	std::string text, error;
	Value root;
	if (root_.empty() || !read_file(to_path(path), kMaxPackBytes, &text) || !json::parse(text, &root, &error)) return -1;

	struct Item { std::string folder; FlareDef flare; };
	std::vector<Item> items;
	const std::string stem = to_path(path).stem().u8string();
	if (const Value* list = root.find("presets"); list && list->is_array()) {
		const Value* pack = root.find("pack");
		const std::string top = pack && pack->is_string() && !pack->string().empty() ? safe_file_name(pack->string()) : stem;
		for (const Value& v : list->items()) {
			const Value *flare = v.find("flare"), *folder = v.find("folder");
			Item item;
			if (!flare || !load_flare(flare->dump(), &item.flare).ok) continue;
			item.folder = top + (folder && folder->is_string() ? "/" + folder->string() : "");
			items.push_back(std::move(item));
			if (items.size() >= kMaxPresets) break;
		}
	} else {
		Item item;
		if (!load_flare(text, &item.flare).ok) return -1;
		if (item.flare.name.empty()) item.flare.name = stem;
		items.push_back(std::move(item));
	}

	int count = 0;
	for (Item& item : items) {
		const std::string dir = safe_folder(item.folder), name = item.flare.name.empty() ? "名前なし" : item.flare.name;
		if (!make_dir(dir)) break;
		// 同じ名前があれば番号を付ける。中身も同じなら取り込まない
		const std::string data = save_flare(item.flare);
		for (int n = 1; n < 1000; n++) {
			std::error_code ec;
			item.flare.name = n == 1 ? name : name + " (" + std::to_string(n) + ")";
			const fs::path to = to_path(preset_dir() + "/" + (dir.empty() ? "" : dir + "/") + safe_file_name(item.flare.name) + kPresetExt);
			std::string existing;
			if (fs::exists(to, ec)) {
				if (read_file(to, kMaxPresetBytes, &existing) && (existing == data || existing == save_flare(item.flare))) break;
				continue;
			}
			if (write_file(to, save_flare(item.flare))) count++;
			break;
		}
	}
	reload();
	return count;
}

} // namespace flare::editor
