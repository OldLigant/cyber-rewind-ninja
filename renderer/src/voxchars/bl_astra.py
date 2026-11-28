# -*- coding: utf-8 -*-
"""Astra（B 站版，照 art/bili_v1/astra.png）：第二高的修长女性。浅薄荷色过膝大波浪长发（大部分垂在身后、右肩前一束），
左后脑一只深绿丝带结；冰蓝斜裁短风衣（高翻领、黑色内搭）、深色腰带，左胯一片冰蓝斜切围片带深色口袋；
石墨蓝直筒裤、裤脚翻边；黑色低帮分趾靴。"""
from voxkit import Model, head, face, legs, arms, hair_back, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "bl_astra"
LABEL = "Astra"
COLOR = "#A4C3DB"
NOTES = ("冰蓝", ["薄荷色过膝大波浪", "冰蓝斜裁短风衣", "左胯冰蓝围片 · 石墨直筒裤"])
PAL = dict(hair="#B2C9AE", hair_d="#8EAA8A", hair_hi="#D2E2CE", bow="#2E6B44", ice="#9CC6E6", ice_d="#7CA8CC",
           black="#24262E", graphite="#3E4757", graphite_l="#56607A", belt="#2A2E36", boot="#1F2228", sole="#5A606A",
           metal="#9098A4")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=10)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 4, hz, c["graphite"])                               # 直筒裤的胯部
    B.box(-2, 2, -1, 2, 6, hz, c["ice"])                                    # 冰蓝短风衣
    B.box(-3, 3, 0, 2, hz - 1, hz, c["ice"])                                # 肩
    B.box(-2, 1, -2, 2, hz - 1, hz + 1, c["ice"])                           # 高翻领（偏一边）
    B.face(0, -1, hz - 2, FRONT, c["black"]).face(-1, -1, hz - 2, FRONT, c["black"])   # 黑色内搭
    B.face(1, -1, hz - 3, FRONT, c["ice_d"]).face(1, -1, 7, FRONT, c["metal"])          # 斜门襟 + 扣
    B.tint(-2, 2, -1, 2, 5, 6, c["belt"])                                   # 腰带
    B.face(0, -1, 5, FRONT, c["metal"])
    B.box(1, 3, -2, 1, 3, 6, c["ice"])                                      # 左胯的斜切围片
    B.cut(2, 3, -2, -1, 3, 4)
    B.face(2, -2, 4, FRONT, c["black"])                                     # 围片上的深色口袋
    legs(M, c["boot"], c["graphite"], h=4, sole=c["sole"])
    for nm, x0 in (("footA", 1), ("footB", -2)):                            # 裤脚翻边 + 分趾
        P = M.parts[nm]
        P.tint(x0, x0 + 1, 0, 1, 1, 2, c["graphite_l"])
    arms(M, c["ice"], x=2, n=5, cuff=c["black"])
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, -2, 2), bangs2=(-3, 2))
    H.tint(-4, 4, 1, 4, hz, hz + 2, c["hair_d"], only=c["hair"])
    H.box(-5, -4, 0, 3, hz - 3, hz + 4, c["hair"])                         # 右肩前垂下的一束
    H.box(-5, -4, 0, 3, hz - 4, hz - 3, c["hair_hi"])
    H.box(4, 5, 0, 3, hz, hz + 4, c["hair"])                                # 左侧蓬出来的卷
    H.box(3, 5, 2, 4, hz + 5, hz + 7, c["bow"])                             # 左后脑的深绿丝带结
    H.put(4, 4, hz + 4, c["bow"])
    hair_back(M, c["hair"], -5, 5, z0=1, z1=hz + 4, y0=3, y1=6, wavy=True, tip=c["hair_hi"], tip_rows=1,
              shade=c["hair_d"], shade_rows=3)                              # 过膝的大波浪
    M.hair_swing = 0.7
    face(M, eye="#5E9C7A")
    team_scarf(M, team)
    M.pal = c
    return M
