# AviUtl2 レンズフレアプラグイン(名称未定)

AviUtl ExEdit2 用のレンズフレアプラグイン(汎用プラグイン .aux2)。GPU(D3D11)専用。

> いまは **S0 確認用の試作**(仮称 `FlareProto`)です。SDK の機能が実機で使えるかを確かめるためのもので、フレアの見た目は仮です。

## 動作環境

- AviUtl ExEdit2 の最新版(SDK 2026/12/12 版の機能 `get_camera_param` などを使うため)
- D3D11 機能レベル 11_0 以上の GPU

## ビルド

必要なもの: Visual Studio 2022(C++ デスクトップ開発)、CMake 3.21 以上

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

`build\Release\FlareProto.aux2` ができます。AviUtl2 のプレビュー画面にD&Dするか、本体の `Plugin` フォルダに置いて再起動します。

- CRT は静的リンク(VC++ ランタイム不要)
- シェーダーはソースに埋め込み、読み込み時に `D3DCompile`(D3DCOMPILER_47.dll、Windows 10 以降に標準)でコンパイルします

## フォルダ

| 場所 | 中身 |
|---|---|
| `src/core` | ログ・名前・版 |
| `src/gpu` | レンダラー(インスタンス描画・合成・GPU時間)、埋め込みHLSL、ステートの保存と復元 |
| `src/host` | フィルタの登録と描画、窓からの編集の試験、D&D |
| `src/window` | 編集ウィンドウ(S0 は試験パネル)、プレビュー、OLE ドラッグ |
| `third_party/aviutl2_sdk` | SDK ヘッダ(MIT、取得元は `SOURCE.md`) |
| `docs` | ステップごとの報告書 |

## 進め方

S0〜S10 を1ステップ1PRで進め、実機で確かめてからマージします。S0 の結果は [docs/S0_REPORT.md](docs/S0_REPORT.md)。

## ライセンス

MIT(`LICENSE`)。同梱の SDK ヘッダは AviUtl ExEdit2 Plugin SDK(MIT)。
