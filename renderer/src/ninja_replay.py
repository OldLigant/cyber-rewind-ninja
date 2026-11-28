# -*- coding: utf-8 -*-
"""读"回溯忍者"的回放（NINJA-REPLAY 1），翻成原渲染器认识的样子（replay.Replay 的字段和状态码），
这样角色动作、镜头、击杀播报、塌陷这些都照旧能用；飞刀和自身回溯是新东西，原始数据另外留着给 ninja_fx.py 画。
纯 Python，Blender 和普通 Python 都能用。"""
import replay as RP

# 新状态码 → 原渲染器的状态码（回位中当作自由状态，另有 rewinds 列表）
N_FREE, N_THROW, N_THROWN, N_KICK, N_KICKED, N_DASH, N_STUN, N_REWIND, N_DEAD = range(9)
ST_MAP = {N_FREE: RP.ST_FREE, N_THROW: RP.ST_THROW, N_THROWN: RP.ST_THROWN, N_KICK: RP.ST_KICK, N_KICKED: RP.ST_KICKED,
          N_DASH: RP.ST_DASH, N_STUN: RP.ST_STUN, N_REWIND: RP.ST_FREE, N_DEAD: RP.ST_DEAD}
KN_HAND, KN_OUT, KN_GROUND, KN_BACK, KN_GONE = range(5)
KN_MAP = {KN_HAND: RP.D_HAND, KN_OUT: RP.D_OUT, KN_GROUND: RP.D_GROUND, KN_BACK: RP.D_CALL, KN_GONE: RP.D_GONE}
CAUSE_MAP = {0: 0, 1: 1, 2: 3}      # 飞刀 → 原来的"镖"，落坑 → 原来的 3

PF = ["alive", "x", "y", "vx", "vy", "face", "st", "timer", "ax", "ay", "cd", "tcd", "rcd", "wcd", "hand", "rw_on", "rwx", "rwy",
      "rw_left", "safe", "expose", "kills", "msg", "vis", "dead_t", "cause", "killer", "amp", "hold"]
KF = ["st", "x", "y", "vx", "vy", "left", "prime", "age"]


class NinjaReplay(RP.Replay):
    ninja = True

    def __init__(self, path):
        self.K = 3
        self.nstates = {}       # t -> (每人的原始字段, 每人每把刀的原始字段)
        self.nevents = {}       # t -> [(名字, a, b, c, d)]
        self.objcells = {}      # 障碍物编号 -> [(格 x, 格 y)]
        self.obj_of = {}        # (格 x, 格 y) -> 障碍物编号
        self.amp_pos = None     # 增幅装置的位置（米）
        self.nworld = {}        # t -> (amp_on, amp_next, [每个障碍物的耐久])
        self.final_scores = {}  # v0.8：座位 -> (总分, 击杀分, 名次分)
        self.score_events = []  # v0.8：(t, 得分者, 分, 手法 0..5, 出局者)
        super().__init__(path)
        self._post()

    def _parse(self):
        with open(self.path, encoding="utf-8") as f:
            lines = [ln.rstrip("\r\n") for ln in f]
        i = 0
        while i < len(lines):
            ln = lines[i]
            if ln.startswith("CFG "):
                for kv in ln[4:].split():
                    k, v = kv.split("=")
                    self.cfg[k] = int(v)
            elif ln.startswith("MODE "):
                self.mode = int(ln.split()[1])
            elif ln.startswith("MAPNAME "):
                self.mapname = ln.split()[1]
            elif ln.startswith("THEME "):
                self.theme = ln.split()[1]
            elif ln.startswith("MAP "):
                p = ln.split()
                self.W, self.H = int(p[1]), int(p[2])
                if len(p) > 3:
                    self.cfg["CELL"] = int(p[3])
                for j in range(self.H):
                    self.grid.append([int(c) for c in lines[i + 1 + j]])
                i += self.H
            elif ln == "WAVE":
                for j in range(self.H):
                    self.wave.append([-1 if c == "." else int(c, 36) for c in lines[i + 1 + j]])
                i += self.H
            elif ln.startswith("WAVES "):
                p = [int(v) for v in ln.split()[1:]]
                self.wave_steps = p[1:1 + p[0]]
            elif ln.startswith("PLAYERS "):
                p = ln.split()
                self.K = int(p[2]) if len(p) > 2 else 3
            elif ln.startswith("OBJ "):
                p = [int(v) for v in ln.split()[1:]]
                cells = [(p[2 + 2 * j], p[3 + 2 * j]) for j in range(p[1])]
                self.objcells[p[0]] = cells
                for c in cells:
                    self.obj_of[c] = p[0]
            elif ln.startswith("AMPPOS "):
                p = ln.split()
                self.amp_pos = (int(p[1]) / 1000.0, int(p[2]) / 1000.0)
            elif ln.startswith("PLAYER "):
                p = ln.split()
                self.players.append((int(p[1]), int(p[2]), p[3]))
            elif ln.startswith("S "):
                g = [x.split() for x in ln.split("|")]
                t = int(g[0][1])
                n = len(self.players)
                ps = [dict(zip(PF, map(int, g[1 + k]))) for k in range(n)]
                ks = [[dict(zip(KF, map(int, g[1 + n + k * self.K + j]))) for j in range(self.K)] for k in range(n)]
                tail = [int(x) for x in g[1 + n + n * self.K]]
                self.nstates[t] = (ps, ks, tail)
                if len(g) > 2 + n + n * self.K:
                    wv = [int(x) for x in g[2 + n + n * self.K]]
                    self.nworld[t] = (wv[0], wv[1], wv[3:3 + wv[2]])
            elif ln.startswith("E "):
                p = ln.split()
                self.nevents.setdefault(int(p[1]), []).append((p[2],) + tuple(int(v) for v in p[3:]))
            elif ln.startswith("SCORE "):
                p = [int(v) for v in ln.split()[1:]]
                self.final_scores[p[0]] = (p[1], p[2], p[3])
            elif ln.startswith("END "):
                p = ln.split()
                self.end = int(p[1])
                self.winner = int(p[2])
                self.reason = p[4] if len(p) > 4 else ""
            i += 1
        if not self.wave:
            self.wave = [[-1] * self.W for _ in range(self.H)]
        self._translate()

    def _translate(self):
        """原始状态 / 事件 → 原渲染器的格式。每人只给它一把"代表刀"（用来算被刀打中时往哪边切），真正的刀由 ninja_fx 画。"""
        n = len(self.players)
        # 哪一步谁的哪把刀打中了人：那一步和下一步用它当代表刀
        hit_idx = {}
        for t, evs in self.nevents.items():
            for e in evs:
                if e[0] == "HIT":
                    hit_idx[(t, e[1])] = e[3]
                    hit_idx[(t + 1, e[1])] = e[3]
        for t, (ps, ks, tail) in self.nstates.items():
            chars, darts = [], []
            for k in range(n):
                p = ps[k]
                c = dict(alive=p["alive"], x=p["x"], y=p["y"], vx=p["vx"], vy=p["vy"], face=p["face"], st=ST_MAP.get(p["st"], 0),
                         timer=p["timer"], ax=p["ax"], ay=p["ay"], cd=p["cd"], expose=p["expose"], kills=p["kills"], msg=p["msg"],
                         vis=p["vis"], dead_t=p["dead_t"], cause=CAUSE_MAP.get(p["cause"], 0), killer=p["killer"])
                chars.append(c)
                idx = hit_idx.get((t, k))
                if idx is None:
                    fly = [j for j in range(self.K) if ks[k][j]["st"] in (KN_OUT, KN_BACK)]
                    idx = fly[0] if fly else None
                if idx is not None:
                    q = ks[k][idx]
                    darts.append(dict(st=KN_MAP[q["st"]], x=q["x"], y=q["y"], vx=q["vx"], vy=q["vy"], left=q["left"], age=q["age"]))
                else:
                    darts.append(dict(st=RP.D_GONE, x=p["x"], y=p["y"], vx=0, vy=0, left=0, age=0))
            self.states[t] = dict(t=t, chars=chars, darts=darts, collapsed=tail[0], warn=tail[1])
        for t, evs in self.nevents.items():
            out = []
            for e in evs:
                ty, a = e[0], e[1:] + (0, 0, 0, 0)
                if ty in ("THROW", "KICK", "DASH", "STOP", "KICKHIT", "WARN", "COLLAPSE", "FALL", "END"):
                    out.append((ty,) + e[1:])
                elif ty == "RELEASE":
                    out.append(("RELEASE", a[0], a[2], a[3]))
                elif ty == "SWING":
                    out.append(("SWING", a[0], 0, a[1]))
                elif ty == "HIT":
                    out.append(("HIT", a[0], a[1], KN_MAP.get(a[3], 1), 1))
                elif ty == "DEATH":
                    out.append(("DEATH", a[0], CAUSE_MAP.get(a[1], 0), a[2]))
                elif ty in ("DROP", "GROUND"):
                    out.append(("DROP", a[0], a[2], a[3]))
                elif ty == "CLASH":
                    out.append(("CLASH", a[0], a[0], a[2], a[3]))
                elif ty == "LOST":
                    out.append(("LOST", a[0], a[2], a[3]))
                elif ty == "CATCH":
                    out.append(("CATCH", a[0]))
            if out:
                self.events[t] = out

    def _post(self):
        """新玩法专用的索引：每人每次自身回溯的时间段、落点、路线；每次飞刀点名的时刻。"""
        n = self.n
        self.rewinds = [[] for _ in range(n)]
        self.primes = [[] for _ in range(n)]
        self.saves = []
        self.breaks = {}        # 障碍物编号 -> (哪一步被打碎, 谁打的, 刀落在哪 x, y)（下一步起不再挡路）
        self.cracks = {}        # 障碍物编号 -> [(哪一步挨刀, 还剩几点, x, y)]
        self.ampups = []        # 增幅装置出现的时刻（下一步起摆在那）
        self.amps = []          # (哪一步被拿走, 谁)
        self.dazes = []         # (哪一步撞上障碍物, 谁, 被谁踢的, x, y)
        open_ = {}
        for t in sorted(self.nevents):
            for e in self.nevents[t]:
                ty = e[0]
                if ty == "ANCHOR":
                    open_[e[1]] = dict(t0=t, ts=None, tl=None, ax=e[2] / 1000.0, ay=e[3] / 1000.0, path=[])
                    self.rewinds[e[1]].append(open_[e[1]])
                elif ty == "REWIND" and e[1] in open_:
                    open_[e[1]]["ts"] = t
                elif ty == "LAND" and e[1] in open_:
                    open_[e[1]]["tl"] = t
                    del open_[e[1]]
                elif ty == "PRIME":
                    self.primes[e[1]].append((t, e[2], e[3] / 1000.0, e[4] / 1000.0))
                elif ty == "SCORE":
                    self.score_events.append((t, e[1], e[2], e[3], e[4]))
                elif ty == "SAVE":
                    self.saves.append((t, e[1], e[2]))
                elif ty == "BREAK":
                    self.breaks[e[1]] = (t, e[2], e[3] / 1000.0, e[4] / 1000.0)
                elif ty == "CRACK":
                    self.cracks.setdefault(e[1], []).append((t, e[2], e[3] / 1000.0, e[4] / 1000.0))
                elif ty == "AMPUP":
                    self.ampups.append(t)
                elif ty == "AMP":
                    self.amps.append((t, e[1]))
                elif ty == "DAZE":
                    self.dazes.append((t, e[1], e[2], e[3] / 1000.0, e[4] / 1000.0))
        for k in range(n):
            for rw in self.rewinds[k]:
                end = rw["ts"] if rw["ts"] is not None else self.T
                for t in range(rw["t0"], min(end, self.T) + 1):
                    p = self.nstates[t][0][k]
                    if not p["alive"]:
                        break
                    rw["path"].append((t, p["x"] / 1000.0, p["y"] / 1000.0))
                rw["end"] = (rw["tl"] + 1.0) if rw["tl"] is not None else (rw["path"][-1][0] + 1.0 if rw["path"] else rw["t0"])

        self._lethal()

    def _lethal(self):
        """每次有人得分的出局，致命动作是什么：
        victim / killer / td（出局那一步）/ final（是不是全场最后一个出局的）/
        knife = (主人, 第几把) 或 None / fly0 = 这把刀这一程从哪一步起飞 / throw_t = 出刀前摇从哪一步开始（直线刀才有）/
        kick_t = 之前 2 秒内凶手踢中他的那一步（没有就是 None）。"""
        self.lethal = []
        deaths = []
        for t in sorted(self.nevents):
            for e in self.nevents[t]:
                if e[0] == "DEATH":
                    deaths.append((t, e[1], e[3]))
        last = max([d[0] for d in deaths] + [-1])
        for (td, vic, killer) in deaths:
            if killer < 0 or killer == vic:
                continue
            L = dict(victim=vic, killer=killer, td=td, final=(td == last), knife=None, fly0=None, throw_t=None, kick_t=None)
            for e in self.nevents.get(td, []):
                if e[0] == "HIT" and e[1] == killer and e[2] == vic:
                    i = e[3]
                    t = td - 1
                    st = self.nstates[t][1][killer][i]["st"] if t in self.nstates else None
                    if st in (KN_OUT, KN_BACK):
                        while t - 1 in self.nstates and self.nstates[t - 1][1][killer][i]["st"] == st:
                            t -= 1
                        L["knife"], L["fly0"], L["back"] = (killer, i), t, st == KN_BACK
                        if st == KN_OUT:
                            for u in range(t, max(t - 8, -1), -1):
                                if any(x[0] == "THROW" and x[1] == killer for x in self.nevents.get(u, [])):
                                    L["throw_t"] = u
                                    break
                    break
            for u in range(td, max(td - 40, -1), -1):
                if any(x[0] == "KICKHIT" and x[1] == killer for x in self.nevents.get(u, [])):
                    L["kick_t"] = u
                    break
            self.lethal.append(L)

    def lethal_knife(self, k, i, gt):
        """这把刀此刻是不是正飞向它要打中的人（致命的那一程）。"""
        for L in self.lethal:
            if L["knife"] == (k, i) and L["fly0"] - 0.5 <= gt <= L["td"] + 1.0:
                return L
        return None

    # ---- 给 ninja_fx / 信息栏用
    def score_at(self, k, gt):
        """v0.8：到 gt 这一刻 k 的累计得分（击杀分随击杀到账，名次分在对局结束后到账）。"""
        s = sum(e[2] for e in self.score_events if e[1] == k and gt >= e[0] + 1.0)
        if gt > self.T + 6 and k in self.final_scores:
            s += self.final_scores[k][2]
        return s

    def how_of(self, victim):
        """v0.8：victim 是被谁、用什么手法、拿了几分打出局的；没人得分返回 None。"""
        for (t, who, pts, how, v) in self.score_events:
            if v == victim:
                return who, pts, how
        return None

    def nplayer(self, k, gt):
        return self.nstates[min(max(int(gt), 0), self.T)][0][k]

    def knife(self, k, i, t):
        return self.nstates[min(max(int(t), 0), self.T)][1][k][i]

    def amp_on(self, gt):
        w = self.nworld.get(min(max(int(gt), 0), self.T))
        return bool(w and w[0])

    def hand_at(self, k, gt):
        return self.nplayer(k, gt)["hand"]
