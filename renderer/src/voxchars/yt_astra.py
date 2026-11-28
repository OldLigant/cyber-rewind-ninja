# -*- coding: utf-8 -*-
"""Astra（v6 终稿，照 art/v6/astra.png）：第二高的修长女性，夜骑领航员。银灰头发侧分全梳向后、露额，右后颈一束折起来的低马尾；
冰蓝长袖连体骑行服，外面一件敞开的雾白无袖短马甲（两片前襟中间露一道冰蓝，一侧下摆长一点，一片前襟有网眼口袋）；
细的石墨蓝腰带、侧挂一只扁平地图包；冰蓝直筒裤，一侧大腿外侧一块板岩蓝面料，小腿内侧炭色；黑色分趾骑行靴。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "yt_astra"
LABEL = "Astra"
COLOR = "#9EBACE"
NOTES = ("冰蓝", ["银灰侧分 · 折起的低马尾", "雾白无袖短马甲", "冰蓝连体骑行服"])
PAL = dict(hair="#AEB6B8", hair_d="#868F93", hair_hi="#D2D8D9", ice="#7AA6C6", ice_d="#628AA8", pearl="#E2E5E8",
           mesh="#C3CCD6", graphite="#303744", slate="#637E97", char="#2A2E36", boot="#1F2228", sole="#8A9098",
           metal="#7D828C")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=10)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 4, hz, c["ice"])                                    # 冰蓝骑行服
    B.box(-3, 3, 0, 2, hz - 1, hz, c["ice"])                                # 肩
    B.box(-2, 2, -1, 2, 6, hz - 1, c["pearl"])                              # 雾白无袖马甲
    B.faces(-1, 1, -1, 0, 6, hz - 1, FRONT, c["ice"])                       # 两片前襟中间露出一道冰蓝
    B.face(1, -1, 6, FRONT, c["mesh"])                                      # 网眼口袋
    B.tint(-2, 2, -1, 2, 5, 6, c["graphite"])                               # 细腰带 + 偏一边的扣
    B.face(0, -1, 5, FRONT, c["metal"])
    B.put(-2, -1, 5, c["pearl"])                                            # 一侧前襟下摆长一格
    B.box(-3, -2, -1, 1, 4, 6, c["slate"])                                  # 侧挂的扁平地图包 + 冰蓝小窗
    B.face(-3, -1, 5, FRONT, c["ice"]).face(-3, 0, 5, NX, c["ice"])
    B.box(-2, 2, 2, 3, 5, 6, c["graphite"])                                 # 后腰的记录模块
    legs(M, c["boot"], c["ice"], h=4, sole=c["sole"])
    M.parts["footB"].faces(-2, -1, 0, 1, 2, 4, NX, c["slate"])              # 一侧大腿外侧的板岩蓝面料
    M.parts["footB"].face(-2, 0, 3, FRONT, c["slate"])
    for nm, x0 in (("footA", 1), ("footB", -2)):                            # 小腿内侧炭色
        M.parts[nm].faces(x0, x0 + 1, 0, 1, 1, 2, NX if x0 > 0 else PX, c["char"])
    arms(M, c["ice"], x=2, n=5)
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, 2), bangs2=(-3,))     # 侧分全梳向后，露额
    H.tint(-4, 4, 1, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.put(1, -3, hz + 4, c["hair_hi"]).put(-1, -3, hz + 5, c["hair_hi"])
    T = M.part("tailL", (-2.5, 3.5, hz + 1))                                # 右后颈的折叠低马尾：一截扁扁的银色，贴着颈后
    T.box(-3, -1, 3, 4, hz, hz + 1, c["graphite"])                          # 深色布箍
    T.box(-4, -1, 3, 5, hz - 2, hz, c["hair"])                              # 往下一段
    T.box(-4, -2, 4, 5, hz, hz + 2, c["hair_d"])                            # 折回来朝上的发梢
    face(M, eye="#749C90")
    team_scarf(M, team)
    M.pal = c
    return M
