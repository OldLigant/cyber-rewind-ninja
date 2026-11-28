# -*- coding: utf-8 -*-
"""巨构机械主题（megastructure）专属的东西（Blender 里跑）：场内的机柜 / 管道墙障碍物，和场外的巨构远景
（深不见底的竖井里林立的巨柱、横梁、下层甲板，正北一面占满画面的巨墙；全部往灰雾里褪）。
造型语言和别的主题一样：色块 + 平直着色，不用贴图。"""
import math
import os

import numpy as np

import props as PR
import scene_lib as SL
from geom import MeshBuilder
from scene_lib import PAL, hexc

M_SOLID, M_GLOW = PR.M_SOLID, PR.M_GLOW
RICH = os.environ.get("DART_JUICE", "0") not in ("", "0")     # 加料：远景多一些灯

STEEL = ["#7C8690", "#6E7882", "#8A939C", "#737D88"]
DARK = "#333A43"
LIGHT = "#AAB3BB"
RUST = "#9A5A3C"
HAZARD = "#D9A63A"
GLOW_A = "#FF9A3C"      # 琥珀色指示灯
GLOW_C = "#7FE9F2"      # 冷青色指示灯


# ---------------------------------------------------------------- 场内障碍物
def machine(X0, Y0, Wd, Hd, rng, coll, name="machine"):
    """一组墙格（最大 2 米见方）→ 一台机器。短边够宽 = 机柜（带散热格栅、指示灯、顶上的小机箱和排气管）；
    细长 = 管道墙（几根粗管叠在支架上）。都是实心、比人高，外形不出墙格。Y0 是靠镜头的那条边。"""
    C = PR.C
    mb = MeshBuilder()
    cx, cy = X0 + Wd / 2, Y0 + Hd / 2
    Lg, Sh = max(Wd, Hd), min(Wd, Hd)
    ins = 0.035
    steel = C(STEEL[int(rng.integers(0, len(STEEL)))], rng.uniform(0.94, 1.06))
    dark, light = C(DARK), C(LIGHT)
    PR.box(mb, X0 + 0.01, X0 + Wd - 0.01, Y0 + 0.01, Y0 + Hd - 0.01, -0.03, 0.14, dark, top=C(DARK, 1.25))     # 底座
    if Sh < 0.75 and Lg / Sh >= 2.0:
        # ---- 管道墙：两端各一个支架，中间三根粗管叠起来
        along_x = Wd > Hd
        r = min(0.21, Sh * 0.42)
        hs = [0.14 + r, 0.14 + r * 2.75, 0.14 + r * 4.5]
        cols = [steel, C(RUST, rng.uniform(0.9, 1.1)), steel]
        for k, z in enumerate(hs):
            if along_x:
                pts = [(X0 + 0.02 + (Wd - 0.04) * t, cy, z) for t in (0.0, 0.5, 1.0)]
            else:
                pts = [(cx, Y0 + 0.02 + (Hd - 0.04) * t, z) for t in (0.0, 0.5, 1.0)]
            PR.tube(mb, pts, r, cols[k], seg=10)
            for t in (0.3, 0.7):                                   # 管箍
                if along_x:
                    px = X0 + Wd * t
                    PR.tube(mb, [(px - 0.035, cy, z), (px + 0.035, cy, z)], r * 1.12, dark, seg=10)
                else:
                    py = Y0 + Hd * t
                    PR.tube(mb, [(cx, py - 0.035, z), (cx, py + 0.035, z)], r * 1.12, dark, seg=10)
        top = hs[-1] + r
        for t in (0.06, 0.5, 0.94):                               # 支架
            if along_x:
                px = X0 + Wd * t
                PR.box(mb, px - 0.07, px + 0.07, Y0 + ins, Y0 + Hd - ins, 0.1, top + 0.06, dark, top=C(DARK, 1.3))
            else:
                py = Y0 + Hd * t
                PR.box(mb, X0 + ins, X0 + Wd - ins, py - 0.07, py + 0.07, 0.1, top + 0.06, dark, top=C(DARK, 1.3))
        e = 0.008                                                  # 端头一盏小灯
        gx, gy = (X0 + 0.02, cy) if along_x else (cx, Y0 + 0.02)
        PR.box(mb, gx - 0.05, gx + 0.05, gy - 0.05 - e, gy + 0.05, top + 0.06, top + 0.13, C(GLOW_A), mat=M_GLOW)
        return mb.build(name, PR.mats(), coll)
    # ---- 机柜
    h = (1.25 + 0.3 * min(1.0, Sh / 1.5)) * rng.uniform(0.94, 1.06)
    x0, x1, y0, y1 = X0 + ins, X0 + Wd - ins, Y0 + ins, Y0 + Hd - ins
    PR.box(mb, x0, x1, y0, y1, 0.12, h, steel, top=C(steel, 1.16))
    for z in (0.12 + (h - 0.12) * 0.36, 0.12 + (h - 0.12) * 0.72):  # 两道外凸的箍
        PR.box(mb, x0 - 0.022, x1 + 0.022, y0 - 0.022, y1 + 0.022, z - 0.03, z + 0.03, dark, top=C(DARK, 1.3))
    e = 0.012
    # 朝镜头那一面：散热格栅 + 一排指示灯
    gw = (x1 - x0) * 0.56
    gx0 = x0 + (x1 - x0) * rng.uniform(0.08, 0.3)
    gz0, gz1 = 0.24, 0.12 + (h - 0.12) * 0.3
    PR.quad(mb, [(gx0, y0 - e, gz0), (gx0 + gw, y0 - e, gz0), (gx0 + gw, y0 - e, gz1), (gx0, y0 - e, gz1)], dark)
    nsl = 4
    for k in range(nsl):
        za = gz0 + (gz1 - gz0) * (k + 0.25) / nsl
        zb = za + (gz1 - gz0) * 0.22 / nsl * 2
        PR.quad(mb, [(gx0 + 0.03, y0 - 2 * e, za), (gx0 + gw - 0.03, y0 - 2 * e, za), (gx0 + gw - 0.03, y0 - 2 * e, zb),
                     (gx0 + 0.03, y0 - 2 * e, zb)], C(GLOW_A, 0.9), mat=M_GLOW)
    lz = 0.12 + (h - 0.12) * 0.52
    nl = max(2, int((x1 - x0) / 0.22))
    for k in range(nl):
        lx = x0 + 0.1 + (x1 - x0 - 0.2) * k / max(1, nl - 1)
        gc = GLOW_C if rng.random() < 0.6 else GLOW_A
        PR.quad(mb, [(lx - 0.035, y0 - e, lz), (lx + 0.035, y0 - e, lz), (lx + 0.035, y0 - e, lz + 0.07),
                     (lx - 0.035, y0 - e, lz + 0.07)], C(gc), mat=M_GLOW)
    # 侧面一块检修门、一道黄黑警示边
    PR.quad(mb, [(x1 + e, y0 + (y1 - y0) * 0.2, 0.3), (x1 + e, y0 + (y1 - y0) * 0.8, 0.3),
                 (x1 + e, y0 + (y1 - y0) * 0.8, h * 0.62), (x1 + e, y0 + (y1 - y0) * 0.2, h * 0.62)], C(steel, 0.86))
    PR.box(mb, x0 - 0.012, x1 + 0.012, y0 - 0.012, y1 + 0.012, h - 0.075, h - 0.02, C(HAZARD), top=C(HAZARD, 1.1))
    # 顶上：一个小机箱 + 一根排气管 + 一根弯下来的管子
    tw, td = (x1 - x0) * rng.uniform(0.34, 0.48), (y1 - y0) * rng.uniform(0.36, 0.52)
    tx = x0 + (x1 - x0 - tw) * rng.uniform(0.08, 0.5)
    ty = y0 + (y1 - y0 - td) * rng.uniform(0.3, 0.9)
    th = rng.uniform(0.2, 0.34)
    PR.box(mb, tx, tx + tw, ty, ty + td, h, h + th, C(steel, 0.9), top=light)
    PR.quad(mb, [(tx + 0.04, ty - e, h + 0.05), (tx + tw - 0.04, ty - e, h + 0.05), (tx + tw - 0.04, ty - e, h + th * 0.55),
                 (tx + 0.04, ty - e, h + th * 0.55)], C(GLOW_C, 0.95), mat=M_GLOW)
    if Sh >= 0.9:
        sx, sy = x1 - (x1 - x0) * 0.2, y0 + (y1 - y0) * rng.uniform(0.25, 0.7)
        sr = min(0.12, Sh * 0.1)
        PR.tube(mb, [(sx, sy, h - 0.02), (sx, sy, h + 0.42)], sr, dark, seg=10)
        PR.tube(mb, [(sx, sy, h + 0.36), (sx, sy, h + 0.44)], sr * 1.25, C(RUST), seg=10)
    px = x0 + (x1 - x0) * 0.16
    pr = 0.05
    PR.tube(mb, [(px, y1 - 0.12, h - 0.02), (px, y1 - 0.12, h + 0.16), (px, y0 + 0.02, h + 0.16), (px, y0 - 0.045, h + 0.08),
                 (px, y0 - 0.045, 0.16)], pr, C(RUST, rng.uniform(0.9, 1.15)), seg=8)
    return mb.build(name, PR.mats(), coll)


# ---------------------------------------------------------------- 场外远景
class _Far:
    """往灰雾里褪的大块头：雾按"离场地中心的水平距离"和"在甲板下面多深"算，直接烘进顶点色。"""

    def __init__(self, center):
        self.mb = MeshBuilder()
        self.cx, self.cy = center
        self.haze = np.array(hexc(PAL["haze"]))

    def fog(self, x, y, z):
        dh = math.hypot(x - self.cx, y - self.cy)
        fh = min(0.9, max(0.0, (dh - 9.0) / 34.0))
        fz = min(0.94, max(0.0, (-z - 2.5) / 24.0))
        fu = min(0.6, max(0.0, (z - 6.0) / 30.0))
        return 1.0 - (1.0 - fh) * (1.0 - fz) * (1.0 - fu)

    def quad(self, P, col, mat=M_SOLID, k=1.0):
        cols = []
        for (x, y, z) in P:
            f = self.fog(x, y, z)
            c = np.array(col, dtype=float).copy()
            c[:3] = np.clip(c[:3] * k, 0, 1) * (1 - f) + self.haze[:3] * f
            cols.append(c)
        self.mb.add(np.array(P, dtype=float), [(0, 1, 2, 3)], mat=mat, vcolors=np.array(cols), smooth=False)

    def box(self, x0, x1, y0, y1, z0, z1, col, top=None, mat=M_SOLID):
        self.quad([(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)], col if top is None else top, mat)
        self.quad([(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)], col, mat)            # 朝镜头的面
        self.quad([(x1, y1, z0), (x0, y1, z0), (x0, y1, z1), (x1, y1, z1)], col, mat, k=0.8)
        self.quad([(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)], col, mat, k=0.72)
        self.quad([(x0, y1, z0), (x0, y0, z0), (x0, y0, z1), (x0, y1, z1)], col, mat, k=0.86)


def _pylon(F, x, y, w, d, z_top, rng, z_bot=-46.0):
    """一根方形巨柱：柱身分段（每隔几米一道外凸的环梁），朝镜头的一面有几列小窗灯，顶上一圈檐。"""
    C = PR.C
    body = C(["#59626C", "#4E5761", "#646D77"][int(rng.integers(0, 3))], rng.uniform(0.92, 1.06))
    rib = C("#2F363F")
    F.box(x - w / 2, x + w / 2, y - d / 2, y + d / 2, z_bot, z_top, body, top=C(body, 1.25))
    F.box(x - w / 2 - 0.25, x + w / 2 + 0.25, y - d / 2 - 0.25, y + d / 2 + 0.25, z_top - 0.5, z_top + 0.12, rib, top=C("#6A737D"))
    if RICH:                                    # 柱顶两粒红色航标灯，柱身一道冷青色的竖灯带
        for sx in (-1, 1):
            bx, by = x + sx * (w / 2 - 0.3), y - d / 2 + 0.3
            F.box(bx - 0.14, bx + 0.14, by - 0.14, by + 0.14, z_top + 0.12, z_top + 0.5, C("#FF4A3A"), mat=M_GLOW)
        sxp = x + w * 0.31
        F.quad([(sxp - 0.1, y - d / 2 - 0.03, z_top - 13.0), (sxp + 0.1, y - d / 2 - 0.03, z_top - 13.0),
                (sxp + 0.1, y - d / 2 - 0.03, z_top - 2.2), (sxp - 0.1, y - d / 2 - 0.03, z_top - 2.2)], C(GLOW_C), mat=M_GLOW)
    step = rng.uniform(3.2, 4.6)
    z = z_top - step
    while z > z_bot + 2:
        F.box(x - w / 2 - 0.14, x + w / 2 + 0.14, y - d / 2 - 0.14, y + d / 2 + 0.14, z - 0.22, z + 0.22, rib, top=C("#5A636D"))
        z -= step
    # 小窗灯：几列竖着排的小亮点，给个尺度感
    e = 0.02
    ncol = max(1, int(w / 1.4))
    for i in range(ncol):
        if rng.random() < 0.35:
            continue
        wx = x - w / 2 + w * (i + 0.5) / ncol + rng.uniform(-0.15, 0.15)
        gc = C(GLOW_A if rng.random() < 0.7 else GLOW_C)
        zz = z_top - rng.uniform(0.8, 2.0)
        for k in range(int(rng.integers(3, 9))):
            if rng.random() < 0.75:
                F.quad([(wx - 0.09, y - d / 2 - e, zz), (wx + 0.09, y - d / 2 - e, zz), (wx + 0.09, y - d / 2 - e, zz + 0.2),
                        (wx - 0.09, y - d / 2 - e, zz + 0.2)], gc, mat=M_GLOW)
            zz -= rng.uniform(0.55, 1.1)


def _string(F, x0, y0, x1, y1, z, step, col, size=0.16):
    """一串小灯：沿线段每隔 step 米一粒（朝上、朝镜头各一个面）。"""
    L = math.hypot(x1 - x0, y1 - y0)
    n = max(1, int(L / step))
    for i in range(n + 1):
        t = i / n
        x, y = x0 + (x1 - x0) * t, y0 + (y1 - y0) * t
        F.box(x - size / 2, x + size / 2, y - size / 2, y + size / 2, z, z + size, col, mat=M_GLOW)


def backdrop(rp, coll, rng):
    """巨构远景。镜头从南面斜着往下看：南面只放低于甲板的东西（不挡场地），高的东西都放在北面和两侧靠后。"""
    C = PR.C
    Wm, Hm = rp.Wm, rp.Hm
    cx, cy = Wm / 2, -Hm / 2
    F = _Far((cx, cy))
    girder, gdark = C("#4A535D"), C("#2C333C")
    # 1. 正北一面巨墙：占满画面上方，分成一格格巨大的凹板，零星几排窗灯
    wy = 21.0
    wall = C("#59626C")
    x0, x1 = cx - 62.0, cx + 62.0
    F.quad([(x0, wy, -46.0), (x1, wy, -46.0), (x1, wy, 44.0), (x0, wy, 44.0)], wall, k=0.9)
    bw = 7.5
    nb = int((x1 - x0) / bw)
    for i in range(nb + 1):
        bx = x0 + i * bw
        F.box(bx - 0.5, bx + 0.5, wy - 1.3, wy, -46.0, 44.0, C("#454E58"))                 # 竖向扶壁
    for z in (-30.0, -19.0, -8.0, 3.5, 15.0, 27.0):
        F.box(x0, x1, wy - 1.8, wy, z - 0.55, z + 0.55, C("#3A424C"), top=C("#737C86"))     # 横向大梁
    for i in range(nb):
        for z in (-25.0, -13.5, -2.5, 9.0, 21.0):
            if rng.random() < 0.45:
                continue
            bx = x0 + (i + 0.5) * bw + rng.uniform(-1.5, 1.5)
            gc = C(GLOW_A if rng.random() < 0.75 else GLOW_C)
            for k in range(int(rng.integers(2, 7))):
                wxx = bx + (k - 2.5) * 0.55
                F.quad([(wxx - 0.14, wy - 0.05, z), (wxx + 0.14, wy - 0.05, z), (wxx + 0.14, wy - 0.05, z + 0.34),
                        (wxx - 0.14, wy - 0.05, z + 0.34)], gc, mat=M_GLOW)
    # 2. 巨柱：北面几根高的（柱顶出画），两侧和南面的都比甲板低
    spots = [(cx - 15.5, 9.5, 5.0, 5.0, 30.0), (cx + 14.0, 11.5, 6.0, 5.0, 30.0), (cx - 3.0, 15.0, 7.5, 4.5, 30.0),
             (cx + 27.0, 14.0, 6.0, 6.0, 30.0), (cx - 29.0, 13.0, 6.5, 6.0, 30.0),
             (-8.5, cy + 2.0, 4.6, 5.6, 1.6), (Wm + 8.5, cy - 1.5, 4.8, 6.0, 0.9),
             (-15.5, cy - 7.5, 5.5, 5.5, -3.0), (Wm + 16.0, cy + 6.0, 5.5, 5.0, -2.0),
             (cx - 9.0, -Hm - 9.0, 5.0, 4.5, -7.5), (cx + 11.5, -Hm - 10.5, 6.0, 4.5, -9.0),
             (-6.0, -Hm - 6.5, 3.6, 3.6, -4.5), (Wm + 6.5, -Hm - 7.5, 4.0, 3.6, -5.5),
             (cx + 1.0, -Hm - 17.0, 7.0, 5.0, -13.0), (-24.0, cy - 2.0, 6.0, 7.0, -6.0), (Wm + 25.0, cy - 6.0, 6.5, 7.0, -8.0)]
    for (px, py, w, d, zt) in spots:
        _pylon(F, px, py, w, d, zt, rng)
    # 3. 甲板的来历：北沿一条粗悬臂把它接到巨墙上，下面吊着两束管线
    F.box(cx - 2.2, cx + 2.2, 0.9, wy - 1.0, -2.6, -0.45, girder, top=C("#6E7781"))
    for sx in (-1.0, 1.0):
        F.box(cx + sx * 2.2 - 0.18, cx + sx * 2.2 + 0.18, 0.9, wy - 1.0, -0.45, 0.25, gdark, top=C(HAZARD, 0.9))   # 悬臂两边的护沿
    # 4. 下面一层层的横梁和旧甲板，越往下越淡
    for (z, n, seed_off) in ((-7.0, 3, 0), (-12.5, 4, 1), (-19.0, 5, 2), (-27.0, 6, 3)):
        for k in range(n):
            if (k + seed_off) % 2 == 0:
                gy = cy + (k - (n - 1) / 2) * rng.uniform(7.5, 10.0) + rng.uniform(-2, 2)
                th = rng.uniform(0.7, 1.3)
                F.box(cx - 60.0, cx + 60.0, gy - th, gy + th, z - 1.0, z, girder, top=C("#6A737D"))
                if RICH:
                    _string(F, cx - 44.0, gy - th + 0.1, cx + 44.0, gy - th + 0.1, z, 2.2, C(GLOW_A if k % 2 else GLOW_C))
            else:
                gx = cx + (k - (n - 1) / 2) * rng.uniform(9.0, 12.0) + rng.uniform(-2, 2)
                th = rng.uniform(0.7, 1.3)
                F.box(gx - th, gx + th, cy - 50.0, wy, z - 1.0, z, girder, top=C("#6A737D"))
                if RICH:
                    _string(F, gx + th - 0.1, cy - 34.0, gx + th - 0.1, wy - 2.0, z, 2.6, C(GLOW_C if k % 2 else GLOW_A))
    for (px, py, w, d, z) in ((cx - 13.0, cy - 9.5, 9.0, 6.0, -10.0), (cx + 15.0, cy + 1.0, 8.0, 9.0, -14.5),
                              (cx - 20.0, cy + 6.0, 10.0, 7.0, -17.0), (cx + 4.0, cy - 14.0, 12.0, 6.0, -21.0),
                              (cx - 2.0, cy + 2.0, 26.0, 15.0, -30.0)):
        F.box(px - w / 2, px + w / 2, py - d / 2, py + d / 2, z - 0.8, z, C("#505963"), top=C("#77808A"))
        F.box(px - w / 2 - 0.1, px + w / 2 + 0.1, py - d / 2 - 0.1, py + d / 2 + 0.1, z - 0.25, z + 0.02, C(HAZARD, 0.8))   # 一圈褪色的警示边
        if RICH:
            for (ax, ay, bx_, by_) in ((px - w / 2, py - d / 2, px + w / 2, py - d / 2), (px - w / 2, py + d / 2, px + w / 2, py + d / 2),
                                       (px - w / 2, py - d / 2, px - w / 2, py + d / 2), (px + w / 2, py - d / 2, px + w / 2, py + d / 2)):
                _string(F, ax, ay, bx_, by_, z + 0.02, 1.3, C("#FF4A3A"), size=0.13)
            import juice as _J
            _J._plight("jl_slab", (px, py, z + 2.2), GLOW_A, 1000.0, coll, radius=1.0)
            F.box(px - 0.5, px + 0.5, py - 0.5, py + 0.5, z, z + 1.6, C("#3A424C"), top=C(GLOW_A))
        for i in range(int(w / 2.2)):
            lx = px - w / 2 + 1.1 + i * 2.2
            F.quad([(lx - 0.12, py - d / 2 - 0.12, z - 0.6), (lx + 0.12, py - d / 2 - 0.12, z - 0.6),
                    (lx + 0.12, py - d / 2 - 0.12, z - 0.35), (lx - 0.12, py - d / 2 - 0.12, z - 0.35)], C(GLOW_A), mat=M_GLOW)
    ob = F.mb.build("megastructure", [SL.mat_vcol("M_megafar", rough=0.92, spec=0.06),
                                      SL.mat_vcol("M_megaglow", rough=0.5, spec=0.1, emis=1.6)], coll)
    # 5. 贴着两侧巨柱往下走的粗管线（圆管，单独一个网格，光滑着色）
    mb = MeshBuilder()
    hz = np.array(hexc(PAL["haze"]))
    for (px, py, zt) in ((-8.5 + 2.6, cy + 2.0 - 2.9, 1.4), (Wm + 8.5 - 2.7, cy - 1.5 - 3.1, 0.7), (cx - 15.5 + 1.2, 9.5 - 2.6, 26.0),
                         (cx + 14.0 - 1.6, 11.5 - 2.6, 26.0)):
        for j in range(3):
            col = PR.C([RUST, "#59626C", "#3A424C"][j])
            f = 0.25
            col[:3] = col[:3] * (1 - f) + hz[:3] * f
            PR.tube(mb, [(px + j * 0.5, py, zt), (px + j * 0.5, py, -16.0)], 0.2, col, seg=8)
    if mb.n:
        mb.build("megapipes", [SL.mat_vcol("M_megapipe", rough=0.8, spec=0.15, haze=True)], coll)
    return ob


def pits(rp, coll, extra=None):
    """场内的井口往下看是黑的；最大的那口井（反应井）里有两圈琥珀色的光。
    每个塌陷状态各建一份（井周围的甲板掉光以后，这口井的黑底也跟着没有）。返回 [物体或 None]，下标 = 已经塌掉几波。"""
    C = PR.C
    H, W, cs = rp.H, rp.W, rp.cell
    black = C("#0B0D10")
    out = []
    big0 = None
    for k in range(len(rp.wave_steps) + 1):
        solid = rp.solid_mask(k)
        seen, comps = set(), []
        for y in range(H):
            for x in range(W):
                if solid[y][x] or (x, y) in seen:
                    continue
                st, comp, border = [(x, y)], [], False
                seen.add((x, y))
                while st:
                    q = st.pop()
                    comp.append(q)
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                        r = (q[0] + dx, q[1] + dy)
                        if not (0 <= r[0] < W and 0 <= r[1] < H):
                            border = True
                        elif not solid[r[1]][r[0]] and r not in seen:
                            seen.add(r)
                            st.append(r)
                if not border:
                    comps.append(comp)
        if k == 0 and comps:
            big0 = set(max(comps, key=len))
        mb = MeshBuilder()
        for comp in comps:
            for (x, y) in comp:
                PR.quad(mb, [(x * cs - 0.3, -(y + 1) * cs - 0.3, -1.5), ((x + 1) * cs + 0.3, -(y + 1) * cs - 0.3, -1.5),
                             ((x + 1) * cs + 0.3, -y * cs + 0.3, -1.5), (x * cs - 0.3, -y * cs + 0.3, -1.5)], black)
            if big0 and len(comp) == len(big0):                 # 一样大的几口都算反应井（天台甲板正中左右各一口）
                xs_, ys_ = [c[0] for c in comp], [c[1] for c in comp]
                gx0, gx1 = min(xs_) * cs, (max(xs_) + 1) * cs
                gy0, gy1 = -(max(ys_) + 1) * cs, -min(ys_) * cs
                mx_, my_ = (gx0 + gx1) / 2, (gy0 + gy1) / 2
                for j, (sc, z) in enumerate(((0.7, -1.42), (0.42, -1.36))):
                    hw, hh = (gx1 - gx0) / 2 * sc, (gy1 - gy0) / 2 * sc
                    t = 0.07
                    for (ax0, ax1, ay0, ay1) in ((mx_ - hw, mx_ + hw, my_ - hh, my_ - hh + t), (mx_ - hw, mx_ + hw, my_ + hh - t, my_ + hh),
                                                 (mx_ - hw, mx_ - hw + t, my_ - hh, my_ + hh), (mx_ + hw - t, mx_ + hw, my_ - hh, my_ + hh)):
                        PR.quad(mb, [(ax0, ay0, z), (ax1, ay0, z), (ax1, ay1, z), (ax0, ay1, z)], C(GLOW_A, 1.0 if j == 0 else 0.8),
                                mat=M_GLOW)
        if extra is not None:
            extra(mb, solid, k)
        out.append(mb.build("megapits_%d" % k, PR.mats(), coll) if mb.n else None)
    return out
