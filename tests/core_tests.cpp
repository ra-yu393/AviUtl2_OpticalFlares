// データ構造・JSON・色・四角形の一覧の試験(GPU も Windows も使わない)
#include "check.h"
#include "editor/document.h"
#include "flare/color.h"
#include "flare/json.h"
#include "flare/layout.h"
#include "flare/model.h"
#include "flare/presets.h"
#include "editor/library.h"

#include <filesystem>
#include <fstream>
#include <set>
#include <string>

using namespace flare;

static void test_json() {
	json::Value v;
	std::string err;
	CHECK(json::parse(R"({"a":[1,-2.5e2,true,null,"x\n\"\\\u3042\ud83c\udf1f"],"b":{}})", &v, &err));
	CHECK(v.find("a") && v.find("a")->items().size() == 5);
	CHECK_NEAR(v.find("a")->items()[1].number(), -250, 0);
	CHECK(v.find("a")->items()[4].string() == "x\n\"\\あ🌟");
	json::Value again;
	CHECK(json::parse(v.dump(), &again, &err));
	CHECK(again.dump() == v.dump());
	CHECK(v.dump().find('\n') == std::string::npos);
	CHECK(json::parse("\xEF\xBB\xBF{}", &v, &err));
	for (const char* bad : { "", "{", "[1,]", "{\"a\"}", "{\"a\":1,}", "tru", "1 2", "\"abc", "\"\\u12\"", "nan", "01x", "[1e999]", "\"\\ud800\"" }) {
		err.clear();
		const bool ok = json::parse(bad, &v, &err);
		if (ok) std::printf("  通った入力: %s -> %s\n", bad, v.dump().c_str());
		CHECK(!ok && !err.empty());
	}
	CHECK(!json::parse(std::string(100000, '['), &v, &err)); // 深すぎても落ちない
}

static void test_model() {
	FlareDef def;
	LoadReport r = load_flare(R"({"schema":1,"name":"t","elements":[{"type":"glint","size":2,"params":{"count":5.4}}]})", &def);
	CHECK(r.ok && r.skipped == 0 && r.fixed == 0);
	CHECK(def.elements.size() == 1);
	CHECK(def.elements[0].params[glint::Count] == 5);
	CHECK_NEAR(def.elements[0].params[glint::Falloff], type_desc(ElementType::Glint).params[glint::Falloff].def, 0);

	// 知らない項目は飛ばして数え、範囲外は直して数える
	r = load_flare(R"({"schema":9,"future":1,"elements":[
		{"type":"hologram"},
		{"type":"glow","shader":"x","brightness":-5,"size":"big","blend":"multiply","params":{"core":99,"swirl":1}}]})", &def);
	CHECK(r.ok);
	CHECK(r.skipped == 5); // future, hologram, shader, multiply, swirl
	CHECK(r.fixed == 3);   // brightness, size, core
	CHECK(def.elements.size() == 1);
	CHECK_NEAR(def.elements[0].brightness, 0, 0);
	CHECK_NEAR(def.elements[0].size, 1, 0);
	CHECK_NEAR(def.elements[0].params[glow::Core], 1, 0);
	CHECK(!r.notes.empty());

	// 壊れたデータでは今の内容を変えない
	def.name = "keep";
	CHECK(!load_flare("{\"elements\":[", &def).ok);
	CHECK(!load_flare("[]", &def).ok);
	CHECK(!load_flare("{}", &def).ok);
	CHECK(def.name == "keep");

	// 全項目の往復
	Element e = make_element(ElementType::Ring);
	e.name = "輪 \"1\"";
	e.visible = false; e.solo = true; e.locked = true; e.blend = BlendMode::Screen;
	e.brightness = 0.37f; e.size = 1.25f; e.aspect = 0.6f; e.rotation = -33.3f; e.align = true; e.chroma = 0.2f;
	e.position = 1.7f; e.offset = { 0.1f, -0.2f }; e.move = { 1, 0.5f }; e.seed = 999999;
	e.gradient = { { 0, { 1, 0, 0 } }, { 0.3f, { 0, 1, 0 } }, { 0.6f, { 0, 0, 1 } }, { 1, { 0.2f, 0.4f, 0.6f } } };
	e.arc = 123.4f; e.arc_rotation = 20; e.spectrum = 0.5f; e.speed = 2; e.follow_color = false; e.file = "C:\\絵\\a.png";
	FlareDef a, b;
	a.name = "往復";
	a.elements = { e, make_element(ElementType::Streak) };
	CHECK(load_flare(save_flare(a), &b).ok);
	CHECK(save_flare(a) == save_flare(b));
	CHECK(b.elements[0].name == e.name && b.elements[0].seed == 999999 && b.elements[0].locked && b.elements[0].rotation == e.rotation);

	CHECK(builtin_presets().size() >= 5);
	for (const auto& p : builtin_presets()) {
		r = load_flare(p.json, &def);
		CHECK(r.ok && r.skipped == 0 && r.fixed == 0);
		CHECK(!p.name.empty() && !def.elements.empty());
	}
	for (int t = 0; t < static_cast<int>(ElementType::Count); t++) {
		const auto& d = type_desc(static_cast<ElementType>(t));
		CHECK(d.params.size() <= kMaxTypeParams);
		for (const auto& p : d.params) CHECK(p.min <= p.def && p.def <= p.max);
	}
}

static void test_color() {
	for (float x : { 0.0f, 0.002f, 0.04f, 0.2f, 0.5f, 1.0f }) CHECK_NEAR(linear_to_srgb(srgb_to_linear(x)), x, 1e-5);
	CHECK_NEAR(srgb_to_linear(0.5f), 0.2140, 1e-4);
	for (int i = 0; i < 4; i++) for (int w = 0; w < 3; w++) {
		const ColorSetup c = make_color_setup(static_cast<InputSpace>(i), static_cast<WorkSpace>(w));
		const Vec3 white = mul(c.srgb_to_work, { 1, 1, 1 });
		for (float v : white) CHECK_NEAR(v, 1, 1e-4);
		const Vec3 back = mul(c.from_work, mul(c.to_work, { 0.2f, 0.5f, 0.9f }));
		CHECK_NEAR(back[0], 0.2, 1e-4);
		CHECK_NEAR(back[1], 0.5, 1e-4);
		CHECK_NEAR(back[2], 0.9, 1e-4);
		CHECK_NEAR(c.luma[0] + c.luma[1] + c.luma[2], 1, 1e-4);
	}
	const ColorSetup s = make_color_setup(InputSpace::sRGB, WorkSpace::Rec2020);
	CHECK_NEAR(s.to_work[0][0], 0.6274, 5e-4); // BT.2087 の値
	CHECK_NEAR(s.to_work[1][0], 0.0691, 5e-4);
	CHECK_NEAR(s.to_work[2][2], 0.8956, 5e-4);
}

static void test_layout() {
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	FrameParams f;
	f.light[0] = 500; f.light[1] = 300; f.center[0] = 960; f.center[1] = 540;
	std::vector<Instance> out;
	FlareDef def;
	def.elements = { make_element(ElementType::Glow) };
	def.elements[0].position = 2;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out.size() == 1);
	CHECK_NEAR(out[0].pos[0], 1420, 1e-3); // 中心をはさんだ反対側
	CHECK_NEAR(out[0].pos[1], 780, 1e-3);
	CHECK_NEAR(out[0].lmax[0], 540, 1e-3); // size 1 = 短い辺

	def.elements[0].align = true;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK_NEAR(std::atan2(out[0].dir[1], out[0].dir[0]), std::atan2(240.0, 460.0), 1e-5);

	// 画面の外・見えないもの・明るさ0・大きさ0は描かない
	def.elements[0].offset = { 5, 0 };
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out.empty());
	def.elements[0].offset = { 0, 0 };
	f.brightness = 0;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out.empty());
	f.brightness = 1;
	def.elements[0].visible = false;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out.empty());

	// 本数・ソロ・シード
	def.elements = { make_element(ElementType::Glint), make_element(ElementType::Glow) };
	def.elements[0].params[glint::Count] = 20;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out.size() == 21);
	const float before = out[3].p[0];
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out[3].p[0] == before);
	def.elements[0].seed = 2;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out[3].p[0] != before);
	def.elements[1].solo = true;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out.size() == 1);

	// 置き換え: 要素の色が消えて、色の項目の色になる
	def.elements = { make_element(ElementType::Glow) };
	def.elements[0].gradient = { { 0, { 1, 0, 0 } } };
	f.tint = { 0, 0, 1 };
	f.colorize = true;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK_NEAR(out[0].color[0][0], 0, 1e-6);
	CHECK_NEAR(out[0].color[0][2], 0.2126, 1e-3);

	// 多すぎる要素でも上限で止まる
	def.elements.assign(kMaxElements, make_element(ElementType::Glint));
	for (auto& e : def.elements) e.params[glint::Count] = 256;
	build_instances(def, f, color, 1920, 1080, {}, &out);
	CHECK(out.size() == kMaxInstances);
}

// 画像のパス(\\ と日本語)と、共通・全体の設定が、保存して読み直しても同じ
void test_round_trip() {
	FlareDef def, back;
	Element e = make_element(ElementType::Image);
	e.file = "C:\\素材\\new \"flare\".mp4";
	e.spectrum = 0.5f;
	e.arc = 120;
	e.speed = 0;
	e.follow_color = false;
	def.elements = { e };
	def.global.chroma = 0.25f;
	def.global.contrast = 1.5f;
	const LoadReport r = load_flare(save_flare(def), &back);
	CHECK(r.ok && r.skipped == 0 && r.fixed == 0 && back.elements.size() == 1);
	const Element& b = back.elements[0];
	CHECK(b.file == e.file && b.spectrum == 0.5f && b.arc == 120 && b.speed == 0 && !b.follow_color && b.follow_scale);
	CHECK(back.global.chroma == 0.25f && back.global.contrast == 1.5f);
}

// 進行: 0 なら元のまま、少し進めたら少しだけ変わり、1つ進めたら別の模様になる
void test_evolution() {
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	FrameParams f;
	f.light[0] = 960; f.light[1] = 540;
	f.center[0] = 960; f.center[1] = 540;
	FlareDef def;
	def.elements = { make_element(ElementType::SpikeBall) };
	auto lengths = [&](float evolution) {
		f.evolution = evolution;
		std::vector<Instance> out;
		build_instances(def, f, color, 1920, 1080, {}, &out);
		std::vector<float> v;
		for (const auto& i : out) v.push_back(i.p[0]);
		return v;
	};
	auto diff = [](const std::vector<float>& a, const std::vector<float>& b) {
		if (a.size() != b.size()) return 1e9f;
		float d = 0;
		for (size_t i = 0; i < a.size(); i++) d = std::max(d, std::fabs(a[i] - b[i]));
		return d;
	};
	const auto start = lengths(0);
	CHECK(!start.empty());
	for (float t = -3; t < 3; t += 0.05f) CHECK(diff(lengths(t), lengths(t + 0.001f)) < 5); // 飛ばない
	CHECK(diff(start, lengths(1e-4f)) < 1);
	CHECK(diff(start, lengths(1)) > 20);
	def.elements[0].speed = 0;
	CHECK(diff(start, lengths(1)) == 0); // 要素の速さ 0 なら動かない
}

// 編集ウィンドウの中身: 要素の操作・選択・履歴
static void test_document() {
	using editor::Document;
	Document doc;
	const auto names = [&]() {
		std::string s;
		for (const Element& e : doc.flare().elements) s += e.name;
		return s;
	};
	CHECK(!doc.can_undo() && doc.current() == editor::kGlobal);
	for (const char* n : { "A", "B", "C", "D" }) {
		Element e = make_element(ElementType::Glow);
		e.name = n;
		CHECK(doc.add(e));
	}
	CHECK(names() == "ABCD" && doc.current() == 3 && doc.undo_label() == "D を追加");

	// 並べ替え
	doc.select(0);
	doc.toggle(2);
	CHECK(doc.move_selected(4) && names() == "BDAC" && doc.is_selected(2) && doc.is_selected(3));
	CHECK(!doc.move_selected(4)); // 変わらなければ履歴に積まない
	CHECK(doc.undo() && names() == "ABCD" && doc.redo() && names() == "BDAC");

	// 複製・削除・ロック
	doc.select(1);
	CHECK(doc.duplicate_selected() && names() == "BDDAC" && doc.current() == 2);
	CHECK(doc.remove_selected() && names() == "BDAC");
	doc.edit().elements[0].locked = true;
	CHECK(doc.commit("ロック"));
	doc.select_all();
	CHECK(doc.remove_selected() && names() == "B");
	CHECK(!doc.remove_selected());
	CHECK(doc.undo() && names() == "BDAC" && doc.undo() && !doc.flare().elements[0].locked);

	// グループ: 離れた要素を集める。中へ動かすと入り、外へ動かすと抜ける
	doc.select(0);
	doc.toggle(2);
	CHECK(doc.group_selected() && names() == "BADC");
	int first, last;
	doc.group_range(1, &first, &last);
	CHECK(first == 0 && last == 1 && doc.flare().elements[0].group == "グループ 1");
	doc.select(3);
	CHECK(doc.move_selected(1) && names() == "BCAD" && doc.flare().elements[1].group == "グループ 1");
	doc.select_group(1);
	CHECK(doc.selection().size() == 3);
	CHECK(doc.move_selected(4) && names() == "DBCA" && doc.flare().elements[3].group == "グループ 1");
	CHECK(doc.rename_group(2, "光") && doc.flare().elements[1].group == "光");
	doc.select(3);
	CHECK(doc.move_selected(0) && names() == "ADBC" && doc.flare().elements[0].group.empty());
	doc.select(2);
	CHECK(doc.ungroup_selected() && doc.flare().elements[3].group.empty());

	// コピーと貼り付け(JSON を通す)
	doc.select(0);
	doc.toggle(1);
	FlareDef copy;
	CHECK(load_flare(save_flare(doc.selected_flare("")), &copy).ok && copy.elements.size() == 2);
	CHECK(doc.append(copy, "貼り付け") && names() == "ADBCAD" && doc.selection().size() == 2);

	// 元に戻したあとに編集すると、やり直しは消える
	doc.undo();
	CHECK(doc.can_redo());
	doc.edit().elements[0].size = 2;
	CHECK(doc.commit("大きさ") && !doc.can_redo() && !doc.commit("大きさ"));
	CHECK(doc.json() == save_flare(doc.flare()));

	// 上限
	for (int i = 0; i < 300; i++) doc.add(make_element(ElementType::Ring));
	CHECK(doc.flare().elements.size() == kMaxElements);
	int steps = 0;
	while (doc.undo()) steps++;
	CHECK(steps == static_cast<int>(editor::kMaxHistory) - 1);
	doc.clear();
	CHECK(doc.flare().elements.empty() && doc.current() == editor::kGlobal && !doc.duplicate_selected() && !doc.group_selected());
}

// ランダムにしても、値は範囲の中で、ロックした要素は変わらない
static void test_variation() {
	FlareDef def;
	for (int t = 0; t < static_cast<int>(ElementType::Count); t++) def.elements.push_back(make_element(static_cast<ElementType>(t)));
	def.elements[2].locked = true;
	for (uint32_t seed = 0; seed < 50; seed++) {
		const FlareDef v = editor::make_variation(def, 1.0f, seed);
		FlareDef back;
		const LoadReport r = load_flare(save_flare(v), &back);
		CHECK(r.ok && r.fixed == 0);
		CHECK(v.elements[2].seed == def.elements[2].seed && v.elements[2].size == def.elements[2].size);
	}
	CHECK(save_flare(editor::make_variation(def, 0.5f, 7)) == save_flare(editor::make_variation(def, 0.5f, 7)));
	CHECK(save_flare(editor::make_variation(def, 0.5f, 7)) != save_flare(editor::make_variation(def, 0.5f, 8)));
}

static void write_text(const std::filesystem::path& path, const std::string& text) {
	std::filesystem::create_directories(path.parent_path());
	std::ofstream(path, std::ios::binary) << text;
}

// 文字列を揃える処理
static void test_library_text() {
	using namespace editor;
	CHECK(search_key("ＡｂＣ　ひかり ヒカリ") == "abc ヒカリ ヒカリ");
	CHECK(search_key("\xff\xc3") == "\xef\xbf\xbd\xef\xbf\xbd");
	CHECK(safe_file_name("a/b:c*?") == "a_b_c__" && safe_file_name(" 夕日. ") == "夕日" && safe_file_name("..") == "名前なし" && safe_file_name("") == "名前なし");
	CHECK(safe_file_name("CON") == "_CON" && safe_file_name("com1.x") == "_com1.x" && safe_file_name("COMET") == "COMET");
	const std::string longname = safe_file_name(std::string(100, 'a') + std::string("あああああああああああああああああああああああああああああ"));
	CHECK(longname.size() <= 150 && (longname.size() - 100) % 3 == 0);
	CHECK((split_tags(" 青, 横線、 青 ,,夜") == std::vector<std::string>{ "青", "横線", "夜" }) && join_tags({ "a", "b" }) == "a, b");
}

// 一覧: 保存・分類・検索・お気に入り・まとめて書き出し
static void test_library() {
	namespace fs = std::filesystem;
	using namespace editor;
	using Scope = PresetFilter::Scope;
	const fs::path dir = fs::temp_directory_path() / fs::u8path("flare_library_試験");
	fs::remove_all(dir);
	const std::string root = dir.u8string();
	const size_t builtin = builtin_presets().size();
	const auto count = [](const Library& lib, Scope scope, const std::string& folder = "", const std::string& text = "") {
		PresetFilter f;
		f.scope = scope;
		f.folder = folder;
		f.text = text;
		return lib.filter(f).size();
	};
	Library lib;
	lib.open(root);
	CHECK(!fs::exists(dir)); // 使うまでフォルダーを作らない
	CHECK(builtin >= 20 && lib.presets().size() == builtin && lib.categories().size() >= 5);
	std::set<std::string> ids;
	size_t sum = 0;
	for (const Preset& p : lib.presets()) CHECK(ids.insert(p.id).second && !p.flare.tags.empty());
	for (const std::string& c : lib.categories()) sum += count(lib, Scope::Builtin, c);
	CHECK(sum == builtin);

	// 検索: 名前・タグ・要素の種類。言葉はすべて含むもの
	CHECK(count(lib, Scope::All, "", "あなもるふぃっく") >= 3);
	CHECK(count(lib, Scope::All, "", "caustic") >= 2 && count(lib, Scope::All, "", "CAUSTIC　夜") < count(lib, Scope::All, "", "caustic"));
	CHECK(count(lib, Scope::All, "", "ありえない言葉") == 0);

	// 保存
	FlareDef def;
	def.name = "夕焼け/テスト";
	def.tags = { "赤" };
	def.elements = { make_element(ElementType::Ring) };
	std::string id;
	CHECK(lib.save(def, "空\\../夕方", "", false, &id) == Library::Saved::Ok);
	CHECK(id == "user/空/夕方/夕焼け_テスト.lfpreset" && lib.find(id) && lib.find(id)->name == "夕焼け/テスト");
	CHECK(fs::exists(fs::u8path(lib.path_of(*lib.find(id)))) && lib.folders().size() == 2);
	CHECK(count(lib, Scope::User, "空") == 1 && count(lib, Scope::User, "空/夕") == 0 && count(lib, Scope::User, "", "赤 ring") == 1);
	CHECK(lib.save(def, "空/夕方", "", false, nullptr) == Library::Saved::Exists);
	def.elements.push_back(make_element(ElementType::Glow));
	CHECK(lib.save(def, "空/夕方", "", true, nullptr) == Library::Saved::Ok && lib.find(id)->flare.elements.size() == 2);

	// お気に入りと最近は、名前を変えても付いてくる。開き直しても残る
	const std::string first = lib.presets().front().id;
	lib.set_favorite(id, true);
	lib.set_favorite(first, true);
	lib.touch(first);
	lib.touch(id);
	lib.touch(first);
	const std::string old = id;
	def.name = "別の名前";
	CHECK(lib.save(def, "", old, false, &id) == Library::Saved::Ok && id == "user/別の名前.lfpreset" && !lib.find(old));
	Library again;
	again.open(root);
	CHECK(again.is_favorite(id) && !again.is_favorite(old) && count(again, Scope::Favorite) == 2);
	PresetFilter recent;
	recent.scope = Scope::Recent;
	const auto list = again.filter(recent);
	CHECK(list.size() == 2 && list[0]->id == first && list[1]->id == id);

	// 壊れたファイルは飛ばして数える。エクスプローラーで変えた名前を使う
	write_text(fs::u8path(root) / "Presets" / "bad.lfpreset", "{");
	write_text(fs::u8path(root) / "Presets" / "renamed.LFPRESET", save_flare(def));
	write_text(fs::u8path(root) / "Presets" / "memo.txt", "x");
	again.reload();
	CHECK(again.broken() == 1 && count(again, Scope::User) == 2 && again.find("user/renamed.LFPRESET") && again.find("user/renamed.LFPRESET")->name == "renamed");

	// まとめて書き出して、別の場所に取り込む
	const std::string pack = (dir / "pack.lfpack").u8string();
	PresetFilter all;
	CHECK(Library::export_pack(again.filter(all), "まとめ", pack));
	Library other;
	const fs::path dir2 = fs::temp_directory_path() / "flare_library_2";
	fs::remove_all(dir2);
	other.open(dir2.u8string());
	CHECK(other.import_file(pack) == static_cast<int>(builtin) + 2 && count(other, Scope::User, "まとめ") == builtin + 2);
	CHECK(count(other, Scope::User, "まとめ/" + other.categories()[0]) == count(other, Scope::Builtin, other.categories()[0]));
	CHECK(other.import_file(pack) == 0); // 同じものは取り込まない
	const std::string one = again.path_of(*again.find(id));
	CHECK(other.import_file(one) == 1 && other.find("user/別の名前.lfpreset"));
	def.elements.clear();
	write_text(fs::u8path(one), save_flare(def));
	CHECK(other.import_file(one) == 1 && other.find("user/別の名前 (2).lfpreset"));
	CHECK(other.import_file((dir / "memo.txt").u8string()) == -1 && other.import_file(root + "/none") == -1);

	// 悪意のあるフォルダー名でも、外には書かない
	write_text(dir / "evil.lfpack", R"({"pack":"..","presets":[{"folder":"../../../x","flare":{"schema":1,"name":"../y","elements":[]}}]})");
	CHECK(other.import_file((dir / "evil.lfpack").u8string()) == 1 && other.find("user/名前なし/x/.._y.lfpreset"));
	fs::remove_all(dir);
	fs::remove_all(dir2);
}

int main() {
	test_library_text();
	test_library();
	test_json();
	test_model();
	test_color();
	test_layout();
	test_round_trip();
	test_evolution();
	test_document();
	test_variation();
	return finish("core_tests");
}
