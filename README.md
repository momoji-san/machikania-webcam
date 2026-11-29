# machikania-webcam

## 概要

MachiKania Type PU の画面を PC のブラウザで見ながら、PC のキーボード入力やプログラムをそのまま MachiKania に送るための一式です。

- `webcam.htm` ― カメラ表示とシリアル送信を行う HTML ファイル（単体で動作）
- `minihttp.c` / `build.bat` ― webcam.htm を http で表示するための簡易 Web サーバーのソースとビルド用バッチ
- `README.txt` ― minihttp の詳しい説明

接続の構成は次の通りです。

```
PC（ブラウザ）→ USBシリアル変換アダプタ → 仲介基板（RP2040-Zero）→ MachiKania Type PU
```

仲介基板は、シリアルで受けたデータを USB キーボードとして MachiKania に渡します。MachiKania 側は USB キーボード版ファームウェア（Ver 1.7 以降、puerulus_kb.uf2）が前提です。

## 送信仕様

- Web Serial API を使用。115200bps / 8N1 / フロー制御なし
- 通常文字は UTF-8 のまま送信
- Enter は CR のみ、BS は 0x08、Ctrl＋英字は 0x01〜0x1A
- 矢印キー・ファンクションキーなどの特殊キーは ESC シーケンスで送信（例：矢印↑は `ESC [ A`）
- 送信はキューで順序を保ち、間隔を 0 / 5 / 10 / 20 / 40ms から選べる。USB キーボードの入力間隔が約 10ms のため、**10ms 推奨**（速すぎると文字が欠けることがある）

## webcam.htm の機能

- **カメラ表示**：USB カメラ／ビデオキャプチャの映像を表示。カメラの選択と開始・停止ができる
- **シリアル接続**：ポート選択ダイアログからシリアル変換アダプタを選んで接続
- **キー入力**：入力欄に打ったキーをそのまま送信（IME 変換中は送信しない）
- **特殊キーボタン**：F1〜F12、Esc、Pause、Tab、BS、Enter
- **テキスト一括送信**：貼り付けたテキストの改行を CR に変換し、送信間隔を空けながら 1 文字ずつ送信。プログラムの貼り付け用（送信間隔 10ms 推奨）
- **送信ログ**：送信したバイト列を 16 進数で表示

## 簡易 Web サーバ（minihttp.exe）

`minihttp.c` をビルドして作る、Windows 用の小さな Web サーバーです。exe を置いたフォルダを `http://127.0.0.1:5500` で配信します。

- ダブルクリックで起動し、ブラウザを自動で開く（webcam.htm／webcam.html／index.html の順に探す）
- Chrome がインストールされていれば、既定のブラウザが Edge 等でも Chrome を優先して開く
- 接続は 127.0.0.1 のみ。終わるときはコンソールウィンドウを閉じるだけ
- ビルドは `build.bat` をダブルクリック（MinGW の gcc を使用）。手動では次の通り

```
gcc -O2 -static -o minihttp.exe minihttp.c -lws2_32 -lshell32 -ladvapi32
```

※ exe 本体はこのリポジトリには含まれていません。詳しい使い方は `README.txt` を参照してください。

## 使い方

1. `minihttp.exe` をビルドし、`webcam.htm` と同じフォルダに置いてダブルクリックする（または Live Server 等で `http://127.0.0.1:5500/webcam.htm` を開く）
2. カメラを選んで「カメラ開始」を押す
3. Tera Term など、他のシリアルソフトを終了しておく（COM ポートは同時に 1 つのソフトしか開けない）
4. 「シリアル接続」を押し、シリアル変換アダプタを選ぶ
5. キー入力欄で入力するか、テキスト一括送信でプログラムを貼り付けて送信する。プログラムの実行は F4

## ブラウザの互換性

- シリアル送信（Web Serial API）は Chrome / Edge など Chromium 系ブラウザ専用
- カメラ表示だけなら Firefox / Safari でも可能（シリアル送信は不可）
- `file://` では開かず、必ず `http://127.0.0.1` 経由で開くこと

## 参考リンク

- 元になった仲介基板の記事（ブログ）：https://momoji-san.hateblo.jp/entry/2026/07/06/221857
- ケンケン氏「PC のターミナルソフトからキー入力」（MachiKania Type PU）：http://www.ze.em-net.ne.jp/~kenken/machikania/typepu.html#uartkb
- KEYBOARD.txt（キーコード対応表）：http://www.ze.em-net.ne.jp/~kenken/machikania/KEYBOARD.txt
- Mac2MachiKania（ksakabe 氏）：https://github.com/ksakabe/Mac2MachiKania
- 仲介基板のファイル（Serial_key.zip）：https://img.atwiki.jp/machikania/attach/25/32/Serial_key.zip
