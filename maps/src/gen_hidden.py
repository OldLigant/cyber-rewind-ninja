# -*- coding: utf-8 -*-
"""生成正式比赛用的三张不公开地图（选手包里没有，只有地图元素和公开图一样）。
和公开的五张"各把一个因素推到极端"不同，这三张是几种元素混着来，尺寸也各不相同：
  crossyard  十字院：28×18 米，长管道墙围着正中，掩体、坑、线缆丛都有
  moat       环壕：  24×16 米，正中是被壕沟围住的小岛，只有四座桥进出
  longhall   长廊：  30×14 米，又宽又扁，两排立柱（引擎限制地图最宽 60 格）
都是左右翻、上下翻对称；校验和 gen_variants.py 相同（出生点旁边是平地、正中是平地、能站的地方连成一片、障碍物不超过 64 个）。
用法：python gen_hidden.py <输出目录>      输出目录不要放在选手工作区里"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_variants import build, corners  # noqa: E402


def crossyard(put):
    corners(put, 4)
    put(10, 0, 4, 1, "~")                      # 上下边各两个缺口
    put(0, 9, 2, 3, "~")                       # 左右边各两个缺口
    put(15, 9, 2, 2, "~")                      # 每个象限一口竖井
    put(8, 6, 6, 1, "#")                       # 长管道墙：横的
    put(18, 3, 1, 5, "#")                      # 长管道墙：竖的
    put(22, 11, 4, 1, "#")                     # 正中四周的短墙
    for (x, y) in ((12, 12), (4, 13), (24, 5)):
        put(x, y, 2, 2, "#")                   # 机柜
    put(6, 9, 3, 2, '"')
    put(14, 15, 4, 2, '"')
    put(21, 0, 4, 2, '"')


def moat(put):
    corners(put, 3)
    put(14, 8, 2, 5, "~")                      # 壕沟：竖的一段
    put(16, 8, 5, 2, "~")                      # 壕沟：横的一段（留出 1.5 米宽的桥）
    for (x, y) in ((6, 5), (19, 4), (9, 12)):
        put(x, y, 2, 2, "#")                   # 机柜
    put(10, 3, 1, 4, "#")                      # 管道墙
    put(3, 11, 4, 1, "#")
    put(6, 8, 3, 3, '"')
    put(15, 1, 4, 2, '"')
    put(18, 12, 2, 2, '"')                     # 岛上一小片线缆丛


def longhall(put):
    corners(put, 3)
    put(0, 6, 2, 4, "~")                       # 两端的缺口
    put(18, 0, 5, 1, "~")                      # 长边上的缺口
    put(26, 8, 2, 2, "~")                      # 正中两侧的竖井
    for x in (7, 12, 18, 23):
        put(x, 4, 2, 2, "#")                   # 外侧一排立柱
    for x in (9, 15, 21):
        put(x, 9, 2, 2, "#")                   # 内侧一排立柱
    put(24, 11, 2, 2, "#")                     # 正中两侧各两台机柜（不用横在中线上的墙：只会直走的程序会被它挡死，整局碰不上面）
    put(4, 8, 3, 4, '"')
    put(26, 2, 3, 3, '"')
    put(13, 12, 5, 2, '"')


MAPS = [
    ("crossyard", "十字院", "长管道墙围着正中，掩体、坑、线缆丛都有。不公开。", 56, 36, crossyard, (3.25, 2.25), (4.25, 8.75)),
    ("moat", "环壕", "24×16 米。正中是被壕沟围住的小岛，只有四座桥进出。不公开。", 48, 32, moat, (2.25, 2.25), (2.75, 7.75)),
    ("longhall", "长廊", "30×14 米，又宽又扁，两排立柱。不公开。", 60, 28, longhall, (2.75, 1.75), (3.25, 6.75)),
]

if __name__ == "__main__":
    out = sys.argv[1]
    os.makedirs(out, exist_ok=True)
    for (name, title, note, W, H, design, ffa0, duel0) in MAPS:
        txt, info, g = build(name, title, note, W, H, design, ffa0, duel0)
        open(os.path.join(out, name + ".txt"), "w", encoding="utf-8", newline="\n").write(txt)
        print("== %s（%s）%s  障碍物 %d 个  墙 %.1f%%  坑 %.1f%%  线缆丛 %.1f%%" % (name, title, info["size"], info["nobj"], info["wall"],
                                                                         info["pit"], info["grass"]))
        for r in g:
            print("   " + "".join(r))
