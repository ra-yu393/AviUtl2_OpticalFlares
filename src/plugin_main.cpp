//----------------------------------------------------------------------------------
//  レンズフレア(仮称 FlareProto)S0 確認用の試作 — 汎用プラグイン(.aux2)
//  1つの DLL で、編集ウィンドウ・メディアオブジェクト・フィルタ効果を登録する
//----------------------------------------------------------------------------------
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <logger2.h>
#include <config2.h>

#include <atomic>
#include <cstdio>
#include <string>

#include "core/log.h"
#include "core/names.h"
#include "core/version.h"
#include "host/host.h"
#include "window/main_window.h"

namespace {

HINSTANCE g_inst = nullptr;
std::atomic<int> g_save_count{ 0 };

COMMON_PLUGIN_TABLE g_common_table = {
	FLARE_PLUGIN_NAME,
	FLARE_PLUGIN_NAME L" (レンズフレア・S0試作) version " FLARE_VERSION_WSTR,
};

void on_file_drop(EDIT_SECTION* edit, LPCWSTR file) { flare::host::on_file_drop(edit, file); }

void on_project_load(PROJECT_FILE* project) {
	LPCSTR state = project->get_param_string("s0.state");
	LPCWSTR path = project->get_project_file_path ? project->get_project_file_path() : nullptr;
	FINFO(L"プロジェクトの読み込み: %ls / 保存されていた試作の状態=%ls", path && *path ? path : L"(新規)",
		state ? flare::utf8_to_wide(state).c_str() : L"(なし)");
}

void on_project_save(PROJECT_FILE* project) {
	const int n = ++g_save_count;
	char buf[128];
	std::snprintf(buf, sizeof(buf), "{\"saves\":%d,\"plugin\":\"0.0.1-s0\"}", n);
	project->set_param_string("s0.state", buf);
	FINFO(L"プロジェクトの保存: 試作の状態を書きました(%hs)", buf);
}

void on_layer_menu(EDIT_SECTION* edit) {
	int layer = edit->info->layer, frame = edit->info->frame;
	const bool by_mouse = edit->get_mouse_layer_frame(&layer, &frame);
	const std::string alias = "[Object]\n[Object.0]\neffect.name=" + flare::wide_to_utf8(FLARE_OBJECT_NAME) +
		"\n[Object.1]\neffect.name=標準描画\n";
	OBJECT_HANDLE obj = edit->create_object_from_alias(alias.c_str(), layer, frame, 0);
	FINFO(L"レイヤーメニューから作成: レイヤー%d フレーム%d(%ls)→ %ls", layer + 1, frame, by_mouse ? L"マウス位置" : L"カーソル位置",
		obj ? L"成功" : L"失敗");
	if (obj) edit->set_focus_object(obj);
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
	if (reason == DLL_PROCESS_ATTACH) {
		g_inst = inst;
		DisableThreadLibraryCalls(inst);
	}
	return TRUE;
}

EXTERN_C __declspec(dllexport) void InitializeLogger(LOG_HANDLE* logger) {
	flare::log_set_handle(logger);
}

EXTERN_C __declspec(dllexport) void InitializeConfig(CONFIG_HANDLE* config) {
	flare::host::g_config = config;
}

EXTERN_C __declspec(dllexport) bool InitializePlugin(DWORD version) {
	flare::host::g_host_version = version;
	FINFO(L"読み込み: プラグイン version %ls / 本体 version %lu", FLARE_VERSION_WSTR, static_cast<unsigned long>(version));
	return true;
}

EXTERN_C __declspec(dllexport) void UninitializePlugin() {
	flare::ui::destroy();
	flare::host::release_filters();
}

EXTERN_C __declspec(dllexport) COMMON_PLUGIN_TABLE* GetCommonPluginTable(void) {
	return &g_common_table;
}

EXTERN_C __declspec(dllexport) void RegisterPlugin(HOST_APP_TABLE* host) {
	host->set_plugin_information(g_common_table.information);

	// 1) フィルタ(メディアオブジェクト・フィルタ効果)を同じDLLから登録
	flare::host::register_filters(host);

	// 2) 編集ウィンドウ
	flare::ui::create_and_register(host, g_inst);

	// 3) 編集ハンドル。get_direct3d_device は RegisterPlugin の中でも使える(plugin2.h)
	flare::host::g_edit = host->create_edit_handle();
	if (!flare::host::g_edit) {
		FERR(L"create_edit_handle が nullptr を返しました");
	} else {
		flare::host::log_device_info(flare::host::host_device(), L"RegisterPlugin 時点の get_direct3d_device()");
	}

	// 4) D&D・プロジェクト・メニュー
	host->register_file_drop_handler(L"レンズフレアプリセット(試作)", FLARE_PRESET_FILTER, on_file_drop);
	host->register_project_load_handler(on_project_load);
	host->register_project_save_handler(on_project_save);
	host->register_layer_menu(L"レンズフレア(試作)を作成", on_layer_menu);

	// RegisterPlugin を抜けたあとに残りの初期化(プレビューのデバイスなど)を行う
	flare::ui::post_registered();
	FINFO(L"RegisterPlugin 完了");
}
