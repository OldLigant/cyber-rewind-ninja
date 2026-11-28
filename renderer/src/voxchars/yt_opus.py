# -*- coding: utf-8 -*-
"""Opus（v6 终稿，照 art/v6/opus.png）：精工校准师。棕色波波头、右侧一缕绯红挑染，黑色头带，右眼一片金框单片镜；
绯红短款工装夹克（米白宽翻领、两只带盖胸袋），右肩一块米白方形硬肩（嵌水平气泡），两前臂黑色护具；
腰带左右各挂一只米白快拆模块；深咖色超宽袴式工装裤，小腿处用绯红绑带收口；黑色工装靴。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "yt_opus"
LABEL = "Opus"
COLOR = "#9C313D"
NOTES = ("绯红", ["黑头带 · 金框单片镜", "绯红短夹克 · 米白翻领", "右肩米白方硬肩 · 超宽袴裤"])
PAL = dict(hair="#4A2A1E", hair_d="#36201A", hair_hi="#6A4030", streak="#B3263E", red="#D2444F", red_d="#A0303C",
           cream="#F3E4D2", coffee="#2B1E1E", coffee_d="#201616", black="#1C1A1C", gold="#E0A93B", level="#C9D68A",
           shoe="#1C1A1C", sole="#3A3436")


def monocle(M, color):
    """只在右眼（画面左边那只，x -2 列）挂一片圆框，三套表情都带着。"""
    hz = M.hz
    y0, y1 = -3.16, -2.9
    t = 0.14
    a, b = -2 - 0.34, -1 + 0.34
    z0, z1 = hz + 0.76, hz + 3.24
    k = 0.38
    for nm in ("face_open", "face_tight", "face_happy"):
        P = M.parts[nm]
        P.slab(a + k, b - k, y0, y1, z1 - t, z1, color)
        P.slab(a + k, b - k, y0, y1, z0, z0 + t, color)
        P.slab(a, a + t, y0, y1, z0 + k, z1 - k, color)
        P.slab(b - t, b, y0, y1, z0 + k, z1 - k, color)
        for (u, w) in ((a + k / 2, z1 - k / 2), (b - k / 2, z1 - k / 2), (a + k / 2, z0 + k / 2), (b - k / 2, z0 + k / 2)):
            P.slab(u - t * 0.75, u + t * 0.75, y0, y1, w - t * 0.75, w + t * 0.75, color)


def build(team=None):
    c = PAL
    M = Model(KEY, hz=7)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 4, hz, c["red"])                                    # 绯红短夹克
    B.box(-3, 3, 0, 2, hz - 1, hz, c["red"])                                # 肩
    B.face(-1, -1, hz - 1, FRONT, c["black"]).face(0, -1, hz - 1, FRONT, c["black"])   # 黑色高领内搭
    B.face(-2, -1, hz - 1, FRONT, c["cream"]).face(1, -1, hz - 1, FRONT, c["cream"])   # 米白宽翻领
    B.tint(-2, 2, -1, 2, 4, 5, c["black"])                                  # 腰带 + 金扣
    B.face(0, -1, 4, FRONT, c["gold"])
    B.box(-3, -2, -1, 1, 4, 5, c["cream"]).box(2, 3, -1, 1, 4, 5, c["cream"])   # 左右两只快拆模块
    B.face(-3, -1, 4, FRONT, c["gold"]).face(2, -1, 4, FRONT, c["gold"])
    B.box(-3, 3, -2, 3, 2, 4, c["coffee"]).chamfer(-3, 3, -2, 3, 2, 4)     # 超宽袴裤：鼓出来的一大团
    B.faces(-1, 1, -2, -1, 2, 4, FRONT, c["coffee_d"])                      # 两条裤腿中间的分界
    B.box(-5, -2, -1, 2, hz - 1, hz + 1, c["cream"])                        # 右肩米白方形硬肩 + 水平气泡
    B.face(-4, -1, hz, FRONT, c["level"])
    legs(M, c["shoe"], c["coffee"], h=3, sole=c["sole"])
    for nm in ("footA", "footB"):                                           # 小腿的绯红绑带
        P = M.parts[nm]
        for (x, y, z) in list(P.vox):
            if z == 1:
                P.vox[(x, y, z)] = c["red"]
    arms(M, c["red"], x=2, n=3)
    M.parts["armA"].faces(2, 3, 0, 1, hz - 2, hz - 1, PX, c["black"])       # 前臂外侧的黑色护具
    M.parts["armB"].faces(-3, -2, 0, 1, hz - 2, hz - 1, NX, c["black"])
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, -2, -1, 1, 2), bangs2=(-3, 2))
    H.tint(-4, 4, 1, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.box(-4, -3, -2, 1, hz, hz + 1, c["hair"]).box(3, 4, -2, 1, hz, hz + 1, c["hair"])   # 波波头两侧到下巴
    H.box(-4, 4, -3, 4, hz + 5, hz + 6, c["black"])                         # 黑色头带
    for x in (-4, 3):
        H.cut(x, x + 1, -3, -2, hz + 5, hz + 6).cut(x, x + 1, 3, 4, hz + 5, hz + 6)
    H.face(1, -3, hz + 5, FRONT, c["gold"])                                 # 头带上的小金扣
    H.put(-2, -3, hz + 4, c["streak"]).put(-2, -3, hz + 6, c["streak"])     # 右侧一缕绯红挑染
    face(M, eye="#5A2A18")
    monocle(M, c["gold"])
    team_scarf(M, team)
    M.pal = c
    return M
