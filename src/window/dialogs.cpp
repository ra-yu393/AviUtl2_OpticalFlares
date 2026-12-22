#include "dialogs.h"
#include "../core/log.h"
#include "../editor/library.h"

#include <commdlg.h>
#include <cstring>

namespace flare::ui {

namespace {

constexpr DWORD kCommonFlags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;

OPENFILENAMEW dialog(HWND owner, const wchar_t* filter, wchar_t* path, size_t size) {
	OPENFILENAMEW ofn = {};
	ofn.lStructSize = sizeof(ofn);
	ofn.hwndOwner = GetAncestor(owner, GA_ROOT);
	ofn.lpstrFilter = filter;
	ofn.lpstrFile = path;
	ofn.nMaxFile = static_cast<DWORD>(size);
	return ofn;
}

} // namespace

std::wstring ask_open(HWND owner, const wchar_t* filter) {
	wchar_t path[1024] = L"";
	OPENFILENAMEW ofn = dialog(owner, filter, path, 1024);
	ofn.Flags = kCommonFlags | OFN_FILEMUSTEXIST;
	return GetOpenFileNameW(&ofn) ? path : L"";
}

std::vector<std::wstring> ask_open_many(HWND owner, const wchar_t* filter) {
	std::vector<wchar_t> buffer(65536, L'\0');
	OPENFILENAMEW ofn = dialog(owner, filter, buffer.data(), buffer.size());
	ofn.Flags = kCommonFlags | OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT;
	std::vector<std::wstring> out;
	if (!GetOpenFileNameW(&ofn)) {
		if (CommDlgExtendedError() == FNERR_BUFFERTOOSMALL) FWARN(L"選んだファイルが多すぎます。何回かに分けてください");
		return out;
	}
	// 1つだけなら全部のパス、複数ならフォルダーのあとに名前が並ぶ
	const std::wstring first = buffer.data();
	const wchar_t* p = buffer.data() + first.size() + 1;
	if (!*p) return { first };
	for (; *p; p += wcslen(p) + 1) out.push_back(first + L"\\" + p);
	return out;
}

std::wstring ask_save(HWND owner, const wchar_t* filter, const std::string& name, const wchar_t* ext) {
	wchar_t path[1024] = L"";
	wcsncpy_s(path, utf8_to_wide(editor::safe_file_name(name).c_str()).c_str(), _TRUNCATE);
	OPENFILENAMEW ofn = dialog(owner, filter, path, 1024);
	ofn.lpstrDefExt = ext;
	ofn.Flags = kCommonFlags | OFN_OVERWRITEPROMPT;
	return GetSaveFileNameW(&ofn) ? path : L"";
}

} // namespace flare::ui
