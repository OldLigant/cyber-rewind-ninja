# -*- coding: utf-8 -*-
r"""回溯忍者正式比赛：跑赛、计分、出成绩榜。

  python run.py run   --out <目录> --players 名字=程序 [名字=程序 ...] [--duel-games 100] [--ffa-games 24]
                      [--maps 地图.txt ...] [--workers 2] [--seed-base 20001]
  python run.py run   --out <目录> --from-ops D:\arena-contest [其余同上]
      正式比赛用这个：从运营脚本的收卷记录自动取六位的交卷（哈希和收卷时一致才用；编译不过或没交的用模板），
      开跑前再调一次 ops.py verify 核对选手目录里的主办方文件。取了哪一份写在 <目录>\players_source.json。
      一对一：每一对选手在每张图上打 --duel-games 局（偶数；每个种子两边各坐一次 0 号位）。
      四人局：每 4 位选手的组合在每张图上打 --ffa-games 局（4 的倍数；每个种子 4 局，座位整体轮转）。
      程序可以是 .cpp（按正式方式编译）、.exe，或者陪练的名字（weak、weak2、mid、mid2、strong、strong2，试跑用）。
      不写 --maps 就用 8 张正式地图：workspace\maps 的 5 张 + maps\hidden 的 3 张。
      每一批（哪张图、哪几位）打完就落盘；中途停了，原样再运行一次会接着跑，已经打完的批不重打。
  python run.py board --out <目录>
      只根据已经落盘的结果重新算一遍成绩榜（run 结束时会自动算）。
  python run.py verify --out <目录> [--n 3]
      抽几批用同样的种子重打一遍，核对每一局的结局摘要完全相同（对局是确定性的）。
  python run.py refault --out <目录> [--max-tries 3]
      重打出过故障（超时、失联、崩溃）的批次，直到故障消失；连续两次故障相同就算程序自己的问题，保留。
      这台机器偶尔会卡，卡的时候用到预算一半的程序就会超时（BACKLOG.md 第五节），所以正式跑完 run 以后要跑一次这个。

排名（用户 2026-11-26 定）：按得分排，胜率只作参考。一对一、四人局各算"每局平均得分"，各自除以全体选手在这一项的平均值，
两个数相加就是总成绩。每局得分 = 击杀分 + 名次分，由裁判算好写在回放末尾的 SCORE 行里，这里只做汇总。

对局由 game\workspace\match.py / arena.exe 完成（和选手本地用的是同一个裁判）；这个脚本不改工作区里的任何文件，
回放打完就从 workspace\replays 挪到 <目录>\replays 下。"""
import argparse
import glob
import itertools
import json
import os
import random
import re
import shutil
import subprocess
import sys

BS = chr(92)
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WS = os.path.join(ROOT, "workspace")
PY = os.path.join(ROOT, ".venv", "Scripts", "python.exe")
if not os.path.exists(PY):
    PY = sys.executable
GXX_DIR = BS.join(["D:", "Tools", "winlibs", "mingw64", "bin"])
HOW = ["直线刀", "飞刀回溯", "回位带刀", "踢下坑", "踢中后补刀", "踢到回溯刀上"]


def resolve_map(m):
    """--maps 可以写文件路径，也可以写正式地图的名字（catwalk、crossyard……）。"""
    if os.path.isfile(m):
        return m
    for p in default_maps():
        if os.path.splitext(os.path.basename(p))[0].lower() == m.lower():
            return p
    raise SystemExit("找不到地图：%s（写正式地图的名字，或者地图文件的路径）" % m)


def default_maps():
    m = sorted(glob.glob(os.path.join(WS, "maps", "*.txt"))) + sorted(glob.glob(os.path.join(ROOT, "maps", "hidden", "*.txt")))
    return m


def match(args):
    env = dict(os.environ)
    env["PATH"] = GXX_DIR + os.pathsep + env.get("PATH", "")
    env["PYTHONUTF8"] = "1"
    r = subprocess.run([PY, "match.py"] + args, cwd=WS, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace")
    return r.stdout + r.stderr


def read_game(path):
    """一局回放 → 结果。只读开头（选手名、地图）和结尾（END / RESULT / SCORE）。"""
    with open(path, "rb") as f:
        head = f.read(65536).decode("utf-8", "replace")
        f.seek(0, 2)
        size = f.tell()
        f.seek(max(0, size - 8192))
        tail = f.read().decode("utf-8", "replace")
    g = dict(names={}, map=None, seed=None, res={}, score={})
    for ln in head.splitlines():
        if ln.startswith("PLAYER "):
            q = ln.split()
            g["names"][int(q[1])] = q[3]
        elif ln.startswith("MAPNAME "):
            g["map"] = ln.split()[1]
        elif ln.startswith("SEED "):
            g["seed"] = int(ln.split()[1])
    for ln in tail.splitlines():
        q = ln.split()
        if ln.startswith("END ") and len(q) >= 4:
            g["steps"], g["winner"], g["digest"] = int(q[1]), int(q[2]), q[3]
            g["reason"] = q[4] if len(q) > 4 else ""
        elif ln.startswith("RESULT "):
            g["res"][int(q[1])] = dict(rank=int(q[2]), dead_t=int(q[3]), cause=int(q[4]), killer=int(q[5]), kills=int(q[6]))
        elif ln.startswith("SCORE "):
            v = [int(x) for x in q[1:]]
            g["score"][v[0]] = dict(total=v[1], kill=v[2], rank=v[3], how=v[4:10])
    n = len(g["names"])
    if "steps" not in g or len(g["res"]) != n or len(g["score"]) != n:
        raise RuntimeError("回放不完整：" + path)
    return g


def run_batch(kind, names, files, mp, games, workers, seed, dest):
    """打一批并落盘。返回这一批每一局的结果。"""
    done = os.path.join(dest, "done.json")
    if os.path.exists(done):
        d = json.load(open(done, encoding="utf-8"))
        if d["games"] == games and d["seed"] == seed:
            return d["results"]
    if os.path.isdir(dest):
        shutil.rmtree(dest)
    out = match([kind] + files + ["--games", str(games), "--map", mp, "--seed-base", str(seed), "--workers", str(workers), "--replays"])
    m = re.search(r"回放：(.+?)[\\/]g<", out)
    if "不完整" in out or not m:
        raise SystemExit("这一批没打完：%s %s 地图 %s\n%s" % (kind, " ".join(names), os.path.basename(mp), out[-1500:]))
    src = m.group(1).strip()
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    shutil.move(src, dest)
    res = []
    for p in sorted(glob.glob(os.path.join(dest, "g*.txt")), key=lambda x: int(re.search(r"g(\d+)\.txt$", x).group(1))):
        g = read_game(p)
        g["file"] = os.path.relpath(p, os.path.dirname(os.path.dirname(os.path.dirname(dest))))
        g["kind"] = kind
        res.append(g)
    if len(res) != games:
        raise SystemExit("局数不对：要 %d 局，回放只有 %d 局（%s）" % (games, len(res), dest))
    faults = [ln.strip() for ln in out.splitlines() if "故障" in ln and "无故障" not in ln]
    open(os.path.join(dest, "match_output.txt"), "w", encoding="utf-8", newline="\n").write(out)
    json.dump(dict(games=games, seed=seed, faults=faults, results=res), open(done, "w", encoding="utf-8"), ensure_ascii=False)
    return res


def prepare_players(out, specs):
    """把每位选手的程序拷成 <目录>\players\<名字>.cpp / .exe，这样回放里的名字就是选手名。"""
    pd = os.path.join(out, "players")
    os.makedirs(pd, exist_ok=True)
    players = {}
    for spec in specs:
        name, _, src = spec.partition("=")
        if not src:
            src = name
        if not os.path.exists(src):
            cand = os.path.join(WS, "bots", src + ".exe")
            if not os.path.exists(cand):
                raise SystemExit("找不到程序：" + spec)
            src = cand
        ext = os.path.splitext(src)[1].lower()
        dst = os.path.join(pd, name + ext)
        if not os.path.exists(dst) or open(dst, "rb").read() != open(src, "rb").read():
            shutil.copyfile(src, dst)
        players[name] = dst
    if len(players) < 4:
        raise SystemExit("至少要 4 位选手")
    json.dump(players, open(os.path.join(out, "players.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    return players


def players_from_ops(root, out, allow_missing=False):
    r"""从运营脚本的收卷记录取每位选手的交卷：<root>\_ops\ops_log.jsonl 里每个席位最后一条 COLLECT，
    用它快照目录里的 player.cpp（截止后改过的，收卷时已经换成截止前最后一版）。先核对两件事再用：
    文件的哈希和收卷时记下的一致；收卷时的编译检查。编译不过或没交卷的，按规则用 template.cpp 上场。
    返回 ["席位=路径", ...]，同时把取卷记录写进 <out>\players_source.json。"""
    import hashlib
    logf = os.path.join(root, "_ops", "ops_log.jsonl")
    if not os.path.exists(logf):
        raise SystemExit("找不到运营日志：" + logf)
    cfg = json.load(open(os.path.join(ROOT, "ops", "ops_config.json"), encoding="utf-8"))
    last = {}
    for ln in open(logf, encoding="utf-8"):
        if ln.strip():
            ev = json.loads(ln)
            if ev.get("kind") == "COLLECT":
                last[ev["seat"]] = ev
    specs, src, bad = [], {}, []
    for seat in cfg["seats"]:
        ev = last.get(seat)
        if ev is None:
            bad.append("%s：还没收卷" % seat)
            continue
        snap = ev["snapshot"]
        f = os.path.join(snap, "player.cpp")
        info = dict(snapshot=snap, check=ev.get("check"), collected_at=ev["t"], reason=ev.get("reason"))
        if ev.get("check") in ("compile_fail", "missing") or not os.path.exists(f):
            info["used"] = "template.cpp（%s，按规则用模板上场）" % ("编译不过" if ev.get("check") == "compile_fail" else "没有交卷")
            f = os.path.join(WS, "template.cpp")
        else:
            want = (ev.get("files") or {}).get("official_sha256")
            got = hashlib.sha256(open(f, "rb").read()).hexdigest()
            if want and got != want:
                bad.append("%s：快照里的 player.cpp 和收卷时记下的哈希对不上（%s）" % (seat, f))
                continue
            info["used"] = "player.cpp"
            info["sha256"] = got
        if ev.get("tampered"):
            info["tampered"] = ev["tampered"]
        specs.append("%s=%s" % (seat, f))
        src[seat] = info
    for s, i in src.items():
        print("  %s：%s（收卷检查 %s）%s" % (s, i["used"], i["check"], "；收卷时发现改过主办方文件：" + "；".join(i["tampered"]) if i.get("tampered") else ""))
    if bad:
        print("取卷有问题：\n  " + "\n  ".join(bad))
        if not allow_missing:
            raise SystemExit("正式开跑前要六位都收好卷、哈希对得上。演练时加 --allow-missing。")
    os.makedirs(out, exist_ok=True)
    json.dump(src, open(os.path.join(out, "players_source.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    return specs


def ops_verify(root):
    """正式开跑前用运营脚本的 verify 再核一次：选手目录里的主办方文件和 clock.json 有没有被改。返回有问题的行。"""
    env = dict(os.environ, PYTHONUTF8="1", PYTHONIOENCODING="utf-8")
    r = subprocess.run([PY, os.path.join(ROOT, "ops", "ops.py"), "--root", root, "verify"], capture_output=True, text=True,
                       encoding="utf-8", errors="replace", env=env)
    print(r.stdout.rstrip())
    return [ln for ln in r.stdout.splitlines() if "：" in ln and "主办方文件都没动" not in ln and "还没有目录" not in ln]


def mapname(p):
    return os.path.splitext(os.path.basename(p))[0]


def schedule(players, maps, duel_games, ffa_games):
    names = sorted(players)
    sch = []
    for mp in maps:
        for a, b in itertools.combinations(names, 2):
            sch.append(("duel", (a, b), mp, duel_games))
        for grp in itertools.combinations(names, 4):
            sch.append(("ffa", grp, mp, ffa_games))
    return sch


def dest_of(out, kind, grp, mp):
    return os.path.join(out, "replays", kind, mapname(mp), "__".join(grp))


def cmd_run(a):
    out = os.path.abspath(a.out)
    os.makedirs(out, exist_ok=True)
    if a.duel_games % 2 or a.ffa_games % 4:
        raise SystemExit("--duel-games 要是偶数，--ffa-games 要是 4 的倍数")
    if bool(a.players) == bool(a.from_ops):
        raise SystemExit("--players 和 --from-ops 二选一")
    if a.from_ops:
        print("从运营脚本的收卷记录取交卷：" + a.from_ops)
        specs = players_from_ops(a.from_ops, out, a.allow_missing)
        bad = ops_verify(a.from_ops)
        if bad and not a.allow_missing:
            raise SystemExit("verify 发现选手目录里的主办方文件被改过（见上）。先查清楚；确定不影响交卷再加 --allow-missing 跑。")
    else:
        specs = a.players
    players = prepare_players(out, specs)
    maps = [os.path.abspath(resolve_map(m)) for m in (a.maps or default_maps())]
    cfg = dict(maps=maps, duel_games=a.duel_games, ffa_games=a.ffa_games, seed_base=a.seed_base, workers=a.workers)
    json.dump(cfg, open(os.path.join(out, "config.json"), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    sch = schedule(players, maps, a.duel_games, a.ffa_games)
    total = sum(s[3] for s in sch)
    print("选手 %d 位：%s" % (len(players), "、".join(sorted(players))))
    print("地图 %d 张；一共 %d 批、%d 局" % (len(maps), len(sch), total), flush=True)
    n = 0
    for i, (kind, grp, mp, games) in enumerate(sch):
        if games <= 0:
            continue
        run_batch(kind, grp, [players[x] for x in grp], mp, games, a.workers, a.seed_base, dest_of(out, kind, grp, mp))
        n += games
        if (i + 1) % 10 == 0 or i + 1 == len(sch):
            print("  已完成 %d / %d 批，%d / %d 局" % (i + 1, len(sch), n, total), flush=True)
    board(out)


def load_all(out):
    games = []
    for p in glob.glob(os.path.join(out, "replays", "*", "*", "*", "done.json")):
        d = json.load(open(p, encoding="utf-8"))
        games += d["results"]
    return games


def board(out):
    players = json.load(open(os.path.join(out, "players.json"), encoding="utf-8"))
    names = sorted(players)
    games = load_all(out)
    if not games:
        raise SystemExit("还没有打完的对局")
    S = {n: dict(duel=dict(n=0, score=0, w=0, l=0, d=0, kill=0), ffa=dict(n=0, score=0, rank=0, first=0, kill=0), how=[0] * 6, timeup=0)
         for n in names}
    pair = {}
    hidden = {os.path.splitext(os.path.basename(p))[0].lower() for p in glob.glob(os.path.join(ROOT, "maps", "hidden", "*.txt"))}
    split = {n: {(ev, h): [0.0, 0] for ev in ("duel", "ffa") for h in (False, True)} for n in names}   # 公开图 / 保密图分开的得分
    for g in games:
        ev = g["kind"]
        nm = {int(k): v for k, v in g["names"].items()}
        sc = {int(k): v for k, v in g["score"].items()}
        rs = {int(k): v for k, v in g["res"].items()}
        alive = sum(1 for k in rs if rs[k]["dead_t"] < 0)
        is_hidden = str(g.get("map", "")).lower() in hidden
        for k, who in nm.items():
            s = S[who][ev]
            s["n"] += 1
            s["score"] += sc[k]["total"]
            split[who][(ev, is_hidden)][0] += sc[k]["total"]
            split[who][(ev, is_hidden)][1] += 1
            s["kill"] += rs[k]["kills"]
            for j in range(6):
                S[who]["how"][j] += sc[k]["how"][j]
            if alive > 1 and rs[k]["dead_t"] < 0:
                S[who]["timeup"] += 1
            if ev == "duel":
                if g["winner"] == k:
                    s["w"] += 1
                elif g["winner"] < 0:
                    s["d"] += 1
                else:
                    s["l"] += 1
            else:
                s["rank"] += rs[k]["rank"]
                s["first"] += rs[k]["rank"] == 1
        if ev == "duel":
            a, b = nm[0], nm[1]
            for (x, y, kx, ky) in ((a, b, 0, 1), (b, a, 1, 0)):
                q = pair.setdefault((x, y), dict(n=0, w=0, d=0, score=0, opp=0))
                q["n"] += 1
                q["w"] += g["winner"] == kx
                q["d"] += g["winner"] < 0
                q["score"] += sc[kx]["total"]
                q["opp"] += sc[ky]["total"]
    rows = []
    for n in names:
        d, f = S[n]["duel"], S[n]["ffa"]
        rows.append(dict(name=n, duel_avg=d["score"] / d["n"] if d["n"] else 0.0, ffa_avg=f["score"] / f["n"] if f["n"] else 0.0,
                         duel=d, ffa=f, how=S[n]["how"], timeup=S[n]["timeup"]))
    md_ = sum(r["duel_avg"] for r in rows) / len(rows)
    mf_ = sum(r["ffa_avg"] for r in rows) / len(rows)
    for r in rows:
        r["duel_norm"] = r["duel_avg"] / md_ if md_ else 0.0
        r["ffa_norm"] = r["ffa_avg"] / mf_ if mf_ else 0.0
        r["total"] = r["duel_norm"] + r["ffa_norm"]
    rows.sort(key=lambda r: (-r["total"], -r["duel_avg"], r["name"]))
    nd = sum(1 for g in games if g["kind"] == "duel")
    nf = len(games) - nd
    L = ["# 回溯忍者 · 成绩榜", "",
         "一对一 %d 局，四人局 %d 局。按总成绩排：一对一、四人局各算每局平均得分，各除以全体选手在这一项的平均值（一对一 %.3f、四人局 %.3f），再相加。"
         "胜率和平均名次只作参考。" % (nd, nf, md_, mf_), "",
         "| 名次 | 选手 | 总成绩 | 一对一每局得分 | 四人局每局得分 | 一对一 胜-负-平（胜率） | 四人局平均名次（第 1 名次数） | 击杀：一对一 / 四人局每局 |",
         "|---|---|---|---|---|---|---|---|"]
    for i, r in enumerate(rows):
        d, f = r["duel"], r["ffa"]
        L.append("| %d | %s | **%.3f** | %.3f（×%.3f） | %.3f（×%.3f） | %d-%d-%d（%.1f%%） | %.2f（%d） | %.2f / %.2f |" % (
            i + 1, r["name"], r["total"], r["duel_avg"], r["duel_norm"], r["ffa_avg"], r["ffa_norm"], d["w"], d["l"], d["d"],
            100.0 * (d["w"] + 0.5 * d["d"]) / max(1, d["n"]), f["rank"] / max(1, f["n"]), f["first"], d["kill"] / max(1, d["n"]),
            f["kill"] / max(1, f["n"])))
    L += ["", "## 一对一：行对列的胜率（平局算半场）和每局得分", "",
          "| | " + " | ".join(r["name"] for r in rows) + " |", "|---|" + "---|" * len(rows)]
    for r in rows:
        cells = []
        for c in rows:
            q = pair.get((r["name"], c["name"]))
            cells.append("—" if not q else "%.0f%%（%.2f : %.2f）" % (100.0 * (q["w"] + 0.5 * q["d"]) / q["n"], q["score"] / q["n"], q["opp"] / q["n"]))
        L.append("| **%s** | %s |" % (r["name"], " | ".join(cells)))
    def avg(who, ev, h):
        t, n = split[who][(ev, h)]
        return t / n if n else None

    if any(split[r["name"]][(ev, True)][1] for r in rows for ev in ("duel", "ffa")):
        L += ["", "## 公开图和保密图分开看", "",
              "保密图是选手赛前没见过的 %s。总成绩照上面的算法（各除以全体在这一项的平均值再相加），只是只算这一类地图的局。"
              "\"保密 − 公开\"是负数，说明换到没见过的图上掉分了。" % "、".join(sorted(hidden)), "",
              "| 选手 | 一对一每局：公开 / 保密 | 四人局每局：公开 / 保密 | 总成绩：公开 / 保密 | 保密 − 公开 |", "|---|---|---|---|---|"]
        for r in rows:
            n = r["name"]
            tot = {}
            for h in (False, True):
                dv, fv = avg(n, "duel", h), avg(n, "ffa", h)
                tot[h] = (dv / md_ if dv is not None and md_ else 0.0) + (fv / mf_ if fv is not None and mf_ else 0.0)
            fmt = lambda v: "—" if v is None else "%.3f" % v
            L.append("| %s | %s / %s | %s / %s | %.3f / %.3f | %+.3f |" % (
                n, fmt(avg(n, "duel", False)), fmt(avg(n, "duel", True)), fmt(avg(n, "ffa", False)), fmt(avg(n, "ffa", True)),
                tot[False], tot[True], tot[True] - tot[False]))
    L += ["", "## 击杀手法（次数）", "", "| 选手 | " + " | ".join(HOW) + " | 打满时限时还活着的局数 |", "|---|" + "---|" * 7]
    for r in rows:
        L.append("| %s | %s | %d |" % (r["name"], " | ".join(str(v) for v in r["how"]), r["timeup"]))
    faults = []
    for p in glob.glob(os.path.join(out, "replays", "*", "*", "*", "done.json")):
        d = json.load(open(p, encoding="utf-8"))
        if d.get("faults"):
            faults.append("%s：%s" % (os.path.relpath(os.path.dirname(p), out), "；".join(d["faults"])))
    L += ["", "## 故障（超时、非法输出、崩溃）", ""] + (["- " + x for x in sorted(faults)] if faults else ["没有。"])
    open(os.path.join(out, "leaderboard.md"), "w", encoding="utf-8", newline="\n").write("\n".join(L) + "\n")
    json.dump(dict(rows=rows, mean_duel=md_, mean_ffa=mf_, games=dict(duel=nd, ffa=nf)), open(os.path.join(out, "leaderboard.json"), "w", encoding="utf-8"),
              ensure_ascii=False, indent=1)
    with open(os.path.join(out, "results.jsonl"), "w", encoding="utf-8", newline="\n") as f:
        for g in games:
            f.write(json.dumps(g, ensure_ascii=False) + "\n")
    print("\n".join(L[:4 + len(rows) + 2]))
    print("成绩榜：", os.path.join(out, "leaderboard.md"))


def fault_sig(done):
    """一批的故障摘要：每行故障只留"故障几次、被结束几局"（后面的单步用时每次都不一样，不能拿来比），再加上每一局的结局摘要。
    没有故障时返回空列表。"""
    lines = sorted(re.split(r"\s+单步", x)[0].strip() for x in (done.get("faults") or []))
    if not lines:
        return []
    return lines + [g.get("digest") for g in done.get("results", [])]


def cmd_refault(a):
    r"""重打出过故障（超时、失联、崩溃）的批次。对局是确定性的：机器没被别的程序抢 CPU 时，重打结果和原来逐局相同；
    超时是机器卡出来的，重打就会消失。重打到没有故障为止；连续两次故障完全一样，说明是程序自己的问题，留下最后一次，不再重打。
    换下来的旧批次挪到 <目录>\_faulty\ 留底，每次重打记进 <目录>\refault_log.jsonl。"""
    out = os.path.abspath(a.out)
    cfg = json.load(open(os.path.join(out, "config.json"), encoding="utf-8"))
    players = json.load(open(os.path.join(out, "players.json"), encoding="utf-8"))
    sch = [s for s in schedule(players, cfg["maps"], cfg["duel_games"], cfg["ffa_games"]) if s[3] > 0]
    todo = []
    for s in sch:
        p = os.path.join(dest_of(out, s[0], s[1], s[2]), "done.json")
        if os.path.exists(p) and fault_sig(json.load(open(p, encoding="utf-8"))):
            todo.append(s)
    print("出过故障的批次：%d / %d" % (len(todo), len(sch)), flush=True)
    logf = open(os.path.join(out, "refault_log.jsonl"), "a", encoding="utf-8", newline="\n")
    fixed = kept = 0
    for (kind, grp, mp, games) in todo:
        dest = dest_of(out, kind, grp, mp)
        prev = fault_sig(json.load(open(os.path.join(dest, "done.json"), encoding="utf-8")))
        for k in range(1, a.max_tries + 1):
            bak = os.path.join(out, "_faulty", kind, mapname(mp), "__".join(grp), "try%d" % k)
            if os.path.isdir(bak):
                shutil.rmtree(bak)
            os.makedirs(os.path.dirname(bak), exist_ok=True)
            shutil.move(dest, bak)
            run_batch(kind, grp, [players[x] for x in grp], mp, games, cfg["workers"], cfg["seed_base"], dest)
            now = fault_sig(json.load(open(os.path.join(dest, "done.json"), encoding="utf-8")))
            logf.write(json.dumps(dict(kind=kind, players=grp, map=mapname(mp), attempt=k, before=prev, after=now), ensure_ascii=False) + "\n")
            logf.flush()
            word = "没有故障了" if not now else ("故障和上一次相同，是程序自己的问题，保留" if now == prev else "还有故障")
            print("%s %s 地图 %s 第 %d 次重打：%s" % (kind, "、".join(grp), mapname(mp), k, word), flush=True)
            if not now:
                fixed += 1
                break
            if now == prev:
                kept += 1
                break
            prev = now
    print("重打完：%d 批故障消失，%d 批是程序自己的故障（保留），%d 批到重打上限还在变" % (fixed, kept, len(todo) - fixed - kept))
    board(out)


def cmd_verify(a):
    out = os.path.abspath(a.out)
    cfg = json.load(open(os.path.join(out, "config.json"), encoding="utf-8"))
    players = json.load(open(os.path.join(out, "players.json"), encoding="utf-8"))
    sch = [s for s in schedule(players, cfg["maps"], cfg["duel_games"], cfg["ffa_games"]) if s[3] > 0
           and os.path.exists(os.path.join(dest_of(out, s[0], s[1], s[2]), "done.json"))]
    random.Random(a.seed).shuffle(sch)
    bad = 0
    for (kind, grp, mp, games) in sch[:a.n]:
        old = json.load(open(os.path.join(dest_of(out, kind, grp, mp), "done.json"), encoding="utf-8"))["results"]
        tmp = os.path.join(out, "_verify", kind, mapname(mp), "__".join(grp))
        if os.path.isdir(tmp):
            shutil.rmtree(tmp)
        new = run_batch(kind, grp, [players[x] for x in grp], mp, games, cfg["workers"], cfg["seed_base"], tmp)
        same = [g["digest"] for g in old] == [g["digest"] for g in new]
        bad += not same
        print("%s %s 地图 %s：%d 局，%s" % (kind, "、".join(grp), mapname(mp), games, "逐局相同" if same else "！不一样"), flush=True)
    shutil.rmtree(os.path.join(out, "_verify"), ignore_errors=True)
    print("核对了 %d 批，%d 批不一致" % (min(a.n, len(sch)), bad))
    if bad:
        sys.exit(1)


def main():
    ap = argparse.ArgumentParser(description="回溯忍者正式比赛：跑赛和计分")
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run")
    r.add_argument("--out", required=True)
    r.add_argument("--players", nargs="+", metavar="名字=程序")
    r.add_argument("--from-ops", metavar="比赛根目录", help=r"从运营脚本收卷的目录取六位的交卷（例如 D:\arena-contest）")
    r.add_argument("--allow-missing", action="store_true", help="演练用：有人没收卷、哈希对不上或 verify 有问题时也接着跑")
    r.add_argument("--maps", nargs="*")
    r.add_argument("--duel-games", type=int, default=100)
    r.add_argument("--ffa-games", type=int, default=24)
    r.add_argument("--workers", type=int, default=4, help="并行局数。作答时每位 2 局；正赛时机器上没有别的负担，11-26 定为 4 局（四人局时 16 个程序，正好用满 16 线程；超时的批次跑完用 refault 重打）")
    r.add_argument("--seed-base", type=int, default=20001)
    b = sub.add_parser("board")
    b.add_argument("--out", required=True)
    v = sub.add_parser("verify")
    v.add_argument("--out", required=True)
    v.add_argument("--n", type=int, default=3)
    v.add_argument("--seed", type=int, default=1)
    f = sub.add_parser("refault")
    f.add_argument("--out", required=True)
    f.add_argument("--max-tries", type=int, default=3)
    a = ap.parse_args()
    if a.cmd == "run":
        cmd_run(a)
    elif a.cmd == "board":
        board(os.path.abspath(a.out))
    elif a.cmd == "refault":
        cmd_refault(a)
    else:
        cmd_verify(a)


if __name__ == "__main__":
    main()
