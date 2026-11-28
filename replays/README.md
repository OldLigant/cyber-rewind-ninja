# 回放

正赛 14,880 局的回放一共约 4.5 GB，这里只放：

- **`h001_…` ～ `h100_…`**：`tournament/highlights.py` 挑出的 100 局精彩对局（一对一 65 局、四人局 35 局）。清单和每局的看点见 `picks.md`。B 站视频实战段的 12 局都在里面，或在 `ambush/` 里。
- **`ambush/`**：5 局"卡视野"击杀，清单见 `ambush.md`。视频里第 7 局用的就是 `ambush/pov_opus_sol_duel_pitbox.txt`。

文件名里是局型、选手（席位名）和地图。`gemini1` 是 Gemini 4 Carbon，`gemini2` 是 Gemini 4 Neon。

## 怎么看

- **文本**：回放是纯文本，开头是规则参数，后面每步一行，末尾是 `SCORE` 和结局。格式见 `workspace/README.md`。
- **视频**：用 `renderer/` 渲染（要装 Blender），比如 `python renderer\render_game.py replays\h001_ffa_fable_gemini1_sol_astra_pitbox.txt`。详见 [`renderer/README.md`](../renderer/README.md)。
- **自己打**：`workspace\match.py play` 会把新打的局存进 `workspace\replays\`。
