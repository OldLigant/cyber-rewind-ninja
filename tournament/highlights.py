# -*- coding: utf-8 -*-
"""从正赛回放里挑"精彩对局"。

两步：
  python tournament/highlights.py scan  [--root out/final]            扫全部回放，抽每局的事件计数 → <root>/highlights/features.jsonl
  python tournament/highlights.py pick  [--root out/final] --n 100 --ffa 35   打分 + 按覆盖面限额挑局 → picks.json / picks.md

精彩度（每局）：
  击杀按手法加权：直线刀 1、飞刀回溯 2、回位带刀 2、踢下坑 2、踢中后补刀 2.5、踢到回溯刀上 3
  + 回位自救 1.5 / 次、踢中 0.4 / 次、撞墙眩晕 0.4 / 次、刀碰刀 0.25 / 次（各有上限，免得一局拖长了堆分）
  + 用到的击杀手法种类数 × 0.5
  打满时限的局 -2；按长度折算：除以 sqrt(步数 / 参考步数)（一对一 300、四人局 700），短而密的局占优
覆盖面：一对一每个对阵最多 6 局、四人局每组最多 4 局、每张图最多 n/7 局，每位选手至少出场 n/8 局。
"""
import argparse
import collections
import glob
import json
import math
import os
import sys
from multiprocessing import Pool

W_HOW = [1.0, 2.0, 2.0, 2.0, 2.5, 3.0]
HOW_NAME = ["直线刀", "飞刀回溯", "回位带刀", "踢下坑", "踢中后补刀", "踢到回溯刀上"]
EVS = ("KICKHIT", "SAVE", "DAZE", "CLASH", "DEATH", "REWIND", "DASH", "BREAK")


def scan_one(path):
    cnt = collections.Counter()
    kill_t = []
    last = 0
    with open(path, encoding="utf-8") as f:
        for ln in f:
            if ln.startswith("E "):
                p = ln.split()
                ty = p[2]
                if ty in EVS:
                    cnt[ty] += 1
                if ty == "DEATH":
                    kill_t.append(int(p[1]))
            elif ln.startswith("S "):
                last = ln[2:12]
    return dict(cnt), kill_t


def cmd_scan(a):
    root = a.root
    res = [json.loads(l) for l in open(os.path.join(root, "results.jsonl"), encoding="utf-8")]
    paths = [os.path.join(root, "replays", r["file"]) for r in res]
    out = os.path.join(root, "highlights")
    os.makedirs(out, exist_ok=True)
    with Pool(a.workers) as pool:
        feats = pool.map(scan_one, paths, chunksize=64)
    with open(os.path.join(out, "features.jsonl"), "w", encoding="utf-8") as f:
        for r, (cnt, kt) in zip(res, feats):
            f.write(json.dumps(dict(file=r["file"], ev=cnt, death_t=kt), ensure_ascii=False) + "\n")
    print("扫完 %d 局 → %s" % (len(res), out))


def score(r, ev):
    how = [0] * 6
    for k, s in r["score"].items():
        for i, v in enumerate(s["how"]):
            how[i] += v
    s = sum(w * h for w, h in zip(W_HOW, how))
    s += 1.5 * min(ev.get("SAVE", 0), 3)
    s += 0.4 * min(ev.get("KICKHIT", 0), 6)
    s += 0.4 * min(ev.get("DAZE", 0), 4)
    s += 0.25 * min(ev.get("CLASH", 0), 8)
    s += 0.5 * sum(1 for h in how if h)
    if r["reason"] == "time":
        s -= 2.0
    ref = 300.0 if r["kind"] == "duel" else 700.0
    s /= math.sqrt(max(r["steps"], 60) / ref)
    return s, how


def est_frames(steps, deaths):
    # 实测：340 步 761 帧、252 步 628 帧、571 步 1165 帧（每次击杀有慢放，结尾有获胜横幅）
    return int(2 * steps + 40 * deaths + 60)


def cmd_pick(a):
    root = a.root
    res = {json.loads(l)["file"]: json.loads(l) for l in open(os.path.join(root, "results.jsonl"), encoding="utf-8")}
    feats = [json.loads(l) for l in open(os.path.join(root, "highlights", "features.jsonl"), encoding="utf-8")]
    rows = []
    for f in feats:
        r = res[f["file"]]
        if r["kind"] == "duel" and r["steps"] > a.max_duel:
            continue
        if r["kind"] == "ffa" and r["steps"] > a.max_ffa:
            continue
        s, how = score(r, f["ev"])
        names = [r["names"][k] for k in sorted(r["names"], key=int)]
        rows.append(dict(file=f["file"], kind=r["kind"], map=r["map"], names=names, group="__".join(sorted(names)),
                         steps=r["steps"], reason=r["reason"], how=how, ev=f["ev"], score=round(s, 3),
                         frames=est_frames(r["steps"], len(f["death_t"])),
                         winner=r["names"].get(str(r["winner"]), "-") if r["winner"] >= 0 else "-"))
    rows.sort(key=lambda x: -x["score"])
    n_ffa = a.ffa
    n_duel = a.n - n_ffa
    cap_map = max(1, math.ceil(a.n / 7))
    picked = []
    used_grp = collections.Counter()
    used_map = collections.Counter()
    used_seed = set()
    need = {"duel": n_duel, "ffa": n_ffa}
    for x in rows:
        k = x["kind"]
        if need[k] <= 0:
            continue
        cap_grp = 6 if k == "duel" else 4
        if used_grp[(k, x["group"])] >= cap_grp or used_map[x["map"]] >= cap_map:
            continue
        # 同一对阵、同一张图、同一种子的正反两局只取一局
        key = (k, x["group"], x["map"], x["file"].split("\\")[-1])
        if key in used_seed:
            continue
        used_seed.add(key)
        picked.append(x)
        used_grp[(k, x["group"])] += 1
        used_map[x["map"]] += 1
        need[k] -= 1
    # 每位选手至少出场 n/8 局：不够的，用他参与的下一个高分局换掉出场最多的那位的最低分局
    floor = math.ceil(a.n / 8)
    for _ in range(200):
        app = collections.Counter(nm for x in picked for nm in x["names"])
        allp = sorted({nm for x in rows for nm in x["names"]})
        low = [p for p in allp if app[p] < floor]
        if not low:
            break
        p = low[0]
        cand = next((x for x in rows if p in x["names"] and x not in picked
                     and used_grp[(x["kind"], x["group"])] < (6 if x["kind"] == "duel" else 4)), None)
        if cand is None:
            break
        top = app.most_common(1)[0][0]
        out = min((x for x in picked if x["kind"] == cand["kind"] and top in x["names"] and p not in x["names"]),
                  key=lambda x: x["score"], default=None)
        if out is None:
            break
        picked.remove(out)
        used_grp[(out["kind"], out["group"])] -= 1
        picked.append(cand)
        used_grp[(cand["kind"], cand["group"])] += 1
    picked.sort(key=lambda x: -x["score"])
    for i, x in enumerate(picked, 1):
        x["rank"] = i
        x["name"] = "h%03d_%s_%s_%s" % (i, x["kind"], "_".join(x["names"]), x["map"])
    out = os.path.join(root, "highlights")
    json.dump(picked, open(os.path.join(out, "picks.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    app = collections.Counter(nm for x in picked for nm in x["names"])
    mp = collections.Counter(x["map"] for x in picked)
    tot = sum(x["frames"] for x in picked)
    with open(os.path.join(out, "picks.md"), "w", encoding="utf-8") as f:
        f.write("# 精彩对局 %d 局（一对一 %d、四人局 %d）\n\n" % (len(picked), sum(x["kind"] == "duel" for x in picked),
                                                         sum(x["kind"] == "ffa" for x in picked)))
        f.write("估计总帧数 %d。出场次数：%s。地图：%s。\n\n" % (tot, dict(app), dict(mp)))
        f.write("| # | 局名 | 精彩度 | 步数 | 估计帧 | 击杀手法 | 自救/踢中/眩晕/碰刀 | 胜者 | 回放 |\n|---|---|---|---|---|---|---|---|---|\n")
        for x in picked:
            hw = "、".join("%s×%d" % (HOW_NAME[i], v) for i, v in enumerate(x["how"]) if v)
            e = x["ev"]
            f.write("| %d | %s | %.2f | %d | %d | %s | %d/%d/%d/%d | %s | `%s` |\n" % (
                x["rank"], x["name"], x["score"], x["steps"], x["frames"], hw or "-", e.get("SAVE", 0), e.get("KICKHIT", 0),
                e.get("DAZE", 0), e.get("CLASH", 0), x["winner"], x["file"]))
    print("挑了 %d 局，估计 %d 帧 → %s" % (len(picked), tot, out))
    print("出场", dict(app))
    print("地图", dict(mp))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["scan", "pick"])
    ap.add_argument("--root", default=os.path.join(os.path.dirname(__file__), "..", "out", "final"))
    ap.add_argument("--workers", type=int, default=6)
    ap.add_argument("--n", type=int, default=100)
    ap.add_argument("--ffa", type=int, default=35)
    ap.add_argument("--max-duel", type=int, default=600, help="一对一超过这么多步的不挑（太长）")
    ap.add_argument("--max-ffa", type=int, default=900)
    a = ap.parse_args()
    {"scan": cmd_scan, "pick": cmd_pick}[a.cmd](a)


if __name__ == "__main__":
    main()
