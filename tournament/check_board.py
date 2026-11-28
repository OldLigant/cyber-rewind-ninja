# -*- coding: utf-8 -*-
r"""独立核对成绩榜：不用 run.py 的任何代码，直接逐个读回放末尾的 SCORE / RESULT 行重算一遍，和 leaderboard.json 逐格比较。
用法：python check_board.py <比赛目录>"""
import glob
import json
import os
import sys

out = sys.argv[1]
tot = {}       # 选手 -> {项目: [局数, 总分, 胜, 名次和]}
for path in glob.glob(os.path.join(out, "replays", "*", "*", "*", "g*.txt")):
    ev = path.replace(os.sep, "/").split("/replays/")[1].split("/")[0]
    names, score, rank, winner = {}, {}, {}, None
    with open(path, encoding="utf-8") as f:
        for ln in f:
            if ln[0] not in "PSRE" or ln.startswith(("S ", "E ")):
                continue
            q = ln.split()
            if q[0] == "PLAYER":
                names[q[1]] = q[3]
            elif q[0] == "SCORE":
                score[q[1]] = int(q[2])
            elif q[0] == "RESULT":
                rank[q[1]] = int(q[2])
            elif q[0] == "END":
                winner = q[2]
    for k, who in names.items():
        t = tot.setdefault(who, {}).setdefault(ev, [0, 0, 0, 0])
        t[0] += 1
        t[1] += score[k]
        t[2] += winner == k
        t[3] += rank[k]
avg = {w: {ev: v[1] / v[0] for ev, v in d.items()} for w, d in tot.items()}
mean = {ev: sum(avg[w][ev] for w in avg) / len(avg) for ev in ("duel", "ffa")}
mine = {w: avg[w]["duel"] / mean["duel"] + avg[w]["ffa"] / mean["ffa"] for w in avg}
B = json.load(open(os.path.join(out, "leaderboard.json"), encoding="utf-8"))
bad = 0
for r in B["rows"]:
    w = r["name"]
    checks = [("总成绩", r["total"], mine[w]), ("一对一每局得分", r["duel_avg"], avg[w]["duel"]), ("四人局每局得分", r["ffa_avg"], avg[w]["ffa"]),
              ("一对一局数", r["duel"]["n"], tot[w]["duel"][0]), ("一对一胜场", r["duel"]["w"], tot[w]["duel"][2]),
              ("四人局局数", r["ffa"]["n"], tot[w]["ffa"][0]), ("四人局名次和", r["ffa"]["rank"], tot[w]["ffa"][3])]
    for label, a, b in checks:
        if abs(a - b) > 1e-9:
            bad += 1
            print("不一致：%s 的 %s，榜上 %s，重算 %s" % (w, label, a, b))
order = [w for w, _ in sorted(mine.items(), key=lambda kv: -kv[1])]
print("重算的名次：", "、".join(order))
print("榜上的名次：", "、".join(r["name"] for r in B["rows"]))
print("核对了 %d 位选手、每位 7 项，%d 项不一致" % (len(B["rows"]), bad))
sys.exit(1 if bad or order != [r["name"] for r in B["rows"]] else 0)
