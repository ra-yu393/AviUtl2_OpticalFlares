#pragma once
// 名前はすべてここで定義する。
// ※エフェクト名(FLARE_OBJECT_NAME / FLARE_FILTER_NAME)と項目名(host/items.h)は、
//   プロジェクトやエイリアスに保存されるため、S1 以降は変えないこと。

// プラグイン名。ログの頭に [FLARE_PLUGIN_NAME] を付ける
#define FLARE_PLUGIN_NAME L"LuminousFlare"
// ウィンドウ名(表示メニューに出る名前)
#define FLARE_WINDOW_NAME L"LuminousFlare"
// メディアオブジェクト(新しく出すフレア)
#define FLARE_OBJECT_NAME L"LuminousFlare"
// フィルタ効果(元画像に重ねるフレア)
#define FLARE_FILTER_NAME L"LuminousFlare効果"
// 追加メニューのラベル(本体標準の「光効果」に入れる)
#define FLARE_LABEL L"光効果"
// プリセットファイル(中身はフレアの JSON)
#define FLARE_PRESET_EXT L".lfpreset"
// 複数のプリセットを1つにまとめたファイル
#define FLARE_PACK_EXT L".lfpack"
#define FLARE_PACK_FILTER L"LuminousFlare プリセット集 (*.lfpack)\0*.lfpack\0"
#define FLARE_IMPORT_FILTER L"プリセットとプリセット集\0*.lfpreset;*.lfpack\0"
#define FLARE_PRESET_FILTER L"LuminousFlare プリセット (*.lfpreset)\0*.lfpreset\0"
