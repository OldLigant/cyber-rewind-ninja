# -*- coding: utf-8 -*-
"""找"卡视野"击杀：出手的那一刻，被杀的人看不见杀手（而且之前已经看不见一阵子），杀手看得见他。

python tournament/ambush.py [--root out/final] [--min-hidden 20] [--top 30]
输出 <root>/highlights/ambush.json、ambush.md。

判定（全按回放的 vis 位，和选手实际收到的观察一致，含 2 步延迟）：
  致命动作的时刻 ta：直线刀 = 这把刀起手（THROW）那一步；飞刀回溯 = 点名（CALL）那一步；回位带刀 = 开始回位（REWIND）那一步；
                     踢下坑 / 踢中后补刀 / 踢到回溯刀上 = 出脚那一步（KICKHIT 前 1 步）。
  卡视野：ta 那一步受害者看不见杀手，往前连续看不见的步数 ≥ --min-hidden；ta 那一步杀手看得见受害者。
  从出手到命中这段时间里受害者有没有看见杀手也记下来（"命中前被看见"），完全没被看见的最干净。
  "获胜"：一对一 = 杀手赢了这局；四人局 = 杀手是最后的胜者。
"""
import argparse
import json
import os
from multiprocessing import Pool

HOW = ["直线刀", "飞刀回溯", "回位带刀", "踢下坑", "踢中后补刀", "踢到回溯刀上"]
VIS = 23   # S 行每人一段里 vis 的位置


def scan(args):
    path, rel = args
    vis = {}          # t -> [vis bitmap per seat]
    alive = {}
    ev = []
    with open(path, encoding="utf-8") as f:
        for ln in f:
            if ln.startswith("S "):
                g = ln.split("|")
                t = int(g[0].split()[1])
                n = 0
                vs, al = [], []
                for seg in g[1:]:
                    p = seg.split()
                    if len(p) >= 29:
                        vs.append(int(p[VIS]))
                        al.append(int(p[0]))
                        n += 1
                    if n and len(p) < 29:
                        break
                vis[t], alive[t] = vs, al
            elif ln.startswith("E "):
                p = ln.split()
                ev.append((int(p[1]), p[2], [int(x) for x in p[3:]]))
    out = []
    for (t, ty, a) in ev:
        if ty != "SCORE" or len(a) < 4:
            continue
        killer, pts, hw, victim = a[0], a[1], a[2], a[3]
        if not (0 <= hw <= 5):
            continue
        # 致命动作的时刻
        ta = None
        if hw == 0:
            knife = next((b[2] for (u, y, b) in ev if u == t and y == "HIT" and b[0] == killer and b[1] == victim), None)
            rel_t = max((u for (u, y, b) in ev if u <= t and y == "RELEASE" and b[0] == killer and (knife is None or b[1] == knife)), default=None)
            if rel_t is not None:
                ta = max((u for (u, y, b) in ev if u <= rel_t and y == "THROW" and b[0] == killer), default=rel_t)
        elif hw == 1:
            knife = next((b[2] for (u, y, b) in ev if u == t and y == "HIT" and b[0] == killer and b[1] == victim), None)
            ta = max((u for (u, y, b) in ev if u <= t and y == "CALL" and b[0] == killer and (knife is None or b[1] == knife)), default=None)
        elif hw == 2:
            ta = max((u for (u, y, b) in ev if u <= t and y == "REWIND" and b[0] == killer), default=None)
        else:
            kh = max((u for (u, y, b) in ev if u <= t and y == "KICKHIT" and b[0] == killer and b[1] == victim), default=None)
            ta = None if kh is None else kh - 1
        if ta is None or ta not in vis:
            continue

        def v_sees_k(u):          # 受害者看得见杀手？（杀手那一段的 vis 位里受害者那一位）
            return bool((vis[u][killer] >> victim) & 1) if u in vis else True

        def k_sees_v(u):
            return bool((vis[u][victim] >> killer) & 1) if u in vis else False
        if v_sees_k(ta) or not k_sees_v(ta):
            continue
        hid = 0
        u = ta
        while u >= 0 and u in vis and not v_sees_k(u) and alive[u][killer]:
            hid += 1
            u -= 1
        seen_before_hit = sum(1 for u in range(ta + 1, t + 1) if v_sees_k(u))
        out.append(dict(file=rel, t_hit=t, t_act=ta, killer=killer, victim=victim, how=hw, pts=pts,
                        hidden=hid, seen_before_hit=seen_before_hit, lead=t - ta))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", default=os.path.join(os.path.dirname(__file__), "..", "out", "final"))
    ap.add_argument("--min-hidden", type=int, default=20, help="出手前受害者连续看不见杀手的步数（20 步 = 1 秒）")
    ap.add_argument("--top", type=int, default=30)
    ap.add_argument("--workers", type=int, default=8)
    a = ap.parse_args()
    res = [json.loads(l) for l in open(os.path.join(a.root, "results.jsonl"), encoding="utf-8")]
    byfile = {r["file"]: r for r in res}
    jobs = [(os.path.join(a.root, "replays", r["file"]), r["file"]) for r in res]
    with Pool(a.workers) as pool:
        allk = [k for lst in pool.imap_unordered(scan, jobs, chunksize=32) for k in lst]
    rows = []
    for k in allk:
        r = byfile[k["file"]]
        names = {int(s): nm for s, nm in r["names"].items()}
        k["kind"], k["map"] = r["kind"], r["map"]
        k["killer_name"], k["victim_name"] = names[k["killer"]], names[k["victim"]]
        k["winner"] = names.get(r["winner"], "-") if r["winner"] >= 0 else "-"
        k["won"] = r["winner"] == k["killer"]
        if r["kind"] == "ffa":   # 四人局：只算决定胜负的最后一杀
            last = max(x["t_hit"] for x in allk if x["file"] == k["file"]) if False else None
        if k["hidden"] >= a.min_hidden:
            rows.append(k)
    # 四人局只留每局最后一次击杀
    lastkill = {}
    for k in allk:
        lastkill[k["file"]] = max(lastkill.get(k["file"], -1), k["t_hit"])
    rows = [k for k in rows if k["won"] and (k["kind"] == "duel" or k["t_hit"] == lastkill[k["file"]])]
    # 排序：命中前一直没被看见的优先，再按藏了多久、出手到命中的提前量
    rows.sort(key=lambda k: (k["seen_before_hit"] > 0, -k["hidden"], -k["lead"]))
    out = os.path.join(a.root, "highlights")
    os.makedirs(out, exist_ok=True)
    json.dump(rows, open(os.path.join(out, "ambush.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    from collections import Counter
    with open(os.path.join(out, "ambush.md"), "w", encoding="utf-8") as f:
        f.write("# 卡视野获胜 %d 次（出手前对方连续看不见 ≥ %d 步）\n\n" % (len(rows), a.min_hidden))
        f.write("杀手：%s\n\n手法：%s\n\n" % (dict(Counter(k["killer_name"] for k in rows)), dict(Counter(HOW[k["how"]] for k in rows))))
        f.write("| # | 杀手 → 受害者 | 手法 | 出手前藏了 | 出手到命中 | 命中前被看见 | 图 | 回放 | 出手步 / 命中步 |\n|---|---|---|---|---|---|---|---|---|\n")
        for i, k in enumerate(rows[:a.top], 1):
            f.write("| %d | %s → %s | %s | %.1f 秒 | %.1f 秒 | %d 步 | %s | `%s` | %d / %d |\n" % (
                i, k["killer_name"], k["victim_name"], HOW[k["how"]], k["hidden"] / 20.0, k["lead"] / 20.0,
                k["seen_before_hit"], k["map"], k["file"], k["t_act"], k["t_hit"]))
    print("卡视野获胜 %d 次" % len(rows))
    print(open(os.path.join(out, "ambush.md"), encoding="utf-8").read()[:3000])


if __name__ == "__main__":
    main()
