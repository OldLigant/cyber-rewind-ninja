# -*- coding: utf-8 -*-
"""生成开阔地图 skydeck（56×36 格 = 28×18 米，左右翻、上下翻都对称，支持 1v1 和四人局）。
只写左上四分之一的设计，其余三块由翻转得到。用法：python gen_skydeck.py <输出文件> [<输出文件> ...]"""
import sys

W, H = 56, 36
QW, QH = W // 2, H // 2
g = [["." for _ in range(W)] for _ in range(H)]


def put(x0, y0, w, h, ch):
    for y in range(y0, y0 + h):
        for x in range(x0, x0 + w):
            if not (0 <= x < QW and 0 <= y < QH):
                continue
            for (X, Y) in ((x, y), (W - 1 - x, y), (x, H - 1 - y), (W - 1 - x, H - 1 - y)):
                g[Y][X] = ch


# 四角斜切
for k in range(5):
    put(0, k, 5 - k, 1, "~")
# 上沿一段检修缺口、左沿一个对接口
put(17, 0, 5, 1, "~")
put(0, 12, 1, 4, "~")
# 每个象限一口竖井（3×3 格 = 1.5 米见方）
put(9, 6, 3, 3, "~")
# 正中留一条 3 米宽的通道（60 秒后增幅装置出现在这里），左右各一口反应井（3×4 格 = 1.5×2 米）
put(22, 16, 3, 2, "~")
# 掩体：很少的几块，留出大片空地
put(16, 4, 2, 2, "#")       # 象限里一台机柜
put(20, 11, 1, 4, "#")      # 一段竖着的管道墙
put(5, 13, 2, 2, "#")       # 靠边的一台机柜
put(24, 10, 2, 2, "#")      # 中间通道口的一台机柜
put(9, 2, 4, 1, "#")        # 靠上沿的一段横着的管道墙
# 线缆丛（能藏人）：每个象限一小片
put(12, 12, 4, 3, '"')
put(24, 4, 4, 2, '"')       # 上下沿中间各一长条

L = ["CELL 500",
     "// 天台甲板：一块开阔的八角形钢甲板。四个象限各有一口竖井，正中通道两侧各一口反应井；",
     "// 机柜和管道墙能被飞刀打坏（挨 2 刀碎），越打越空；线缆丛打不坏，能藏人。正中的通道 60 秒后出现增幅装置。",
     "// TITLE 天台甲板", "// CELL 0.5", "// THEME megastructure",
     "NAME skydeck", "MODES 0 1",
     "SPAWN 0 4.25 8.75 23.75 9.25",
     "SPAWN 1 3.25 2.75 24.75 2.75 24.75 15.25 3.25 15.25",   # 上下两个出生点相距 12.5 米，在飞刀射程（9 米）以外
     "GRID %d %d" % (W, H)]
L += ["".join(r) for r in g]
txt = "\n".join(L) + "\n"
for p in sys.argv[1:]:
    open(p, "w", encoding="utf-8", newline="\n").write(txt)
print("\n".join("".join(r) for r in g))
for (mx, my) in ((4.25, 8.75), (23.75, 9.25), (3.25, 2.75), (24.75, 2.75), (24.75, 15.25), (3.25, 15.25)):
    c = g[int(my / 0.5)][int(mx / 0.5)]
    assert c == ".", (mx, my, c)
assert g[H // 2][W // 2] == "." and g[H // 2 - 1][W // 2 - 1] == ".", "正中要是平地（增幅装置）"
assert all(g[y][x] == g[y][W - 1 - x] == g[H - 1 - y][x] for y in range(H) for x in range(W))
