# -*- coding: utf-8 -*-
"""Fable（B 站版，照 art/bili_v1/fable.png）：长线说书人。红棕色微卷短发、侧分刘海，脑后一个低盘发，左侧一枚橙色方发夹；
细金框圆眼镜；琥珀橙不对称羽织式外套（右片长到膝），奶油色兜帽放下堆在颈后，奶油色宽腰带在身前打结；
可可色高领内搭和工装长裤，奶油色分趾运动鞋；右后腰横挂奶油色卷轴筒（橙色端盖、金环）。衣服同 v6。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "bl_fable"
LABEL = "Fable"
COLOR = "#F0732F"
NOTES = ("琥珀橙", ["红棕盘发 · 金框圆眼镜", "琥珀橙羽织外套 · 右片长到膝", "放下的奶油兜帽 · 后腰卷轴筒"])
PAL = dict(hair="#A44A3C", hair_d="#7E3428", hair_hi="#C8664E", orange="#F27A30", orange_d="#CC5E24",
           cream="#E6D4BA", cream_d="#CDB89A", cocoa="#3A2A2C", gold="#F2C14E", frame="#E0B24A", clip="#F08A2A",
           shoe="#E6D4BA", sole="#C9B59C")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=8)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 3, hz, c["orange"])                                 # 羽织外套
    B.box(-3, 3, 0, 2, hz - 1, hz, c["orange"])                             # 肩
    B.face(-1, -1, hz - 1, FRONT, c["cocoa"]).face(0, -1, hz - 1, FRONT, c["cocoa"])   # 交叉前襟露出可可色内搭
    B.face(0, -1, hz - 2, FRONT, c["cocoa"])
    B.box(-3, 3, 1, 4, hz - 1, hz + 1, c["cream"])                          # 放下的兜帽，堆在颈后
    B.box(-2, 2, 2, 4, hz - 2, hz - 1, c["cream_d"])
    B.tint(-2, 2, -1, 2, 4, 5, c["cream"])                                  # 奶油色宽腰带
    B.box(-1, 1, -2, -1, 3, 5, c["cream"])                                  # 身前的结 + 垂下来的带尾
    B.put(-1, -2, 2, c["cream"]).face(0, -2, 4, FRONT, c["cream_d"])
    B.box(-3, -2, -1, 3, 1, 4, c["orange"])                                 # 右片长到膝
    B.box(-2, 0, 1, 3, 1, 3, c["orange"])
    B.tint(-3, 0, -1, 3, 1, 2, c["orange_d"])
    B.box(-5, 0, 3, 5, 3, 5, c["cream"])                                    # 右后腰的卷轴筒
    B.chamfer(-5, 0, 3, 5, 3, 5)
    B.tint(-5, -4, 3, 5, 3, 5, c["orange"]).tint(-1, 0, 3, 5, 3, 5, c["orange"])
    B.tint(-3, -2, 3, 5, 3, 5, c["gold"])
    legs(M, c["shoe"], c["cocoa"], h=3, sole=c["sole"])
    M.parts["footA"].face(1, -1, 0, FRONT, c["cream_d"])                    # 分趾
    M.parts["footB"].face(-2, -1, 0, FRONT, c["cream_d"])
    M.parts["footA"].face(1, 0, 2, PX, "#2C2022")                           # 工装裤侧袋
    arms(M, c["orange"], x=2, n=4, cuff=c["cream"])
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, -2, -1, 2), bangs2=(-3, 2))   # 侧分刘海偏向右边
    H.tint(-4, 4, 1, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.box(-4, -3, -2, 1, hz, hz + 1, c["hair"]).box(3, 4, -2, 1, hz, hz + 1, c["hair"])   # 两侧微卷到下巴
    H.box(-2, 3, 4, 6, hz + 1, hz + 4, c["hair"])                           # 脑后的低盘发
    H.cut(-2, -1, 5, 6, hz + 1, hz + 2).cut(2, 3, 5, 6, hz + 3, hz + 4)
    H.faces(-2, 3, 4, 6, hz + 3, hz + 4, TOP, c["hair_hi"])
    H.box(3, 4, -2, 0, hz + 4, hz + 5, c["clip"])                           # 左侧橙色方发夹
    face(M, eye="#D88A2A", glasses=c["frame"])
    team_scarf(M, team)
    M.pal = c
    return M
