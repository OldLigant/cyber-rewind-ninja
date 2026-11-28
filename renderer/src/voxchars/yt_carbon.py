# -*- coding: utf-8 -*-
"""Carbon（v6 终稿，照 art/v6/carbon.png）：六人里最高的瘦高青年。碳黑短发，右眉上一缕淡紫刘海；
深紫硬质倒三角披罩（两角翘出双肩，正面一道钛白 V 形镶边），肩胛后两片短短的稳定鳍；碳黑紧身上衣，一条斜胸带、银扣；
碳黑窄腿裤，右膝到小腿一块碳色硬壳，左前臂一只深紫终端；黑色分趾高帮靴、钛白鞋底。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "yt_carbon"
LABEL = "Carbon"
COLOR = "#6A2B68"
NOTES = ("深紫", ["深紫倒三角披罩", "右眉上一缕淡紫刘海", "肩后两片稳定鳍"])
PAL = dict(hair="#1E1E26", hair_hi="#3A3A4A", lilac="#D6C2FF", violet="#6A2B68", violet_d="#4A1C4C",
           white="#ECECF4", black="#201F29", shell="#43424F", gear="#2A2933", silver="#B8BCC8", slot="#C58CFF",
           shoe="#17161D", sole="#ECECF4")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=11)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 5, hz, c["black"])                                  # 紧身上衣
    B.tint(-2, 2, -1, 2, 5, 6, c["gear"])                                   # 腰带
    B.face(-1, -1, 5, FRONT, c["silver"])
    for i, (x, z) in enumerate(((-2, 6), (-1, 7), (0, 7), (1, 8))):         # 斜胸带 + 银色快拆扣
        B.face(x, -1, z, FRONT, c["silver"] if i == 2 else c["gear"])
    # 倒三角披罩：肩上最宽，往下收到胸口一个尖
    B.box(-5, 5, -2, 3, hz - 2, hz, c["violet"])
    B.box(-6, -4, -1, 2, hz - 1, hz + 1, c["violet"])                       # 两角翘出肩外
    B.box(4, 6, -1, 2, hz - 1, hz + 1, c["violet"])
    B.box(-3, 3, -2, 3, hz - 3, hz - 2, c["violet"])
    B.box(-1, 1, -2, -1, hz - 4, hz - 3, c["violet"])
    B.cut(-2, 2, -2, -1, hz - 1, hz)                                        # 领口在正面让出一块，露出黑衣
    B.tint(-5, 5, 1, 3, hz - 3, hz, c["violet_d"])                          # 背面暗一号
    for x, z in ((-3, hz - 2), (-2, hz - 3), (-1, hz - 4), (2, hz - 2), (1, hz - 3), (0, hz - 4)):   # 钛白 V 形镶边
        B.face(x, -2, z, FRONT, c["white"])
    B.faces(-6, -4, -1, 2, hz, hz + 1, TOP, c["white"]).faces(4, 6, -1, 2, hz, hz + 1, TOP, c["white"])
    for x0, sx in ((-4, -1), (3, 1)):                                       # 肩胛后两片稳定鳍：斜着从肩后探出来
        B.put(x0, 3, hz - 1, c["white"]).put(x0 + sx, 3, hz, c["white"]).put(x0 + 2 * sx, 3, hz + 1, c["gear"])
        B.face(x0 + sx, 3, hz, BACK, c["slot"])
    legs(M, c["shoe"], c["black"], h=5, sole=c["sole"])
    P = M.parts["footB"]                                                    # 右膝到小腿的碳色硬壳
    P.box(-2, -1, -1, 0, 2, 4, c["shell"])
    P.face(-2, -1, 3, FRONT, "#5A5968")
    M.parts["footA"].faces(1, 2, 0, 1, 2, 3, FRONT, c["gear"])              # 左小腿的绑带
    arms(M, c["black"], x=2, z_top=hz - 2, n=5)
    A = M.parts["armA"]                                                     # 左前臂的深紫终端 + 淡紫状态条
    A.tint(2, 3, 0, 1, hz - 6, hz - 4, c["violet_d"])
    A.faces(2, 3, 0, 1, hz - 6, hz - 4, PX, c["lilac"])
    H = head(M, c["hair"], c["hair_hi"], bangs=(-2, -1, 0, 1, 2), bangs2=(2,))
    H.put(-3, -3, hz + 3, c["lilac"]).put(-3, -3, hz + 2, c["lilac"])       # 右眉上那一缕淡紫刘海
    H.put(-2, -3, hz + 4, c["lilac"])
    for (x, y) in ((-3, -1), (-1, 0), (1, -1), (2, 1), (-2, 2)):            # 层次短发：头顶几撮翘起
        H.put(x, y, hz + 7, c["hair"])
    face(M, eye="#A855F7")
    team_scarf(M, team)
    M.pal = c
    return M
