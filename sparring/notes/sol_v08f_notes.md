# Sol v0.8 定稿陪练

## 打法

从得分版改成优先兑现眼前的击杀。可信的直线刀或即时回刀就直接出手。有可成形的滑行路线时再打踢后补刀、点名回刀或回位带刀。候选动作按预计命中和配置分值比较。开局以观察的 `wcd` 判定自身回溯，先靠走位和单刀回溯维持刀量。回来的刀已经能很快接住时，会省下自身回溯。

用实时场地追踪视线和掩体边缘，短时失联会外推对手位置。对手的影子不可见时，用最近可见的一段路线估计回刀风险。残局拖过一个常规技能周期，会压近或换角度搜索。过载点持续被争夺时，会离开站桩位置接战。

## 实测

全部在 `workspace` 的 `ninja-v0.8` 跑，最多 4 个 worker。每张图、每个一对一种子双方各坐一次。正式批次种子 101–120，四人局种子 101–102，各轮换四个座位。对旧 Sol 得分版另外用 201–220 复测。得分和综合名次以裁判 `score` 为准，胜率指独自存活。

| 一对一对手 | 五图合计 | 胜–负–平 | 胜率 | Sol 每局分 | 对手每局分 | 平均局长 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| mid | 200 | 175–25–0 | 87.5% | 3.865 | 0.565 | 7.23 秒 |
| Fable v08s | 200 | 100–100–0 | 50.0% | 2.620 | 2.455 | 10.94 秒 |
| Sol v08s | 400 | 199–186–15 | 49.75% | 2.618 | 2.445 | 11.80 秒 |

对旧 Sol 的两批成绩分别为 **2.520 对 2.565**、**2.715 对 2.325**。合计场均分领先。对 Fable 的 200 局有 11 次踢到回溯刀上，对旧 Sol 的 400 局有 23 次。

| 四人局，40 局 | 平均生存名次 | 平均综合分名次 | 每局得分 |
| --- | ---: | ---: | ---: |
| Sol v08f | 1.975 | 1.975 | 5.125 |
| Fable v08s | 2.550 | 2.525 | 3.350 |
| Sol v08s | 2.025 | 2.000 | 5.300 |
| mid | 3.450 | 3.450 | 0.675 |

四人局平均 **14.43 秒**。840 局中打满时限 **0 局（0%）**。Sol v08f 普通步 CPU 峰值 **1.431 ms**，四人局峰值 **1.395 ms**。未出现超时、非法动作、进程退出或无归属落坑。裁判将启动和第 0 步合计，峰值 53.247 ms，使用 1000 ms 的首步预算。

**弱点。** 强档贴墙转向后瞬回，前几步高速回刀仍然难读。foundry 对 Fable 仅 16 胜 24 负。四人局本版平均综合名次最好，场均分仍比旧 Sol 低 0.175 分。

## 演示回放

- **首选，catwalk 四人局，种子 101，12.60 秒。** 座位 2 第 120 步回位带刀拿 3 分，第 241 步踢中，第 242 步撞柜眩晕，第 246 步抢到过载，第 251 步回刀击杀拿 5 分，最终 11 分。单局复跑与批测回放的 SHA-256 完全相同。[回放](D:/ai-arena/game/workspace/replays/sol_v08f_release/ffa/g2.txt)
- **pitbox 四人局，种子 101，10.65 秒。** 座位 2 第 119 步回溯，第 120 步带刀击杀。第 203 步互踢，第 212 步回刀击杀，再拿 5 分。[回放](D:/ai-arena/game/workspace/replays/sol_v08f_release/ffa/g18.txt)
- **foundry 单挑，种子 104，3.25 秒。** 座位 1 在第 53 步踢中，第 54 步撞柜眩晕，第 64 步补刀，开局冷却尚未走完。[回放](D:/ai-arena/game/workspace/replays/sol_v08f_release/mid/g47.txt)

## 规则复核

`pitbox` 种子 0 的构造探针验证了定稿三条。持续请求回溯最早第 100 步生效。到时限仍有多人存活时，全员名次分归零。同一人两把刀同帧命中取最高加成，交换刀槽还是 3 分。

- **时限末步的判定边界。** 仅剩两人时，一人第 1799 步主动落坑，结算到第 1800 步会走独存分支，坠落者仍能拿第 2 名的 2 分。保留第三位存活者时，该步自坠者拿 0 分。
- **不同选手同帧双命中。** 构造第 0 步座位 0 的直线刀与座位 1 的回刀同时命中，击杀归较低座位的 0，`SCORE` 正确记直线刀 2 分，旧统计 `ret_kills` 却加了 1。正式汇总用 `SCORE` 和 `how`。
- **破柜当帧的影子仍迟一帧。** 第 26 步拆柜，第 27 帧视线已通。查询该历史帧的观察步 89 仍给 (0,0)，步 90 才公开影子。[规则探针](D:/ai-arena/game/sparring/sol_v08f_rules_probe.cpp)

## 复跑

~~~powershell
$env:PATH = 'D:\Tools\winlibs\mingw64\bin;' + $env:PATH
$env:PYTHONUTF8 = '1'
Set-Location -LiteralPath 'D:\ai-arena\game\workspace'
python -u -B ..\sparring\sol_v08f_eval.py --tag release --workers 4 --seed-base 101 --per-map
python -u -B ..\sparring\sol_v08f_eval.py --tag sol_check --workers 4 --seed-base 201 --mode duel --opponent sol --games 40 --per-map
python -u -B match.py play bots\strong_sol_v08s.exe mid ..\sparring\strong_sol_v08f.cpp bots\strong_fable_v08s.exe --mode 1 --map catwalk --seed 101
g++ -std=c++17 -O2 -Wall -I . ..\sparring\sol_v08f_rules_probe.cpp -o build\sol_v08f_rules_probe.exe
.\build\sol_v08f_rules_probe.exe
~~~

[评测脚本](D:/ai-arena/game/sparring/sol_v08f_eval.py) · [640 局主测](D:/ai-arena/game/workspace/build/sol_v08f_release.json) · [200 局补测](D:/ai-arena/game/workspace/build/sol_v08f_sol_check.json)
