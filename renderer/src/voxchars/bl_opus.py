# -*- coding: utf-8 -*-
"""Opus（B 站版，照 art/bili_v1/opus.png）：杏橙色直长发（大部分垂在身后到腰下，两侧各一束过肩），左鬓一股细编发；
黑色头带、右侧一枚金色圆环；绯红短款工装夹克（米白宽翻领、黑高领内搭），右肩一块米白方形硬肩（嵌水平气泡），两前臂黑色护具；
腰带金扣、左右各挂一只米白快拆模块；深咖色超宽袴式工装裤，小腿处绯红绑带收口；黑色工装靴。衣服同 v6，没有单片镜。"""
from voxkit import Model, head, face, legs, arms, hair_back, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "bl_opus"
LABEL = "Opus"
COLOR = "#A4323C"
NOTES = ("绯红", ["杏橙直长发 · 黑头带金环", "绯红短夹克 · 米白翻领", "右肩米白方硬肩 · 超宽袴裤"])
PAL = dict(hair="#F79448", hair_d="#DC803C", hair_hi="#FFB474", red="#DA4A46", red_d="#A0303C",
           cream="#F3E4D2", coffee="#2B1E1E", coffee_d="#201616", black="#1C1A1C", gold="#E0A93B", level="#C9D68A",
           shoe="#1C1A1C", sole="#3A3436")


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
    B.box(-3, 3, -2, 3, 2, 4, c["coffee"]).chamfer(-3, 3, -2, 3, 2, 4)     # 超宽袴裤
    B.faces(-1, 1, -2, -1, 2, 4, FRONT, c["coffee_d"])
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
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, -2, 1, 2), bangs2=(-3, 2))
    H.box(-4, -3, -2, 1, hz, hz + 1, c["hair"]).box(3, 4, -2, 1, hz, hz + 1, c["hair"])   # 两侧垂到下巴（再往下会挡住绯红夹克）
    H.box(-4, 4, -3, 4, hz + 5, hz + 6, c["black"])                         # 黑色头带
    for x in (-4, 3):
        H.cut(x, x + 1, -3, -2, hz + 5, hz + 6).cut(x, x + 1, 3, 4, hz + 5, hz + 6)
    H.box(-5, -4, -1, 1, hz + 4, hz + 6, c["gold"])                         # 头带右侧的金色圆环
    for z in (hz + 1, hz + 2, hz + 3, hz + 4):                              # 左鬓的细编发
        H.face(3, -2 if z % 2 else -1, z, FRONT, c["hair_d"])
    hair_back(M, c["hair"], -4, 4, z0=2, z1=hz + 3, shade=c["hair_d"], shade_rows=2)   # 直长发垂在身后到腰下
    face(M, eye="#C8781E")
    team_scarf(M, team)
    M.pal = c
    return M
