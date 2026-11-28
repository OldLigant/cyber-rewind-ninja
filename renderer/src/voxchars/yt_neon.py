# -*- coding: utf-8 -*-
"""Neon（v6 终稿，照 art/v6/neon.png）：娇小活泼的少女。樱粉色头发，右侧一束蓬松高马尾甩向外上方，左侧一缕齐下巴的发；
黑白头戴式耳机、耳罩上一圈霓虹粉灯；霓虹粉短款风衣半敞、泡泡袖，两块白色肩片；炭黑紧身上衣和百褶短裙，斜挂粉色腰带；
白色喇叭护腿缠粉带，黑粉白厚底运动鞋，炭黑露指手套，后腰一枚电紫胶囊。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "yt_neon"
LABEL = "Neon"
COLOR = "#FC50A0"
NOTES = ("霓虹粉", ["右侧蓬松高马尾", "黑白耳机 · 粉色灯圈", "霓虹粉泡泡袖短外套"])
PAL = dict(hair="#FFACE2", hair_d="#EC86C6", hair_hi="#FFD3EF", pink="#FF4F8E", pink_d="#D63A78", white="#F5F5FC",
           char="#23202E", char_d="#18161F", phone="#1D1C22", violet="#9844F5", tag="#E6E2EC",
           shoe="#1D1C22", sole="#F5F5FC")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=6)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 2, hz, c["char"])                                   # 炭黑紧身上衣
    B.box(-3, 3, -2, 3, 2, 3, c["char"]).chamfer(-3, 3, -2, 3, 2, 3)        # 百褶短裙
    for x in (-2, 0, 2):
        B.faces(x, x + 1, -2, -1, 2, 3, FRONT, c["char_d"])                 # 褶子：隔一格暗一格
    B.tint(-2, 2, -1, 2, 3, 4, c["pink"])                                   # 斜挂的粉色宽腰带
    B.put(1, -1, 2, c["pink"])
    B.box(2, 3, -1, 0, 2, 3, c["tag"])                                      # 腰侧的半透明数据牌
    B.box(-2, 1, 2, 3, 3, 4, c["violet"])                                   # 后腰的电紫胶囊
    B.tint(-3, 3, -1, 2, 4, hz, c["pink"])                                  # 霓虹粉短外套（敞开，前襟露黑衣）
    B.box(-3, 3, -1, 2, 4, hz, c["pink"])
    B.cut(-3, 3, -1, 0, 4, hz).box(-2, 2, -1, 0, 4, hz, c["char"])
    B.faces(-2, -1, -1, 0, 4, hz, FRONT, c["pink"]).faces(1, 2, -1, 0, 4, hz, FRONT, c["pink"])
    B.faces(-3, 3, -1, 2, hz - 1, hz, TOP, c["white"])                      # 两块白色肩片
    legs(M, c["shoe"], c["white"], sole=c["sole"])
    for nm, x0 in (("footA", 1), ("footB", -2)):                            # 喇叭护腿：下沿往外张一圈 + 粉色交叉带
        P = M.parts[nm]
        P.slab(x0 - 0.22, x0 + 1.22, -0.22, 1.22, 0.75, 1.45, c["white"])
        P.face(x0, 0, 1, FRONT, c["pink"])
        P.face(x0, -1, 0, TOP, c["pink"])
    arms(M, c["pink"], c["char"], x=2, cuff=c["char"])                      # 泡泡袖 + 收紧的袖口 + 露指手套
    for nm, x0 in (("armA", 2), ("armB", -3)):
        M.parts[nm].slab(x0 - 0.25, x0 + 1.25, -0.25, 1.25, hz - 2.0, hz - 0.15, c["pink"])
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, -2, 0, 1, 2), bangs2=(-3, 2))
    H.tint(-4, 4, 1, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.box(3, 4, -3, -1, hz - 1, hz + 3, c["hair"])                          # 左侧齐下巴的一缕
    for x0 in (-5, 4):                                                      # 耳机：两只耳罩 + 头顶的宽头梁
        H.box(x0, x0 + 1, -1, 2, hz + 1, hz + 4, c["phone"])
        H.face(x0, 0, hz + 2, PX if x0 > 0 else NX, c["pink"])
        H.faces(x0, x0 + 1, -1, 2, hz + 3, hz + 4, PX if x0 > 0 else NX, c["white"])
    H.box(-4, 4, 0, 2, hz + 7, hz + 8, c["phone"]).box(-5, -4, 0, 2, hz + 4, hz + 7, c["phone"])
    H.box(4, 5, 0, 2, hz + 4, hz + 7, c["phone"])
    T = M.part("tailL", (-4.5, 1.5, hz + 5))                                # 右侧高马尾：甩向外上方的一大团
    T.box(-6, -4, 0, 3, hz + 4, hz + 6, c["hair"])
    T.box(-8, -6, 0, 3, hz + 3, hz + 7, c["hair"])
    T.box(-9, -8, 1, 2, hz + 2, hz + 5, c["hair_d"])
    T.cut(-8, -7, 0, 1, hz + 6, hz + 7).cut(-8, -7, 2, 3, hz + 3, hz + 4)
    T.box(-5, -4, 0, 2, hz + 5, hz + 6, c["pink"])                          # 发圈
    face(M, eye="#E0389A")
    team_scarf(M, team)
    M.pal = c
    return M
