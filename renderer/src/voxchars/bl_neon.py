# -*- coding: utf-8 -*-
"""Neon（B 站版猫娘，照 art/bili_v2/neon.png，设计稿 art/bili_v2_design/family_gemini_catgirl.md）：
娇小活泼的电光猫少女。浅樱粉齐下巴外翘短发（盖住人耳，没有马尾、帽子和耳机）；头顶一对偏大、往外斜的霓虹粉猫耳（黑耳尖、白内耳，右耳一枚白紫耳夹）；
颈上一圈暗色颈环、正面一点电紫；霓虹粉宽袖短外套（白色肩片、敞开露黑衣），炭黑百褶短裙裤、斜挂粉腰带和半透明数据牌，右胯一枚电紫胶囊；
白色喇叭护腿缠粉带，黑粉白厚底鞋，黑色露指手套；身后一条蓬松大猫尾，往左后方高高翘起、尾梢往前卷（霓虹粉 → 电紫环 → 白尾尖）。
旧的 B 站 v1 版（= v6，耳机 + 高马尾）存在 bl_neon.py.bak_v1。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "bl_neon"
LABEL = "Neon"
COLOR = "#FB57AF"
NOTES = ("霓虹粉", ["粉色黑尖大猫耳 · 樱粉短发", "霓虹粉宽袖短外套 · 白肩片", "高翘的粉紫白蓬松大尾"])
PAL = dict(hair="#FFB0DE", hair_d="#EC86C6", hair_hi="#FFD3EF", pink="#FF4F8E", pink_d="#D63A78", white="#F5F5FC",
           char="#23202E", char_d="#18161F", violet="#9844F5", tag="#E6E2EC", ear="#FF4FA6", ear_tip="#23202E",
           shoe="#1D1C22", sole="#F5F5FC")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=6)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 2, hz, c["char"])                                   # 炭黑紧身上衣
    B.box(-3, 3, -2, 3, 2, 3, c["char"]).chamfer(-3, 3, -2, 3, 2, 3)        # 百褶短裙裤
    for x in (-2, 0, 2):
        B.faces(x, x + 1, -2, -1, 2, 3, FRONT, c["char_d"])
    B.tint(-2, 2, -1, 2, 3, 4, c["pink"])                                   # 斜挂的粉色宽腰带
    B.put(1, -1, 2, c["pink"])
    B.box(2, 3, -1, 0, 2, 3, c["tag"])                                      # 腰侧的半透明数据牌
    B.box(-4, -3, 0, 2, 3, 4, c["violet"])                                  # 右胯的电紫胶囊（让出后腰给尾巴）
    B.box(-3, 3, -1, 2, 4, hz, c["pink"])                                   # 霓虹粉短外套（敞开，前襟露黑衣）
    B.cut(-3, 3, -1, 0, 4, hz).box(-2, 2, -1, 0, 4, hz, c["char"])
    B.faces(-2, -1, -1, 0, 4, hz, FRONT, c["pink"]).faces(1, 2, -1, 0, 4, hz, FRONT, c["pink"])
    B.faces(-3, 3, -1, 2, hz - 1, hz, TOP, c["white"])                      # 两块白色肩片
    B.face(0, -1, hz - 1, FRONT, c["violet"])                               # 颈环正面的电紫小灯条
    legs(M, c["shoe"], c["white"], sole=c["sole"])
    for nm, x0 in (("footA", 1), ("footB", -2)):                            # 喇叭护腿 + 粉色交叉带
        P = M.parts[nm]
        P.slab(x0 - 0.22, x0 + 1.22, -0.22, 1.22, 0.75, 1.45, c["white"])
        P.face(x0, 0, 1, FRONT, c["pink"])
        P.face(x0, -1, 0, TOP, c["pink"])
    arms(M, c["pink"], c["char"], x=2, cuff=c["char"])                      # 宽袖 + 收紧的袖口 + 露指手套
    for nm, x0 in (("armA", 2), ("armB", -3)):
        M.parts[nm].slab(x0 - 0.25, x0 + 1.25, -0.25, 1.25, hz - 2.0, hz - 0.15, c["pink"])
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, -2, 0, 1, 2), bangs2=(-3, 2))
    H.tint(-4, 4, 1, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.box(-4, -3, -2, 2, hz - 1, hz + 1, c["hair"]).box(3, 4, -2, 2, hz - 1, hz + 1, c["hair"])   # 齐下巴，盖住人耳
    H.put(-5, 0, hz, c["hair"]).put(4, 0, hz, c["hair"])                    # 发尾外翘
    for x0, sg in ((-4, -1), (1, 1)):                                       # 偏大、往外斜的猫耳：三格宽的耳根坐在头顶外角上
        H.box(x0, x0 + 3, 0, 1, hz + 6, hz + 7, c["ear"])
        for k in range(3):
            H.face(x0 + k, 0, hz + 6, FRONT, c["white"])
        xo = x0 if sg < 0 else x0 + 2                                       # 外侧一格再长一格，黑耳尖
        xi = x0 + 1
        H.put(xo, 0, hz + 7, c["ear"]).put(xi, 0, hz + 7, c["ear"])
        H.face(xi, 0, hz + 7, FRONT, c["white"])
        H.put(xo + (-1 if sg < 0 else 1), 0, hz + 7, c["ear_tip"])
    H.face(-4, 0, hz + 6, NX, c["violet"])                                  # 右耳外侧的白紫耳夹
    T = M.part("tail", (0, 3, 3.5))                                         # 蓬松大猫尾：往左后方高高翘起，尾梢往前卷
    T.box(0, 2, 3, 5, 3, 5, c["pink"])
    T.box(1, 3, 4, 6, 4, 8, c["pink"])
    T.box(1, 3, 4, 6, 8, 9, c["violet"])                                    # 电紫环
    T.box(1, 3, 3, 5, 9, 11, c["white"])                                    # 白尾尖，往前卷
    T.put(1, 2, 10, c["white"])
    M.tail_swing = 1.2
    face(M, eye="#E0389A")
    team_scarf(M, team)
    M.pal = c
    return M
