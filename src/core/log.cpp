#include "log.h"
#include "names.h"
#include <logger2.h>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace flare {

namespace {
LOG_HANDLE* g_logger = nullptr;
HWND g_log_hwnd = nullptr;
UINT g_log_message = 0;
std::mutex g_log_mutex;
}

void log_set_handle(LOG_HANDLE* handle) { g_logger = handle; }

void log_set_window(HWND hwnd, UINT message) {
	std::lock_guard<std::mutex> lock(g_log_mutex);
	g_log_hwnd = hwnd;
	g_log_message = message;
}

void logf(LogLevel level, const wchar_t* format, ...) {
	wchar_t body[960];
	va_list args;
	va_start(args, format);
	_vsnwprintf_s(body, _countof(body), _TRUNCATE, format, args);
	va_end(args);

	wchar_t line[1024];
	_snwprintf_s(line, _countof(line), _TRUNCATE, L"[%ls] %ls", FLARE_PLUGIN_NAME, body);

	if (g_logger) {
		switch (level) {
		case LogLevel::Info: g_logger->info(g_logger, line); break;
		case LogLevel::Warn: g_logger->warn(g_logger, line); break;
		case LogLevel::Error: g_logger->error(g_logger, line); break;
		case LogLevel::Verbose: g_logger->verbose(g_logger, line); break;
		default: g_logger->log(g_logger, line); break;
		}
	} else {
		OutputDebugStringW(line);
		OutputDebugStringW(L"\n");
	}

	std::lock_guard<std::mutex> lock(g_log_mutex);
	if (g_log_hwnd) {
		const wchar_t* tag = L"";
		switch (level) {
		case LogLevel::Warn: tag = L"[警告] "; break;
		case LogLevel::Error: tag = L"[エラー] "; break;
		default: break;
		}
		// 受け取ったウィンドウ側で delete する
		auto* text = new std::wstring(tag);
		*text += body;
		if (!PostMessageW(g_log_hwnd, g_log_message, 0, reinterpret_cast<LPARAM>(text))) {
			delete text;
		}
	}
}

std::wstring utf8_to_wide(const char* s) {
	if (!s || !*s) return {};
	int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
	if (n <= 0) return {};
	std::wstring out(static_cast<size_t>(n - 1), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), n);
	return out;
}

std::string wide_to_utf8(const wchar_t* s) {
	if (!s || !*s) return {};
	int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, nullptr, 0, nullptr, nullptr);
	if (n <= 0) return {};
	std::string out(static_cast<size_t>(n - 1), '\0');
	WideCharToMultiByte(CP_UTF8, 0, s, -1, out.data(), n, nullptr, nullptr);
	return out;
}

} // namespace flare
