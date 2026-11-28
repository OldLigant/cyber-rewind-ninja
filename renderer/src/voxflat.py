# -*- coding: utf-8 -*-
"""体素小人的平面预览（不用 Blender，几秒出图）：正面、侧面、俯视三张正交投影并排，给改造型时快速对照立绘。
    python voxflat.py <输出.png> key1,key2,...   [--px 14]
只画方块和面漆（贴片里只画眼睛那一套表情），不打光。正式效果仍以 voxpreview.py（Blender）为准。"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from PIL import Image, ImageDraw  # noqa: E402

import voxchars  # noqa: E402
from voxkit import FRONT, TOP, PX, NX  # noqa: E402

BG = (233, 233, 233)


def shade(c, k):
    c = c.lstrip("#")
    r, g, b = (int(c[i:i + 2], 16) for i in (0, 2, 4))
    return (int(r * k), int(g * k), int(b * k))


def views(M):
    """返回三张视图的格子：dict[(u, v)] = 颜色，u 向右、v 向上。"""
    vox = {}
    paint = {}
    for nm, P in M.parts.items():
        if nm.startswith("face_"):
            continue
        for k, c in P.vox.items():
            vox[k] = c
        for k, c in P.paint.items():
            paint[k] = c
    front, side, top = {}, {}, {}
    fd, sd, td = {}, {}, {}
    for (x, y, z), c in vox.items():
        # 正面：从 -Y 看，取 y 最小的；画面 u = x（+X 是角色左手，在画面右侧），v = z
        k = (x, z)
        if k not in fd or y < fd[k]:
            fd[k] = y
            front[k] = paint.get((x, y, z, FRONT), c)
        # 侧面：从 -X 看（角色右侧），u = -y，v = z
        k = (-y - 1, z)
        if k not in sd or x < sd[k]:
            sd[k] = x
            side[k] = paint.get((x, y, z, NX), c)
        # 俯视：从 +Z 看，u = x，v = y（正面朝画面下方）
        k = (x, y)
        if k not in td or z > td[k]:
            td[k] = z
            top[k] = paint.get((x, y, z, TOP), c)
    return (front, fd), (side, sd), (top, td)


def draw_view(cells, depth, px, nearer_is_low=True):
    if not cells:
        return Image.new("RGB", (px, px), BG)
    us = [u for u, v in cells]
    vs = [v for u, v in cells]
    u0, u1, v0, v1 = min(us), max(us), min(vs), max(vs)
    W, H = (u1 - u0 + 3) * px, (v1 - v0 + 3) * px
    im = Image.new("RGB", (W, H), BG)
    d = ImageDraw.Draw(im)
    dmin, dmax = min(depth.values()), max(depth.values())
    for (u, v), c in cells.items():
        t = depth[(u, v)]
        k = 1.0 - 0.25 * ((t - dmin) / max(1, dmax - dmin) if nearer_is_low else (dmax - t) / max(1, dmax - dmin))
        x = (u - u0 + 1) * px
        y = (v1 - v + 1) * px
        d.rectangle([x, y, x + px - 1, y + px - 1], fill=shade(c, k), outline=shade(c, k * 0.8))
    return im


def sheet(keys, px):
    cols = []
    for key in keys:
        M = voxchars.build(key)
        (f, fd), (s, sd), (t, td) = views(M)
        ims = [draw_view(f, fd, px), draw_view(s, sd, px), draw_view(t, td, px, nearer_is_low=False)]
        H = max(i.height for i in ims) + 30
        W = sum(i.width for i in ims) + 20
        col = Image.new("RGB", (W, H), BG)
        x = 0
        for i in ims:
            col.paste(i, (x, H - i.height))
            x += i.width + 10
        ImageDraw.Draw(col).text((4, 4), f"{key}  h={max(v for (u, v) in f) + 1}", fill=(30, 30, 30))
        cols.append(col)
    W = max(c.width for c in cols)
    H = sum(c.height for c in cols)
    out = Image.new("RGB", (W, H), BG)
    y = 0
    for c in cols:
        out.paste(c, (0, y))
        y += c.height
    return out


if __name__ == "__main__":
    a = sys.argv[1:]
    px = 14
    if "--px" in a:
        i = a.index("--px")
        px = int(a[i + 1])
        del a[i:i + 2]
    sheet(a[1].split(","), px).save(a[0])
    print("写好了：" + a[0])
