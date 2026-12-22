#pragma once
#include <windows.h>
#include <string>
#include <vector>

// ファイルを選ぶダイアログ。描画の途中では呼ばない(Editor::defer を通す)
namespace flare::ui {

// 開くファイルを選ぶ。やめたら空
std::wstring ask_open(HWND owner, const wchar_t* filter);
std::vector<std::wstring> ask_open_many(HWND owner, const wchar_t* filter);
// 保存先を選ぶ。ext は "." を除いた拡張子
std::wstring ask_save(HWND owner, const wchar_t* filter, const std::string& name, const wchar_t* ext);

} // namespace flare::ui
