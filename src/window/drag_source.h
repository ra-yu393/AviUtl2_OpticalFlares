#pragma once
#include <windows.h>
#include <string>

namespace flare::ui {

// ファイルを OLE の D&D(CF_HDROP ほか、シェルと同じ形式)で運ぶ。
// エクスプローラーからファイルを落としたときと同じに見えるので、
// 本体の register_file_drop_handler で受け取れるかを確かめる(方式A)
// 戻り値: DoDragDrop の結果(DRAGDROP_S_DROP など)。effect に実際の効果が入る
HRESULT drag_file(const std::wstring& path, DWORD* effect);

} // namespace flare::ui
