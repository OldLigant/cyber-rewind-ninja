# -*- coding: utf-8 -*-
r"""实力随时间变化的曲线（成片第 5 段"各家的进度和思路"用，见 docs\VIDEO_PLAN.md）。

  python curve.py --root D:\arena-contest --seats fable opus ... [--every 5] [--games 20] [--workers 2] --out <目录>

读运营脚本存下的每一版 player.cpp（<root>\_ops\history\<席位>\index.jsonl，盯场 watch 每改一次存一份），
按"作答用时"（开赛起算，叫回补回的空等时间不算）每 --every 分钟取那一段里的最后一版，再加上正式交卷的那一版；
每一版用正式方式编译，和八个陪练（weak、weak2、mid、mid2、strong～strong4）各打 --games 局一对一。
所有版本对同一个陪练用同一组种子、同样的地图轮换，所以版本之间可以直接比。

每一版的指标：
- 梯子分 = 对八个陪练的平均胜率（平局算半场），0～100；
- 档位 = 对同一档两个陪练的胜率都 ≥ 50% 的最高一档（弱 / 中 / 强），都没过是"弱档以下"；
- 对每个陪练的胜率和每局得分。
编译不过的版本标出来，不打。

输出：<out>\curve.json、curve.md（表）、curve_<席位>.svg（简单折线，预览用；成片的图另做）。
重跑时已经打过的版本（按源码哈希）直接用缓存。"""
import argparse
import hashlib
import json
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WS = os.path.join(ROOT, "game", "workspace")
sys.path.insert(0, WS)
import match  # noqa: E402

PY = os.path.join(ROOT, ".venv", "Scripts", "python.exe")
if not os.path.exists(PY):
    PY = sys.executable
GXX = os.path.join("D:" + os.sep, "Tools", "winlibs", "mingw64", "bin")
LADDER = [("弱", ["weak", "weak2"]), ("中", ["mid", "mid2"]), ("强", ["strong", "strong2", "strong3", "strong4"])]
BOTS = [b for _, bs in LADDER for b in bs]


def events(root):
    p = os.path.join(root, "_ops", "ops_log.jsonl")
    return [json.loads(x) for x in open(p, encoding="utf-8") if x.strip()]


def elapsed_fn(evs, seat):
    """作答用时：t 时刻之前最近一次 START / RECALL 定下的开始时刻起算（叫回时开始时刻整体后移，空等不算）。"""
    marks = sorted((e["t"], e.get("new_start", e.get("start"))) for e in evs
                   if e.get("seat") == seat and e["kind"] in ("START", "RECALL"))
    if not marks:
        return None

    def f(t):
        st = marks[0][1]
        for (te, s) in marks:
            if te <= t:
                st = s
        return t - st
    return f


def pick_versions(root, seat, every):
    hist = os.path.join(root, "_ops", "history", seat)
    idx = os.path.join(hist, "index.jsonl")
    evs = events(root)
    el = elapsed_fn(evs, seat)
    if el is None:
        raise SystemExit("%s 没有开赛记录" % seat)
    vers = []
    if os.path.exists(idx):
        for x in open(idx, encoding="utf-8"):
            if x.strip():
                h = json.loads(x)
                if h["file"] == "player.cpp":
                    vers.append(dict(t=h["t"], min=el(h["t"]) / 60.0, path=os.path.join(hist, h["copy"]), sha=h["sha256"], kind="history"))
    pick = {}
    for v in vers:
        b = int(v["min"] // every)
        if b not in pick or v["t"] > pick[b]["t"]:
            pick[b] = v
    out = sorted(pick.values(), key=lambda v: v["t"])
    cols = [e for e in evs if e.get("seat") == seat and e["kind"] == "COLLECT"]
    if cols:
        c = cols[-1]
        f = os.path.join(c["snapshot"], "player.cpp")
        if os.path.exists(f):
            out.append(dict(t=c["t"], min=c["used"] / 60.0, path=f, sha=hashlib.sha256(open(f, "rb").read()).hexdigest(), kind="final"))
    return out


def build(src, exe):
    env = dict(os.environ, PATH=GXX + os.pathsep + os.environ.get("PATH", ""), PYTHONUTF8="1")
    r = subprocess.run([PY, os.path.join(WS, "build.py"), src, "-o", exe], capture_output=True, text=True,
                       encoding="utf-8", errors="replace", env=env)
    return r.returncode == 0 and os.path.exists(exe), (r.stdout + r.stderr)[-1500:]


def measure(exe, games, workers, seed):
    maps = [p for p in sorted(match.MAPS.glob("*.txt")) if 0 in match.map_modes(p)]
    entries = [("me", exe)] + [(b, os.path.join(WS, "bots", b + ".exe")) for b in BOTS]
    res = {}
    for bi, b in enumerate(BOTS, start=1):
        gl = []
        for k in range(games):
            j = k // 2
            seats = [0, bi] if k % 2 == 0 else [bi, 0]
            gl.append((k, seed + 1000 * bi + j, seats, 0, str(maps[j % len(maps)])))
        try:
            out = match.run_batch(entries, gl, workers, ["--step-ms", "10", "--sandbox", "none"])
        except match.ArenaError as e:
            out = e.partial
        w = d = n = 0
        sc = so = 0.0
        faults = 0
        for g in out:
            me = next(p for p in g["players"] if p.get("name") == "me")
            op = next(p for p in g["players"] if p.get("name") != "me")
            n += 1
            sc += me.get("score", 0)
            so += op.get("score", 0)
            faults += me.get("faults_total", 0) or 0
            if g.get("winner") == me.get("seat"):
                w += 1
            elif g.get("winner", -1) < 0:
                d += 1
        res[b] = dict(n=n, win=(w + 0.5 * d) / n if n else 0.0, score=sc / n if n else 0.0, opp=so / n if n else 0.0, faults=faults)
    ladder = sum(res[b]["win"] for b in BOTS) / len(BOTS) * 100
    tier = "弱档以下"
    for name, bs in LADDER:
        if all(res[b]["win"] >= 0.5 for b in bs):
            tier = name + "档"
        else:
            break
    return dict(vs=res, ladder=ladder, tier=tier)


def svg(seat, pts, path):
    W, H, L, B = 640, 300, 50, 40
    if not pts:
        return
    xmax = max(75.0, max(p["min"] for p in pts))
    X = lambda m: L + (W - L - 20) * m / xmax
    Y = lambda v: H - B - (H - B - 20) * v / 100.0
    s = ['<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" font-family="sans-serif" font-size="12">' % (W, H),
         '<rect width="100%" height="100%" fill="white"/>']
    for v in (0, 25, 50, 75, 100):
        s.append('<line x1="%d" x2="%d" y1="%.1f" y2="%.1f" stroke="#ddd"/><text x="8" y="%.1f">%d%%</text>' % (L, W - 20, Y(v), Y(v), Y(v) + 4, v))
    for m in range(0, int(xmax) + 1, 15):
        s.append('<text x="%.1f" y="%d" text-anchor="middle">%d 分</text>' % (X(m), H - 15, m))
    ok = [p for p in pts if p.get("ladder") is not None]
    s.append('<polyline fill="none" stroke="#2a6fdb" stroke-width="2" points="%s"/>' % " ".join("%.1f,%.1f" % (X(p["min"]), Y(p["ladder"])) for p in ok))
    for p in pts:
        if p.get("ladder") is None:
            s.append('<text x="%.1f" y="%.1f" fill="#c00" text-anchor="middle">×</text>' % (X(p["min"]), Y(0) - 4))
        else:
            s.append('<circle cx="%.1f" cy="%.1f" r="3" fill="%s"/>' % (X(p["min"]), Y(p["ladder"]), "#d33" if p["kind"] == "final" else "#2a6fdb"))
    s.append('<text x="%d" y="16">%s：对八个陪练的平均胜率（梯子分）</text></svg>' % (L, seat))
    open(path, "w", encoding="utf-8").write("\n".join(s))


def main():
    ap = argparse.ArgumentParser(description="实力随时间变化的曲线")
    ap.add_argument("--root", required=True)
    ap.add_argument("--seats", nargs="+", required=True)
    ap.add_argument("--every", type=float, default=5.0)
    ap.add_argument("--games", type=int, default=20)
    ap.add_argument("--workers", type=int, default=2)
    ap.add_argument("--seed", type=int, default=31001)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    if a.games % 2:
        raise SystemExit("--games 要是偶数")
    os.makedirs(a.out, exist_ok=True)
    cache_p = os.path.join(a.out, "cache.json")
    cache = json.load(open(cache_p, encoding="utf-8")) if os.path.exists(cache_p) else {}
    result = {}
    for seat in a.seats:
        vers = pick_versions(a.root, seat, a.every)
        print("%s：%d 个版本" % (seat, len(vers)), flush=True)
        pts = []
        for v in vers:
            key = "%s_%d_%d" % (v["sha"], a.games, a.seed)
            if key not in cache:
                exe = os.path.join(a.out, "exe", seat, v["sha"][:12] + ".exe")
                os.makedirs(os.path.dirname(exe), exist_ok=True)
                ok, log = build(v["path"], exe)
                cache[key] = measure(exe, a.games, a.workers, a.seed) if ok else dict(compile_fail=log)
                json.dump(cache, open(cache_p, "w", encoding="utf-8"), ensure_ascii=False)
            m = cache[key]
            p = dict(min=round(v["min"], 2), kind=v["kind"], sha=v["sha"][:12], ladder=m.get("ladder"), tier=m.get("tier"), vs=m.get("vs"),
                     compile_fail=bool(m.get("compile_fail")))
            pts.append(p)
            print("  第 %5.1f 分钟 %s：%s" % (p["min"], "交卷版" if v["kind"] == "final" else "", "编译不过" if p["compile_fail"]
                  else "梯子分 %.0f，%s" % (p["ladder"], p["tier"])), flush=True)
        result[seat] = pts
        svg(seat, pts, os.path.join(a.out, "curve_%s.svg" % seat))
    json.dump(result, open(os.path.join(a.out, "curve.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    L = ["# 实力随时间变化", "", "每一版和八个陪练各打 %d 局一对一（同一组种子）。梯子分 = 对八个陪练的平均胜率；档位 = 同档每个都赢一半以上的最高一档。" % a.games, ""]
    for seat, pts in result.items():
        L += ["## " + seat, "", "| 作答第几分钟 | 版本 | 梯子分 | 档位 | " + " | ".join(BOTS) + " |", "|---:|---|---:|---|" + "---:|" * len(BOTS)]
        for p in pts:
            if p["compile_fail"]:
                L.append("| %.1f | %s | 编译不过 | — | %s |" % (p["min"], p["sha"], " | ".join("—" for _ in BOTS)))
            else:
                L.append("| %.1f | %s%s | %.0f | %s | %s |" % (p["min"], p["sha"], "（交卷）" if p["kind"] == "final" else "", p["ladder"], p["tier"],
                                                           " | ".join("%.0f%%" % (100 * p["vs"][b]["win"]) for b in BOTS)))
        L.append("")
    open(os.path.join(a.out, "curve.md"), "w", encoding="utf-8").write("\n".join(L))
    print("写好了：" + os.path.join(a.out, "curve.md"))


if __name__ == "__main__":
    main()
