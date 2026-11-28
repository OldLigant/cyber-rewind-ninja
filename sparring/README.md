# 陪练

选手包里有 8 个陪练，当时**只发了编译好的程序**。选手被要求不读本目录以外的文件，赛后也逐条检查过。这里是它们的源码，`python build_engine.py` 会把它们编进 `workspace/bots/`。

| 选手包里的名字 | 档位 | 源码 | 谁写的 |
|---|---|---|---|
| `weak` | 弱 | `workspace/template.cpp` | 主办方（就是选手包里的模板） |
| `weak2` | 弱 | `mid_los.cpp` | 主办方 |
| `mid` | 中 | `strong_sol_v08f.cpp` | GPT-6.2 Sol（赛前按同一份规则文档写的强档陪练） |
| `mid2` | 中 | `strong_opus_v08f.cpp` | Claude Opus 5.5（同上） |
| `strong` | 强 | `strong_fable_v08f.cpp` | Claude Fable 5.2（同上） |
| `strong2` | 强 | `strong_astra_v08f.cpp` | GPT-6.2 Astra（同上） |
| `strong3` | 强 | `strong_neon_v08f.cpp` | Gemini 4 Neon（同上） |
| `strong4` | 强 | `strong_carbon_v08f_t.cpp` | Gemini 4 Carbon（同上；`_t` 是加了计时保护的那一版） |

- 六个中强档陪练，是六位选手**赛前**按文本要求自由发挥写的，当时没有强制用时限制。按强度分成了中、强两档。
- 写陪练时的说明在 `notes/`。
- 陪练是谁写的没有告诉选手，详情见 [`../CONDITIONS.md`](../CONDITIONS.md)"选手包里的陪练是谁写的"一节。
- 正式作答时，选手面对的是自己赛前写的程序（编译好、匿名）。比如 Neon 在练习中被"三号强档陪练"按着打，那个陪练就是它自己赛前写的。
