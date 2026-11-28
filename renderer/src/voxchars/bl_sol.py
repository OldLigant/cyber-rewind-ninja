# -*- coding: utf-8 -*-
"""Sol（B 站版，照 art/bili_v1/sol.png）：个子最小的十岁女孩。浅薄荷色短发、头顶一根呆毛从帽子开口翘出来，
两侧低低的两个小辫扎深绿蝴蝶结；钴蓝棒球帽反戴（白色调节带），左耳一只青柠圆耳盘；
钴蓝宽松教练夹克敞开、里面白 T，右下一只白色大口袋、拉链头青柠；靛蓝工装五分裤、一侧青柠小带；
两块白色护膝、灰袜，钴蓝白高帮板鞋；白手套。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "bl_sol"
LABEL = "Sol"
COLOR = "#3645C2"
NOTES = ("钴蓝", ["反戴钴蓝帽 · 呆毛 · 两个小辫", "左耳青柠色圆耳盘", "钴蓝教练夹克 · 白护膝"])
PAL = dict(hair="#BCD6B8", hair_d="#98B894", bow="#2E8A44", cap="#3A4AC2", cap_d="#283080", lime="#D9ED58",
           white="#F2F0F8", blue="#3A4AC2", blue_d="#2A389C", navy="#2A2E66", sock="#A6A8B4",
           shoe="#3A4AC2", sole="#F2F0F8", black="#22233A", clip="#A8C8A0")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=5)
    hz = M.hz
    B = M.part("body")
    B.box(-3, 3, -1, 2, 2, 3, c["navy"])                                    # 宽松的靛蓝五分裤
    B.face(2, -1, 2, FRONT, c["lime"])                                      # 一侧青柠小带
    B.box(-3, 3, -1, 2, 3, hz, c["blue"])                                   # 宽松教练夹克
    B.faces(-1, 1, -1, 0, 3, hz, FRONT, c["white"])                         # 敞开的前襟露出白 T
    B.face(-3, -1, 3, FRONT, c["white"]).face(-2, -1, 3, FRONT, c["white"])   # 右下的白色大口袋
    B.face(1, -1, 4, FRONT, c["black"])                                     # 左胸的深色贴片
    B.face(0, -1, 3, FRONT, c["lime"])                                      # 青柠拉链头
    B.box(-2, 2, 2, 3, hz - 1, hz, c["blue_d"])                             # 后领
    legs(M, c["shoe"], c["sock"], sole=c["sole"])
    for nm, x0 in (("footA", 1), ("footB", -2)):                            # 白护膝
        P = M.parts[nm]
        P.vox[(x0, -1, 1)] = c["white"]
        P.face(x0, 0, 0, BACK, c["white"])
    arms(M, c["blue"], c["white"], x=3, n=3)                                # 宽袖 + 白手套
    H = head(M, c["hair"], None, bangs=(-3, -2, 0, 1, 2), bangs2=(-3, 2))
    H.tint(-4, 4, 0, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.box(-4, 4, -2, 4, hz + 5, hz + 7, c["cap"])                           # 反戴的帽身（露出前面的刘海）
    H.box(-3, 3, -1, 3, hz + 7, hz + 8, c["cap"])
    H.cut(-4, -3, -2, -1, hz + 5, hz + 7).cut(3, 4, -2, -1, hz + 5, hz + 7)
    H.faces(-3, 3, -2, -1, hz + 5, hz + 6, FRONT, c["white"])               # 帽子前沿的白色调节带
    H.cut(-1, 1, -1, 1, hz + 7, hz + 8)                                     # 调节带上方的开口，呆毛从这里翘出来
    H.put(0, 0, hz + 7, c["hair"]).put(0, 0, hz + 8, c["hair"])   # 呆毛只露出帽顶一格，不比 Neon 高
    H.box(-3, 3, 4, 7, hz + 4, hz + 5, c["cap_d"])                          # 朝后的帽檐
    H.cut(-3, -2, 6, 7, hz + 4, hz + 5).cut(2, 3, 6, 7, hz + 4, hz + 5)
    H.box(4, 5, -1, 2, hz + 1, hz + 4, c["white"])                          # 左耳的青柠圆耳盘
    H.faces(4, 5, -1, 2, hz + 1, hz + 4, PX, c["lime"])
    H.face(2, -3, hz + 4, FRONT, c["clip"])                                 # 刘海上的薄荷小发夹
    for nm, sg in (("tailL", 1), ("tailR", -1)):                            # 两侧低低的小辫 + 深绿蝴蝶结
        x0 = 4 if sg > 0 else -6
        T = M.part(nm, (4 * sg, 2, hz + 1))
        T.box(x0, x0 + 2, 1, 3, hz - 1, hz + 1, c["hair"])
        xb = 4 if sg > 0 else -5
        T.box(xb, xb + 1, 1, 3, hz + 1, hz + 2, c["bow"])
    face(M, eye="#3FAE4A")
    team_scarf(M, team)
    M.pal = c
    return M
