# -*- coding: utf-8 -*-
"""Sol（v6 终稿，照 art/v6/sol.png）：个子最小的少年短跑手。靛紫色短发，钴蓝棒球帽反戴（白色调节带、帽檐朝后），
左耳一只青柠色圆耳盘；钴蓝无袖竞速背心（翻领、青柠内领）、白色宽胸带绕过一侧肩、青柠方扣，白色短袖片；
右肘一块蓝护肘，白色短手套；钴蓝短裤外侧一道白条，两块白色硬壳膝甲，蓝白厚底跑鞋带一点青柠。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "yt_sol"
LABEL = "Sol"
COLOR = "#3853CF"
NOTES = ("钴蓝", ["反戴的钴蓝帽", "左耳青柠色圆耳盘", "白胸带 · 两块白膝甲"])
PAL = dict(hair="#514589", hair_d="#342D6C", cap="#3853CF", cap_d="#283080", lime="#D9ED58", white="#EBE9F8",
           blue="#3853CF", blue_d="#283080", shoe="#3853CF", sole="#EBE9F8", black="#22233A")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=5)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 2, hz, c["blue"])                                   # 背心 + 短裤
    B.faces(-2, 2, -1, 0, 2, 3, FRONT, c["blue_d"])
    B.face(-2, -1, 2, FRONT, c["white"]).face(-2, 0, 2, NX, c["white"])     # 短裤外侧白条
    B.face(1, -1, 2, FRONT, c["white"]).face(1, 0, 2, PX, c["white"])
    B.tint(-2, 2, -1, 2, 3, 4, c["white"])                                  # 绕过肋下的白胸带
    B.face(-1, -1, 4, FRONT, c["white"])                                    # 斜着翻上一侧肩
    B.face(0, -1, 3, FRONT, c["lime"])                                      # 青柠方扣
    B.box(-3, 3, 0, 2, hz - 1, hz, c["white"])                              # 白色短袖片
    B.box(-2, 2, -1, 3, hz - 1, hz, c["blue"])                              # 翻领
    B.face(1, -1, hz - 1, FRONT, c["lime"])                                 # 青柠内领（不对称）
    legs(M, c["shoe"], c["black"], sole=c["sole"])
    for nm, x0 in (("footA", 1), ("footB", -2)):                            # 白色硬壳膝甲 + 鞋跟一点青柠
        P = M.parts[nm]
        P.vox[(x0, 0, 1)] = c["white"]
        P.vox[(x0, -1, 1)] = c["white"]
        P.face(x0, 0, 0, BACK, c["lime"])
    arms(M, M.skin, c["white"], x=2, n=3)                                   # 白短袖、光胳膊、白手套
    for nm in ("armA", "armB"):
        M.parts[nm].tint(-3, 3, 0, 1, hz - 1, hz, c["white"])
    M.parts["armB"].tint(-3, -2, 0, 1, hz - 2, hz - 1, c["blue"])           # 右肘的蓝护肘
    H = head(M, c["hair"], None, bangs=(-3, -2, 0, 1, 2), bangs2=(-3, 2))
    H.tint(-4, 4, 0, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.put(3, -3, hz + 1, c["hair"])                                         # 侧边一撮翘起
    H.box(-4, 4, -2, 4, hz + 5, hz + 7, c["cap"])                           # 帽身（露出前面的刘海）
    H.box(-3, 3, -1, 3, hz + 7, hz + 8, c["cap"])
    H.cut(-4, -3, -2, -1, hz + 5, hz + 7).cut(3, 4, -2, -1, hz + 5, hz + 7)
    H.faces(-3, 3, -2, -1, hz + 5, hz + 6, FRONT, c["white"])               # 帽子前沿的白色调节带
    H.box(-3, 3, 4, 7, hz + 4, hz + 5, c["cap_d"])                          # 朝后的帽檐
    H.cut(-3, -2, 6, 7, hz + 4, hz + 5).cut(2, 3, 6, 7, hz + 4, hz + 5)
    H.box(4, 5, -1, 2, hz + 1, hz + 4, c["white"])                          # 左耳的青柠圆耳盘（白框）
    H.faces(4, 5, -1, 2, hz + 1, hz + 4, PX, c["lime"])
    H.face(4, 0, hz + 2, PX, c["black"])
    face(M, eye="#3F8FE0")
    team_scarf(M, team)
    M.pal = c
    return M
