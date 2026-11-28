# -*- coding: utf-8 -*-
"""回溯忍者的 3D 层（Blender 里跑）：每人几把飞刀（飞出、插在地上、被点名、飞回带重影），
自身回溯的落点残影和倒计时环、回位时的一串角色重影。角色本体的动作仍由原来的 pose.py / chars_voxel.py 负责。
所有东西都是游戏时间 gt 的纯函数（可以单独渲任意一帧）。"""
import math
import os

import bpy
import numpy as np

import env as ENV
import props as PR
import scene_lib as SL
from geom import MeshBuilder
from scene_lib import hexc

KN_HAND, KN_OUT, KN_GROUND, KN_BACK, KN_GONE = range(5)
FLY_Z = 0.62
GHOSTS = 4          # 回位时角色身后留几个重影
GOLD = (1.0, 0.76, 0.24)
AMBER = (1.0, 0.6, 0.22)
KGHOSTS = 4         # 飞回的刀身后留几个重影
KILLCAM = os.environ.get("DART_KILLCAM", "1") != "0"
ROUTE_N = 33        # 召回路线的带子分几段
ROUTE = os.environ.get("DART_ROUTE", "1") != "0"         # 召回刀的路线画不画
CYAN = (0.55, 0.95, 1.0)


def clamp(x, a=0.0, b=1.0):
    return a if x < a else (b if x > b else x)


def _knife_mesh(color_hex, ghost=False):
    """一把苦无：刀尖朝 +X，平放。ghost=True 给重影用（整把一个颜色，材质是透明发光）。"""
    C = PR.C
    mb = MeshBuilder()
    col = np.array(hexc(color_hex))
    steel, dark, edge = C("#E8EEF4"), C("#2A2F37"), C(color_hex, 1.25)
    if ghost:
        steel = dark = edge = np.array([1.0, 1.0, 1.0, 1.0])
    g = PR.M_SOLID if ghost else PR.M_GLOW
    PR.box(mb, 0.02, 0.30, -0.055, 0.055, -0.016, 0.016, steel)                       # 刀身
    for z in (-0.016, 0.016):                                                         # 刀尖：上下两个三角片 + 两条侧边
        PR.tri(mb, [(0.30, -0.055, z), (0.47, 0.0, 0.0), (0.30, 0.055, z)] if z > 0 else [(0.30, 0.055, z), (0.47, 0.0, 0.0), (0.30, -0.055, z)],
               steel)
    PR.quad(mb, [(0.30, -0.055, -0.016), (0.47, 0.0, 0.0), (0.47, 0.0, 0.0), (0.30, -0.055, 0.016)], steel)
    PR.quad(mb, [(0.30, 0.055, 0.016), (0.47, 0.0, 0.0), (0.47, 0.0, 0.0), (0.30, 0.055, -0.016)], steel)
    PR.box(mb, 0.04, 0.34, -0.014, 0.014, 0.016, 0.024, edge, mat=g)                  # 刀脊上一道主人颜色的光
    PR.box(mb, 0.04, 0.34, -0.014, 0.014, -0.024, -0.016, edge, mat=g)
    PR.box(mb, -0.20, 0.02, -0.024, 0.024, -0.02, 0.02, dark)                         # 缠绳的柄
    for (y0, y1) in ((-0.062, -0.03), (0.03, 0.062)):                                 # 柄尾的环（方的）
        PR.box(mb, -0.32, -0.20, y0, y1, -0.014, 0.014, edge, mat=g)
    PR.box(mb, -0.32, -0.29, -0.062, 0.062, -0.014, 0.014, edge, mat=g)
    PR.box(mb, -0.23, -0.20, -0.062, 0.062, -0.014, 0.014, edge, mat=g)
    if ghost:
        for c in mb.C:
            c[:, :3] = col[:3] * 0.5 + np.array(CYAN) * 0.5
    return mb


class NinjaLayer:
    def __init__(self, rp, stage, ribbon_cls):
        self.rp = rp
        self.stage = stage
        self.fx = stage.fx
        self.anim = stage.anim
        coll = self.coll = ENV.new_coll("ninja")
        n, K = rp.n, rp.K
        self.cols = stage.colors                       # 每个座位的主色（#RRGGBB）
        self.lin = [hexc(c)[:3] for c in self.cols]
        gmat = SL.mat_emit_alpha("M_ninja_ghost", strength=0.95)
        cgmat = SL.mat_emit_alpha("M_ninja_cghost", strength=1.05)     # 角色重影：用角色自己的配色；亮度别太高，不然辉光一糊就成一团
        cgmat.use_backface_culling = True                              # 只画朝外的面：里外两层叠在一起颜色会糊
        crmat = SL.mat_emit_alpha("M_ninja_cghost_rim", strength=1.2)  # 重影外面一层淡淡的主色光晕（反向外壳）
        crmat.use_backface_culling = True
        self.knives, self.kghost, self.trails = [], [], []
        for k in range(n):
            row, grow, trow = [], [], []
            base = _knife_mesh(self.cols[k]).build("knife_%d_0" % k, PR.mats(), coll)
            gbase = _knife_mesh(self.cols[k], ghost=True).build("kghost_%d_0_0" % k, [gmat], coll)
            for i in range(K):
                ob = base if i == 0 else bpy.data.objects.new("knife_%d_%d" % (k, i), base.data)
                if i:
                    coll.objects.link(ob)
                ob.rotation_mode = 'XYZ'
                row.append(ob)
                gs = []
                for j in range(KGHOSTS):
                    g = gbase if (i == 0 and j == 0) else bpy.data.objects.new("kghost_%d_%d_%d" % (k, i, j), gbase.data)
                    if not (i == 0 and j == 0):
                        coll.objects.link(g)
                    g.hide_render = True
                    gs.append(g)
                grow.append(gs)
                trow.append(ribbon_cls("ktrail_%d_%d" % (k, i), coll, n=13))
            self.knives.append(row)
            self.kghost.append(grow)
            self.trails.append(trow)
        self.routes = [[ribbon_cls("kroute_%d_%d" % (k, i), coll, n=ROUTE_N) for i in range(K)] for k in range(n)]    # 召回刀的路线
        # 角色的剪影重影：每人 1 个落点残影 + GHOSTS 个回位重影，共用一份网格
        self.cghost = []
        for k in range(n):
            rig = stage.rigs[k]
            obs = []
            model = getattr(rig, "model", None)
            if model is not None:
                import voxkit as VK
                mb = MeshBuilder()
                main = np.array(self.lin[k], dtype=float)                # 角色主色
                for nm, part in model.parts.items():
                    if nm in ("face_tight", "face_happy"):
                        continue
                    d = part.mesh(outline_w=0.024)
                    if not len(d["V"]):
                        continue
                    piv = np.array(part.pivot) * VK.U
                    Cc = d["C"].copy()
                    rgb = Cc[:, :3]
                    grey = rgb.mean(axis=1, keepdims=True)
                    rgb = np.clip(grey + (rgb - grey) * 1.7, 0.0, 1.0)   # 自己的配色，饱和度提上去（半透明发光会把颜色冲淡）
                    Cc[:, :3] = rgb * 0.86 + main * 0.14
                    mb.add(d["V"] + piv, d["F"], 0, vcolors=Cc, smooth=False)
                    if "OV" in d and len(d["OV"]):
                        oc = np.ones((len(d["OV"]), 4))
                        oc[:, :3] = main
                        oc[:, 3] = 0.3       # 淡：只当光晕，别把身上的颜色盖掉
                        mb.add(d["OV"] + piv, d["OF"], 1, vcolors=oc, smooth=False)
                first = mb.build("cghost_%d_0" % k, [cgmat, crmat], coll)
                for j in range(GHOSTS + 1):
                    ob = first if j == 0 else bpy.data.objects.new("cghost_%d_%d" % (k, j), first.data)
                    if j:
                        coll.objects.link(ob)
                    ob.hide_render = True
                    obs.append(ob)
            self.cghost.append(obs)
        # 每把刀每一步"最近一次飞行的方向"（插在地上时刀身朝哪）
        self.kdir = [[{} for _ in range(K)] for _ in range(n)]
        for k in range(n):
            for i in range(K):
                last = (1.0, 0.0)
                for t in range(rp.T + 1):
                    q = rp.knife(k, i, t)
                    if q["st"] == KN_OUT and (q["vx"] or q["vy"]):
                        L = math.hypot(q["vx"], q["vy"])
                        last = (q["vx"] / L, q["vy"] / L)
                    elif q["st"] == KN_BACK and t > 0:
                        p = rp.knife(k, i, t - 1)
                        dx, dy = q["x"] - p["x"], q["y"] - p["y"]
                        if dx or dy:
                            L = math.hypot(dx, dy)
                            last = (dx / L, dy / L)
                    self.kdir[k][i][t] = last
        self._init_walls()
        self._init_amp()

    # ------------------------------------------------------------ 飞刀
    def knife_state(self, k, i, gt):
        """返回 None（不画）或 dict(x, y, z, yaw, pitch, roll, scale, st, glow)。坐标是地图坐标（米）。"""
        rp = self.rp
        if gt < 0:
            return None
        t = min(int(gt), rp.T)
        a = gt - t if t < rp.T else 0.0
        q0, q1 = rp.knife(k, i, t), rp.knife(k, i, min(t + 1, rp.T))
        st = q0["st"]
        if st in (KN_HAND, KN_GONE):
            return None
        x0, y0, x1, y1 = q0["x"] / 1000.0, q0["y"] / 1000.0, q1["x"] / 1000.0, q1["y"] / 1000.0
        dx, dy = self.kdir[k][i].get(min(t + 1, rp.T), (1.0, 0.0)) if st != KN_GROUND else self.kdir[k][i].get(t, (1.0, 0.0))
        yaw = math.atan2(-dy, dx)
        if st in (KN_OUT, KN_BACK):
            z, sc, pitch = FLY_Z, 1.0, 0.0
            if q1["st"] == KN_HAND:                      # 这一步被接住：飞进手里
                ox, oy = rp.char_pos(k, t + 1.0)
                x1, y1 = ox, oy
                z = FLY_Z + (0.5 - FLY_Z) * a
                sc = 1 - 0.6 * a
            elif q1["st"] == KN_GROUND:                  # 这一步落地：扎下去
                z = FLY_Z + (0.2 - FLY_Z) * a
                pitch = math.radians(55) * a
            elif q1["st"] == KN_GONE:
                sc = 1 - a
            return dict(x=x0 + (x1 - x0) * a, y=y0 + (y1 - y0) * a, z=z, yaw=yaw, pitch=pitch,
                        roll=gt * 1.9 if st == KN_OUT else gt * 3.2, scale=sc, st=st, glow=1.0 if st == KN_BACK else 0.0, prime=0.0)
        # 插在地上（或者悬在虚空里）
        cell, wv = rp.cell_at(x0, y0)
        on_ground = cell != 2 and not (wv >= 0 and rp.wave_steps[wv] <= gt)
        z, pitch, roll = (0.2, math.radians(55), 0.0) if on_ground else (-0.35 + 0.05 * math.sin(gt * 0.5 + k + i), math.radians(90), gt * 0.15)
        pr = 0.0
        if q0["prime"] > 0:                              # 被点名：抖动着拔起来，刀尖转向主人
            total = float(rp.cfg.get("RECALL_DELAY", 10))
            pr = clamp(1 - (q0["prime"] - a) / max(1.0, total))
            ox, oy = rp.char_pos(k, gt)
            tyaw = math.atan2(-(oy - y0), ox - x0)
            z += (FLY_Z - z) * pr * pr + 0.02 * math.sin(gt * 4.0)
            pitch *= (1 - pr)
            dyaw = (tyaw - yaw + math.pi) % (2 * math.pi) - math.pi
            yaw += dyaw * pr
            roll = 0.3 * math.sin(gt * 5.0) * (1 - pr)
        if q1["st"] == KN_BACK:
            x0, y0 = x0 + (x1 - x0) * a, y0 + (y1 - y0) * a
        return dict(x=x0, y=y0, z=z, yaw=yaw, pitch=pitch, roll=roll, scale=(1.3 - 0.3 * pr) if on_ground or pr > 0 else 0.8, st=st,
                    glow=pr, prime=pr, void=not on_ground)

    def _place_knife(self, ob, d, alpha=None):
        ob.hide_render = False
        ob.location = (d["x"], -d["y"], d["z"])
        ob.rotation_euler = (d["roll"], d["pitch"], d["yaw"])
        s = d["scale"] * 1.9
        ob.scale = (s, s, s)
        if alpha is not None:
            ob.color = (1.0, 1.0, 1.0, alpha)

    def update(self, gt):
        rp, fx = self.rp, self.fx
        n, K = rp.n, rp.K
        for k in range(n):
            col = self.lin[k]
            for i in range(K):
                ob = self.knives[k][i]
                d = self.knife_state(k, i, gt)
                gs = self.kghost[k][i]
                if d is None:
                    ob.hide_render = True
                    for g in gs:
                        g.hide_render = True
                    self.trails[k][i].update([], col, None)
                    continue
                self._place_knife(ob, d)
                # 拖尾：飞出去是主人颜色的细带，飞回是青白色的
                pts = []
                if d["st"] in (KN_OUT, KN_BACK):
                    for j in range(13):
                        tt = gt - j * 0.4
                        e = self.knife_state(k, i, tt) if tt >= 0 else None
                        if e is None or e["st"] != d["st"]:
                            break
                        pts.append((e["x"], e["y"], e["z"], e["st"]))
                back = d["st"] == KN_BACK
                tc = tuple(c * 0.4 + w * 0.6 for c, w in zip(col, CYAN)) if back else col
                hot = KILLCAM and pts and hasattr(rp, "lethal_knife") and rp.lethal_knife(k, i, gt) is not None
                if hot:                                  # 致命的那一程：拖尾加粗加亮，刀头一团光，慢放时一眼找得到
                    tc = tuple(c * 0.7 + 0.3 for c in col)
                    self.trails[k][i].update(pts, tc, (lambda j, t, st: (0.30 * (1 - t) ** 0.6, 1.0 * (1 - t) ** 0.9, 0.85)))
                    fx.put(fx.disc, d["x"], d["y"], d["z"], 0.42 + 0.06 * math.sin(gt * 9.0), tc, 0.55, flat=False)
                    fx.put(fx.disc, d["x"], d["y"], d["z"], 0.2, (1.0, 1.0, 1.0), 0.9, flat=False)
                else:
                    self.trails[k][i].update(pts, tc, (lambda j, t, st, back=back: (0.11 * (1 - t) ** 0.7, (0.75 if back else 0.9) * (1 - t) ** 1.2,
                                                                                0.75 if back else 0.5)))
                # 飞回的刀：身后几个虚化的重影
                for j, g in enumerate(gs):
                    e = self.knife_state(k, i, gt - 0.55 * (j + 1)) if back else None
                    if e is None or e["st"] != KN_BACK:
                        g.hide_render = True
                        continue
                    self._place_knife(g, e, alpha=0.5 * (1 - (j + 1) / (KGHOSTS + 1.5)))
                # 被点名：地上一圈往里收的光环；起飞前的一瞬间闪一下
                if d.get("prime", 0.0) > 0:
                    pr = d["prime"]
                    fx.put(fx.ring, d["x"], d["y"], 0.03 if not d.get("void") else d["z"], 0.75 - 0.4 * pr, CYAN, 0.35 + 0.5 * pr)
                    fx.put(fx.disc, d["x"], d["y"], d["z"], 0.16 + 0.1 * math.sin(gt * 3.0) ** 2, CYAN, 0.5 * pr, flat=False)
                elif d.get("void"):                      # 悬在虚空里的刀：一点微光
                    fx.put(fx.disc, d["x"], d["y"], d["z"], 0.2, col, 0.35 + 0.15 * math.sin(gt * 0.7 + i), flat=False)
                elif d["st"] == KN_GROUND:               # 插在地上的刀：脚下一小圈主人颜色的光，远了也找得到
                    fx.put(fx.ring, d["x"], d["y"], 0.03, 0.3, col, 0.5)
        self._update_rewinds(gt)
        self._update_walls(gt)
        self._update_amp(gt)
        self._update_daze(gt)
        self._update_routes(gt)
        self._update_hits(gt)

    # ------------------------------------------------------------ 自身回溯
    def _ghost_at(self, ob, k, x, y, heading, alpha, z=0.0, scale=1.0):
        rig = self.stage.rigs[k]
        s = getattr(rig, "scale", 1.0) * scale
        ob.hide_render = False
        ob.location = (x, -y, z)
        ob.rotation_euler = (0.0, 0.0, math.radians(90.0 - heading))
        ob.scale = (s, s, s)
        ob.color = (1.0, 1.0, 1.0, alpha)

    def _update_rewinds(self, gt):
        rp, fx = self.rp, self.fx
        for k in range(rp.n):
            obs = self.cghost[k]
            if not obs:
                continue
            for ob in obs:
                ob.hide_render = True
            if k in getattr(self.stage, "pov_hidden", ()):
                continue
            dth = rp.deaths.get(k)
            if dth is not None and gt >= dth[0] + 1.0:
                continue
            col = self.lin[k]
            hot = tuple(c * 0.55 + 0.45 for c in col)                    # 角色主色提亮：回位的光环用它，不再统一用青色
            back = float(rp.cfg.get("REWIND_BACK", 0))
            if back > 0 and 0 <= gt <= rp.T:                             # v0.8：回溯可用时，3 秒前的位置上一个很淡的影子
                P = rp.nplayer(k, gt)
                if P["alive"] and P["wcd"] == 0 and P["st"] != 7:
                    tb = max(0.0, gt - back)
                    sx, sy = rp.char_pos(k, tb)
                    cx, cy = rp.char_pos(k, gt)
                    near = clamp((math.hypot(sx - cx, sy - cy) - 1.2) / 1.0)   # 离本人太近就不画，免得叠在一起
                    if near > 0.02:
                        self._ghost_at(obs[0], k, sx, sy, self.anim.heading(k, tb), 0.2 * near)
                        fx.put(fx.ring, sx, sy, 0.035, 0.42, col, 0.35 * near)
            for rw in rp.rewinds[k]:
                t0, ts, tl, end = rw["t0"], rw["ts"], rw["tl"], rw["end"]
                if not (t0 + 0.5 <= gt < end + 3.0):
                    continue
                ax, ay = rw["ax"], rw["ay"]
                total = float(rp.cfg.get("REWIND_T", 60))
                going = ts is not None and gt >= ts
                # 落点残影：站在落点的半透明剪影，越临近回位越实；脚下一圈倒计时环（往里收）
                if gt < end:
                    prog = clamp((gt - t0) / total)
                    head = self.anim.heading(k, t0 + 0.5)
                    al = (0.30 + 0.22 * prog + 0.05 * math.sin(gt * 0.6)) if not going else 0.6
                    self._ghost_at(obs[0], k, ax, ay, head, al)
                    r = 1.25 - 0.75 * prog if not going else 0.5
                    fx.put(fx.ring, ax, ay, 0.035, r, col, 0.55 + 0.3 * prog)
                    rmin = float(rp.cfg.get("REWIND_MIN", 0))
                    if rmin > 0 and not going and gt - t0 >= rmin:     # 挂满了、可以主动回位：外面多一圈呼吸的亮环，人脚下也亮一圈
                        pulse = 0.45 + 0.4 * math.sin(gt * 1.3) ** 2
                        fx.put(fx.ring, ax, ay, 0.045, r + 0.16, hot, pulse)
                        px, py = rp.char_pos(k, gt)
                        fx.put(fx.ring, px, py, 0.05, 0.66, hot, pulse * 0.8)
                    if prog > 0.8 and not going:                       # 最后 0.6 秒：闪
                        fx.put(fx.ring, ax, ay, 0.04, r * 0.7, hot, 0.6 * (0.5 + 0.5 * math.sin(gt * 3.0)))
                if going:
                    te = tl + 1.0 if tl is not None else gt
                    if gt < te:
                        # 回位中：身后（也就是刚经过的路线上）一串逐渐变淡的重影
                        # （按路程取：每隔 0.95 米放一个；原地打转的那段路不会叠成一团）
                        lx, ly = rp.char_pos(k, gt)
                        j, tt = 0, gt
                        while j < GHOSTS:
                            tt -= 0.12
                            if tt < ts:
                                break
                            x, y = rp.char_pos(k, tt)
                            if math.hypot(x - lx, y - ly) < 0.95:
                                continue
                            j += 1
                            lx, ly = x, y
                            self._ghost_at(obs[j], k, x, y, self.anim.heading(k, tt), 0.8 * (1 - j / (GHOSTS + 1.2)))
                        x, y = rp.char_pos(k, gt)
                        fx.put(fx.ring, x, y, 0.05, 0.62, hot, 0.7)
                    else:
                        # 落地：一圈往外扩的光环；无敌时间里脚下留一圈青色
                        u = gt - te
                        fx.put(fx.ring, ax, ay, 0.04, 0.5 + 0.22 * u, hot, clamp(1 - u / 6.0) * 0.9)
                        safe = float(rp.cfg.get("REWIND_SAFE", 6))
                        if u < safe:
                            x, y = rp.char_pos(k, gt)
                            fx.put(fx.ring, x, y, 0.05, 0.6, hot, 0.75 * (0.6 + 0.4 * math.sin(gt * 3.5)))

    # ------------------------------------------------------------ 场景破坏：障碍物挨刀、碎掉
    def _init_walls(self):
        rp = self.rp
        self.walls = []
        if not getattr(rp, "objcells", None):
            return
        C = PR.C
        cs = rp.cell
        protos = []
        for hx in ("#7C8690", "#333A43", "#9A5A3C", "#AAB3BB"):
            mb = MeshBuilder()
            col = C(hx)
            PR.box(mb, -0.5, 0.5, -0.5, 0.5, -0.5, 0.5, col, top=C(hx, 1.15))
            PR.quad(mb, [(-0.5, 0.5, -0.5), (0.5, 0.5, -0.5), (0.5, -0.5, -0.5), (-0.5, -0.5, -0.5)], C(hx, 0.8))
            ob = mb.build("chunk_proto_" + hx[1:], PR.mats(), self.coll)
            ob.hide_render = True
            protos.append(ob.data)
        groups = {}
        for w in getattr(self.stage.env, "wallobs", []):
            oid = rp.obj_of.get((w["rect"][0], w["rect"][1]))
            if oid is not None:
                groups.setdefault(oid, []).extend(w["obs"])
        rng = np.random.default_rng(77)
        for oid in sorted(groups):
            cells = rp.objcells[oid]
            xs, ys = [c[0] for c in cells], [c[1] for c in cells]
            cx, cy = (min(xs) + max(xs) + 1) * cs / 2, (min(ys) + max(ys) + 1) * cs / 2
            hw, hh = (max(xs) - min(xs) + 1) * cs / 2, (max(ys) - min(ys) + 1) * cs / 2
            obs = groups[oid]
            chunks = []
            for j in range(9 + 2 * len(cells)):
                ob = bpy.data.objects.new("chunk_%d_%d" % (oid, j), protos[j % len(protos)])
                self.coll.objects.link(ob)
                ob.hide_render = True
                ob.rotation_mode = 'XYZ'
                sx, sy = cx + rng.uniform(-hw, hw) * 0.8, cy + rng.uniform(-hh, hh) * 0.8
                ang = math.atan2(sy - cy, sx - cx) + rng.uniform(-0.7, 0.7)
                sp = rng.uniform(0.025, 0.105)
                z0, vz = rng.uniform(0.25, 1.25), rng.uniform(0.07, 0.22)
                s = rng.uniform(0.1, 0.27)
                size = (s * rng.uniform(0.7, 1.3), s * rng.uniform(0.7, 1.3), s * rng.uniform(0.35, 0.8))
                rest = size[2] / 2
                g = 0.0122
                ul = (vz + math.sqrt(vz * vz + 4 * g * (z0 - rest))) / (2 * g)
                lx, ly = sx + math.cos(ang) * sp * ul, sy + math.sin(ang) * sp * ul
                cell = rp.cell_at(lx, ly)[0] if (0 <= lx < rp.Wm and 0 <= ly < rp.Hm) else 2
                chunks.append(dict(ob=ob, x=sx, y=sy, z0=z0, vx=math.cos(ang) * sp, vy=math.sin(ang) * sp, vz=vz, size=size, ul=ul, rest=rest,
                                   fall=(cell == 2), spin=(rng.uniform(-0.5, 0.5), rng.uniform(-0.5, 0.5), rng.uniform(-0.4, 0.4)),
                                   yaw=rng.uniform(0, 6.28)))
            mb = MeshBuilder()
            PR.box(mb, cx - hw * 0.96, cx + hw * 0.96, -(cy + hh * 0.96), -(cy - hh * 0.96), 0.004, 0.016, C("#1C2025"), top=C("#23282E"))
            for j in range(5):                                             # 断掉的底座螺栓、烧黑的板
                px, py = cx + rng.uniform(-hw, hw) * 0.8, cy + rng.uniform(-hh, hh) * 0.8
                r = rng.uniform(0.05, 0.12)
                PR.box(mb, px - r, px + r, -py - r, -py + r, 0.016, 0.03 + rng.uniform(0.0, 0.05), C("#2A2F37"), top=C("#3A4049"),
                       rz=rng.uniform(0, 1.5))
            scorch = mb.build("scorch_%d" % oid, PR.mats(), self.coll)
            scorch.hide_render = True
            self.walls.append(dict(id=oid, obs=obs, base=[tuple(o.location) for o in obs], cx=cx, cy=cy, hw=hw, hh=hh, chunks=chunks,
                                   scorch=scorch))

    def _update_walls(self, gt):
        rp, fx = self.rp, self.fx
        WHITE = (1.0, 1.0, 1.0)
        for w in self.walls:
            oid = w["id"]
            br = rp.breaks.get(oid)
            u = gt - (br[0] + 1.0) if br else -1.0
            crs = rp.cracks.get(oid, [])
            dx = dy = dz = 0.0
            hurt = False
            for (tc, hp, x, y) in crs:
                v = gt - (tc + 1.0)
                if v < 0:
                    continue
                hurt = True
                if v < 10:                                                 # 挨刀：晃一下、溅火花
                    e = 0.04 * math.exp(-v / 3.0)
                    dx += e * math.sin(v * 5.1 + oid)
                    dy += e * math.cos(v * 4.3 + oid)
                    fx.sparks(x, y, 0.62, v, 8, 0.11, AMBER, seed=oid * 3 + 1, life=9.0, size=0.11, col2=WHITE, up=0.9)
                    if v < 3:
                        fx.put(fx.disc, x, y, 0.62, 0.55 * (1 - v / 3.0) + 0.1, WHITE, 0.8 * (1 - v / 3.0), flat=False)
            gone = br is not None and u >= 4.0
            sz = 1.0
            if br is not None and 0 <= u < 4.0:                             # 垮下去
                sz = max(0.05, 1 - u / 4.0)
                dx += 0.05 * math.sin(u * 7.0)
                dy += 0.05 * math.cos(u * 6.0)
            if hurt:
                dz -= 0.035
            for ob, b in zip(w["obs"], w["base"]):
                if ob.hide_render != gone:
                    ob.hide_render = gone
                ob.location = (b[0] + dx, b[1] + dy, b[2] + dz)
                ob.scale = (1.0, 1.0, sz)
            if hurt and (br is None or u < 0):                             # 受损：隔一阵冒一串火花，顶上一缕烟
                ph = (gt + oid * 5.3) % 17.0
                if ph < 7:
                    fx.sparks(w["cx"] + w["hw"] * 0.45, w["cy"] - w["hh"] * 0.3, 1.05, ph, 4, 0.045, AMBER, seed=oid + int((gt + oid * 5.3) / 17.0),
                              life=7.0, size=0.08, col2=WHITE, up=0.4)
                fx.puffs(w["cx"], w["cy"], 1.25, (gt * 0.45 + oid * 2.7) % 13.0, 2, 0.14, 0.34, life=13.0, seed=oid, rise=0.07, alpha=0.3)
            sc = w["scorch"]
            show = br is not None and u >= 2.0
            if sc.hide_render != (not show):
                sc.hide_render = not show
            if br is None or u < 0:
                for ch in w["chunks"]:
                    if not ch["ob"].hide_render:
                        ch["ob"].hide_render = True
                continue
            if u < 14:                                                     # 碎的那一下：闪光、冲击环、火花、尘
                fx.put(fx.disc, w["cx"], w["cy"], 0.7, (1.2 + 0.25 * u) * max(w["hw"], w["hh"]) * 1.6, (1.0, 0.9, 0.7), clamp(1 - u / 5.0) * 0.9,
                       flat=False)
                fx.put(fx.ring, w["cx"], w["cy"], 0.05, 0.7 + 0.24 * u, AMBER, clamp(1 - u / 12.0) * 0.85)
                fx.sparks(w["cx"], w["cy"], 0.7, u, 14, 0.2, AMBER, seed=oid * 7 + 3, life=13.0, size=0.14, col2=WHITE, up=1.3)
                fx.puffs(w["cx"], w["cy"], 0.25, u, 7, max(w["hw"], w["hh"]) + 0.5, 0.75, life=14.0, seed=oid * 5 + 2, rise=0.035, alpha=0.6)
            for ch in w["chunks"]:
                ob = ch["ob"]
                tt = u if (ch["fall"] or u < ch["ul"]) else ch["ul"]
                z = ch["z0"] + ch["vz"] * tt - 0.0122 * tt * tt
                if ch["fall"] and z < -8.0:
                    ob.hide_render = True
                    continue
                ob.hide_render = False
                landed = (not ch["fall"]) and u >= ch["ul"]
                ob.location = (ch["x"] + ch["vx"] * tt, -(ch["y"] + ch["vy"] * tt), ch["rest"] if landed else z)
                ob.rotation_euler = (0.0, 0.0, ch["yaw"]) if landed else (ch["spin"][0] * tt, ch["spin"][1] * tt, ch["yaw"] + ch["spin"][2] * tt)
                k = min(1.0, 0.35 + u / 3.0)
                ob.scale = (ch["size"][0] * k, ch["size"][1] * k, ch["size"][2] * k)

    # ------------------------------------------------------------ 增幅装置
    def _init_amp(self):
        rp = self.rp
        self.amp_core = self.amp_pad = None
        if not getattr(rp, "amp_pos", None) or int(rp.cfg.get("AMP_START", 0)) <= 0:
            return
        C = PR.C
        ax, ay = rp.amp_pos
        mb = MeshBuilder()
        for (r, hx, rz) in ((0.2, "#FFC84A", 0.0), (0.13, "#FFF4D0", math.pi / 4)):
            col = C(hx, 1.2)
            PR.box(mb, -r, r, -r, r, -r, r, col, mat=PR.M_GLOW, rz=rz)
            PR.quad(mb, [(-r, r, -r), (r, r, -r), (r, -r, -r), (-r, -r, -r)], col, mat=PR.M_GLOW)
        core = mb.build("amp_core", PR.mats(), self.coll)
        core.rotation_mode = 'XYZ'
        core.hide_render = True
        self.amp_core = core
        mb = MeshBuilder()                                                 # 地上的底座：一直在，告诉人装置会出现在哪
        PR.box(mb, ax - 0.5, ax + 0.5, -ay - 0.5, -ay + 0.5, 0.0, 0.035, C("#2A2F37"), top=C("#3A4049"), rz=math.pi / 4)
        PR.box(mb, ax - 0.36, ax + 0.36, -ay - 0.36, -ay + 0.36, 0.035, 0.05, C("#4A515B"), top=C("#5A626D"))
        for k in range(4):
            a = k * math.pi / 2
            px, py = ax + math.cos(a) * 0.27, -ay + math.sin(a) * 0.27
            PR.box(mb, px - 0.06, px + 0.06, py - 0.06, py + 0.06, 0.05, 0.062, C("#FFC84A", 0.9), mat=PR.M_GLOW)
        self.amp_pad = mb.build("amp_pad", PR.mats(), self.coll)

    def _update_amp(self, gt):
        rp, fx = self.rp, self.fx
        core = self.amp_core
        if core is None:
            return
        ax, ay = rp.amp_pos
        R = float(rp.cfg.get("AMP_R", 800)) / 1000.0
        live = gt <= rp.T + 1.0
        on_u = None
        for tu in rp.ampups:
            v = gt - (tu + 1.0)
            if -100 <= v < 0 and live:                                     # 预告：地上一圈往里收的金环，越来越急
                k = 1 + v / 100.0
                fx.put(fx.ring, ax, ay, 0.045, 2.0 - 1.2 * k, GOLD, 0.2 + 0.6 * k * (0.5 + 0.5 * math.sin(gt * (0.35 + 1.1 * k))))
                fx.put(fx.disc, ax, ay, 0.2 + 0.6 * k, 0.12 + 0.2 * k, GOLD, 0.5 * k, flat=False)
            if v >= 0:
                picked = [tp for (tp, who) in rp.amps if tp >= tu]
                if not picked or gt < picked[0] + 1.0:
                    on_u = v
        if on_u is None:
            core.hide_render = True
        else:
            core.hide_render = False
            s = min(1.0, 0.2 + on_u / 5.0) * (1.0 + 0.06 * math.sin(gt * 0.5))
            z = 0.95 + 0.09 * math.sin(gt * 0.22)
            core.location = (ax, -ay, z)
            core.rotation_euler = (0.9553, 0.0, gt * 0.11)
            core.scale = (s, s, s)
            fx.put(fx.disc, ax, ay, z, 0.62 + 0.06 * math.sin(gt * 0.5), GOLD, 0.42, flat=False)
            fx.put(fx.ring, ax, ay, 0.045, R, GOLD, 0.6 + 0.2 * math.sin(gt * 0.4))
            ph = (gt * 0.05) % 1.0
            fx.put(fx.ring, ax, ay, 0.05, R * (0.35 + 0.65 * ph), GOLD, 0.5 * (1 - ph))
            if on_u < 10:
                fx.put(fx.ring, ax, ay, 0.05, 0.4 + 0.3 * on_u, WHITE3, clamp(1 - on_u / 10.0) * 0.8)
            if live:
                H = float(max(1, rp.cfg.get("AMP_HOLD", 20)))
                inside = 0
                for k in range(rp.n):
                    P = rp.nplayer(k, gt)
                    if not P["alive"]:
                        continue
                    if math.hypot(P["x"] / 1000.0 - ax, P["y"] / 1000.0 - ay) <= R and P["st"] != 7:
                        inside += 1
                    h = P.get("hold", 0)
                    if h > 0:                                              # 进度：选手颜色的环从外往里收，快满时变亮
                        f = clamp((h + (gt - int(gt))) / H)
                        fx.put(fx.ring, ax, ay, 0.06, R * (1.25 - 0.95 * f), self.lin[k], 0.55 + 0.4 * f)
                        fx.put(fx.disc, ax, ay, z, 0.3 + 0.5 * f, self.lin[k], 0.25 + 0.35 * f, flat=False)
                if inside >= 2:                                            # 有人争：进度停住，外圈闪红
                    fx.put(fx.ring, ax, ay, 0.055, R * 1.12, (1.0, 0.25, 0.2), 0.45 + 0.45 * math.sin(gt * 2.2) ** 2)
        for (tp, who) in rp.amps:                                          # 拿到的那一下
            v = gt - (tp + 1.0)
            if 0 <= v < 14:
                x, y = rp.char_pos(who, gt)
                fx.put(fx.ring, x, y, 0.05, 0.5 + 0.25 * v, GOLD, clamp(1 - v / 14.0) * 0.9)
                fx.sparks(x, y, 0.8, v, 12, 0.14, GOLD, seed=who * 11 + int(tp), life=12.0, size=0.12, col2=WHITE3, up=1.5)
                fx.put(fx.disc, x, y, 0.9, 0.9 * (1 - v / 6.0) + 0.2, GOLD, clamp(1 - v / 6.0) * 0.8, flat=False)
        for k in range(rp.n):                                              # 增幅中的人：脚下金环、身上往上冒的金色光点
            if not live:
                break
            P = rp.nplayer(k, gt)
            a = P.get("amp", 0)
            if not P["alive"] or a <= 0:
                continue
            x, y = rp.char_pos(k, gt)
            blink = 1.0 if a > 30 else 0.45 + 0.55 * (0.5 + 0.5 * math.sin(gt * 1.6))
            fx.put(fx.ring, x, y, 0.045, 0.74 + 0.05 * math.sin(gt * 0.9), GOLD, 0.85 * blink)
            fx.put(fx.ring, x, y, 0.04, 0.5, GOLD, 0.4 * blink)
            # 过载刚开始的无敌时间（AMP_SAFE 步）：身上罩一层亮白的光罩，脚下一圈白环；快结束时闪
            safe, dur = float(rp.cfg.get("AMP_SAFE", 0)), float(rp.cfg.get("AMP_DUR", 200))
            left = a - (dur - safe)
            if safe > 0 and left > 0:
                fl = 1.0 if left > 6 else 0.5 + 0.5 * math.sin(gt * 3.2) ** 2
                fx.put(fx.disc, x, y, 0.8, 1.02 + 0.05 * math.sin(gt * 1.9), WHITE3, (0.26 + 0.12 * math.sin(gt * 2.3) ** 2) * fl, flat=False)
                fx.put(fx.disc, x, y, 0.8, 0.8, GOLD, 0.22 * fl, flat=False)
                fx.put(fx.ring, x, y, 0.06, 0.98 + 0.06 * math.sin(gt * 2.1), WHITE3, 0.95 * fl)
            ph = (gt + k * 2.3) % 7.0
            fx.sparks(x, y, 0.25, ph, 5, 0.035, GOLD, seed=k * 13 + int((gt + k * 2.3) / 7.0), life=7.0, size=0.085, col2=WHITE3, up=2.4)


WHITE3 = (1.0, 1.0, 1.0)


def _update_daze(self, gt):
    """被踢撞上障碍物：撞的那一下闪光、扬尘；眩晕期间头顶转着几颗星。"""
    rp, fx = self.rp, self.fx
    D = float(rp.cfg.get("WALL_DAZE", 15))
    YEL = (1.0, 0.9, 0.35)
    for (t, k, by, x, y) in getattr(rp, "dazes", []):
        v = gt - (t + 1.0)
        if v < 0 or v > D + 1:
            continue
        dth = rp.deaths.get(k)
        if v < 6:
            fx.put(fx.disc, x, y, 0.8, 0.9 * (1 - v / 6.0) + 0.15, WHITE3, clamp(1 - v / 4.0) * 0.85, flat=False)
            fx.put(fx.ring, x, y, 0.05, 0.45 + 0.2 * v, YEL, clamp(1 - v / 6.0) * 0.8)
            fx.sparks(x, y, 0.9, v, 9, 0.12, YEL, seed=k * 17 + int(t), life=7.0, size=0.12, col2=WHITE3, up=1.0)
            fx.puffs(x, y, 0.15, v, 4, 0.5, 0.4, life=8.0, seed=k * 3 + int(t), rise=0.03, alpha=0.5)
        if dth is not None and gt > dth[0] + 1.0:
            continue
        px, py = rp.char_pos(k, gt)
        fade = clamp((D + 1 - v) / 3.0)
        for j in range(3):                                                 # 头顶三颗转圈的星
            a = gt * 0.55 + j * 2.094
            fx.put(fx.star, px + math.cos(a) * 0.36, py + math.sin(a) * 0.22, 1.78 + 0.05 * math.sin(gt * 0.9 + j), 0.17, YEL, 0.95 * fade,
                   rot=gt * 0.3 + j, flat=False)
        fx.put(fx.ring, px, py, 0.045, 0.6, YEL, 0.5 * fade * (0.6 + 0.4 * math.sin(gt * 2.5)))


NinjaLayer._update_daze = _update_daze


def _eo(t):
    t = clamp(t)
    return 1.0 - (1.0 - t) ** 3


def _update_routes(self, gt):
    """召回刀的路线：被点名的刀和正在飞回的刀，到主人此刻的位置画一条流动的光线。"""
    rp = self.rp
    for k in range(rp.n):
        col = self.lin[k]
        tc = tuple(c * 0.8 + 0.2 for c in col)
        dth = rp.deaths.get(k)
        dead = dth is not None and gt >= dth[0] + 1.0
        for i in range(rp.K):
            rb = self.routes[k][i]
            d = self.knife_state(k, i, gt) if (KILLCAM and ROUTE and not dead) else None
            pr = d.get("prime", 0.0) if d else 0.0
            if d is None or not (d["st"] == KN_BACK or pr > 0):
                rb.update([], col, None)
                continue
            ox, oy = rp.char_pos(k, gt)
            dx, dy = ox - d["x"], oy - d["y"]
            L = math.hypot(dx, dy)
            if L < 1.1:
                rb.update([], col, None)
                continue
            a0, a1 = 0.35 / L, 1.0 - 0.5 / L                 # 刀尖前面一点 → 主人身前
            seg = (a1 - a0) * L
            pts = []
            for j in range(ROUTE_N):
                a = a0 + (a1 - a0) * j / (ROUTE_N - 1.0)
                pts.append((d["x"] + dx * a, d["y"] + dy * a, FLY_Z - 0.03, 0))
            back = d["st"] == KN_BACK
            base = 1.0 if back else (0.3 + 0.7 * pr)         # 起飞前越来越亮
            hw = 0.085 if back else 0.065

            def style(j, t, st, seg=seg, base=base, hw=hw, gt=gt):
                s = t * seg                                   # 离刀多远（米）
                ph = math.sin(2 * math.pi * (s / 1.5 - gt * 0.42))        # 一节一节往主人那边流
                pulse = ph * ph if ph > 0 else 0.0
                edge = clamp(s / 0.4) * clamp((seg - s) / 0.6)            # 两头淡出
                return hw * (0.8 + 0.5 * pulse), base * (0.5 + 0.5 * pulse) * edge, 0.15 + 0.55 * pulse

            rb.update(pts, tc, style)


def _update_hits(self, gt):
    """命中：刀碰到人的那一点上一个小星芒、顺着刀的方向三道短冲击线、几粒火花。范围控制在半米左右，不盖住人。"""
    if not KILLCAM:
        return
    rp, fx = self.rp, self.fx
    for L in getattr(rp, "lethal", []):
        if L["knife"] is None:
            continue
        T0 = L["td"] + 1.0
        u = gt - T0
        if u < 0.0 or u > 9.0:
            continue
        k, i = L["knife"]
        vx, vy = rp.char_pos(L["victim"], T0)
        dr = self.kdir[k][i].get(L["td"]) or self.kdir[k][i].get(L["td"] - 1)
        if not dr:
            kx, ky = rp.char_pos(k, T0)
            n = math.hypot(vx - kx, vy - ky) or 1.0
            dr = ((vx - kx) / n, (vy - ky) / n)
        x, y, z = vx - dr[0] * 0.3, vy - dr[1] * 0.3, FLY_Z + 0.08          # 刀进身体的那一点
        col = self.lin[k]
        hot = tuple(c * 0.55 + 0.45 for c in col)
        big = 1.15 if L["final"] else 1.0
        fade = clamp(1 - (u - 0.9) / 2.4)
        fx.put(fx.star, x, y, z, big * (0.26 + 0.34 * _eo(u / 0.8)), hot, fade, rot=L["td"] * 1.3, flat=False)
        fx.put(fx.star, x, y, z + 0.02, big * (0.14 + 0.2 * _eo(u / 0.8)), WHITE3, fade, rot=L["td"] * 1.3 + 0.39, flat=False)
        a0 = math.atan2(dr[1], dr[0])
        for j, (da, ln, dl) in enumerate(((0.0, 1.1, 0.0), (0.38, 0.75, 0.2), (-0.38, 0.75, 0.35))):
            a = a0 + da
            half = big * ln * 0.5 * _eo((u - dl) / 1.2)
            al = clamp(1 - (u - 1.2) / 3.0)
            if half <= 0.02 or al <= 0.0:
                continue
            cx, cy = x + math.cos(a) * (0.25 + half), y + math.sin(a) * (0.25 + half)
            fx.put(fx.streak, cx, cy, z, half, WHITE3 if j == 0 else hot, al * (0.95 if j == 0 else 0.75),
                   rot=math.atan2(-math.sin(a), math.cos(a)), sy=0.05 if j == 0 else 0.035)
        fx.sparks(x, y, z, u, 8, 0.32 * big, hot, seed=L["td"] * 7 + k, life=7.0, size=0.12, col2=WHITE3)


NinjaLayer._update_routes = _update_routes
NinjaLayer._update_hits = _update_hits

