#pragma once
#include <windows.h>

struct HOST_APP_TABLE;

namespace flare::ui {

// ウィンドウ(S3 で編集ウィンドウに置き換える簡単なパネル)を作って本体に登録する
bool create_and_register(HOST_APP_TABLE* host, HINSTANCE inst);
// RegisterPlugin を抜けたあとに呼ぶ(EDIT_HANDLE の関数が使えるようになる)
void on_registered();
// RegisterPlugin の中から呼ぶ:抜けたあとに on_registered が走るよう窓へ投げる
void post_registered();
void destroy();
HWND window();

} // namespace flare::ui
