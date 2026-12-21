#pragma once
// 名前はすべてここで定義する。正式名称が決まったらここだけ直す。
// ※エフェクト名(effect.name)はプロジェクトやエイリアスに保存されるため、
//   正式版(S1以降)で名前を決めたあとは変えないこと。

// プラグイン名(仮称)。ログの頭に [FLARE_PLUGIN_NAME] を付ける
#define FLARE_PLUGIN_NAME L"FlareProto"
// ウィンドウ名(表示メニューに出る名前)
#define FLARE_WINDOW_NAME L"レンズフレア編集(試作)"
// メディアオブジェクト(新しく出すフレア)
#define FLARE_OBJECT_NAME L"レンズフレア(試作)"
// フィルタ効果(元画像に重ねるフレア)
#define FLARE_FILTER_NAME L"レンズフレア効果(試作)"
// 追加メニューのラベル(本体標準の「光効果」に入れる)
#define FLARE_LABEL L"光効果"
// D&Dの試験に使う独自拡張子
#define FLARE_PRESET_EXT L".flarepreset"
#define FLARE_PRESET_FILTER L"レンズフレアプリセット (*.flarepreset)\0*.flarepreset\0"
