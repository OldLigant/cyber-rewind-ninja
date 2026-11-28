# -*- coding: utf-8 -*-
"""Carbon（B 站版猫娘，照 art/bili_v2/carbon.png，设计稿 art/bili_v2_design/family_gemini_catgirl.md）：
六人里最高的黑猫系成年女性。碳黑齐锁骨波波头（盖住人耳），右眉上一大缕淡紫挑染；头顶一对修长尖猫耳（碳黑、深紫耳尖、淡紫内耳，左耳一枚银夹）；
深曜紫平展硬肩短外套（钛白 V 形开襟包边），碳黑高领紧身衣和锥形长裤；左腕终端，右膝到小腿碳色硬壳，左小腿淡紫绑带；黑色分趾短靴、钛白鞋底；
身后一条细长猫尾，往右后方低低地弯出去（碳黑 → 深紫 → 淡紫尾尖，尾根一圈银环）。旧的 B 站 v1 版（无猫耳、带肩鳍）存在 bl_carbon.py.bak_v1。"""
from voxkit import Model, head, face, legs, arms, team_scarf, FRONT, BACK, TOP, PX, NX

KEY = "bl_carbon"
LABEL = "Carbon"
COLOR = "#6F2262"
NOTES = ("深曜紫", ["修长尖猫耳 · 右侧淡紫挑染", "深紫平展硬肩短外套 · 钛白 V 边", "细长黑紫猫尾 · 淡紫尾尖"])
PAL = dict(hair="#2A2632", hair_d="#1C1922", hair_hi="#4A4458", lilac="#DCC2EE", violet="#7E2A5C", violet_d="#5A1E44",
           white="#ECECF4", black="#201F29", shell="#43424F", gear="#2A2933", silver="#B8BCC8", ear_in="#DCC2EE",
           shoe="#17161D", sole="#ECECF4")


def build(team=None):
    c = PAL
    M = Model(KEY, hz=11)
    hz = M.hz
    B = M.part("body")
    B.box(-2, 2, -1, 2, 5, hz, c["black"])                                  # 高领紧身衣
    B.tint(-2, 2, -1, 2, 5, 6, c["gear"])                                   # 腰带 + 银扣
    B.face(-1, -1, 5, FRONT, c["silver"])
    for i, (x, z) in enumerate(((-2, 6), (-1, 7), (0, 7), (1, 8))):         # 斜胸带
        B.face(x, -1, z, FRONT, c["silver"] if i == 2 else c["gear"])
    # 深曜紫短外套：平展硬肩（不再有肩鳍），只到胸下
    B.box(-3, 3, -2, 3, hz - 3, hz, c["violet"])
    B.box(-5, -3, -1, 2, hz - 2, hz, c["violet"])
    B.box(3, 5, -1, 2, hz - 2, hz, c["violet"])
    B.cut(-1, 1, -2, -1, hz - 3, hz)                                        # 前襟敞开，露出黑衣
    B.tint(-3, 3, 1, 3, hz - 3, hz, c["violet_d"])                          # 背面暗一号
    for x, z in ((-2, hz - 1), (-2, hz - 2), (-2, hz - 3), (1, hz - 1), (1, hz - 2), (1, hz - 3)):   # 钛白开襟包边
        B.face(x, -2, z, FRONT, c["white"])
    B.faces(-5, -3, -1, 2, hz - 1, hz, TOP, c["white"]).faces(3, 5, -1, 2, hz - 1, hz, TOP, c["white"])
    legs(M, c["shoe"], c["black"], h=5, sole=c["sole"])
    P = M.parts["footB"]                                                    # 右膝到小腿的碳色硬壳
    P.box(-2, -1, -1, 0, 2, 4, c["shell"])
    P.face(-2, -1, 3, FRONT, "#5A5968")
    M.parts["footA"].tint(1, 2, 0, 1, 2, 3, c["lilac"])                     # 左小腿的淡紫绑带
    arms(M, c["black"], x=2, z_top=hz - 1, n=5)
    for nm in ("armA", "armB"):                                             # 深紫上袖（到肘下）
        M.parts[nm].tint(-3, 3, 0, 1, hz - 3, hz - 1, c["violet"])
    A = M.parts["armA"]                                                     # 左腕终端 + 淡紫状态条
    A.tint(2, 3, 0, 1, hz - 5, hz - 4, c["white"])
    A.faces(2, 3, 0, 1, hz - 5, hz - 4, PX, c["lilac"])
    H = head(M, c["hair"], c["hair_hi"], bangs=(-3, -2, -1, 1, 2), bangs2=(-3, 2))
    H.box(-4, -3, -2, 3, hz - 2, hz, c["hair"]).box(3, 4, -2, 3, hz - 2, hz, c["hair"])   # 齐锁骨，盖住人耳
    H.box(-3, 3, 2, 4, hz - 2, hz, c["hair_d"])                             # 后颈的发
    for (x, y, z) in ((-2, -3, hz + 4), (-3, -3, hz + 3), (-3, -3, hz + 2), (-4, -2, hz + 1), (-4, -2, hz),
                      (-4, -2, hz - 1)):                                    # 右侧淡紫挑染
        H.put(x, y, z, c["lilac"])
    for x0, sg in ((-3, -1), (1, 1)):                                       # 修长尖猫耳：两格宽的耳根，往上收成一格的尖
        H.box(x0, x0 + 2, 0, 1, hz + 7, hz + 8, c["hair"])
        H.face(x0, 0, hz + 7, FRONT, c["ear_in"]).face(x0 + 1, 0, hz + 7, FRONT, c["ear_in"])
        xt = x0 if sg < 0 else x0 + 1                                       # 耳尖偏外侧
        H.put(xt, 0, hz + 8, c["violet"])                                  # 深紫耳尖（高出头顶两格）
    H.face(2, 0, hz + 8, PX, c["silver"])                                   # 左耳的银色矩形耳夹
    T = M.part("tail", (0, 3, 5.5))                                         # 细长猫尾：从后腰往右后方低低地弯出去
    T.box(-1, 0, 3, 4, 5, 6, c["hair"])
    T.face(-1, 3, 5, BACK, c["silver"])                                     # 尾根银环
    T.box(-2, -1, 4, 5, 4, 6, c["hair"])
    T.box(-3, -2, 5, 6, 3, 5, c["violet"])
    T.box(-4, -3, 5, 6, 2, 4, c["violet"])
    T.box(-5, -4, 5, 6, 2, 3, c["lilac"])                                   # 尾尖轻轻上挑
    T.put(-5, 5, 3, c["lilac"])
    M.tail_swing = 0.8
    face(M, eye="#A060E8")
    team_scarf(M, team)
    M.pal = c
    return M
