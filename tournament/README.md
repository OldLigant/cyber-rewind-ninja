# 赛事脚本

| 脚本 | 做什么 |
|---|---|
| `run.py` | 正式比赛：跑赛、计分、出成绩榜、抽查重打（对局是确定性的）、重打出过故障的批次 |
| `check_board.py` | 按逐局结果重算成绩榜，和 `run.py` 算的对一遍 |
| `curve.py` | 实力曲线：把一位选手作答时存下的每一版，各对陪练打一批，看第几分钟打到哪一档 |
| `highlights.py` | 从全部回放里给每局的看点打分，挑精彩局（`replays/` 里的 100 局就是它挑的） |
| `ambush.py` | 找"卡视野"击杀：出手那一刻对方看不见杀手，而且已经连续看不见至少 1 秒 |

## 复现正式赛

先 `python build_engine.py`。然后在仓库根目录：

```bat
python tournament\run.py run --out my_run --workers 4 --players astra=bots\gpt-6.2-astra\player.cpp sol=bots\gpt-6.2-sol\player.cpp fable=bots\claude-fable-5.2\player.cpp opus=bots\claude-opus-5.5\player.cpp gemini1=bots\gemini-4-carbon\player.cpp gemini2=bots\gemini-4-neon\player.cpp
python tournament\run.py refault --out my_run
python tournament\run.py verify --out my_run
```

- 默认就是正式赛的设置：8 张图（`workspace/maps` 的 5 张 + `maps/hidden` 的 3 张），一对一每对每图 100 局、四人局每组每图 24 局，种子从 20001 起。
- 每打完一批就落盘，中途停了再运行一次会接着跑。
- 跑完后 `my_run/leaderboard.md` 应该和 [`results/leaderboard.md`](../results/leaderboard.md) 一样。

**机器负载**：正式赛是在一台 16 线程的机器上同时开 4 局跑的。机器太忙时，用到预算一半的程序就可能超时，所以跑完要用 `refault` 把出过故障的批次重打一遍。

**`--from-ops`**：这个选项是当时从运营脚本的收卷记录取交卷用的。运营脚本没有公开，用 `--players` 就行。
