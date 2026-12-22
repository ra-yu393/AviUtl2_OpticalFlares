//----------------------------------------------------------------------------------
//  LuminousFlare — レンズフレアの汎用プラグイン(.aux2)
//  1つの DLL で、編集ウィンドウ・メディアオブジェクト・フィルタ効果を登録する
//----------------------------------------------------------------------------------
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <plugin2.h>
#include <filter2.h>
#include <cache2.h>
#include <config2.h>
#include <logger2.h>

#include "core/log.h"
#include "core/names.h"
#include "core/version.h"
#include "host/host.h"
#include "window/main_window.h"

namespace {

HINSTANCE g_inst = nullptr;

COMMON_PLUGIN_TABLE g_common_table = {
	FLARE_PLUGIN_NAME,
	FLARE_PLUGIN_NAME L" (レンズフレア) version " FLARE_VERSION_WSTR,
};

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
	flare::host::set_config_handle(config);
}

EXTERN_C __declspec(dllexport) void InitializeCache(CACHE_HANDLE* cache) {
	flare::host::set_cache_handle(cache);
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
	}

	// 4) プリセットファイルのD&Dと、レイヤー編集のメニュー
	host->register_file_drop_handler(L"LuminousFlare プリセット", FLARE_PRESET_FILTER, flare::host::on_file_drop);
	host->register_layer_menu(L"LuminousFlare を作成", flare::host::create_from_menu);

	// RegisterPlugin を抜けたあとに残りの初期化(プレビューのデバイスなど)を行う
	flare::ui::post_registered();
}
