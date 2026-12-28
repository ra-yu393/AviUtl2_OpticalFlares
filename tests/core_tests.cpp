// データ構造・JSON・色・四角形の一覧の試験(GPU も Windows も使わない)
#include "check.h"
#include "editor/document.h"
#include "flare/animate.h"
#include "flare/blur.h"
#include "flare/camera.h"
#include "flare/color.h"
#include "flare/json.h"
#include "flare/layout.h"
#include "flare/model.h"
#include "flare/lens.h"
#include "flare/presets.h"
#include "flare/react.h"
#include "flare/sound.h"
#include <functional>
#include <cstring>
#include <cmath>
#include "flare/source.h"
#include "editor/library.h"

#include <algorithm>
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

// 光の筋と照り返しの色: 光源のそばの要素の色。ゴーストの色は入らない
static void test_light_hue() {
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	FrameParams f;
	f.light[0] = 500; f.light[1] = 300; f.center[0] = 960; f.center[1] = 540;
	FlareDef def;
	def.elements = { make_element(ElementType::Glow), make_element(ElementType::Iris) };
	def.elements[0].gradient[0].rgb = { 1, 0, 0 };
	def.elements[1].gradient[0].rgb = { 0, 0, 1 };
	def.elements[1].position = 2;
	def.elements[1].brightness = 50;
	const Vec3 red = light_hue(def, f, color, 1920, 1080, {});
	CHECK_NEAR(red[0], 1, 1e-4);
	CHECK(red[1] < 0.2f && red[2] < 0.2f);
	// 隠れていても、画面の外でも、明るさが 0 でも同じ色
	f.light[0] = -5000; f.brightness = 0; f.scale = 3;
	f.lights = std::vector<LightSource>{};
	const Vec3 same = light_hue(def, f, color, 1920, 1080, {});
	for (size_t k = 0; k < 3; k++) CHECK_NEAR(same[k], red[k], 1e-5);
	// 光源のそばに何も無ければ、全体の色
	def.elements.erase(def.elements.begin());
	f.tint = { 0, 1, 0 };
	const Vec3 green = light_hue(def, f, color, 1920, 1080, {});
	CHECK_NEAR(green[0], 0, 1e-6);
	CHECK_NEAR(green[1], 1, 1e-6);
	CHECK_NEAR(green[2], 0, 1e-6);
	for (const auto& p : builtin_presets()) {
		CHECK(load_flare(p.json, &def).ok);
		const Vec3 hue = light_hue(def, f, color, 1920, 1080, {});
		CHECK(std::isfinite(hue[0] + hue[1] + hue[2]) && std::max({ hue[0], hue[1], hue[2] }) <= 1.0001f && std::min({ hue[0], hue[1], hue[2] }) >= 0);
	}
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

	// 値の変更を元に戻しても、選んでいる要素は変わらない
	doc.select(3);
	doc.edit().elements[3].size = 1.5f;
	CHECK(doc.commit("大きさ") && doc.undo() && doc.current() == 3 && doc.redo() && doc.current() == 3);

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

static SampleGrid blank_grid(int w, int h) { return { w, h, std::vector<float>(static_cast<size_t>(w * h) * 4) }; }
static void set_cell(SampleGrid& g, int x, int y, float r, float gr, float b, float v) {
	float* c = &g.cells[static_cast<size_t>(y * g.w + x) * 4];
	c[0] = r; c[1] = gr; c[2] = b; c[3] = v;
}
static void fill_disc(SampleGrid& g, float cx, float cy, float r) { // 縁は1升でなめらかに変わる
	for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) {
		const float v = std::clamp(r - std::hypot(x + 0.5f - cx, y + 0.5f - cy) + 0.5f, 0.0f, 1.0f);
		if (v > 0) set_cell(g, x, y, v, v, v, v);
	}
}

// 明るい部分から光源を作る
static void test_spots() {
	int w, h;
	grid_size(1920, 1080, 128, &w, &h);
	CHECK(h == 128 && w == 228);
	grid_size(100, 50, 128, &w, &h);
	CHECK(w == 100 && h == 50);
	grid_size(30000, 100, 128, &w, &h);
	CHECK(w == 1024 && h >= 1);
	SampleGrid g = blank_grid(160, 90);
	SpotParams p;
	CHECK(find_spots(g, p).empty() && find_spots(SampleGrid{}, p).empty());
	fill_disc(g, 40, 30, 6);
	fill_disc(g, 120, 60, 3);
	set_cell(g, 5, 80, 1, 0, 0, 1); // 赤い小さな点
	auto v = find_spots(g, p);
	CHECK(v.size() == 3);
	CHECK(std::fabs(v[0].x - 0.25f) < 0.003f && std::fabs(v[0].y - 30 / 90.0f) < 0.005f && std::fabs(v[1].x - 0.75f) < 0.003f); // 大きい順
	CHECK(v[0].brightness > 0.99f && v[0].scale == 1 && v[2].tint[1] == 1);
	p.use_color = 1; p.use_size = 1;
	v = find_spots(g, p);
	CHECK(v[2].tint[0] > 0.999f && v[2].tint[1] < 0.01f && v[0].scale > v[1].scale * 1.5f && v[1].scale > v[2].scale);
	p.max_count = 2;
	CHECK(find_spots(g, p).size() == 2);
	// 近いものは1つにまとめる
	p = SpotParams{};
	set_cell(g, 7, 80, 1, 0, 0, 1);
	p.spacing = 0;
	CHECK(find_spots(g, p).size() == 4);
	p.spacing = 0.05f;
	CHECK(find_spots(g, p).size() == 3);
	// しきい値をまたぐとき、急に点かない
	SampleGrid dim = blank_grid(32, 32);
	const float level = std::pow((0.805f + 0.055f) / 1.055f, 2.4f); // sRGB で 0.805
	set_cell(dim, 10, 10, level, level, level, level);
	v = find_spots(dim, p);
	CHECK(v.size() == 1 && v[0].brightness > 0 && v[0].brightness < 0.05f);
	// 壊れた値・ノイズだらけでも止まらない
	SampleGrid noise = blank_grid(256, 144);
	for (int y = 0; y < 144; y += 2) for (int x = 0; x < 256; x += 2) set_cell(noise, x, y, NAN, INFINITY, -1, (x + y) % 6 ? 1.0f : NAN);
	p.max_count = 1000;
	for (const LightSource& l : find_spots(noise, p)) CHECK(std::isfinite(l.x) && std::isfinite(l.brightness) && std::isfinite(l.tint[0]));
	CHECK(find_spots(noise, p).size() <= static_cast<size_t>(kMaxLights));
}

// 輪郭に沿って光源を並べる
static void test_outline() {
	SampleGrid g = blank_grid(200, 100);
	OutlineParams p;
	CHECK(along_outline(g, p).empty());
	fill_disc(g, 60, 50, 30);
	const auto at = [&](const LightSource& l) { return std::pair{ l.x * g.w, l.y * g.h }; };
	p.count = 4; // 真上から時計回りに、上・右・下・左
	auto v = along_outline(g, p);
	CHECK(v.size() == 4);
	const float want[4][2] = { { 60, 20 }, { 90, 50 }, { 60, 80 }, { 30, 50 } };
	for (size_t i = 0; i < 4; i++) CHECK(std::hypot(at(v[i]).first - want[i][0], at(v[i]).second - want[i][1]) < 0.6f);
	// 位置は1周で元に戻る。どこでも円の上にあり、進む量は一定
	p.count = 1;
	float lx = 0, ly = 0;
	for (int i = 0; i <= 100; i++) {
		p.position = i / 100.0f - 3;
		const auto [x, y] = at(along_outline(g, p)[0]);
		CHECK(std::fabs(std::hypot(x - 60, y - 50) - 30) < 0.4f);
		if (i) CHECK(std::fabs(std::hypot(x - lx, y - ly) - 2 * 3.14159f * 30 / 100) < 0.15f);
		lx = x; ly = y;
	}
	// 形が2つ: 長いほうだけ / 左から順にすべて
	fill_disc(g, 150, 50, 15);
	p.position = 0.02f; p.count = 3;
	for (const auto& l : along_outline(g, p)) CHECK(at(l).first < 100);
	p.all = true;
	v = along_outline(g, p); // 長さは 2:1 なので、2つが左、1つが右
	CHECK(at(v[0]).first < 100 && at(v[1]).first < 100 && at(v[2]).first > 130 && at(v[2]).second < 40);
	// 画面いっぱいの形でも、端を回って閉じる
	for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) set_cell(g, x, y, 1, 1, 1, 1);
	p = OutlineParams{};
	p.count = 32;
	for (const auto& l : along_outline(g, p)) CHECK(l.x > -0.01f && l.x < 1.01f && l.y > -0.02f && l.y < 1.02f);
	// 斜めに触れ合う形・ノイズ・おかしな値でも、輪郭は閉じて有限
	uint32_t noise = 1;
	for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) {
		noise = noise * 1664525u + 1013904223u;
		set_cell(g, x, y, 0, 0, 0, noise >> 31 ? 1.0f : (x % 17 ? 0.0f : NAN));
	}
	p.all = true;
	p.position = INFINITY;
	v = along_outline(g, p);
	CHECK(v.size() == 32);
	for (const auto& l : v) CHECK(std::isfinite(l.x) && std::isfinite(l.y));
}

static void test_edge() {
	EdgeParams p;
	CHECK(edge_factor(-5000, 50, 200, 100, p) == 1); // 初期値では何も変えない
	p.fade = 0.5f;
	CHECK(edge_factor(100, 50, 200, 100, p) == 1 && edge_factor(0, 50, 200, 100, p) == 1);
	CHECK(std::fabs(edge_factor(-25, 50, 200, 100, p) - 0.5f) < 1e-4f && edge_factor(-50, 50, 200, 100, p) == 0 && edge_factor(300, 200, 200, 100, p) == 0);
	p.fade = 0; p.weaken = 0.6f; p.width = 0.2f;
	CHECK(edge_factor(100, 50, 200, 100, p) == 1 && std::fabs(edge_factor(0, 50, 200, 100, p) - 0.4f) < 1e-4f && std::fabs(edge_factor(190, 50, 200, 100, p) - 0.7f) < 1e-4f && std::fabs(edge_factor(900, 50, 200, 100, p) - 0.4f) < 1e-4f);
	float x, y;
	const Transform2D t = Transform2D::place(10, 20, 90, 2, 2);
	t.apply(5, 0, &x, &y);
	CHECK(std::fabs(x - 10) < 1e-4f && std::fabs(y - 30) < 1e-4f);
	t.then(t.inverse()).apply(3, 4, &x, &y);
	CHECK(std::fabs(x - 3) < 1e-4f && std::fabs(y - 4) < 1e-4f);
	Transform2D::place(1, 2, 0, 0, 1).inverse().apply(3, 4, &x, &y);
	CHECK(x == 3 && y == 4);
}

static void test_camera() {
	const auto near_to = [](double a, double b) { return std::fabs(a - b) < 1e-3 * std::max(1.0, std::fabs(b)); };
	const auto same = [&](const Point3& a, const Point3& b) { return near_to(a.x, b.x) && near_to(a.y, b.y) && near_to(a.z, b.z); };
	float x, y, u, v;
	// 標準の視点では、Z = 0 が画面と重なる。奥へ行くほど中心に寄る
	const Camera plain;
	CHECK(plain.project({ 300, -200, 0 }, &x, &y) && x == 300 && y == -200);
	CHECK(plain.project({ 300, -200, 1024 }, &x, &y) && x == 150 && y == -100);
	CHECK(!plain.project({ 0, 0, -1024 }, &x, &y) && !plain.project({ 0, 0, -3000 }, &x, &y));
	// 同じ値から作ったカメラは、標準の視点と同じ
	Camera c = Camera::look({ 0, 0, -1024 }, { 0, 0, 0 }, { 0, -1, 0 }, 0, 1024);
	CHECK(same(c.right, plain.right) && same(c.down, plain.down) && same(c.forward, plain.forward));
	// 右を向くと左へ、上へ動くと下へずれる。時計回りに傾けると、絵は反時計回りに回る
	c = Camera::look({ 0, 0, -1024 }, { 500, 0, 0 }, { 0, -1, 0 }, 0, 1024);
	CHECK(c.project({ 0, 0, 0 }, &x, &y) && x < -400 && near_to(y, 0));
	c = Camera::look({ 0, -100, -1024 }, { 0, -100, 0 }, { 0, -1, 0 }, 0, 1024);
	CHECK(c.project({ 0, 0, 0 }, &x, &y) && near_to(x, 0) && near_to(y, 100));
	c = Camera::look({ 0, 0, -1024 }, { 0, 0, 0 }, { 0, -1, 0 }, 90, 1024);
	CHECK(c.project({ 100, 0, 0 }, &x, &y) && near_to(x, 0) && near_to(y, -100));
	// おかしな値でも、軸は直交した単位ベクトルのまま
	for (const Camera& k : { Camera::look({ NAN, 0, 0 }, {}, {}, 0, 0), Camera::look({ 5, 5, 5 }, { 5, 5, 5 }, { 0, 0, 0 }, INFINITY, -1), Camera::look({ 0, -500, 0 }, { 0, 0, 0 }, { 0, -1, 0 }, 0, 500), Camera::look({ 1, 2, 3 }, { -300, 80, 900 }, { 0.1, -0.9, 0.2 }, 25, 700) }) {
		CHECK(near_to(k.right.length(), 1) && near_to(k.down.length(), 1) && near_to(k.forward.length(), 1));
		CHECK(near_to(k.right.dot(k.down), 0) && near_to(k.right.dot(k.forward), 0) && same(k.right.cross(k.down), k.forward) && k.distance > 0);
	}
	// 画面の位置と奥行きから、元の位置に戻る
	const Point3 p{ 120, -80, 300 };
	CHECK(c.project(p, &x, &y) && same(c.at(x, y, c.depth(p)), p));

	// 置き方: 平面の変換は、1点ずつ投影したものと同じ
	const Placement flat = Placement::make({ 10, 20, 0 }, { 0, 0, 90 }, { 2, 2, 1 }, {});
	Transform2D::place(10, 20, 90, 2, 2).apply(5, 3, &x, &y);
	CHECK(flat.view(plain).apply(5, 3, &u, &v) && near_to(u, x) && near_to(v, y));
	const Placement tilted = Placement::make({ 40, -30, 200 }, { 25, 50, -15 }, { 1.5, 0.7, 1 }, { 12, 8, 0 });
	c = Camera::look({ 300, -200, -900 }, { 20, 10, 100 }, { 0, -1, 0 }, 10, 1100);
	const Transform2D view = tilted.view(c);
	for (const auto& q : { Point3{ 0, 0, 0 }, Point3{ 90, -40, 0 }, Point3{ -200, 150, 0 } }) {
		CHECK(c.project(tilted.apply(q), &x, &y) && view.apply(static_cast<float>(q.x), static_cast<float>(q.y), &u, &v) && near_to(x, u) && near_to(y, v));
		CHECK(view.inverse().apply(u, v, &x, &y) && std::fabs(x - q.x) < 0.01 && std::fabs(y - q.y) < 0.01);
	}
	// 中心をずらすと、絵は反対へ動く。回転は Z、Y、X の順
	CHECK(same(Placement::make({ 0, 0, 0 }, {}, { 1, 1, 1 }, { 100, 0, 0 }).apply({}), { -100, 0, 0 }));
	CHECK(same(Placement::make({}, { 90, 0, 90 }, { 1, 1, 1 }, {}).apply({ 1, 0, 0 }), { 0, 0, 1 }));
	CHECK(same(Placement::make({}, {}, { 1, 1, 1 }, {}).front(), { 0, 0, -1 }));

	// 奥行きと向き
	const auto lit = [&](const Point3& at, const Point3* front, const DepthParams& d) { LightSource l; place_light(&l, plain, at, front, d); return l; };
	DepthParams d;
	CHECK(near_to(lit({ 0, 0, 0 }, nullptr, d).scale, 1) && near_to(lit({ 0, 0, 0 }, nullptr, d).brightness, 1));
	d.size = d.brightness = 1;
	CHECK(near_to(lit({ 0, 0, 1024 }, nullptr, d).scale, 0.5) && near_to(lit({ 0, 0, 1024 }, nullptr, d).brightness, 0.25));
	d.reference = 2048;
	CHECK(near_to(lit({ 0, 0, 1024 }, nullptr, d).scale, 1));
	d = DepthParams{};
	CHECK(lit({ 0, 0, -1100 }, nullptr, d).brightness == 0 && lit({ 0, 0, -1020 }, nullptr, d).brightness == 0);
	float last = 1e9f;
	for (int z = -900; z < 20000; z += 100) { const float b = lit({ 0, 0, static_cast<double>(z) }, nullptr, d).brightness; CHECK(b > 0 && b <= last); last = b; }
	d.facing = 1; d.spread = 90;
	const Point3 toward{ 0, 0, -1 }, side{ 1, 0, 0 };
	CHECK(near_to(lit({ 0, 0, 0 }, &toward, d).brightness, 1) && lit({ 0, 0, 0 }, &side, d).brightness == 0);
	d.facing = 0.25f;
	CHECK(near_to(lit({ 0, 0, 0 }, &side, d).brightness, 0.75));
}

// 光源がいくつもあるときの四角形
static void test_lights() {
	FlareDef d;
	d.elements = { make_element(ElementType::Glow) };
	FrameParams f;
	f.light[0] = 100; f.light[1] = 100; f.center[0] = 320; f.center[1] = 180; f.unit = 360;
	const ColorSetup c = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	std::vector<Instance> one, many;
	build_instances(d, f, c, 640, 360, {}, &one);
	f.lights = std::vector<LightSource>(3);
	for (LightSource& l : *f.lights) { l.x = 100; l.y = 100; }
	(*f.lights)[1].x = 300; (*f.lights)[1].brightness = 0.5f; (*f.lights)[1].tint = { 1, 0, 0 };
	(*f.lights)[2].brightness = 0;
	build_instances(d, f, c, 640, 360, {}, &many);
	CHECK(many.size() == one.size() * 2 && std::memcmp(&one[0], &many[0], sizeof(Instance)) == 0);
	const Instance &a = many[0], &b = many[one.size()];
	CHECK(b.pos[0] == 300 && std::fabs(b.color[0][0] - a.color[0][0] * 0.5f) < 1e-4f && std::fabs(b.color[0][1]) < 1e-5f);
	f.lights->clear();
	build_instances(d, f, c, 640, 360, {}, &many);
	CHECK(many.empty());
}

// ちらつき・きらめき: 0〜1 に収まり、時刻だけで決まり、光源ごとに違う
static void test_flicker() {
	FlickerParams p;
	CHECK(flicker_level(p, 1.23, 0) == 1); // 種類が「なし」なら元の明るさのまま
	for (FlickerKind kind : { FlickerKind::Smooth, FlickerKind::Twitch, FlickerKind::Blink }) {
		p.kind = kind;
		float lo = 1, hi = 0, jump = 0, other = 0, sum = 0, last = flicker_level(p, -2, 0);
		const int n = 6000;
		for (int i = 0; i < n; i++) {
			const double t = -2 + i * 0.002;
			const float v = flicker_level(p, t, 0);
			CHECK(v >= 0 && v <= 1 && v == flicker_level(p, t, 0));
			lo = std::min(lo, v); hi = std::max(hi, v); sum += v / n;
			jump = std::max(jump, std::fabs(v - last));
			other = std::max(other, std::fabs(v - flicker_level(p, t, 1)));
			last = v;
		}
		std::printf("  ちらつき %d: %.2f〜%.2f 平均 %.2f、1回の変化 %.3f\n", static_cast<int>(kind), lo, hi, sum, jump);
		CHECK(lo < 0.15f && hi > 0.85f && sum > 0.25f && sum < 0.85f && other > 0.5f);
		if (kind == FlickerKind::Smooth) CHECK(jump < 0.08f);
		if (kind == FlickerKind::Twitch) CHECK(jump < 0.3f);
		p.each = false;
		CHECK(flicker_level(p, 0.77, 0) == flicker_level(p, 0.77, 5) && flicker_level(p, 0.77, 5, 3.5f) == flicker_level(p, 0.77, 5));
		p.each = true;
		bool differs = false;
		FlickerParams q = p;
		q.seed = 2;
		for (int i = 0; i < 100; i++) differs |= flicker_level(p, i * 0.1, 0) != flicker_level(q, i * 0.1, 0);
		CHECK(differs);
		for (double bad : { static_cast<double>(NAN), static_cast<double>(INFINITY), 1e300 }) CHECK(flicker_level(p, bad, 0) == 1);
	}
	// 不規則さ 0 の点滅は、同じ間隔で点いて消える
	p.kind = FlickerKind::Blink; p.irregular = 0; p.speed = 4; p.each = false;
	for (int i = 0; i < 40; i++) CHECK(flicker_level(p, i / 8.0 + 0.01, 0) == (i % 2 ? 0.0f : 1.0f));

	float jump = 0, last = twinkle_level(3, 7, 0);
	for (int i = 0; i < 4000; i++) {
		const float v = twinkle_level(3, 7, i * 0.005);
		CHECK(v >= 0 && v <= 1);
		jump = std::max(jump, std::fabs(v - last));
		last = v;
	}
	CHECK(jump < 0.02f && twinkle_level(3, 7, 4.4) != twinkle_level(3, 8, 4.4));
	CHECK(std::isfinite(twinkle_level(3, 7, NAN)));
}

// 要素への効き方: 0 なら今までと同じ、上げると1本ずつ明るさが変わる
static void test_twinkle_layout() {
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	std::vector<Instance> plain, now, later;
	for (ElementType type : { ElementType::Glint, ElementType::MultiGlint, ElementType::SpikeBall, ElementType::Sparkle, ElementType::Hoop, ElementType::Shimmer }) {
		FlareDef d;
		d.elements = { make_element(type) };
		FrameParams f;
		f.light[0] = 960; f.light[1] = 540; f.center[0] = 960; f.center[1] = 540;
		f.twinkle_phase = 3.3;
		build_instances(d, f, color, 1920, 1080, {}, &plain);
		f.twinkle_phase = 8.1;
		build_instances(d, f, color, 1920, 1080, {}, &now);
		CHECK(!plain.empty() && plain.size() == now.size());
		const bool shader = type == ElementType::Hoop || type == ElementType::Shimmer; // 筋ごとの計算は GPU でする
		if (!shader) CHECK(std::memcmp(plain.data(), now.data(), plain.size() * sizeof(Instance)) == 0);
		f.twinkle = 1;
		build_instances(d, f, color, 1920, 1080, {}, &now);
		f.twinkle_phase = 9.7;
		build_instances(d, f, color, 1920, 1080, {}, &later);
		CHECK(!now.empty() && (now.size() != later.size() || std::memcmp(now.data(), later.data(), now.size() * sizeof(Instance)) != 0));
	}
}

static void test_trigger() {
	TriggerSpace s;
	s.width = 1920; s.height = 1080; s.unit = 1080;
	s.light[0] = 100; s.light[1] = 540; s.center[0] = 960; s.center[1] = 540;
	Trigger t;
	CHECK(trigger_amount(t, 0, 0, s) == 0); // なし
	t.type = TriggerType::Border;
	t.inner = 0.25f; t.outer = 0.5f;
	CHECK_NEAR(trigger_level(t, 0, 540, s), 1, 1e-6);
	CHECK_NEAR(trigger_level(t, 1920, 1080, s), 1, 1e-6);
	CHECK_NEAR(trigger_level(t, 135, 540, s), 0.5, 1e-5);   // 内側 0.125
	CHECK_NEAR(trigger_level(t, 270, 540, s), 0, 1e-6);
	CHECK_NEAR(trigger_level(t, 960, -270, s), 0.5, 1e-5);  // 外側 0.25
	CHECK_NEAR(trigger_level(t, 960, -540, s), 0, 1e-6);
	t.width = 0.1f;
	CHECK_NEAR(trigger_level(t, 108, 540, s), 1, 1e-6);
	t.invert = true;
	CHECK_NEAR(trigger_level(t, 960, 540, s), 1, 1e-6);
	CHECK_NEAR(trigger_level(t, 0, 540, s), 0, 1e-6);
	t = Trigger{};
	t.type = TriggerType::Center; t.outer = 0; t.width = 0.2f;
	CHECK(trigger_level(t, 960 + 215, 540, s) == 1 && trigger_level(t, 960 + 217, 540, s) == 0);
	t.by_light = true;
	CHECK(trigger_amount(t, 960, 540, s) == 0); // 測るのは光源の位置
	t.type = TriggerType::Light;
	CHECK(trigger_amount(t, 100, 540, s) == 1 && trigger_amount(t, 960, 540, s) == 0); // 光源からの距離は要素の位置で測る
	CHECK(trigger_amount(t, NAN, 0, s) == 0);

	// 保存して読み直しても同じ。知らない種類は飛ばす
	FlareDef a, b;
	Element e = make_element(ElementType::Iris);
	e.trigger = { TriggerType::Center, true, true, 0.05f, 0.3f, 0.6f, 3, 1.5f, 2, -30, { 1, 0.4f, 0.2f } };
	a.elements = { e, make_element(ElementType::Glow) };
	const std::string text = save_flare(a);
	CHECK(load_flare(text, &b).skipped == 0 && save_flare(b) == text);
	const Trigger& r = b.elements[0].trigger;
	CHECK(r.type == TriggerType::Center && r.by_light && r.invert && r.size == 1.5f && r.rotation == -30 && r.color == e.trigger.color);
	CHECK(b.elements[1].trigger.type == TriggerType::None && text.find("\"trigger\"") == text.rfind("\"trigger\"")); // 使わない要素には書かない
	const LoadReport report = load_flare(R"({"schema":1,"elements":[{"type":"glow","trigger":{"type":"magic","swirl":1,"size":99}}]})", &b);
	CHECK(report.ok && report.skipped == 2 && report.fixed == 1 && b.elements[0].trigger.type == TriggerType::None);

	// 四角形への効き方
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	FrameParams f;
	f.light[0] = 960; f.light[1] = 540; f.center[0] = 960; f.center[1] = 540;
	std::vector<Instance> plain, out;
	FlareDef d;
	d.elements = { make_element(ElementType::Glow) };
	build_instances(d, f, color, 1920, 1080, {}, &plain);
	Trigger& on = d.elements[0].trigger;
	on.type = TriggerType::Center; on.brightness = 3; on.size = 2; on.color = { 1, 0, 0 };
	build_instances(d, f, color, 1920, 1080, {}, &out);
	CHECK(plain.size() == 1 && out.size() == 1);
	CHECK_NEAR(out[0].lmax[0], plain[0].lmax[0] * 2, 1e-2);
	CHECK_NEAR(out[0].color[0][0], plain[0].color[0][0] * 3, 1e-3);
	CHECK_NEAR(out[0].color[0][1], 0, 1e-6);
	f.light[0] = 0; // 範囲の外では、付けていないときと同じ
	build_instances(d, f, color, 1920, 1080, {}, &out);
	d.elements[0].trigger = Trigger{};
	build_instances(d, f, color, 1920, 1080, {}, &plain);
	CHECK(out.size() == 1 && std::memcmp(&out[0], &plain[0], sizeof(Instance)) == 0);
	// たくさんのアイリスは、1枚ずつ自分の位置で効く
	d.elements = { make_element(ElementType::MultiIris) };
	f.light[0] = 200;
	build_instances(d, f, color, 1920, 1080, {}, &plain);
	d.elements[0].trigger.type = TriggerType::Border;
	d.elements[0].trigger.brightness = 5;
	build_instances(d, f, color, 1920, 1080, {}, &out);
	size_t same = 0, brighter = 0;
	CHECK(out.size() == plain.size());
	for (size_t i = 0; i < std::min(out.size(), plain.size()); i++) (out[i].color[0][0] > plain[i].color[0][0] * 1.01f ? brighter : same)++;
	std::printf("  端のトリガー: %zu 枚が明るく、%zu 枚はそのまま\n", brighter, same);
	CHECK(same > 0 && brighter > 0);
}

// ほかのオブジェクトを指す名前と、隠れている割合
static void test_covered() {
	CHECK(layer_file(12) == "layer:12" && file_layer("layer:12") == 12);
	for (const char* bad : { "", "layer:", "layer:x", "layer:1x", "layer:-1", "layer:99999", "C:\\layer:1", "layer" }) CHECK(file_layer(bad) == 0);

	SampleGrid g;
	g.w = 40; g.h = 20;
	g.cells.assign(40 * 20 * 4, 0.0f);
	for (int y = 0; y < 20; y++) for (int x = 20; x < 40; x++) g.cells[static_cast<size_t>(y * 40 + x) * 4 + 3] = 1; // 右半分が隠す
	Transform2D to; // 400x200 の画像、左上が原点
	to = Transform2D::place(0, 0, 0, 1.0f / 400, 1.0f / 200);
	CHECK_NEAR(covered(g, to, 50, 100, 20), 0, 1e-6);
	CHECK_NEAR(covered(g, to, 300, 100, 20), 1, 1e-6);
	CHECK_NEAR(covered(g, to, 200, 100, 40), 0.5, 0.03);
	CHECK_NEAR(covered(g, to, 500, 100, 20), 0, 1e-6); // 絵の外
	CHECK_NEAR(covered(g, to, 400, 100, 40), 0.5, 0.05); // 半分だけ絵の外
	CHECK(covered(g, to, 300, 100, 0) == 1 && covered(g, to, NAN, 0, 5) == 0 && covered({}, to, 0, 0, 5) == 0);
	float last = 0;
	for (int x = 100; x <= 300; x += 5) { const float v = covered(g, to, static_cast<float>(x), 100, 60); CHECK(v >= last - 0.02f); last = v; } // 近づくほど隠れる

	// 隠すものが2つ: 左上と右、左下と右のように重なり方が違っても、隠れた所の合計になる
	SampleGrid left = g, half = g;
	for (int y = 0; y < 20; y++) for (int x = 0; x < 40; x++) {
		left.cells[static_cast<size_t>(y * 40 + x) * 4 + 3] = x < 20 ? 1.0f : 0.0f;
		half.cells[static_cast<size_t>(y * 40 + x) * 4 + 3] = 0.5f;
	}
	const auto both = [&](const SampleGrid& a, float alpha_a, const SampleGrid& b, float alpha_b) { return covered(std::vector<Cover>{ { &a, to, alpha_a }, { &b, to, alpha_b } }, 200, 100, 40); };
	CHECK_NEAR(both(g, 1, left, 1), 1, 0.03);      // 半分ずつ隠すと、全部隠れる
	CHECK_NEAR(both(g, 1, g, 1), 0.5, 0.03);       // 同じ半分を隠すものは、二重に数えない
	CHECK_NEAR(both(half, 1, half, 1), 0.75, 1e-3); // 半透明が2枚
	CHECK_NEAR(both(g, 0, left, 1), 0.5, 0.03);    // 見えないものは隠さない
	CHECK(covered(std::vector<Cover>{}, 200, 100, 40) == 0);
}

// 近似を使わない光線の追跡(2次元、スネルの法則)。センサーでの高さを返す
static double exact_ray(const lens::Lens& lens, double end, double z, double y, double slope, int near_side, int far_side) {
	const auto& s = lens.surfaces;
	const int n = static_cast<int>(s.size());
	std::vector<double> at{ 0 };
	for (const auto& f : s) at.push_back(at.back() + static_cast<double>(f.gap));
	double dz = 1 / std::sqrt(1 + slope * slope), dy = slope * dz;
	const auto index = [&](int k) { return k < 0 ? 1.0 : static_cast<double>(s[static_cast<size_t>(k)].index); };
	const auto meet = [&](int k, bool mirror) {
		const double r = static_cast<double>(s[static_cast<size_t>(k)].radius), v = at[static_cast<size_t>(k)];
		double nz = -1, ny = 0, t;
		if (r == 0) t = (v - z) / dz;
		else {
			// 円との交点のうち、面の頂点に近いほう
			const double cz = z - (v + r), b = cz * dz + y * dy, c = cz * cz + y * y - r * r, q = std::sqrt(b * b - c);
			t = std::fabs(z + (-b - q) * dz - v) < std::fabs(z + (-b + q) * dz - v) ? -b - q : -b + q;
		}
		z += t * dz; y += t * dy;
		if (r != 0) { nz = (z - (v + r)) / r; ny = y / r; }
		double cs = -(dz * nz + dy * ny);
		if (cs < 0) { nz = -nz; ny = -ny; cs = -cs; }
		if (mirror) { dz += 2 * cs * nz; dy += 2 * cs * ny; return; }
		const double from = dz > 0 ? index(k - 1) : index(k), to = dz > 0 ? index(k) : index(k - 1), e = from / to;
		const double w = e * cs - std::sqrt(1 - e * e * (1 - cs * cs));
		dz = e * dz + w * nz; dy = e * dy + w * ny;
	};
	if (far_side < 0) for (int k = 0; k < n; k++) meet(k, false);
	else {
		for (int k = 0; k < far_side; k++) meet(k, false);
		meet(far_side, true);
		for (int k = far_side - 1; k > near_side; k--) meet(k, false);
		meet(near_side, true);
		for (int k = near_side + 1; k < n; k++) meet(k, false);
	}
	return y + (end - z) / dz * dy;
}

// レンズの形と、ゴーストの計算
static void test_lens() {
	CHECK(lens::lenses().size() == static_cast<size_t>(lens::kLensCount));
	double worst = 0;
	size_t checked = 0;
	for (int l = 0; l < lens::kLensCount; l++) {
		const lens::Lens& lens = lens::lens_of(l);
		lens::Settings s;
		s.lens = l;
		s.count = 1000;
		CHECK(lens.back > 0.2f && lens.stop > 0 && lens.stop + 1 < static_cast<int>(lens.surfaces.size()) && lens.surfaces[static_cast<size_t>(lens.stop)].index == 1);
		// 形: 縁は球面の中に収まり、となりの面と交わらない
		const auto sag = [&](size_t k) {
			const float r = std::fabs(lens.surfaces[k].radius), h = lens.rims[k];
			if (r == 0) return 0.0f;
			CHECK(h < r);
			return (r - std::sqrt(r * r - h * h)) * (lens.surfaces[k].radius > 0 ? 1.0f : -1.0f);
		};
		for (size_t k = 0; k + 1 < lens.surfaces.size(); k++) CHECK(lens.surfaces[k].gap + sag(k + 1) - sag(k) > -0.01f);

		// 光軸に平行な光は、センサーの上で光軸に集まる。焦点距離は 1
		CHECK_NEAR(lens::trace(s, 0, 1, nullptr).back().y, 0, 1e-4);
		const auto path = lens::trace(s, 0, 1, nullptr);
		CHECK_NEAR(path[1].y / ((path[path.size() - 2].y - path.back().y) / lens.back), 1, 0.01);

		// 近軸の計算が、近似しない追跡と、光軸の近くで合う
		const float field = 0.004f, h = 0.02f;
		const auto exact = [&](float x, const lens::Ghost* g) {
			const auto p = lens::trace(s, field, x, g);
			// 1つ目の面の位置は面のふくらみの分だけずれているが、高さは面の頂点でのもの。そこから向きを出す
			const double slope = static_cast<double>(p[1].y - p[0].y) / 0.3;
			const double got = exact_ray(lens, static_cast<double>(p.back().z), static_cast<double>(p[0].z), static_cast<double>(p[0].y), slope, g ? g->second : -1, g ? g->first : -1);
			worst = std::max(worst, std::fabs(got - static_cast<double>(p.back().y)) / (std::fabs(static_cast<double>(p.back().y)) + 0.002));
			checked++;
			return got;
		};
		const double light = exact(0, nullptr);
		s.vignette = 0;
		const auto ghosts = lens::solve(s);
		CHECK(ghosts.size() >= 10);
		for (const lens::Ghost& g : ghosts) {
			CHECK(g.first > g.second && g.second >= 0 && g.gain > 0 && g.gain <= 1 && g.radius > 0 && std::isfinite(g.position) && g.dispersion >= 0 && g.dispersion <= 1 && g.clip_radius == 0);
			CHECK_NEAR(std::max({ g.tint[0], g.tint[1], g.tint[2] }), 1, 1e-5);
			const double center = exact(0, &g), edge = exact(h, &g);
			if (g.second <= lens.stop) continue; // はね返ったあとで絞りを通る像は、入る光と絞りの位置の関係が違う
			CHECK_NEAR(center / light, g.position, 0.01 + 0.01 * std::fabs(static_cast<double>(g.position)));
			const double radius = std::fabs(edge - center) / static_cast<double>(h) / (24.0 / static_cast<double>(lens.focal));
			CHECK_NEAR(std::sqrt(radius * radius + 0.006 * 0.006), g.radius, 0.002 + 0.01 * static_cast<double>(g.radius));
		}
	}
	std::printf("  レンズ: 近似しない追跡と %zu 本を比べて、ずれは最大 %.2f%%\n", checked, worst * 100);
	CHECK(worst < 0.02);

	// 光源の位置で変わるのは、欠けだけ(動かしても、選ばれる像・明るさ・大きさが変わらない)
	size_t clipped = 0, hidden = 0;
	for (int l = 0; l < lens::kLensCount; l++) {
		lens::Settings s;
		s.lens = l;
		const auto base = lens::solve(s);
		CHECK(base.size() <= 20);
		for (float field = 0; field < 2; field += 0.05f) {
			s.field = field;
			const auto list = lens::solve(s);
			size_t at = 0;
			for (const lens::Ghost& g : list) {
				while (at < base.size() && (base[at].first != g.first || base[at].second != g.second)) at++;
				CHECK(at < base.size() && base[at].gain == g.gain && base[at].radius == g.radius && base[at].position == g.position && base[at].tint == g.tint);
				if (g.clip_radius > 0) clipped++;
			}
			hidden += base.size() - list.size();
		}
		// 絞り込むと小さくなり、並びは変わらない。シードは色だけを変える
		s.field = 0;
		s.count = 1000;
		s.stop = 4;
		const auto open = lens::solve(s);
		s.stop = 8;
		const auto closed = lens::solve(s);
		const auto same = [](const std::vector<lens::Ghost>& list, const lens::Ghost& g) {
			const auto it = std::find_if(list.begin(), list.end(), [&](const lens::Ghost& x) { return x.first == g.first && x.second == g.second; });
			return it == list.end() ? nullptr : &*it;
		};
		for (const lens::Ghost& g : closed) if (const lens::Ghost* o = same(open, g)) {
			if (g.radius > 0.05f) CHECK_NEAR(o->radius / g.radius, 2, 0.02);
			CHECK_NEAR(o->position, g.position, 1e-4);
		}
		s.seed = 9;
		float moved = 0;
		for (const lens::Ghost& g : lens::solve(s)) if (const lens::Ghost* o = same(closed, g)) {
			CHECK(o->radius == g.radius && o->position == g.position);
			for (size_t k = 0; k < 3; k++) moved = std::max(moved, std::fabs(o->tint[k] - g.tint[k]));
		}
		CHECK(moved > 0.2f);
		s.coating = 0; // コーティングが無ければ、色は付かない
		for (const lens::Ghost& g : lens::solve(s)) for (float c : g.tint) CHECK_NEAR(c, 1, 1e-5);
	}
	std::printf("  レンズの縁: %zu 個が欠け、%zu 個が隠れた\n", clipped, hidden);
	CHECK(clipped > 50 && hidden > 0);
	// 光源をゆっくり動かしたとき、欠けて残る面積が急に変わらない(ちらついて見えない)
	const auto rest = [](const lens::Ghost& g) {
		if (!(g.clip_radius > 0)) return 1.0f;
		int in = 0, all = 0;
		for (int y = -15; y <= 15; y++) for (int x = -15; x <= 15; x++) {
			const float u = static_cast<float>(x) / 15, v = static_cast<float>(y) / 15;
			if (u * u + v * v > 1) continue;
			all++;
			if (std::hypot(u - g.clip_center, v) < g.clip_radius) in++;
		}
		return static_cast<float>(in) / static_cast<float>(all);
	};
	float jump = 0;
	for (int l = 0; l < lens::kLensCount; l++) {
		lens::Settings s;
		s.lens = l;
		std::array<float, 64 * 64> last{};
		for (float field = 0; field < 1; field += 0.004f) {
			s.field = field;
			std::array<float, 64 * 64> now{};
			for (const lens::Ghost& g : lens::solve(s)) now[static_cast<size_t>(g.first * 64 + g.second)] = rest(g);
			if (field > 0) for (size_t i = 0; i < now.size(); i++) jump = std::max(jump, std::fabs(now[i] - last[i]));
			last = now;
		}
	}
	std::printf("  光源を画面の 0.4%% 動かしたときの面積の変化: 最大 %.3f\n", jump);
	CHECK(jump < 0.12f);

	lens::Settings one; // 範囲の外の値でも落ちない
	one.lens = 99; one.count = 0; one.stop = 0; one.focus = 5; one.even = 3; one.vignette = 1e-3f; one.field = 1e6f;
	CHECK(lens::solve(one).size() <= 1);

	// 要素から四角形へ。Iris に分けても、同じ場所に同じ大きさと色で並ぶ
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::Rec2020);
	FrameParams f;
	f.light[0] = 500; f.light[1] = 300; f.center[0] = 960; f.center[1] = 540;
	FlareDef d;
	Element e = make_element(ElementType::LensGhosts);
	e.params[lens_ghosts::Vignette] = 0;
	e.params[lens_ghosts::Spread] = 1.3f;
	e.gradient = { { 0, { 1, 0.8f, 0.6f } }, { 1, { 0.4f, 0.6f, 1 } } };
	e.position = 0.1f; e.size = 0.7f; e.rotation = 20; e.chroma = 0.4f; e.group = "前のグループ";
	editor::Document doc;
	d.elements = { make_element(ElementType::Glow), e, make_element(ElementType::Ring) };
	doc.reset(d);
	doc.select(0);
	CHECK(!doc.split_ghosts());
	doc.select(1);
	std::vector<Instance> whole, parts;
	d.elements = { e };
	build_instances(d, f, color, 1920, 1080, {}, &whole);
	CHECK(doc.split_ghosts());
	const auto& list = doc.flare().elements;
	CHECK(list.size() == 22 && list.front().type == ElementType::Glow && list.back().type == ElementType::Ring && doc.selection().size() == 20);
	d.elements.assign(list.begin() + 1, list.end() - 1);
	for (const Element& it : d.elements) CHECK(it.type == ElementType::Iris && it.group == d.elements[0].group && !it.group.empty() && it.group != e.group);
	build_instances(d, f, color, 1920, 1080, {}, &parts);
	CHECK(whole.size() == parts.size() && whole.size() > 10);
	for (size_t i = 0; i < std::min(whole.size(), parts.size()); i++) {
		const Instance &a = whole[i], &b = parts[i];
		for (int k = 0; k < 2; k++) { CHECK_NEAR(a.pos[k], b.pos[k], 0.01); CHECK_NEAR(a.p[k], b.p[k], 0.01); CHECK_NEAR(a.dir[k], b.dir[k], 1e-5); }
		CHECK_NEAR(a.chroma, b.chroma, 1e-5);
		for (size_t c = 0; c < 4; c++) for (size_t k = 0; k < 3; k++) CHECK_NEAR(a.color[c][k], b.color[c][k], 1e-3);
	}
	FlareDef saved;
	CHECK(load_flare(save_flare(doc.flare()), &saved).fixed == 0);
	CHECK(doc.undo() && doc.flare().elements.size() == 3 && doc.flare().elements[1].type == ElementType::LensGhosts);
	doc.select(1);
	doc.current_element()->locked = true;
	CHECK(!doc.split_ghosts());

	// 縁の影の中心は、光軸の上にある。回した要素でも同じ
	e = make_element(ElementType::LensGhosts);
	f.light[0] = 100; f.light[1] = 100;
	d.elements = { e };
	build_instances(d, f, color, 1920, 1080, {}, &whole);
	d.elements[0].rotation = 50;
	build_instances(d, f, color, 1920, 1080, {}, &parts);
	size_t shaded = 0;
	for (const auto* instances : { &whole, &parts }) {
		for (const Instance& s : *instances) {
			if (!(s.q[2] > 0)) continue;
			shaded++;
			const float x = s.q[0] * s.dir[0] - s.q[1] * s.dir[1], y = s.q[0] * s.dir[1] + s.q[1] * s.dir[0];
			CHECK_NEAR(x * 440 - y * 860, 0, 0.5);
		}
	}
	CHECK(shaded >= 2);
	// 色を置き換えるときは、コーティングの色を使わない
	f.colorize = true;
	build_instances(d, f, color, 1920, 1080, {}, &whole);
	for (const Instance& s : whole) CHECK_NEAR(s.color[0][0], s.color[0][2], 1e-4);
	// バリエーションで、レンズの種類は変わらない
	d.elements[0].params[lens_ghosts::Lens] = 3;
	for (uint32_t seed = 0; seed < 30; seed++) CHECK(editor::make_variation(d, 1, seed).elements[0].params[lens_ghosts::Lens] == 3);
}

// つまみ: 項目をつないで、まとめて動かす
static void test_knobs() {
	FlareDef d;
	const char* json = R"({"schema":1,"knob_names":["広がり","","数"],"global":{"brightness":2,"links":[{"knob":"B","item":"brightness","to":4}]},"elements":[
{"type":"glint","size":1,"rotation":10,"offset":[0.5,0],"params":{"count":10},"trigger":{"type":"border","width":1},"links":[
{"knob":"A","item":"size","to":3},{"knob":"A","item":"rotation","to":100},{"knob":"C","item":"params.count","to":21},{"knob":"B","item":"offset.x","to":-0.5},{"knob":"D","item":"trigger.width","to":3}]},
{"type":"ring","size":0.5}]})";
	const LoadReport r = load_flare(json, &d);
	CHECK(r.ok && r.skipped == 0 && r.fixed == 0);
	CHECK(d.knob_names[0] == "広がり" && d.knob_names[2] == "数" && d.elements[0].links.size() == 5 && d.global.links.size() == 1);
	CHECK(knob_used(d, 0) && knob_used(d, 1) && knob_used(d, 3));

	// 0 のままなら、何も変わらない。1 でつないだ値、途中はその間、マイナスは反対向き。範囲は超えない
	CHECK(!knobs_matter(d, {}) && save_flare(with_knobs(d, {})) == save_flare(d));
	FlareDef t = with_knobs(d, { 1, 1, 1, 1 });
	const Element& e = t.elements[0];
	CHECK_NEAR(e.size, 3, 1e-6); CHECK_NEAR(e.rotation, 100, 1e-4); CHECK(e.params[glint::Count] == 21);
	CHECK_NEAR(e.offset[0], -0.5, 1e-6); CHECK_NEAR(e.trigger.width, 3, 1e-6); CHECK_NEAR(t.global.brightness, 4, 1e-6);
	CHECK(t.elements[1].size == 0.5f && e.links.size() == 5);
	t = with_knobs(d, { 0.25f, 0, 0.5f, 0 });
	CHECK_NEAR(t.elements[0].size, 1.5, 1e-6);
	CHECK(t.elements[0].params[glint::Count] == 16); // 本数は整数にそろえる(15.5)
	CHECK(t.global.brightness == 2 && t.elements[0].offset[0] == 0.5f);
	t = with_knobs(d, { -1, 0, 0, 0 });
	CHECK(t.elements[0].size == 0); // 1 - 2 = -1 は範囲の外
	CHECK_NEAR(t.elements[0].rotation, -80, 1e-4);
	Element one = d.elements[0];
	apply_knobs(&one, { 1, 0, 0, 0 });
	CHECK_NEAR(one.size, 3, 1e-6);
	d.elements[1].links = { { 3, "size", 1 } };
	CHECK(knobs_matter(d, { 0, 0, 0, 0.1f }));

	// 保存して読み直しても同じ
	FlareDef again;
	const LoadReport rr = load_flare(save_flare(d), &again);
	CHECK(rr.ok && rr.fixed == 0 && rr.skipped == 0 && save_flare(again) == save_flare(d));

	// すべての項目につなげる。選択肢・知らない項目・重なり・知らないつまみは飛ばす
	for (int i = 0; i < static_cast<int>(ElementType::Count); i++) {
		Element any = make_element(static_cast<ElementType>(i));
		for (const auto& p : type_desc(any.type).params) CHECK((find_slot(any, std::string("params.") + p.key).value != nullptr) == (p.choices == nullptr));
		for (const auto& f : common_fields()) CHECK(find_slot(any, f.key).value == &(any.*(f.field)));
		for (const char* bad : { "", "params.", "params.none", "seed", "trigger.color", "offset", "offset.z" }) CHECK(!find_slot(any, bad).value);
	}
	const LoadReport b = load_flare(R"({"knob_names":[1,"x","","","",""],"elements":[{"type":"lens_ghosts","links":[{"knob":"A","item":"params.lens","to":2},{"knob":"E","item":"size","to":2},{"knob":"","item":"size","to":2},
{"knob":"A","item":"size","to":99},{"knob":"B","item":"size","to":2},{"item":"size"},5]},{"type":"glow","links":{"a":1}}]})", &again);
	CHECK(b.ok && b.skipped == 3 && b.fixed == 6);
	CHECK(again.elements[0].links.size() == 1 && again.elements[0].links[0].to == 20 && again.knob_names[1] == "x");

	// 編集: 使っていないつまみの名前は、足した要素からもらう
	editor::Document doc;
	doc.reset(d);
	doc.select(0);
	const FlareDef part = doc.selected_flare("部品");
	CHECK(part.knob_names[0] == "広がり");
	doc.reset(FlareDef{});
	CHECK(doc.append(part, "足す") && doc.flare().knob_names[0] == "広がり" && doc.flare().elements[0].links.size() == 5);
	FlareDef other = part;
	other.knob_names[0] = "別の名前";
	CHECK(doc.append(other, "足す") && doc.flare().knob_names[0] == "広がり");

	// Lens Ghosts を分けても、大きさのつまみは同じように効く
	Element ghosts = make_element(ElementType::LensGhosts);
	ghosts.links = { { 0, "size", 2 }, { 0, "brightness", 0.6f }, { 1, "params.stop", 2 }, { 1, "params.fill", 1 } };
	Element big = ghosts;
	apply_knobs(&big, { 1, 0, 0, 0 });
	const std::vector<Element> small_parts = lens::split(ghosts), big_parts = lens::split(big);
	CHECK(!small_parts.empty() && small_parts.size() == big_parts.size());
	for (size_t i = 0; i < std::min(small_parts.size(), big_parts.size()); i++) {
		Element p = small_parts[i];
		CHECK(p.links.size() == 3);
		apply_knobs(&p, { 1, 0, 0, 0 });
		CHECK_NEAR(p.size, big_parts[i].size, 1e-4);
		CHECK_NEAR(p.brightness, big_parts[i].brightness, 1e-4);
	}

	// 同梱のプリセット: つないだつまみには名前がある
	int with = 0;
	for (const auto& p : builtin_presets()) {
		FlareDef f;
		load_flare(p.json, &f);
		for (int i = 0; i < kKnobs; i++) CHECK(knob_used(f, i) == !f.knob_names[static_cast<size_t>(i)].empty());
		with += knob_used(f, 0);
	}
	CHECK(with >= 10);
}

// 曲のテンポに合わせた動き
static void test_rhythm() {
	const std::vector<TempoSection> grid = { { 0, 120, 0.25, 4 }, { 10, 90, 0, 3 } };
	const double frame = 1 / 30.0;
	// 120 BPM は 0.5 秒ごと。1拍目は 0.25 秒
	BeatPosition at = beat_at(grid, 0.25, 0, RhythmStep::Beat1, 0);
	CHECK(at.index == 0 && at.head && at.phase == 0);
	at = beat_at(grid, 0.875, 0, RhythmStep::Beat1, 0);
	CHECK(at.index == 1 && !at.head);
	CHECK_NEAR(at.phase, 0.25, 1e-5);
	CHECK(beat_at(grid, 2.25, 0, RhythmStep::Beat1, 0).head && beat_at(grid, 2.25, 0, RhythmStep::Beat1, 0).index == 4);
	CHECK(beat_at(grid, 0, 0, RhythmStep::Beat1, 0).index == -1 && !beat_at(grid, 0, 0, RhythmStep::Beat1, 0).head); // 1拍目より前も続く
	CHECK(beat_at(grid, 4.3, 0, RhythmStep::Bar2, 0).index == 1 && beat_at(grid, 4.3, 0, RhythmStep::Bar2, 0).head);
	CHECK(beat_at(grid, 0.25 + 0.5 / 3 + 0.001, 0, RhythmStep::Third, 0).index == 1);
	CHECK(beat_at(grid, 0.25 + 2, 0, RhythmStep::Quarter, 0).head && !beat_at(grid, 0.25 + 1.125, 0, RhythmStep::Quarter, 0).head);
	CHECK(beat_at(grid, 0.5, 0, RhythmStep::Beat1, 0.5f).index == 0); // 半拍遅らせる
	// 次の区間からは、そのテンポと拍子
	at = beat_at(grid, 10 + 2, 0, RhythmStep::Beat1, 0);
	CHECK(at.index == 3 && at.head);
	CHECK(beat_at({}, 1, 0, RhythmStep::Beat1, 0).index == 2); // グリッドが無ければ 120 BPM
	CHECK(beat_at({ { 0, 0, 0, 0 } }, 1e300, frame, RhythmStep::Beat1, 0).index == 0);

	// 拍がフレームの途中に来ても、最初のフレームはいつも同じ強さで光る
	RhythmParams p;
	p.kind = RhythmKind::Pulse;
	const std::vector<TempoSection> odd = { { 0, 173, 0.111, 4 } };
	int64_t last = beat_at(odd, 0, frame, p.step, 0).index;
	int beats = 0;
	for (int f = 1; f < 900; f++) {
		at = beat_at(odd, f * frame, frame, p.step, 0);
		const float v = rhythm_level(p, at);
		CHECK(v >= 0 && v <= 1);
		if (at.index != last) { beats++; CHECK_NEAR(v, 1, 1e-3); }
		last = at.index;
	}
	CHECK(beats == 87); // 0.111 秒から 0.347 秒ごと
	p.kind = RhythmKind::Rise; // 拍の直前のフレームで最大になる
	for (int f = 1; f < 900; f++) {
		at = beat_at(odd, f * frame, frame, p.step, 0);
		if (beat_at(odd, (f + 1) * frame, frame, p.step, 0).index != at.index) CHECK_NEAR(rhythm_level(p, at), 1, 1e-3);
	}

	// 形: 光って弱まる・上下・点滅。長さと、1拍目のほかを弱める量
	const auto level = [&](RhythmKind kind, double t) { p.kind = kind; return rhythm_level(p, beat_at(grid, 0.25 + t * 0.5, 0, RhythmStep::Beat1, 0)); };
	CHECK(level(RhythmKind::None, 0) == 0);
	CHECK(level(RhythmKind::Pulse, 0) > level(RhythmKind::Pulse, 0.3) && level(RhythmKind::Pulse, 0.3) > level(RhythmKind::Pulse, 0.9));
	CHECK(level(RhythmKind::Pulse, 0.999) < 0.01f && level(RhythmKind::Rise, 0) < 0.01f && level(RhythmKind::Rise, 0.999) > 0.95f);
	CHECK_NEAR(level(RhythmKind::Wave, 0), 1, 1e-5); CHECK_NEAR(level(RhythmKind::Wave, 0.5), 0, 1e-5);
	CHECK(level(RhythmKind::Blink, 0.4) == 1 && level(RhythmKind::Blink, 0.6) == 0);
	const float short_tail = (p.tail = 0.1f, level(RhythmKind::Pulse, 0.3)), long_tail = (p.tail = 1, level(RhythmKind::Pulse, 0.3));
	CHECK(short_tail < 0.2f && long_tail > 0.5f);
	p.accent = 0.75f;
	CHECK_NEAR(level(RhythmKind::Pulse, 4), 1, 1e-5); CHECK_NEAR(level(RhythmKind::Pulse, 5), 0.25, 1e-5);
	p.accent = 0;

	// 光源を順番に: 番の来た光源がいちばん明るい
	for (RhythmKind kind : { RhythmKind::Pulse, RhythmKind::Wave, RhythmKind::Blink, RhythmKind::Rise }) {
		p.kind = kind;
		p.tail = 0.2f;
		for (int i = -5; i < 10; i++) {
			at = beat_at(grid, 0.25 + i * 0.5 + (kind == RhythmKind::Rise ? 0.499 : 0.0), 0, RhythmStep::Beat1, 0);
			for (int light = 0; light < 4; light++) CHECK_NEAR(chain_level(p, at, light, 4), light == ((i % 4) + 4) % 4 ? 1 : 0, 0.02);
		}
	}
	p.kind = RhythmKind::Pulse;
	p.tail = 1; // 余韻が長いと、前の光源がまだ残る
	at = beat_at(grid, 0.75, 0, RhythmStep::Beat1, 0);
	CHECK(chain_level(p, at, 0, 4) > 0.3f && chain_level(p, at, 1, 4) == 1 && chain_level(p, at, 0, 0) == 0);
}

// 音の大きさ。1秒ごとに、低い音(60Hz)と高い音(9kHz)が 0.1 秒ずつ交互に鳴る
struct TestSound : SoundReader {
	int reads = 0;
	bool fail = false;
	bool info(const std::string& file, int track, Info* out) override { *out = { 48000, 480000 }; return file == "song" && track == 0; }
	int read(const std::string&, int, int64_t start, int count, float* left, float* right) override {
		reads++;
		if (fail) return 0;
		int n = 0;
		for (; n < count && start + n < 480000; n++) {
			const double t = static_cast<double>(start + n) / 48000, in = std::fmod(t, 1.0);
			left[n] = right[n] = static_cast<float>(in < 0.1 ? 0.5 * std::sin(2 * 3.14159265358979 * (std::fmod(t, 2.0) < 1 ? 60 : 9000) * t) : 0);
		}
		return n;
	}
};

static void test_sound() {
	TestSound reader;
	Loudness loud(&reader);
	CHECK_NEAR(loud.length("song", 0), 10, 1e-9);
	CHECK(loud.length("none", 0) < 0 && loud.db("none", 0, 1, SoundBand::All) == Loudness::kSilence);
	// 0.5 の正弦波は -9 dB。音域に合わない音は小さい
	CHECK_NEAR(loud.db("song", 0, 4.05, SoundBand::All), -9.03, 1); // 波の途中で区切るので、少しずれる
	CHECK_NEAR(loud.db("song", 0, 4.05, SoundBand::Low), -9.03, 1);
	CHECK(loud.db("song", 0, 4.05, SoundBand::High) < -60 && loud.db("song", 0, 4.05, SoundBand::Mid) < -35);
	CHECK_NEAR(loud.db("song", 0, 5.05, SoundBand::High), -9.03, 1);
	CHECK(loud.db("song", 0, 5.05, SoundBand::Low) < -60 && loud.db("song", 0, 4.5, SoundBand::All) < -60);
	CHECK(loud.db("song", 0, -1, SoundBand::All) == Loudness::kSilence && loud.db("song", 0, 11, SoundBand::All) == Loudness::kSilence);
	// まとまりの境目(2秒ごと)でも、鳴り始めを逃さない
	for (int i = 0; i < 10; i++) CHECK(loud.db("song", 0, i + 0.02, SoundBand::All) > -12);
	// 見る順番を変えても同じ値。2回目は読み直さない
	Loudness other(&reader);
	std::vector<float> a, b;
	for (int i = 0; i < 1000; i++) a.push_back(loud.db("song", 0, i * 0.01 + 0.005, SoundBand::Low));
	for (int i = 999; i >= 0; i--) b.push_back(other.db("song", 0, i * 0.01 + 0.005, SoundBand::Low));
	std::reverse(b.begin(), b.end());
	CHECK(a == b);
	const int before = reader.reads;
	for (int i = 0; i < 1000; i++) loud.db("song", 0, i * 0.01, SoundBand::High);
	CHECK(reader.reads == before);
	// 読めなかった所は、少し待ってから読み直す
	Loudness patient(&reader, 100), retry(&reader, 0);
	reader.fail = true;
	const int tries = reader.reads;
	for (int i = 0; i < 10; i++) CHECK(patient.db("song", 0, 4.05, SoundBand::All) == Loudness::kSilence);
	CHECK(reader.reads == tries + 1 && retry.db("song", 0, 4.05, SoundBand::All) == Loudness::kSilence);
	reader.fail = false;
	CHECK(retry.db("song", 0, 4.05, SoundBand::All) > -12);

	// 置き方から、ファイルの中の位置へ: 頭を切る・速さ・繰り返し・逆再生・途中で速さが変わる
	SoundClip c{ "song", 0, 100, 110, { { 100, 3, 1 } }, 3, 5, false };
	CHECK_NEAR(clip_position(c, 101.5, 10), 4.5, 1e-9);
	CHECK(clip_position(c, 99, 10) < 0 && clip_position(c, 102.5, 10) < 0 && clip_position(c, 110, 10) < 0);
	c.loop = true;
	CHECK_NEAR(clip_position(c, 102.5, 10), 3.5, 1e-9);
	c = { "song", 0, 0, 100, { { 0, 0, 2 }, { 3, 6, 0.5 } }, 0, 0, false };
	CHECK_NEAR(clip_position(c, 1, 10), 2, 1e-9); CHECK_NEAR(clip_position(c, 5, 10), 7, 1e-9);
	CHECK(clip_position(c, 12, 10) < 0);
	c.steps = { { 0, 9, -1 } };
	CHECK_NEAR(clip_position(c, 2, 10), 7, 1e-9);
	CHECK(clip_position(c, 9.5, 10) < 0);

	// 反応: 鳴った瞬間に最大になり、余韻で弱まる。0.1 秒の音は 10.0 秒と 12.0 秒(ファイルの 0 秒と 2 秒)に鳴る
	const std::vector<SoundClip> clips = { { "song", 0, 10, 20, { { 10, 0, 1 } }, 0, 0, false } };
	SoundParams p;
	p.band = SoundBand::Low;
	p.release = 0.2f;
	const double frame = 1 / 30.0;
	const auto at = [&](double t) { return sound_level(loud, clips, p, t, frame); };
	CHECK(at(9.9) == 0 && at(12) > 0.8f && at(12.05) > 0.8f);
	CHECK_NEAR(at(12.4) / at(12.2), std::exp(-0.2 / 0.2), 0.03);
	CHECK(at(13.05) < 0.02f); // 高い音には反応しない
	p.release = 0;
	CHECK(at(12.05) > 0.8f && at(12.2) == 0);
	p.shift = 0.5; // 先の音に反応する
	CHECK(at(11.55) > 0.8f && at(12.05) == 0);
	p.shift = 0;
	p.high = p.low; // 範囲が無くても割り算で壊れない
	CHECK(at(12.05) == 1);
	CHECK(sound_level(loud, {}, p, 12, frame) == 0);
	// 切った音声をまたいでも、余韻が続く
	p = {};
	p.band = SoundBand::Low;
	p.release = 0.5f;
	const std::vector<SoundClip> cut = { { "song", 0, 10, 12.15, { { 10, 0, 1 } }, 0, 0, false }, { "song", 0, 12.15, 20, { { 12.15, 2.15, 1 } }, 0, 0, false } };
	for (double t = 11.9; t < 13; t += frame) CHECK_NEAR(sound_level(loud, cut, p, t, frame), sound_level(loud, clips, p, t, frame), 1e-6);

	float low = 0, high = 0;
	CHECK(fit_sound(loud, clips, SoundBand::All, 10, 20, &low, &high) && high > -11 && high < -8 && low <= high - 6);
	CHECK(!fit_sound(loud, clips, SoundBand::All, 30, 40, &low, &high));
	reader.reads = 0;
}

// 登場と退場
static void test_entrance() {
	EntranceParams p;
	const double frame = 1 / 30.0;
	CHECK(entrance_pose(p, 0).light == 1 && entrance_pose(p, 0).flash == 0); // なし
	for (EntranceKind kind : { EntranceKind::Fade, EntranceKind::Flash, EntranceKind::Flicker, EntranceKind::Bounce }) {
		p.kind = kind;
		float peak = 0, jump = 0, size = 0;
		EntrancePose last = entrance_pose(p, 0);
		CHECK(last.light <= 0.05f && last.motion <= 1e-5f);
		for (int i = 0; i <= 1000; i++) {
			const EntrancePose now = entrance_pose(p, i / 1000.0f);
			CHECK(now.light >= 0 && now.light <= 1 && now.flash >= 0 && std::isfinite(now.size) && std::isfinite(now.motion));
			peak = std::max(peak, now.light * (1 + now.flash));
			size = std::max(size, now.size);
			jump = std::max({ jump, std::fabs(now.motion - last.motion), kind == EntranceKind::Flicker ? 0 : std::fabs(now.light * (1 + now.flash) - last.light * (1 + last.flash)) });
			last = now;
		}
		std::printf("  登場 %d: 明るさの最大 %.2f、大きさの最大 %.2f、1回の変化 %.3f\n", static_cast<int>(kind), peak, size, jump);
		CHECK(last.light == 1 && last.flash == 0 && last.size == 1 && last.motion == 1); // 終わったら元のまま
		CHECK_NEAR(entrance_pose(p, 0.9999f).motion, 1, 0.01);
		CHECK(jump < 0.06f && (kind == EntranceKind::Flash ? peak > 3 : peak == 1) && (kind == EntranceKind::Bounce ? size > 1.2f && size < 1.6f : size == 1));
	}
	// ちらつき: どのシードでも、早いうちに1回はついて、そのあと消える
	p.kind = EntranceKind::Flicker;
	for (p.seed = 0; p.seed < 200; p.seed++) {
		bool on = false, off = false;
		for (int i = 0; i < 700; i++) {
			const float v = entrance_pose(p, i / 1000.0f).light;
			if (i < 334 && v > 0.5f) on = true;
			if (on && v < 0.1f) off = true;
		}
		CHECK(on && off);
	}
	p.seed = 1;

	// 加減速・強さ
	p.kind = EntranceKind::Fade;
	p.ease = 1; const float quick = entrance_pose(p, 0.3f).light;
	p.ease = -1; const float slow = entrance_pose(p, 0.3f).light;
	p.ease = 0;
	CHECK(quick > 0.7f && slow < 0.05f);
	for (EntranceKind kind : { EntranceKind::Flash, EntranceKind::Flicker, EntranceKind::Bounce }) {
		p.kind = kind;
		p.strength = 0;
		float last = 0;
		for (int i = 0; i <= 200; i++) { // 強さ 0 なら、行きすぎずにそのまま近づく
			const EntrancePose now = entrance_pose(p, i / 200.0f);
			CHECK(now.flash == 0 && now.size <= 1 && now.light >= last - 1e-5f);
			last = now.light;
		}
		p.strength = 1;
	}

	// 時刻: 前後が重なるときは縮める
	EntranceParams in, out;
	in.kind = EntranceKind::Fade; in.length = 1;
	out.kind = EntranceKind::Fade; out.length = 0.5f;
	EntranceTime at = entrance_time(in, out, 0.25, 3, 0);
	CHECK_NEAR(at.enter, 0.25, 1e-6); CHECK(at.leave == 1);
	at = entrance_time(in, out, 2.75, 3, 0);
	CHECK(at.enter == 1); CHECK_NEAR(at.leave, 0.5, 1e-6);
	at = entrance_time(in, out, 0.4, 0.6, 0);
	CHECK_NEAR(at.enter, 1, 1e-6); CHECK_NEAR(at.leave, 1, 1e-6);
	CHECK(entrance_time(in, out, 9, 0, frame).leave == 1); // 長さが分からなければ退場しない
	CHECK(entrance_time({}, {}, 0, 3, frame).enter == 1 && entrance_time({}, {}, 3, 3, frame).leave == 1);
	in.length = 0;
	CHECK(entrance_time(in, {}, 0, 3, frame).enter == 1);
	in.length = out.length = 0.5f;
	const EntranceTime head = entrance_time(in, out, 0, 2, frame), tail = entrance_time(in, out, 2 - frame, 2, frame);
	CHECK(head.enter > 0); CHECK_NEAR(head.enter, tail.leave, 1e-5); // 最初と最後のフレームは同じだけ出る

	// 順番: 光源に近いものから出て、近いものから消える
	EntranceState s;
	s.enter = in; s.leave = out;
	s.enter.spread = s.leave.spread = 1;
	s.at.enter = 0.4f;
	const auto gain = [&](float d) { return entrance_gain(s, { d, 1 - d, 0 }); };
	CHECK(gain(0).brightness == 1 && gain(0.5f).brightness < 0.5f && gain(1).brightness == 0 && gain(1).scale == 0.5f);
	s.enter.order = EntranceOrder::Distant;
	CHECK(gain(0).brightness == 0 && gain(1).brightness == 1);
	s.enter.order = EntranceOrder::List;
	CHECK(gain(0).brightness == 0 && gain(1).brightness == 1);
	s.at.enter = 1;
	s.at.leave = 0.6f;
	CHECK(gain(0).brightness == 0 && gain(1).brightness == 1);
	s.at.leave = 0;
	CHECK(gain(0).brightness == 0 && gain(0.5f).brightness == 0 && gain(1).brightness == 0);
	s.at.leave = 1;
	CHECK(!s.active() && gain(0.3f).brightness == 1);

	// 全体で1つの値
	s.enter.rotation = 90; s.enter.x = -200; s.enter.knobs[2] = 1;
	s.at.enter = 0;
	EntranceShift shift = entrance_shift(s);
	CHECK(shift.rotation == 90 && shift.x == -200 && shift.y == 0 && shift.knobs[2] == 1);
	s.at.enter = 0.5f;
	shift = entrance_shift(s);
	CHECK_NEAR(shift.rotation, 45, 1e-3); CHECK_NEAR(shift.x, -100, 1e-3);

	// 描くとき: 全体の明るさに従わない要素も消える。ゴーストは光源に近いものから出る
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	FlareDef d;
	for (float position : { 2.0f, 0.0f, 1.0f }) {
		d.elements.push_back(make_element(ElementType::Iris));
		d.elements.back().position = position;
		d.elements.back().follow_brightness = d.elements.back().follow_scale = position == 1;
	}
	FrameParams f;
	f.light[0] = 400; f.light[1] = 300; f.center[0] = 960; f.center[1] = 540;
	std::vector<Instance> all, some;
	build_instances(d, f, color, 1920, 1080, {}, &all);
	CHECK(all.size() == 3);
	f.entrance.enter = in;
	f.entrance.at.enter = 0;
	build_instances(d, f, color, 1920, 1080, {}, &some);
	CHECK(some.empty());
	f.entrance.at.enter = 0.5f;
	build_instances(d, f, color, 1920, 1080, {}, &some);
	CHECK(some.size() == 3);
	for (size_t i = 0; i < some.size(); i++) {
		CHECK_NEAR(some[i].color[0][0], all[i].color[0][0] * 0.5f, 1e-4);
		CHECK_NEAR(some[i].p[0], all[i].p[0] * 0.75f, 0.01);
	}
	f.entrance.enter.spread = 1;
	f.entrance.at.enter = 0.3f;
	build_instances(d, f, color, 1920, 1080, {}, &some);
	CHECK(some.size() == 1 && std::fabs(some[0].pos[0] - 400) < 1);
	f.entrance.enter.order = EntranceOrder::List;
	build_instances(d, f, color, 1920, 1080, {}, &some);
	CHECK(some.size() == 1 && std::fabs(some[0].pos[0] - 1520) < 1);
	// 光源の番号順
	d.elements = { d.elements[1] };
	f.lights = std::vector<LightSource>(3);
	for (int i = 0; i < 3; i++) (*f.lights)[static_cast<size_t>(i)].x = 100.0f + 300 * i, (*f.lights)[static_cast<size_t>(i)].y = 500;
	f.entrance.enter.order = EntranceOrder::Lights;
	build_instances(d, f, color, 1920, 1080, {}, &some);
	CHECK(some.size() == 1 && std::fabs(some[0].pos[0] - 100) < 1);
	f.entrance.enter.order = EntranceOrder::Near;
	build_instances(d, f, color, 1920, 1080, {}, &some);
	CHECK(some.size() == 3);
}

// モーションブラー: 部品ごとの動きの読み取り
static void test_blur() {
	CHECK(shutter_keys(10) == 3 && shutter_keys(90) == 3 && shutter_keys(180) == 5 && shutter_keys(360) == 9 && shutter_keys(720) == 17);
	const ColorSetup color = make_color_setup(InputSpace::sRGB, WorkSpace::SameAsInput);
	FrameParams f;
	f.light[0] = 500; f.light[1] = 400;
	f.center[0] = 960; f.center[1] = 540;
	const auto shutter_of = [&](std::shared_ptr<const FlareDef> d, size_t n, const std::function<void(FrameParams*, float)>& move) {
		Shutter s;
		for (size_t i = 0; i < n; i++) {
			s.push_back({ d, f });
			move(&s.back().frame, static_cast<float>(i) / static_cast<float>(n - 1) - 0.5f);
		}
		return s;
	};
	const auto same = [](const Instance& a, const Instance& b) {
		const float *p = reinterpret_cast<const float*>(&a), *q = reinterpret_cast<const float*>(&b);
		for (size_t i = 0; i < sizeof(Instance) / sizeof(float); i++) if (std::fabs(p[i] - q[i]) > 1e-4f * std::max(std::fabs(q[i]), 1.0f)) return false;
		return true;
	};
	std::vector<Instance> plain, blurred;
	float length = -1;
	// 止まっていれば、どのプリセットでも、ふつうに描くのと同じ
	for (const auto& p : builtin_presets()) {
		auto d = std::make_shared<FlareDef>();
		load_flare(p.json, d.get());
		build_instances(*d, f, color, 1920, 1080, {}, &plain);
		build_blurred(shutter_of(d, 5, [](FrameParams*, float) {}), color, 1920, 1080, {}, &blurred, 0, 0, &length);
		// 並びは、ゴーストの順だけが違ってよい
		size_t found = 0;
		for (const Instance& a : plain) found += std::any_of(blurred.begin(), blurred.end(), [&](const Instance& b) { return same(a, b); });
		CHECK(blurred.size() == plain.size() && found == plain.size() && length == 0);
	}

	auto d = std::make_shared<FlareDef>();
	d->elements = { make_element(ElementType::Glow), make_element(ElementType::Iris), make_element(ElementType::Glint) };
	d->elements[1].position = 2; // 光源の反対側。逆向きに同じだけ動く
	d->elements[2].params[glint::Count] = 7;
	build_instances(*d, f, color, 1920, 1080, {}, &plain);
	build_blurred(shutter_of(d, 5, [](FrameParams* f, float t) { f->light[0] += 60 * t; f->light[1] += 20 * t; }), color, 1920, 1080, {}, &blurred, 0, 0, &length);
	CHECK(plain.size() == 9 && blurred.size() == 9); // まっすぐな動きは分けない
	CHECK_NEAR(length, std::hypot(60.0, 20.0), 0.5);
	CHECK_NEAR(blurred[0].motion[0], 60, 0.01);
	CHECK_NEAR(blurred[0].motion[1], 20, 0.01);
	CHECK_NEAR(blurred[1].motion[0] * blurred[1].dir[0] - blurred[1].motion[1] * blurred[1].dir[1], -60, 0.01);
	CHECK_NEAR(blurred[0].pos[0], 500, 0.01);
	CHECK_NEAR(blurred[0].color[0][0], plain[0].color[0][0], 1e-4);
	CHECK(blurred[0].lmax[0] >= plain[0].lmax[0] + 30 && blurred[0].lmin[0] <= plain[0].lmin[0] - 30);
	for (size_t i = 2; i < 9; i++) {
		// 光の線の向きから見た動きを、画面の向きに戻す
		const Instance& s = blurred[i];
		CHECK_NEAR(s.motion[0] * s.dir[0] - s.motion[1] * s.dir[1], 60, 0.02);
		CHECK_NEAR(s.motion[0] * s.dir[1] + s.motion[1] * s.dir[0], 20, 0.02);
	}
	// 回転と大きさ
	build_blurred(shutter_of(d, 5, [](FrameParams* f, float t) { f->rotation = 8 * t; f->scale = 1 + 0.1f * t; }), color, 1920, 1080, {}, &blurred);
	CHECK(blurred.size() == 9);
	CHECK(blurred[0].motion[2] == 0); // 丸い光は回っても変わらない
	CHECK_NEAR(blurred[2].motion[2], 8 * 3.14159265 / 180, 1e-3);
	CHECK_NEAR(blurred[2].motion[3], std::log(1.05 / 0.95), 1e-3);

	// 曲がった動きは分ける。明るさの合計は変わらない
	const auto circle = [](FrameParams* f, float t) { f->light[0] = 960 + 300 * std::cos(t * 1.5f); f->light[1] = 540 + 300 * std::sin(t * 1.5f); };
	d->elements.resize(1);
	build_blurred(shutter_of(d, 9, circle), color, 1920, 1080, {}, &blurred);
	float sum = 0;
	for (const Instance& s : blurred) sum += s.color[0][0];
	std::printf("  弧の動きは %zu 個に分ける\n", blurred.size());
	CHECK(blurred.size() == 4 || blurred.size() == 8);
	CHECK_NEAR(sum, plain[0].color[0][0], 1e-3);
	for (size_t i = 1; i < blurred.size(); i++) { // 端がつながっている
		const Instance &a = blurred[i - 1], &b = blurred[i];
		CHECK_NEAR(a.pos[0] + a.motion[0] / 2, b.pos[0] - b.motion[0] / 2, 0.05);
		CHECK_NEAR(a.pos[1] + a.motion[1] / 2, b.pos[1] - b.motion[1] / 2, 0.05);
	}
	// スクリーンは、重ねて1回分になるように薄くする
	auto screen = std::make_shared<FlareDef>(*d);
	screen->elements[0].blend = BlendMode::Screen;
	build_blurred(shutter_of(screen, 9, circle), color, 1920, 1080, {}, &blurred);
	CHECK_NEAR(blurred[0].screen * static_cast<float>(blurred.size()), 1, 1e-5);
	CHECK_NEAR(blurred[0].color[0][0], plain[0].color[0][0], 1e-3);

	// 途中から出る要素は、出ている間の分だけ明るい
	build_blurred(shutter_of(d, 5, [](FrameParams* f, float t) { if (t < 0) f->brightness = 0; }), color, 1920, 1080, {}, &blurred);
	CHECK(blurred.size() == 1);
	CHECK_NEAR(blurred[0].color[0][0], plain[0].color[0][0] * 0.625, 1e-3); // 5か所のうち後ろの3か所(端は半分)
	build_blurred(shutter_of(d, 5, [](FrameParams* f, float) { f->brightness = 0; }), color, 1920, 1080, {}, &blurred);
	CHECK(blurred.empty());
	build_blurred({}, color, 1920, 1080, {}, &blurred);
	CHECK(blurred.empty());
	// 画面の外から飛び込む光も描く
	build_blurred(shutter_of(d, 5, [](FrameParams* f, float t) { f->light[0] = -3000 + 5000 * t; f->light[1] = 500; }), color, 1920, 1080, {}, &blurred);
	CHECK(blurred.size() == 1);

	// 多すぎる要素でも上限を超えない
	auto many = std::make_shared<FlareDef>();
	for (int i = 0; i < 20; i++) {
		many->elements.push_back(make_element(ElementType::SpikeBall));
		many->elements.back().params[spike_ball::Count] = 1000;
	}
	build_blurred(shutter_of(many, 5, circle), color, 1920, 1080, {}, &blurred);
	CHECK(blurred.size() > kMaxInstances / 2 && blurred.size() <= kMaxBlurred);
}

int main() {
	test_blur();
	test_entrance();
	test_rhythm();
	test_sound();
	test_knobs();
	test_lens();
	test_flicker();
	test_twinkle_layout();
	test_trigger();
	test_covered();
	test_spots();
	test_outline();
	test_edge();
	test_camera();
	test_lights();
	test_library_text();
	test_library();
	test_json();
	test_model();
	test_color();
	test_layout();
	test_light_hue();
	test_round_trip();
	test_evolution();
	test_document();
	test_variation();
	return finish("core_tests");
}
