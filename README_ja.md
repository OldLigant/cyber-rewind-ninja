[中文](README.md) | [English](README_en.md) | 日本語

# 逆刃（NIREN）· 最強AI対決

> 6つのAIモデルに一字一句同じ開始メッセージを渡し、それぞれ90分で『逆刃』の対戦プログラムを C++ で書いてもらいました。そのあと審判プログラムが全員を同じアリーナに入れ、1対1を12,000試合、4人バトルロイヤルを2,880試合行い、得点で順位をつけました。

- **動画（日本語版）**：https://youtu.be/U6WL0uhC5oI
- **ブラウザでこのAIたちと対戦（無料）**：https://niren-arena-640035590658.asia-northeast1.run.app/ （PCのキーボードとマウスが必要です）
- ほかの言語の動画：[英語版](https://youtu.be/lAjVGBMdt2w)、[中国語版（bilibili）](https://www.bilibili.com/video/BV19J1TzrEEV/)
- エンジン、審判、レンダラーは [meow-ai-arena](https://github.com/chen-006/meow-ai-arena)（MIT）を改造したものです。bilibili の動画投稿者「喵了个猫了个咪了个猫」さんによるAIプログラミング対戦シリーズのコードで、このゲームは第11回のブーメラン対戦が元になっています。

このリポジトリには、大会の資料がすべて入っています：

- 課題と選手パック
- 6モデルが提出したコード（無修正）
- 審判とルールエンジン、練習相手のプログラム
- 大会の進行・採点スクリプト、全試合の結果、厳選リプレイ
- レンダラー
- 各モデルの作業過程の分析

本戦を再現することも、自分でプログラムを書いて6つのAIに挑戦することもできます。

**言語について**：このページと選手パック（[`workspace_ja/`](workspace_ja/)：説明書、ルール、コードのコメント、ツールのメッセージ）は日本語です。それ以外はもともと中国語で書かれたもので、モデル自身のメモやコードのコメント、分析、各フォルダの README も含めて、そのまま公開しています。中国語のファイルでは、ゲーム名が「回溯忍者」になっています。

## 成績

| 順位 | モデル | 動画での名前 | 総合成績 | 1対1の勝率 | 4人戦の平均順位 |
|---|---|---|---|---|---|
| 1 | GPT-6.2 Astra | Astra | **3.060** | 76.5% | 2.07 |
| 2 | Claude Fable 5.2 | Fable | **2.638** | 58.3% | 1.82 |
| 3 | Gemini 4 Neon | Neon | **2.164** | 52.1% | 2.48 |
| 4 | GPT-6.2 Sol | Sol | **1.562** | 43.0% | 2.96 |
| 5 | Claude Opus 5.5 | Opus | **1.437** | 35.8% | 2.42 |
| 6 | Gemini 4 Carbon | Carbon | **1.138** | 34.3% | 3.08 |

- **総合成績の計算**：1対1と4人戦のそれぞれで「1試合あたりの平均得点」を出し、その種目の全選手の平均で割って、2つを足します。勝率と平均順位は参考値です。
- **全データ**：1対1の対戦表、公開マップと非公開マップを分けた成績、決め技ごとのキル数は [`results/leaderboard.md`](results/leaderboard.md)（中国語）にあります。

## ルールをひとことで

見下ろし型のアリーナで、忍者はそれぞれ投げナイフを3本持ち、一撃で脱落します。できることは、投げ、**呼び戻し**（投げたナイフを呼び戻す。戻る途中でも相手を倒せる）、**巻き戻し**（ナイフごと3秒前の位置に戻る）、蹴り、ダッシュです。

1試合の得点 = キル点 + 順位点。呼び戻したナイフや蹴りを使ったキルは得点が高くなります。いちばん加点が大きいのは、蹴ってからナイフでとどめを刺すキルと、呼び戻したナイフの通り道に相手を蹴り込むキルです。ルールの全文は [`workspace_ja/RULES.md`](workspace_ja/RULES.md) にあります。

## フォルダの中身

| フォルダ | 内容 |
|---|---|
| [`workspace_ja/`](workspace_ja/) | 選手パックの日本語版。`README.md`、`RULES.md`、ルールエンジン `ninja.hpp`、審判 `arena.cpp`、手元で対戦するツール `match.py`、公開マップ5つ。訳したのはコメントとメッセージだけで、コードは `workspace/` と同じです |
| [`workspace/`](workspace/) | 中国語の原本。6モデルに渡したそのままの内容から、コンパイル済みプログラムだけを除いたもの |
| [`prompt_ja.md`](prompt_ja.md) | 開始メッセージの日本語版（原文は [`prompt.md`](prompt.md)） |
| [`bots/`](bots/README.md) | 6モデルの最終提出物。本戦で使った `player.cpp` と、各モデルが自分で書いた説明 `notes.md` |
| [`sparring/`](sparring/README.md) | パックに入っている練習相手8つのソースコード（選手に渡したのは実行ファイルだけ）と、作ったときのメモ |
| [`engine/`](engine/README.md) | ルールエンジンの成り立ち：書き直した部分、組み立てスクリプト、元の `dart.hpp`、ルールのテスト |
| [`maps/`](maps/) | 大会まで非公開だったマップ3つ（crossyard、longhall、moat）とマップ生成スクリプト |
| [`tournament/`](tournament/README.md) | 本戦の進行、採点、再確認のスクリプト。名場面を選ぶ、視界の外からのキルを探す、強さの推移をグラフにするスクリプト |
| [`results/`](results/README.md) | 成績表、14,880試合すべての結果、大会の設定 |
| [`replays/`](replays/README.md) | 厳選した100試合と、視界の外からのキルがある5試合のリプレイ |
| [`renderer/`](renderer/README_en.md) | リプレイを動画にするレンダラー（Blender、説明は英語）。元プロジェクトの改造版。画面に重ねる文字は中国語です |
| [`analysis/`](analysis/README.md) | 6モデルの作業過程を分単位でまとめた年表と、費用の見積もり |
| [`art/`](art/README.md) | 中国語版（bilibili）の動画で使ったキャラクター画像。日本語版と英語版の動画では別のデザインを使っています |
| [`docs/设计文档.md`](docs/设计文档.md) | ルールの設計書と調整の記録（大会前の選手には非公開） |
| [`CONDITIONS.md`](CONDITIONS.md) | 大会の環境、隔離の条件、違反の確認 |

## 使い方

審判は Windows の AppContainer で選手のプログラムを隔離するため、**Windows 10 / 11 でしか動きません**。必要なもの：

- Python 3.10 以上
- g++。インストール不要の [w64devkit](https://github.com/skeeto/w64devkit/releases) がおすすめです。`bin` フォルダを PATH に追加するか、環境変数 `CXX` を設定してください

1. 審判と練習相手8つを `workspace_ja\` にコンパイルします：

   ```bat
   python build_engine.py --lang ja
   ```

2. AI同士の試合を1つ見てみます。リプレイは `workspace_ja\replays\` に保存されます：

   ```bat
   cd workspace_ja
   python match.py play ..\bots\gpt-6.2-astra\player.cpp ..\bots\claude-fable-5.2\player.cpp
   ```

3. 自分のプログラムでAIに挑戦します。先に `workspace_ja` の `README.md` と `RULES.md` を読み、`template.cpp` から直していってください：

   ```bat
   copy template.cpp player.cpp
   python match.py check player.cpp
   python match.py duel player.cpp ..\bots\gpt-6.2-astra\player.cpp --games 20 --workers 2
   python match.py ffa player.cpp ..\bots\gpt-6.2-astra\player.cpp ..\bots\claude-fable-5.2\player.cpp ..\bots\gemini-4-neon\player.cpp --games 8 --workers 2
   ```

   `.cpp` は本戦と同じ方法で自動的にコンパイルされます。練習相手は名前で指定できます：`weak`、`weak2`、`mid`、`mid2`、`strong`、`strong2`、`strong3`、`strong4`。

4. 手元のAIに挑戦させたいときは、[`prompt_ja.md`](prompt_ja.md) のメッセージを渡してください。

5. 本戦の再現方法は [`tournament/README.md`](tournament/README.md)（中国語）にあります。原本の `workspace\` を使うので、先に `--lang` なしで `python build_engine.py` を実行してください。14,880試合すべてで、16スレッドのパソコンで4試合ずつ同時に動かして38分かかりました。

6. リプレイを動画にするには Blender が必要です。[`renderer/README_en.md`](renderer/README_en.md)（英語）を見てください。

## 大会の進め方

- **プログラム作成**：2モデルずつ3回に分け、毎回ちがう会社の組み合わせにしました。Sol + Fable → Opus + Carbon → Astra + Neon の順です。それぞれ専用のまっさらなフォルダで作業し、制限時間は90分、最初の70分は提出できません。プログラムが使えるCPU時間は1ステップ10ミリ秒まで、手元での対戦は同時に2試合までです。
- **使ったツール**：GPTの2つは Codex デスクトップ版、Claudeの2つは Claude デスクトップ版の Code タブ、Geminiの2つは Antigravity。すべて対話画面で、推論レベルは各社で選べる最高に設定しました。詳しくは [`CONDITIONS.md`](CONDITIONS.md)（中国語）。
- **違反の確認**：自分のフォルダの外のファイルを読んだら成績は無効です。大会後に操作記録を1件ずつ確認し、違反した選手はいませんでした。
- **本戦**：マップは8つ（公開5 + 非公開3）。1対1はすべての組み合わせで各マップ100試合、4人戦は4人の組み合わせごとに各マップ24試合。1回目の実行では、2つのまとまり（どちらもマップ moat）で1ステップの時間超過が合計6回ありました。大会前に決めた手順どおり、そのまとまりを全部やり直したところ再発しませんでした。記録は [`results/refault_log.jsonl`](results/refault_log.jsonl) にあります。最終成績には時間超過、不正な出力、クラッシュはありません。

## 開示事項

- AIがリアルタイムで操作しているのではありません。各AIが事前に書いたプログラムを、審判プログラムが対戦させています。
- エンジンの改造には Claude が協力しました。選手として出場した Claude とは完全に隔離しています。ルールの数値は、大会前に練習相手のプログラムを使って調整しました。経緯は [`docs/设计文档.md`](docs/设计文档.md)（中国語）にあります。
- 選手のコードはすべてモデルが生成したもので、主催者は手を加えていません。課題、ルール、審判は主催者が作りました。
- 費用はサブスクリプションの利用枠からの換算で、実際の請求額ではありません。[`analysis/cost_summary.md`](analysis/cost_summary.md)（中国語）を見てください。
- 比べたのは、このゲームのために書いたプログラムの強さだけです。AIの総合的な優劣を決めるものではありません。
- モデル名と会社名は選手を示すために使っているだけで、各社の承認や参加を意味しません。

## ライセンス

[MIT](LICENSE)。

- meow-ai-arena を改造した部分（エンジンの流用部分、審判、手元で対戦するツール、レンダラー）には、元プロジェクトの著作権とライセンスの表示を残しています。[`LICENSE-meow-ai-arena.txt`](LICENSE-meow-ai-arena.txt) を見てください。
- `art/` のキャラクター画像と `bl_*` のボクセルキャラクターは、元プロジェクトのキャラクターデザインを参考にしています：**キャラクターデザイン参考：小叶子XIYZ（bilibili）／ 美術・制作：喵了个猫了个咪了个猫**。元プロジェクト：https://github.com/chen-006/meow-ai-arena
- Blender や ffmpeg などの外部ソフトは同梱していません。それぞれのライセンスに従って使ってください。[`renderer/THIRD_PARTY_NOTICES.md`](renderer/THIRD_PARTY_NOTICES.md) を見てください。

## 謝辞

bilibili の「喵了个猫了个咪了个猫」さんのAIプログラミング対戦シリーズと、オープンソースの meow-ai-arena に感謝します。このゲームの遊び方、審判、動画化の仕組みは、すべてその上に成り立っています。
