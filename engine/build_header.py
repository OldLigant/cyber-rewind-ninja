# -*- coding: utf-8 -*-
"""把 src/ 里的几段拼成 workspace/ninja.hpp。
沿用的部分（整数工具、地图、撞墙、选手工具函数）直接从原项目的 dart.hpp 按行号取，改写的部分在 part_*.hpp 里。
用法：python build_header.py"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ORIG = os.path.join(HERE, "original", "dart.hpp")   # 原项目 boomerang/workspace/dart.hpp（MIT）
OUT = os.path.join(os.environ.get("NINJA_WS") or os.path.join(HERE, "..", "workspace"), "ninja.hpp")

L = open(ORIG, encoding="utf-8").read().split("\n")


def seg(a, b):
    """原文件第 a..b 行（含，1 起）。"""
    return "\n".join(L[a - 1:b]) + "\n"


def part(name):
    return open(os.path.join(HERE, name), encoding="utf-8").read()


assert L[81].startswith("// ------------------------------------------------------------------ 整数工具"), L[81]
assert L[199].startswith("// ------------------------------------------------------------------ 参数"), L[199]
assert L[353].startswith("// ------------------------------------------------------------------ 地图"), L[353]
assert L[861].startswith("// ------------------------------------------------------------------ 状态"), L[861]
assert L[2143].startswith("// ------------------------------------------------------------------ 工具函数"), L[2143]
assert L[2271].startswith("// ------------------------------------------------------------------ 选手主循环"), L[2271]

text = (part("part_head.hpp")
        + seg(82, 199)            # 整数工具、三角表、随机数
        + part("part_config.hpp")
        + seg(354, 861)           # 地图、对称、地图文件、撞墙、移动、扫掠判定
        + part("part_core.hpp")
        + seg(2144, 2271)         # 选手工具函数（寻路等）
        + part("part_main.hpp"))
# ---- v0.4：障碍物（相连的墙格 = 一个障碍物）可以被飞刀打坏；默认不塌陷
def must(a, b):
    global text
    assert a in text, a[:60]
    text = text.replace(a, b, 1)


OBJ_CODE = """// 给障碍物编号：上下左右相连的墙格算同一个障碍物，按从上到下、从左到右第一次碰到的顺序编号。
inline void index_objects(Map& M) {
    M.obj.assign(size_t(M.nx) * M.ny, -1);
    M.nobj = 0;
    std::vector<int> st;
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) {
            if (M.c[size_t(y) * M.nx + x] != C_WALL || M.obj[size_t(y) * M.nx + x] >= 0) continue;
            const short id = short(M.nobj++);
            st.assign(1, y * M.nx + x);
            M.obj[size_t(y) * M.nx + x] = id;
            while (!st.empty()) {
                const int cur = st.back();
                st.pop_back();
                const int cx = cur % M.nx, cy = cur / M.nx;
                const int ax[4] = {cx + 1, cx - 1, cx, cx}, ay[4] = {cy, cy, cy + 1, cy - 1};
                for (int d = 0; d < 4; ++d) {
                    if (!M.inside(ax[d], ay[d])) continue;
                    const size_t q = size_t(ay[d]) * M.nx + ax[d];
                    if (M.c[q] != C_WALL || M.obj[q] >= 0) continue;
                    M.obj[q] = id;
                    st.push_back(int(q));
                }
            }
        }
    M.osize.assign(size_t(M.nobj), 0);
    M.othin.assign(size_t(M.nobj), 1);
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) {
            const int id = M.obj[size_t(y) * M.nx + x];
            if (id < 0) continue;
            ++M.osize[size_t(id)];
            if (M.object(x + 1, y) == id && M.object(x, y + 1) == id && M.object(x + 1, y + 1) == id) M.othin[size_t(id)] = 0;
        }
}
// 线段撞墙的那一点 (hx, hy)（seg_wall 给的，已经往回退了 1 毫米）贴着哪几个障碍物。一般 1 个；正好撞在两个障碍物的接缝上是 2 个。
inline int objects_at(const Map& M, i64 hx, i64 hy, int* out, int cap) {
    int n = 0;
    const int cx = int((hx >= 0 ? hx : hx - CELL + 1) / CELL), cy = int((hy >= 0 ? hy : hy - CELL + 1) / CELL);
    for (int y = cy - 1; y <= cy + 1; ++y)
        for (int x = cx - 1; x <= cx + 1; ++x) {
            const int id = M.object(x, y);
            if (id < 0 || M.at(x, y) != C_WALL) continue;
            const i64 bx = i64(x) * CELL, by = i64(y) * CELL;
            if (hx < bx - 2 || hx > bx + CELL + 2 || hy < by - 2 || hy > by + CELL + 2) continue;
            bool dup = false;
            for (int i = 0; i < n; ++i) dup = dup || out[i] == id;
            if (!dup && n < cap) out[n++] = id;
        }
    return n;
}
"""

must("    int nwave = 0;                             // 一共几波（最大波号 + 1）\n",
     "    int nwave = 0;                             // 一共几波（最大波号 + 1）\n"
     "    std::vector<short> obj;                    // obj[y * nx + x]，这一格属于第几个障碍物（相连的墙格算一个）；-1 = 不是墙\n"
     "    int nobj = 0;                              // 一共几个障碍物\n"
     "    std::vector<short> osize;                  // 每个障碍物占几格\n"
     "    std::vector<char> othin;                   // 每个障碍物是不是细长的（里面没有 2×2 的方块）\n")
must("    int wave(int x, int y) const { return inside(x, y) ? w[size_t(y) * nx + x] : -2; }\n",
     "    int wave(int x, int y) const { return inside(x, y) ? w[size_t(y) * nx + x] : -2; }\n"
     "    // 这一格属于第几个障碍物；-1 = 不是墙（或者在地图外）。被打坏以后编号不变，坏没坏看 Obs::whp / Game::whp\n"
     "    int object(int x, int y) const { return inside(x, y) && !obj.empty() ? obj[size_t(y) * nx + x] : -1; }\n")
must("// 不写 COLLAPSE 时的塌陷：从外往里一圈一圈",
     OBJ_CODE + "// （回溯忍者默认不塌陷：地图文件里写了 COLLAPSE 才塌。）原版不写 COLLAPSE 时的塌陷：从外往里一圈一圈")
must("    M.c.assign(size_t(nx) * ny, C_FLOOR);\n    default_waves(M);\n",
     "    M.c.assign(size_t(nx) * ny, C_FLOOR);\n    M.w.assign(size_t(nx) * ny, -1);\n    index_objects(M);\n")
must("    if (!have_wave) default_waves(M);\n",
     "    if (!have_wave) M.w.assign(size_t(M.nx) * M.ny, -1);  // 回溯忍者：不写 COLLAPSE = 不塌\n"
     "    index_objects(M);\n"
     "    if (M.nobj > MAXOBJ) return \"障碍物太多（相连的墙格算一个，最多 \" + std::to_string(MAXOBJ) + \" 个）\";\n")
must("//   COLLAPSE                        （可选）后面同样多行：0-9 a-z = 第几波塌，. = 永不；不写 = 从外往里一圈一圈、最里面不塌",
     "//   COLLAPSE                        （可选）后面同样多行：0-9 a-z = 第几波塌，. = 永不；不写 = 不塌")
text = text.replace("给选手用；裁判不用这些）\n// 只给最基础的：读地图、某一步某格是什么、两点之间有没有墙、在格子上寻路。\n// 预判、躲闪、算镖的轨迹这些要自己写",
                    "给选手用；裁判不用这些）\n// 只给最基础的：读地图、某一步某格是什么、两点之间有没有墙、在格子上寻路。\n// 预判、躲闪、算刀的轨迹这些要自己写")
text = text.replace("飞镖、挥砍、踢都按这个", "飞刀、踢都按这个").replace("只按格子算最短路，不管角色的半径、不管别人、不管飞镖", "只按格子算最短路，不管角色的半径、不管别人、不管飞刀")
# ---- 候选规则的工作区：NINJA_OVERRIDE="KNIFE_V=850,LOS_WALL=1" 把这些默认值改掉，NINJA_VERSION 改版本号。
# 只动生成出来的头文件，src/ 里的默认值不变（正式工作区照旧）。tests/test_rules.cpp 是按 src/ 的默认值写的，候选工作区用 --no-test。
import re
for kv in [v for v in os.environ.get("NINJA_OVERRIDE", "").split(",") if v]:
    key, val = kv.split("=")
    pat = re.compile(r"(\n    i64 %s = )-?\d+;" % re.escape(key.lower()))
    assert len(pat.findall(text)) == 1, "NINJA_OVERRIDE：找不到参数 " + key
    text = pat.sub(lambda m: m.group(1) + str(int(val)) + ";", text)
if os.environ.get("NINJA_VERSION"):
    assert text.count('ENGINE_VERSION = "ninja-v0.8"') == 1
    text = text.replace('ENGINE_VERSION = "ninja-v0.8"', 'ENGINE_VERSION = "%s"' % os.environ["NINJA_VERSION"])
os.makedirs(os.path.dirname(OUT), exist_ok=True)
open(OUT, "w", encoding="utf-8", newline="\n").write(text)
print("wrote", os.path.abspath(OUT), len(text.split("\n")), "lines")
