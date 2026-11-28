# -*- coding: utf-8 -*-
"""生成几张"变量测试"用的地图：每张只把一个因素推到极端，和基准图 skydeck 对比着看规则的表现。
  foundry  铸造车间：掩体密集（44 个障碍物），坑很少        → 看场景破坏
  catwalk  栈桥：    坑多、路窄，掩体少                      → 看踢击、落坑、冲刺过坑
  thicket  线缆丛林：线缆丛占了大片地方，掩体和坑都少        → 看藏人和视野
  pitbox   小场：    20×13 米，几乎无遮无拦                  → 看场地大小和纯对枪
都是左右翻、上下翻对称（四人局），一对一用转 180 度的一对出生点；正中是平地（增幅装置）。
用法：python gen_variants.py <输出目录>"""
import os
import sys


def build(name, title, note, W, H, design, ffa0, duel0):
    QW, QH = W // 2, H // 2
    g = [["." for _ in range(W)] for _ in range(H)]

    def put(x0, y0, w, h, ch):
        for y in range(y0, y0 + h):
            for x in range(x0, x0 + w):
                if not (0 <= x < QW and 0 <= y < QH):
                    continue
                for (X, Y) in ((x, y), (W - 1 - x, y), (x, H - 1 - y), (W - 1 - x, H - 1 - y)):
                    g[Y][X] = ch

    design(put)
    Wm, Hm = W * 0.5, H * 0.5
    fx, fy = ffa0
    ffa = [(fx, fy), (Wm - fx, fy), (Wm - fx, Hm - fy), (fx, Hm - fy)]
    dx, dy = duel0
    duel = [(dx, dy), (Wm - dx, Hm - dy)]

    # ---- 校验
    def cell(mx, my):
        return g[int(my / 0.5)][int(mx / 0.5)]

    for (mx, my) in ffa + duel:
        cx, cy = int(mx / 0.5), int(my / 0.5)
        for yy in range(cy - 1, cy + 2):
            for xx in range(cx - 1, cx + 2):
                assert g[yy][xx] in '."', (name, "出生点旁边不是平地", mx, my, xx, yy, g[yy][xx])
    for (xx, yy) in ((W // 2, H // 2), (W // 2 - 1, H // 2 - 1), (W // 2, H // 2 - 1), (W // 2 - 1, H // 2)):
        assert g[yy][xx] == ".", (name, "正中要是平地")
    assert all(g[y][x] == g[y][W - 1 - x] == g[H - 1 - y][x] for y in range(H) for x in range(W)), name
    # 能站的地方要连成一片
    walk = {(x, y) for y in range(H) for x in range(W) if g[y][x] in '."'}
    st = [(int(ffa[0][0] / 0.5), int(ffa[0][1] / 0.5))]
    seen = set(st)
    while st:
        x, y = st.pop()
        for q in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
            if q in walk and q not in seen:
                seen.add(q)
                st.append(q)
    assert seen == walk, (name, "有走不到的地方", len(walk) - len(seen))
    # 障碍物个数（相连的墙格算一个）
    wl = {(x, y) for y in range(H) for x in range(W) if g[y][x] == "#"}
    nobj, left = 0, set(wl)
    while left:
        nobj += 1
        st = [left.pop()]
        while st:
            x, y = st.pop()
            for q in ((x + 1, y), (x - 1, y), (x, y + 1), (x, y - 1)):
                if q in left:
                    left.remove(q)
                    st.append(q)
    assert nobj <= 64, (name, nobj)
    cnt = {ch: sum(row.count(ch) for row in g) for ch in '.#~"'}
    tot = W * H
    L = ["CELL 500", "// %s：%s" % (title, note), "// TITLE " + title, "// CELL 0.5", "// THEME megastructure",
         "NAME " + name, "MODES 0 1",
         "SPAWN 0 " + " ".join("%g %g" % p for p in duel),
         "SPAWN 1 " + " ".join("%g %g" % p for p in ffa),
         "GRID %d %d" % (W, H)]
    L += ["".join(r) for r in g]
    info = dict(name=name, title=title, size="%g×%g 米" % (Wm, Hm), nobj=nobj, wall=cnt["#"] * 100.0 / tot, pit=cnt["~"] * 100.0 / tot,
                grass=cnt['"'] * 100.0 / tot)
    return "\n".join(L) + "\n", info, g


def corners(put, n):
    for k in range(n):
        put(0, k, n - k, 1, "~")


def foundry(put):
    corners(put, 4)
    put(0, 15, 3, 3, "~")                      # 左右两侧各一个大缺口
    put(14, 0, 4, 1, "~")
    for (x, y) in ((5, 4), (11, 3), (17, 6), (23, 3), (9, 9), (21, 10), (25, 14), (15, 12)):
        put(x, y, 2, 2, "#")                   # 机柜
    put(14, 8, 1, 4, "#")                      # 管道墙
    put(19, 2, 3, 1, "#")
    put(2, 12, 4, 1, "#")
    put(20, 15, 1, 3, "#")
    put(10, 14, 3, 2, '"')


def catwalk(put):
    corners(put, 5)
    # 一格格的坑把甲板切成几块平台，中间用 1～1.5 米宽的桥连着
    put(6, 4, 5, 3, "~")
    put(15, 2, 3, 5, "~")
    put(22, 5, 4, 3, "~")
    put(3, 11, 3, 5, "~")
    put(10, 10, 6, 3, "~")
    put(19, 11, 3, 5, "~")
    put(24, 12, 2, 2, "~")
    put(9, 16, 5, 2, "~")
    put(12, 6, 2, 2, "#")                      # 每个象限一台机柜、一段管道墙
    put(17, 9, 4, 1, "#")
    put(23, 2, 3, 2, '"')
    put(7, 8, 2, 2, '"')


def thicket(put):
    corners(put, 5)
    put(0, 13, 1, 4, "~")
    for (x, y, w, h) in ((4, 3, 6, 4), (14, 2, 5, 3), (20, 8, 6, 4), (6, 11, 5, 5), (15, 13, 6, 3), (24, 1, 3, 3)):
        put(x, y, w, h, '"')                   # 大片的线缆丛
    put(16, 8, 3, 3, "~")                      # 每个象限一口竖井
    put(12, 8, 2, 2, "#")
    put(22, 4, 2, 2, "#")
    put(11, 15, 1, 3, "#")


def pitbox(put):
    corners(put, 3)
    put(9, 0, 3, 1, "~")
    put(6, 8, 2, 2, "~")                       # 每个象限一个小坑
    put(12, 4, 2, 2, "#")                      # 一台机柜
    put(15, 9, 1, 3, "#")                      # 一小段管道墙
    put(4, 10, 5, 1, "#")                      # 两侧各一段横着的管道墙：挡住上下两个出生点之间的直线
    put(15, 1, 3, 2, '"')


MAPS = [
    ("foundry", "铸造车间", "掩体密集：机柜和管道墙一共 44 个，坑很少。看场景破坏。", 56, 36, foundry, (4.25, 1.75), (4.25, 8.75)),
    ("catwalk", "栈桥", "坑多路窄：甲板被坑切成几块平台，靠窄桥相连；掩体少。看踢击、落坑、冲刺过坑。", 56, 36, catwalk, (2.25, 2.75), (3.25, 8.75)),
    ("thicket", "线缆丛林", "线缆丛占了大片地方（能藏人、打不坏），掩体和坑都少。看藏人和视野。", 56, 36, thicket, (3.25, 2.25), (4.25, 8.75)),
    ("pitbox", "小场", "20×13 米的小场地，几乎无遮无拦。看场地大小和纯对枪。", 40, 26, pitbox, (3.25, 1.25), (3.25, 6.25)),
]

if __name__ == "__main__":
    out = sys.argv[1]
    for (name, title, note, W, H, design, ffa0, duel0) in MAPS:
        txt, info, g = build(name, title, note, W, H, design, ffa0, duel0)
        open(os.path.join(out, name + ".txt"), "w", encoding="utf-8", newline="\n").write(txt)
        print("== %s（%s）%s  障碍物 %d 个  墙 %.1f%%  坑 %.1f%%  线缆丛 %.1f%%" % (name, title, info["size"], info["nobj"], info["wall"],
                                                                         info["pit"], info["grass"]))
        print("\n".join("".join(r) for r in g))
