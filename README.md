# LuminousFlare

AviUtl ExEdit2 用のレンズフレアプラグイン(汎用プラグイン .aux2)。GPU(D3D11)専用。

> 開発中です(S3 まで)。要素は17種類あり([一覧と項目](docs/FLARE_DATA.md))、編集ウィンドウで組み合わせてフレアを作ります。プリセットの一覧は S4 で作ります。

## 動作環境

- AviUtl ExEdit2 の最新版(SDK 2026/12/12 版の機能 `get_camera_param` などを使うため)
- D3D11 機能レベル 11_0 以上の GPU

## 編集ウィンドウ

本体の表示メニューから「LuminousFlare」を開きます。

1. 「見本」のタブから、好きなフレアをタイムラインへドラッグします。
2. 作ったフレアを選ぶと、ウィンドウで編集できます。変えた内容はすぐに反映されます。
3. 「レンズ要素」のタブで要素を足し、右の「重ね順」で選んで、下の項目で調整します。

| 操作 | キー・マウス |
|---|---|
| 光源・光軸の中心を動かす | プレビューの上でドラッグ(中心は白い丸をつかむ) |
| 値を変える | 左右にドラッグ。ダブルクリックか Ctrl+クリックで数値を入力 |
| 値のコピー・初期値に戻す | 項目名か見出しを右クリック |
| 元に戻す / やり直す | Ctrl+Z / Ctrl+Y |
| 複製 / 削除 / グループ化 | Ctrl+D / Delete / Ctrl+G |
| コピー / 切り取り / 貼り付け | Ctrl+C / Ctrl+X / Ctrl+V |
| 名前の変更 | ダブルクリックか F2 |

時間で動かす値(光源の位置・明るさ・大きさ・色・進行など)は、AviUtl2 の設定項目にあります。

## ビルド

必要なもの: Visual Studio 2022(C++ デスクトップ開発)、CMake 3.21 以上

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

`build\Release\LuminousFlare.aux2` ができます。AviUtl2 のプレビュー画面にD&Dするか、本体の `Plugin` フォルダに置いて再起動します。

- CRT は静的リンク(VC++ ランタイム不要)
- シェーダーはソースに埋め込み、読み込み時に `D3DCompile`(D3DCOMPILER_47.dll、Windows 10 以降に標準)でコンパイルします

## フォルダ

| 場所 | 中身 |
|---|---|
| `src/core` | ログ・名前・版 |
| `src/flare` | フレアのデータ(JSON の読み書き、色、四角形の一覧、同梱の見本)。Windows にも D3D にも依存しない |
| `src/gpu` | レンダラー(インスタンス描画・ブルーム・合成・GPU時間)、画像・動画のテクスチャ、埋め込みHLSL、ステートの保存と復元 |
| `src/host` | フィルタの登録と描画、設定項目、画像・動画の読み込み、窓やメニューからの編集 |
| `src/editor` | 編集の中身(選択・並べ替え・履歴・バリエーション)。Windows にも D3D にも依存しない |
| `src/window` | 編集ウィンドウ(画面・プレビュー・見た目) |
| `third_party/aviutl2_sdk` | SDK ヘッダ(MIT、取得元は `SOURCE.md`) |
| `third_party/imgui` | Dear ImGui(MIT、取得元は `SOURCE.md`) |
| `tests` | 試験 |
| `docs` | [フレアのデータの書き方](docs/FLARE_DATA.md)、ステップごとの報告書 |

## 試験

```bat
cmake -S . -B build -DFLARE_BUILD_TESTS=ON
cmake --build build --config Release
ctest --test-dir build -C Release
```

- `core_tests`: JSON・データ・色の計算・編集の操作(GPU 不要)
- `render_tests`: 実際に D3D11 で描いて確かめる。フォルダを渡すと見本の画像を書き出す
- `host_tests LuminousFlare.aux2`: にせものの本体に読み込ませて動かす。本物のマウスとキーの入力を使うので、終わるまで触らないこと

## 進め方

S0〜S10 を1ステップ1PRで進め、実機で確かめてからマージします。S0 の結果は [docs/S0_REPORT.md](docs/S0_REPORT.md)。

## ライセンス

MIT(`LICENSE`)。同梱の SDK ヘッダは AviUtl ExEdit2 Plugin SDK(MIT)、画面の部品は Dear ImGui(MIT)。
