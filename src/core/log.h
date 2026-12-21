#pragma once
#include <windows.h>
#include <string>

struct LOG_HANDLE;

namespace flare {

enum class LogLevel { Log, Info, Warn, Error, Verbose };

// 本体のロガーを設定する(InitializeLogger から呼ぶ)
void log_set_handle(LOG_HANDLE* handle);
// ウィンドウにもログを流す(nullptr で止める)。PostMessage で送るのでどのスレッドからでも呼べる
void log_set_window(HWND hwnd, UINT message);

// printf 形式。頭に [プラグイン名] を付けて本体のログへ出す。1024文字で切られる
void logf(LogLevel level, const wchar_t* format, ...);

#define FLOG(...)  ::flare::logf(::flare::LogLevel::Log, __VA_ARGS__)
#define FINFO(...) ::flare::logf(::flare::LogLevel::Info, __VA_ARGS__)
#define FWARN(...) ::flare::logf(::flare::LogLevel::Warn, __VA_ARGS__)
#define FERR(...)  ::flare::logf(::flare::LogLevel::Error, __VA_ARGS__)

// UTF-8 ⇔ UTF-16
std::wstring utf8_to_wide(const char* s);
std::string wide_to_utf8(const wchar_t* s);

} // namespace flare
