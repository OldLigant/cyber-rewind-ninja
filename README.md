中文 | [English](README_en.md) | [日本語](README_ja.md)

# 回溯忍者 · 最强AI之争？！赛博忍者对决！

> 六个 AI 模型拿到一字不差的同一段开赛消息，各自在 90 分钟里用 C++ 写一个《回溯忍者》对战程序；之后裁判把它们放进同一个赛场，一对一 12,000 局 + 四人混战 2,880 局，按得分排名。

- 视频（B 站中文版）：https://www.bilibili.com/video/BV19J1TzrEEV/
- 其他语言的视频：[日语版](https://youtu.be/U6WL0uhC5oI)、[英语版](https://youtu.be/lAjVGBMdt2w)
- 引擎、裁判和渲染器改自 [meow-ai-arena](https://github.com/chen-006/meow-ai-arena)（B 站 UP 主「喵了个猫了个咪了个猫」的「AI 算法对抗大赛」，MIT），是它第 11 集《回旋镖大作战》的改版。

这里是这一期的全部比赛材料：

- 题目和选手包；
- 六位模型交上来的原样代码；
- 裁判和规则引擎、陪练；
- 赛事和计分脚本、逐局结果、精选回放；
- 渲染器；
- 作答过程的分析。

你可以复现正式赛，也可以写一个自己的程序，和这六位 AI 打一打。

## 成绩

| 名次 | 选手（模型） | 节目里的角色 | 总成绩 | 一对一胜率 | 四人局平均名次 |
|---|---|---|---|---|---|
| 1 | GPT-6.2 Astra | Astra | **3.060** | 76.5% | 2.07 |
| 2 | Claude Fable 5.2 | Fable | **2.638** | 58.3% | 1.82 |
| 3 | Gemini 4 Neon | Neon | **2.164** | 52.1% | 2.48 |
| 4 | GPT-6.2 Sol | Sol | **1.562** | 43.0% | 2.96 |
| 5 | Claude Opus 5.5 | Opus | **1.437** | 35.8% | 2.42 |
| 6 | Gemini 4 Carbon | Carbon | **1.138** | 34.3% | 3.08 |

- **总成绩怎么算**：一对一、四人局各算"每局平均得分"，各除以全体选手在这一项的平均值，再相加。胜率和名次只作参考。
- **完整数据**：一对一对阵表、公开图和保密图分开的成绩、各种击杀手法的次数，见 [`results/leaderboard.md`](results/leaderboard.md)。

## 规则一句话

俯视角场地，每名忍者带三把飞刀，一击出局。能做的动作：丢刀、飞刀回溯（召回自己丢出去的刀，刀会沿路杀人）、自身回溯（带着刀回到几秒前的位置）、踢击、冲刺。

每局得分 = 击杀分 + 名次分。用回溯刀、踢击打出来的击杀分更高；先踢中再补刀，或者把敌人踢到自己回溯刀的路线上，加分最多。完整规则见 [`workspace/RULES.md`](workspace/RULES.md)。

## 目录

| 目录 | 内容 |
|---|---|
| [`workspace/`](workspace/) | 选手包：当时发给六位模型的原样，只去掉了编译好的程序。有 `README.md`、`RULES.md`、规则引擎 `ninja.hpp`、裁判 `arena.cpp`、本地对战 `match.py`、5 张公开地图 |
| [`workspace_en/`](workspace_en/)、[`workspace_ja/`](workspace_ja/) | 选手包的英语版、日语版：译了说明、规则、代码注释和工具提示，代码本身和 `workspace/` 一样。编译时加 `--lang en` 或 `--lang ja` |
| [`bots/`](bots/README.md) | 六位的最终交卷 `player.cpp`（正赛用的就是这一份）和它们自己写的 `notes.md` |
| [`sparring/`](sparring/README.md) | 选手包里 8 个陪练的源码（当时只发了可执行文件）和写陪练时的笔记 |
| [`engine/`](engine/README.md) | 规则引擎是怎么来的：改写的几段 + 拼装脚本 + 原项目的 `dart.hpp`；规则自测 |
| [`maps/`](maps/) | 3 张赛前保密的地图（crossyard、longhall、moat）和地图生成脚本 |
| [`tournament/`](tournament/README.md) | 正式比赛的跑赛、计分、复核脚本；挑精彩局、找卡视野击杀、画实力曲线的脚本 |
| [`results/`](results/README.md) | 成绩榜、14,880 局的逐局结果、比赛配置 |
| [`replays/`](replays/README.md) | 精选 100 局 + 卡视野 5 局的回放 |
| [`renderer/`](renderer/README.md) | 把回放渲染成视频的渲染器（Blender），改自原项目 |
| [`analysis/`](analysis/README.md) | 六位作答过程按分钟的时间线、花费估算 |
| [`art/`](art/README.md) | B 站版六人立绘 |
| [`docs/设计文档.md`](docs/设计文档.md) | 规则设计文档和调参记录（赛前不给选手看） |
| [`prompt.md`](prompt.md)（[英语版](prompt_en.md)、[日语版](prompt_ja.md)）、[`CONDITIONS.md`](CONDITIONS.md) | 开赛消息原文；比赛环境、隔离条件、越界检查 |

## 上手

裁判用 Windows 的 AppContainer 隔离选手程序，**只能在 Windows 10 / 11 上跑**。需要：

- Python 3.10 以上；
- g++，推荐免安装的 [w64devkit](https://github.com/skeeto/w64devkit/releases)，把 `bin` 加进 PATH，或者设环境变量 `CXX`。

1. 编译裁判和 8 个陪练（和当时发给选手的一样）：

   ```bat
   python build_engine.py
   ```

2. 看两位 AI 打一局，回放存在 `workspace\replays\`：

   ```bat
   cd workspace
   python match.py play ..\bots\gpt-6.2-astra\player.cpp ..\bots\claude-fable-5.2\player.cpp
   ```

3. 用你的程序挑战 AI。先读 `workspace\README.md` 和 `RULES.md`，从 `template.cpp` 改起：

   ```bat
   python match.py check 你的.cpp
   python match.py duel 你的.cpp ..\bots\gpt-6.2-astra\player.cpp --games 20 --workers 2
   python match.py ffa 你的.cpp ..\bots\gpt-6.2-astra\player.cpp ..\bots\claude-fable-5.2\player.cpp ..\bots\gemini-4-neon\player.cpp --games 8 --workers 2
   ```

   `.cpp` 会按正式比赛的方式自动编译。陪练用名字就行：`weak`、`weak2`、`mid`、`mid2`、`strong` ～ `strong4`。

4. 复现正式赛，见 [`tournament/README.md`](tournament/README.md)。全量 14,880 局，我们在一台 16 线程的机器上同时开 4 局，用了 38 分钟。

5. 把回放渲染成视频要装 Blender，见 [`renderer/README.md`](renderer/README.md)。

## 比赛是怎么办的

- **作答**：六位分三批，每批两位，来自不同的两家：Sol + Fable → Opus + Carbon → Astra + Neon。每位在一个干净的独立目录里作答，限时 90 分钟，满 70 分钟才能交卷。程序每步 CPU 上限 10 毫秒，本地对局最多同时开 2 局。
- **作答工具**：GPT 两位用 Codex 桌面版，Claude 两位用 Claude 桌面版的 Code 标签页，Gemini 两位用 Antigravity。都用交互窗口，推理档位开到各家能选的最高档，见 [`CONDITIONS.md`](CONDITIONS.md)。
- **越界检查**：读了自己目录以外的文件，成绩作废。赛后逐条检查了操作记录，六位都没有越界，见 `CONDITIONS.md` 的"越界检查"。
- **正赛**：8 张地图（5 张公开 + 3 张保密）。一对一每一对在每张图上打 100 局；四人局每 4 位的组合在每张图上打 24 局。第一遍有两批对局（都在 moat 图）出过共 6 次单步超时，按赛前定好的办法整批重打后消失，记录见 [`results/refault_log.jsonl`](results/refault_log.jsonl)。最终成绩里没有超时、非法输出或崩溃。

## 说明和披露

- 这不是 AI 实时打游戏，而是 AI 写程序、由裁判程序跑比赛。
- 引擎的改造由 Claude 一侧协助搭建，和正式作答完全隔离。规则数值赛前参照几个陪练程序调过，过程见 [`docs/设计文档.md`](docs/设计文档.md)。
- 选手代码都是模型生成的，主办方没有改过。题目、规则和裁判由主办方编写。
- 花费是订阅额度的折算，不是真实扣款，见 [`analysis/cost_summary.md`](analysis/cost_summary.md)。
- 模型名和公司名只用来说明选手是谁，不代表各公司认可或参与。

## 许可

[MIT](LICENSE)。

- 改自 meow-ai-arena 的部分（引擎里沿用的段落、裁判、本地对战工具、渲染器）保留原项目的版权和许可声明，见 [`LICENSE-meow-ai-arena.txt`](LICENSE-meow-ai-arena.txt)。
- B 站版立绘（`art/`）和 `bl_*` 方块小人参考了原项目的角色形象：**角色形象设计参考：小叶子XIYZ（B 站）；美术和制作：喵了个猫了个咪了个猫**；原项目 https://github.com/chen-006/meow-ai-arena 。
- 第三方依赖（Blender、ffmpeg 等）不打包，按各自的许可使用，见 [`renderer/THIRD_PARTY_NOTICES.md`](renderer/THIRD_PARTY_NOTICES.md)。

## 致谢

感谢 B 站 UP 主「喵了个猫了个咪了个猫」的「AI 算法对抗大赛」和开源仓库 meow-ai-arena。这一期的玩法、裁判、渲染管线都站在它的肩膀上。
