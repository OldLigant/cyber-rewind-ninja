# -*- coding: utf-8 -*-
"""Fable（v6 终稿，照 art/v6/fable.png）：长线说书人。奶油色针织兜帽、帽顶两只尖耳，帽侧一枚金色圆形接收器；
铜棕色长发编成一条粗辫垂在左胸前；琥珀橙不对称羽织式外套（右片长到膝、左片到腰，袖口翻出奶油色），
奶油色宽腰带在身前打结垂下；可可色高领内搭和工装长裤，奶油色分趾运动鞋；右后腰横挂一只奶油色卷轴筒（橙色端盖、金环）。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "yt_fable"
LABEL = "Fable"
COLOR = "#EA6E31"
NOTES = ("琥珀橙", ["奶油色尖耳兜帽", "琥珀橙羽织外套 · 右片长到膝", "铜棕粗辫 · 后腰卷轴筒"])
PAL = dict(hair="#8A3A22", hair_d="#6A2A18", hair_hi="#B0543A", orange="#EC7230", orange_d="#C85A22",
           cream="#E6D4BA", cream_d="#CDB89A", cocoa="#3A2A2C", gold="#F2C14E", shoe="#E6D4BA", sole="#C9B59C")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=8)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 3, hz, c["orange"])                                 # 羽织外套
    B.box(-3, 3, 0, 2, hz - 1, hz, c["orange"])                             # 肩
    B.face(-1, -1, hz - 1, FRONT, c["cocoa"]).face(0, -1, hz - 1, FRONT, c["cocoa"])   # 交叉前襟露出可可色内搭
    B.face(0, -1, hz - 2, FRONT, c["cocoa"])
    B.tint(-2, 2, -1, 2, 4, 5, c["cream"])                                  # 奶油色宽腰带
    B.box(-1, 1, -2, -1, 3, 5, c["cream"])                                  # 身前的结 + 垂下来的带尾
    B.put(-1, -2, 2, c["cream"]).face(0, -2, 4, FRONT, c["cream_d"])
    B.box(-3, -2, -1, 3, 1, 4, c["orange"])                                 # 右片长到膝，往后飘一点
    B.box(-2, 0, 1, 3, 1, 3, c["orange"])
    B.tint(-3, 0, -1, 3, 1, 2, c["orange_d"])
    B.box(-5, 0, 3, 5, 3, 5, c["cream"])                                    # 右后腰横挂的卷轴筒
    B.chamfer(-5, 0, 3, 5, 3, 5)
    B.tint(-5, -4, 3, 5, 3, 5, c["orange"]).tint(-1, 0, 3, 5, 3, 5, c["orange"])        # 两头橙色端盖
    B.tint(-3, -2, 3, 5, 3, 5, c["gold"])                                   # 金环
    legs(M, c["shoe"], c["cocoa"], h=3, sole=c["sole"])
    M.parts["footA"].face(1, -1, 0, FRONT, c["cream_d"])                    # 分趾
    M.parts["footB"].face(-2, -1, 0, FRONT, c["cream_d"])
    M.parts["footA"].face(1, 0, 2, PX, "#2C2022")                           # 工装裤侧袋
    arms(M, c["orange"], x=2, n=4, cuff=c["cream"])
    M.parts["armA"].face(2, 0, hz - 2, PX, c["orange_d"])                   # 左手腕书签带的小尾巴
    H = head(M, c["hair"], None, bangs=(-3, -2, 1, 2), bangs2=(-3, 2))
    H.tint(-4, 4, -3, 4, hz + 4, hz + 7, c["cream"])                        # 针织兜帽：把头发外壳换成奶油色，贴着头
    H.tint(-4, 4, 1, 4, hz, hz + 4, c["cream"])                             # 后脑
    H.tint(-4, -3, -3, 1, hz + 1, hz + 4, c["cream"]).tint(3, 4, -3, 1, hz + 1, hz + 4, c["cream"])   # 两侧包住脸
    H.put(-3, -3, hz + 4, c["cream"]).put(2, -3, hz + 4, c["cream"])
    H.faces(-3, 3, -3, -2, hz + 4, hz + 5, FRONT, c["cream_d"])             # 帽檐的罗纹
    H.box(-4, -2, 0, 2, hz + 7, hz + 8, c["cream"]).box(2, 4, 0, 2, hz + 7, hz + 8, c["cream"])   # 帽顶两只尖耳
    H.box(-5, -4, -1, 1, hz + 2, hz + 4, c["gold"])                         # 帽侧的金色圆形接收器
    H.face(-5, -1, hz + 3, NX, c["cream"])
    T = M.part("tailR", (3.5, -2.5, hz + 3))                                # 铜棕粗辫：从帽檐下垂到左胸前
    for i, z in enumerate(range(hz + 2, hz - 4, -1)):
        y = -3 if z >= hz else -2
        T.put(3, y, z, c["hair"] if i % 2 == 0 else c["hair_d"])
    T.put(3, -2, hz - 4, c["cream"])                                        # 辫梢的发绳
    face(M, eye="#E08A1E")
    team_scarf(M, team)
    M.pal = c
    return M
