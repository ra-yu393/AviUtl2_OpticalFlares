#pragma once
#include <windows.h>

struct HOST_APP_TABLE;

namespace flare::ui {

// 編集ウィンドウを作って本体に登録する
bool create_and_register(HOST_APP_TABLE* host, HINSTANCE inst);
// RegisterPlugin の中から呼ぶ:抜けたあとに残りの準備が走るよう窓へ投げる
// (EDIT_HANDLE の関数は、RegisterPlugin を抜けてから使えるようになる)
void post_registered();
void destroy();

} // namespace flare::ui
