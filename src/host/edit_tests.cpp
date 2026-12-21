// 窓から行う編集の試験(S0)。結果はすべてログに出す
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <filter2.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "host.h"
#include "../core/log.h"
#include "../core/names.h"

namespace flare::host {

namespace {

const wchar_t* kItemLightX = L"基本::光源X";
const wchar_t* kItemLightY = L"基本::光源Y";
const wchar_t* kItemBrightness = L"基本::明るさ";
const wchar_t* kItemScale = L"基本::大きさ";
const wchar_t* kItemJson = L"データ::JSON";
const wchar_t* kItemBlob = L"データ::バイナリ";

struct FlareBlob {
	uint32_t magic = 0x30524C46;
	uint32_t version = 1;
	uint32_t write_count = 0;
	uint32_t reserved = 0;
	char note[48] = "default";
};

// 選択中のオブジェクトが持っている試作のエフェクト名(無ければ nullptr)
const wchar_t* our_effect(EDIT_SECTION* e, OBJECT_HANDLE o, bool* is_object) {
	if (!o) return nullptr;
	if (e->count_object_effect(o, FLARE_OBJECT_NAME) > 0) { if (is_object) *is_object = true; return FLARE_OBJECT_NAME; }
	if (e->count_object_effect(o, FLARE_FILTER_NAME) > 0) { if (is_object) *is_object = false; return FLARE_FILTER_NAME; }
	return nullptr;
}

std::string build_alias(const std::string& json_one_line, bool with_items) {
	std::string a = "[Object]\n[Object.0]\neffect.name=" + wide_to_utf8(FLARE_OBJECT_NAME) + "\n";
	if (with_items) {
		a += wide_to_utf8(kItemLightX) + "=-300.00\n";
		a += wide_to_utf8(kItemLightY) + "=-200.00\n";
		a += wide_to_utf8(kItemJson) + "=" + json_one_line + "\n";
	}
	a += "[Object.1]\neffect.name=標準描画\n";
	return a;
}

std::string one_line(std::string s) {
	for (auto& c : s) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
	return s;
}

OBJECT_HANDLE create_flare_object(EDIT_SECTION* edit, int layer, int frame, const std::string& json) {
	OBJECT_HANDLE obj = edit->create_object_from_alias(build_alias(one_line(json), true).c_str(), layer, frame, 0);
	if (obj) {
		FINFO(L"エイリアス(項目付き)からオブジェクトを作成: レイヤー%d フレーム%d(表示は+1)", layer + 1, frame + 1);
	} else {
		FWARN(L"エイリアス(項目付き)からの作成に失敗。項目なしで再試行します");
		obj = edit->create_object_from_alias(build_alias("", false).c_str(), layer, frame, 0);
		if (obj) FWARN(L"項目なしなら作成できました → 項目のキー名の書き方が違う可能性(要確認)");
		else FERR(L"エイリアスからの作成に失敗(重なり・エフェクト名の不一致など)");
	}
	if (obj) {
		// 書いた値がどのキー名で読めるかを確かめる
		LPCSTR full = edit->get_object_item_value(obj, FLARE_OBJECT_NAME, kItemLightX);
		std::wstring full_w = full ? utf8_to_wide(full) : L"(null)";
		LPCSTR shrt = edit->get_object_item_value(obj, FLARE_OBJECT_NAME, L"光源X");
		std::wstring short_w = shrt ? utf8_to_wide(shrt) : L"(null)";
		FINFO(L"作成後の読み戻し: 「%ls」=%ls / 「光源X」=%ls", kItemLightX, full_w.c_str(), short_w.c_str());
		edit->set_focus_object(obj);
	}
	return obj;
}

std::wstring temp_dir() {
	wchar_t tmp[MAX_PATH] = {};
	GetTempPathW(MAX_PATH, tmp);
	std::wstring dir = std::wstring(tmp) + FLARE_PLUGIN_NAME;
	CreateDirectoryW(dir.c_str(), nullptr);
	return dir;
}

bool write_utf8_file(const std::wstring& path, const std::string& text) {
	HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) return false;
	DWORD written = 0;
	const BOOL ok = WriteFile(f, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
	CloseHandle(f);
	return ok && written == text.size();
}

bool read_utf8_file(const wchar_t* path, std::string* out) {
	HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) return false;
	LARGE_INTEGER size = {};
	GetFileSizeEx(f, &size);
	if (size.QuadPart < 0 || size.QuadPart > 4 * 1024 * 1024) { CloseHandle(f); return false; }
	out->resize(static_cast<size_t>(size.QuadPart));
	DWORD read = 0;
	const BOOL ok = out->empty() || ReadFile(f, out->data(), static_cast<DWORD>(out->size()), &read, nullptr);
	CloseHandle(f);
	if (out->size() >= 3 && static_cast<unsigned char>((*out)[0]) == 0xEF) out->erase(0, 3); // BOM
	return ok != FALSE;
}

std::string preset_json(const char* name) {
	return std::string("{\"schema\":1,\"kind\":\"flare-preset\",\"name\":\"") + name + "\",\"elements\":[{\"type\":\"glow\"},{\"type\":\"ring\"}]}";
}

} // namespace

//---------------------------------------------------------------------
// 試験
//---------------------------------------------------------------------
namespace tests {

void create_object_at_cursor() {
	const bool ok = g_edit->call_edit_section([](EDIT_SECTION* edit) {
		create_flare_object(edit, edit->info->layer, edit->info->frame, preset_json("作成テスト"));
	});
	if (!ok) FWARN(L"call_edit_section が失敗(再生中・出力中・ドラッグ中は編集できません)");
}

void json_roundtrip() {
	const bool ok = g_edit->call_edit_section([](EDIT_SECTION* edit) {
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj, nullptr);
		if (!eff) { FWARN(L"選択中のオブジェクトに試作のフレアがありません"); return; }
		// 区切り文字・日本語・エスケープ・絵文字を混ぜた1行の JSON
		const std::string unit = "日本語=[セクション];#コメント \\\"引用\\\" \\\\ 🌟 ";
		const size_t sizes[] = { 64, 1024, 4096, 16 * 1024, 64 * 1024, 256 * 1024 };
		for (size_t target : sizes) {
			std::string pad;
			while (pad.size() + 40 < target) pad += unit;
			const std::string json = "{\"schema\":1,\"test\":\"" + pad + "\"}";
			const bool set_ok = edit->set_object_item_value(obj, eff, kItemJson, json.c_str());
			LPCSTR back = edit->get_object_item_value(obj, eff, kItemJson);
			const bool same = back && json == back;
			FINFO(L"JSON %zuバイト: 書き込み=%ls 読み戻し=%ls(%zuバイト)", json.size(), set_ok ? L"成功" : L"失敗",
				same ? L"一致" : L"不一致", back ? std::strlen(back) : 0);
		}
		// 改行を含む値(1行の文字列項目なので失敗・切り詰めが想定)
		const std::string with_newline = "{\"a\":1,\n\"b\":2}";
		const bool nl_ok = edit->set_object_item_value(obj, eff, kItemJson, with_newline.c_str());
		LPCSTR back = edit->get_object_item_value(obj, eff, kItemJson);
		FINFO(L"改行を含む値: 書き込み=%ls 読み戻し=%ls", nl_ok ? L"成功" : L"失敗", back ? (with_newline == back ? L"一致" : L"不一致") : L"(null)");
		// 最後に小さい値へ戻しておく
		edit->set_object_item_value(obj, eff, kItemJson, preset_json("往復テスト後").c_str());
	});
	if (!ok) FWARN(L"call_edit_section が失敗");
}

void data_roundtrip() {
	const bool ok = g_edit->call_edit_section([](EDIT_SECTION* edit) {
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj, nullptr);
		if (!eff) { FWARN(L"選択中のオブジェクトに試作のフレアがありません"); return; }
		EFFECT_HANDLE eh = edit->find_effect(obj, eff);
		if (!eh) { FWARN(L"find_effect が nullptr"); return; }

		FlareBlob current;
		const int cur_size = edit->get_effect_data_value(eh, kItemBlob, nullptr, 0);
		if (cur_size >= static_cast<int>(sizeof(FlareBlob))) edit->get_effect_data_value(eh, kItemBlob, &current, sizeof(current));
		FINFO(L"汎用データの今のサイズ: %dバイト", cur_size);

		const int sizes[] = { 64, 1024, 16 * 1024, 16 * 1024 + 1, 64 * 1024 };
		for (int n : sizes) {
			std::vector<uint8_t> buf(static_cast<size_t>(n));
			for (int i = 0; i < n; i++) buf[static_cast<size_t>(i)] = static_cast<uint8_t>((i * 131 + 7) & 0xff);
			const bool set_ok = edit->set_effect_data_value(eh, kItemBlob, buf.data(), n);
			const int got = edit->get_effect_data_value(eh, kItemBlob, nullptr, 0);
			std::vector<uint8_t> back(static_cast<size_t>(got > 0 ? got : 0));
			if (got > 0) edit->get_effect_data_value(eh, kItemBlob, back.data(), got);
			const bool same = back == buf;
			FINFO(L"汎用データ %dバイト: 書き込み=%ls 読み戻し=%dバイト %ls", n, set_ok ? L"成功" : L"失敗", got, same ? L"一致" : L"不一致");
		}
		// FlareBlob に戻す(書き込み回数を増やす)
		current.write_count++;
		std::snprintf(current.note, sizeof(current.note), "window write #%u", current.write_count);
		const bool restore = edit->set_effect_data_value(eh, kItemBlob, &current, sizeof(current));
		FINFO(L"汎用データを FlareBlob(書き込み回数=%u)に戻しました: %ls", current.write_count, restore ? L"成功" : L"失敗");
	});
	if (!ok) FWARN(L"call_edit_section が失敗");
}

void read_track_values() {
	EDIT_INFO info = {};
	g_edit->get_edit_info(&info, sizeof(info));
	const bool ok = g_edit->call_read_section_param(&info, [](void* param, EDIT_SECTION* edit) {
		const EDIT_INFO& info = *static_cast<EDIT_INFO*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj, nullptr);
		if (!eff) { FWARN(L"選択中のオブジェクトに試作のフレアがありません"); return; }
		const OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
		FINFO(L"選択中: レイヤー%d フレーム%d〜%d / 現在フレーム%d", lf.layer + 1, lf.start, lf.end, info.frame);
		for (const wchar_t* name : { kItemLightX, kItemLightY, kItemBrightness, kItemScale }) {
			double scene_v = 0, local_v = 0, half_v = 0;
			const bool a = edit->get_object_track_value(obj, eff, name, info.frame, &scene_v);
			const bool b = edit->get_object_track_value(obj, eff, name, info.frame - lf.start, &local_v);
			const bool c = edit->get_object_track_value(obj, eff, name, info.frame + 0.5, &half_v);
			TRACK_INFO ti = {};
			const bool d = edit->get_object_track_info(obj, eff, name, &ti, sizeof(ti));
			FINFO(L"%ls: 全体フレーム指定=%ls%.2f / 相対フレーム指定=%ls%.2f / +0.5=%ls%.2f / 移動=%ls 値の数=%d",
				name, a ? L"" : L"(失敗)", scene_v, b ? L"" : L"(失敗)", local_v, c ? L"" : L"(失敗)", half_v,
				d && ti.mode ? ti.mode : L"なし", d ? ti.param_num : -1);
		}
	});
	if (!ok) FWARN(L"call_read_section が失敗");
}

void enum_effects() {
	int count = 0;
	g_edit->enum_effect_name(&count, [](void* param, LPCWSTR name, int type, int flag) {
		(*static_cast<int*>(param))++;
		if (name && (wcscmp(name, FLARE_OBJECT_NAME) == 0 || wcscmp(name, FLARE_FILTER_NAME) == 0)) {
			FINFO(L"エフェクト一覧に「%ls」があります: 種別=%d フラグ=0x%X", name, type, flag);
		}
	});
	FINFO(L"エフェクトの総数: %d", count);
	for (const wchar_t* eff : { FLARE_OBJECT_NAME, FLARE_FILTER_NAME }) {
		std::wstring list;
		const bool ok = g_edit->enum_effect_item(eff, &list, [](void* param, LPCWSTR name, int type) {
			auto& l = *static_cast<std::wstring*>(param);
			wchar_t buf[128];
			_snwprintf_s(buf, _countof(buf), _TRUNCATE, L"%ls(%d) ", name ? name : L"?", type);
			l += buf;
		});
		FINFO(L"「%ls」の項目(エイリアスのキー名): %ls", eff, ok ? list.c_str() : L"(取得失敗)");
	}
}

void apply_preset_to_focus() {
	const bool ok = g_edit->call_edit_section([](EDIT_SECTION* edit) {
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj, nullptr);
		if (!eff) { FWARN(L"選択中のオブジェクトに試作のフレアがありません"); return; }
		const bool a = edit->set_object_item_value(obj, eff, kItemJson, preset_json("選択中に適用").c_str());
		const bool b = edit->set_object_item_value(obj, eff, kItemBrightness, "150.00");
		FINFO(L"選択中に適用: JSON=%ls 明るさ=%ls(Undo 1回で戻るか確認)", a ? L"成功" : L"失敗", b ? L"成功" : L"失敗");
	});
	if (!ok) FWARN(L"call_edit_section が失敗");
}

} // namespace tests

//---------------------------------------------------------------------
// D&D
//---------------------------------------------------------------------
bool write_temp_preset(std::wstring* path) {
	*path = temp_dir() + L"\\S0テスト" + FLARE_PRESET_EXT;
	return write_utf8_file(*path, preset_json("D&Dテスト(独自拡張子)") + "\n");
}

bool write_temp_alias(std::wstring* path) {
	*path = temp_dir() + L"\\S0テスト.object";
	return write_utf8_file(*path, build_alias(preset_json("D&Dテスト(エイリアス)"), true));
}

void on_file_drop(EDIT_SECTION* edit, LPCWSTR file) {
	int layer = -1, frame = -1;
	const bool on_layer = edit->get_mouse_layer_frame(&layer, &frame);
	FINFO(L"ファイルのドロップを受け取りました: %ls / 位置=%ls レイヤー%d フレーム%d", file ? file : L"?",
		on_layer ? L"レイヤー編集上" : L"レイヤー編集の外", layer + 1, frame);
	if (!on_layer) return;
	std::string json;
	if (!file || !read_utf8_file(file, &json)) {
		FERR(L"プリセットファイルを読めません");
		return;
	}
	create_flare_object(edit, layer, frame, json);
}

void create_preset_at_screen_pos(POINT screen_pos) {
	const bool ok = g_edit->call_edit_section_param(&screen_pos, [](void* param, EDIT_SECTION* edit) {
		const POINT pt = *static_cast<POINT*>(param);
		int layer = -1, frame = -1;
		if (!edit->pos_to_layer_frame(pt.x, pt.y, &layer, &frame)) {
			FINFO(L"方式B: 離した位置(%d,%d)はレイヤー編集の上ではありません", pt.x, pt.y);
			return;
		}
		FINFO(L"方式B: 離した位置 → レイヤー%d フレーム%d", layer + 1, frame);
		create_flare_object(edit, layer, frame, preset_json("D&Dテスト(方式B)"));
	});
	if (!ok) FWARN(L"call_edit_section が失敗");
}

//---------------------------------------------------------------------
// プレビュー用
//---------------------------------------------------------------------
bool read_focus_values(FocusValues* out) {
	*out = FocusValues{};
	EDIT_INFO info = {};
	g_edit->get_edit_info(&info, sizeof(info));
	out->scene_w = info.width > 0 ? info.width : 1920;
	out->scene_h = info.height > 0 ? info.height : 1080;
	struct Ctx { FocusValues* out; int frame; } ctx{ out, info.frame };
	const bool ok = g_edit->call_read_section_param(&ctx, [](void* param, EDIT_SECTION* edit) {
		auto& c = *static_cast<Ctx*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		bool is_object = false;
		const wchar_t* eff = our_effect(edit, obj, &is_object);
		if (!eff) return;
		const OBJECT_LAYER_FRAME lf = edit->get_object_layer_frame(obj);
		c.out->layer = lf.layer;
		c.out->frame = c.frame;
		c.out->is_object = is_object;
		// フレームの指定方法(全体基準か相対か)は要確認。範囲外なら開始位置で読む
		const double f = (c.frame >= lf.start && c.frame <= lf.end) ? c.frame : lf.start;
		edit->get_object_track_value(obj, eff, kItemLightX, f, &c.out->light_x);
		edit->get_object_track_value(obj, eff, kItemLightY, f, &c.out->light_y);
		edit->get_object_track_value(obj, eff, kItemBrightness, f, &c.out->brightness);
		edit->get_object_track_value(obj, eff, kItemScale, f, &c.out->scale);
		c.out->valid = true;
	});
	return ok && out->valid;
}

bool write_focus_light(double x, double y) {
	struct P { double x, y; bool done; } p{ x, y, false };
	const bool ok = g_edit->call_edit_section_param(&p, [](void* param, EDIT_SECTION* edit) {
		auto& p = *static_cast<P*>(param);
		OBJECT_HANDLE obj = edit->get_focus_object();
		const wchar_t* eff = our_effect(edit, obj, nullptr);
		if (!eff) return;
		char bx[32], by[32];
		std::snprintf(bx, sizeof(bx), "%.2f", p.x);
		std::snprintf(by, sizeof(by), "%.2f", p.y);
		const bool a = edit->set_object_item_value(obj, eff, kItemLightX, bx);
		const bool b = edit->set_object_item_value(obj, eff, kItemLightY, by);
		p.done = a && b;
		FINFO(L"プレビューのドラッグを反映: 光源=(%hs, %hs) %ls", bx, by, p.done ? L"成功" : L"失敗(中間点ありの項目は要確認)");
	});
	return ok && p.done;
}

} // namespace flare::host
