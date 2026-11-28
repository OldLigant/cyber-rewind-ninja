# -*- coding: utf-8 -*-
""""加料"（Blender 里跑）：在不改玩法读法的前提下把画面做丰富。环境变量 DART_JUICE=1 打开，默认关（和原来逐像素一样）。
通用的：合成器辉光（发光的东西有光晕）、暗角、移轴景深（场地像微缩模型，远处虚化）。
巨构主题专属的：体积雾 + 头顶看不见的格栅投下的光柱和条纹影、反应井和机柜的彩色点光源、
地上的线缆 / 井口导引灯 / 平台边的警示桩、平台侧面的灯带和垂缆。全部由地图数据驱动。"""
import math
import os

import bmesh
import bpy
import numpy as np

import props as PR
import scene_lib as SL
from geom import MeshBuilder
from scene_lib import PAL, hexc

ON = os.environ.get("DART_JUICE", "0") not in ("", "0")
FSTOP = float(os.environ.get("DART_JUICE_FSTOP", "0.14"))
FOG = float(os.environ.get("DART_JUICE_FOG", "1.0"))
AMBER, CYAN, RED = "#FF9A3C", "#7FE9F2", "#FF4A3A"


def _menu(sock, names):
    for n in names:
        try:
            sock.default_value = n
            return True
        except Exception:
            pass
    return False


# ---------------------------------------------------------------- 后期：辉光 + 暗角
def setup_post(sc, bloom=0.42, vignette=0.28):
    t = bpy.data.node_groups.new("juice_comp", "CompositorNodeTree")
    t.interface.new_socket(name="Image", in_out="OUTPUT", socket_type="NodeSocketColor")
    rl = t.nodes.new("CompositorNodeRLayers")
    out = t.nodes.new("NodeGroupOutput")
    img = rl.outputs["Image"]
    try:
        gl = t.nodes.new("CompositorNodeGlare")
        _menu(gl.inputs["Type"], ("Bloom", "BLOOM"))
        _menu(gl.inputs["Quality"], ("High", "HIGH"))
        gl.inputs["Threshold"].default_value = 1.0
        gl.inputs["Smoothness"].default_value = 0.4
        gl.inputs["Strength"].default_value = bloom
        gl.inputs["Size"].default_value = 0.55
        t.links.new(img, gl.inputs["Image"])
        img = gl.outputs["Image"]
    except Exception as e:
        print("JUICE glare failed:", e, flush=True)
    try:
        if vignette > 0:
            el = t.nodes.new("CompositorNodeEllipseMask")
            el.inputs["Size"].default_value = (0.86, 0.84)
            bl = t.nodes.new("CompositorNodeBlur")
            bl.inputs["Size"].default_value = (420.0, 420.0)
            t.links.new(el.outputs[0], bl.inputs["Image"])
            mx = t.nodes.new("ShaderNodeMix")
            mx.data_type = 'RGBA'
            mx.blend_type = 'MULTIPLY'
            [s for s in mx.inputs if s.name == 'Factor' and s.type == 'VALUE'][0].default_value = vignette
            t.links.new(img, [s for s in mx.inputs if s.name == 'A' and s.type == 'RGBA'][0])
            t.links.new(bl.outputs[0], [s for s in mx.inputs if s.name == 'B' and s.type == 'RGBA'][0])
            img = [s for s in mx.outputs if s.type == 'RGBA'][0]
    except Exception as e:
        print("JUICE vignette failed:", e, flush=True)
    t.links.new(img, out.inputs[0])
    sc.compositing_node_group = t
    sc.render.use_compositing = True


def setup_render(sc, mega):
    setup_post(sc)
    ee = sc.eevee
    try:
        ee.bokeh_max_size = 60.0
        ee.use_bokeh_jittered = False
    except Exception:
        pass
    if mega:
        try:
            ee.volumetric_tile_size = '4'
            ee.volumetric_samples = 96
            ee.volumetric_sample_distribution = 0.7
            ee.use_volumetric_shadows = True
            ee.volumetric_shadow_samples = 16
            ee.use_volume_custom_range = True
            ee.volumetric_start = 2.0
            ee.volumetric_end = 150.0
        except Exception as e:
            print("JUICE volumetric settings:", e, flush=True)


def boost_glow(k=2.0):
    """让发光材质亮到能出光晕。"""
    for m in bpy.data.materials:
        if m.name.split(".")[0] in ("M_propglow", "M_megaglow", "M_farglow") and m.node_tree:
            for n in m.node_tree.nodes:
                if n.type == 'BSDF_PRINCIPLED' and not n.get("juiced"):
                    n.inputs['Emission Strength'].default_value *= k
                    n["juiced"] = 1


# ---------------------------------------------------------------- 景深（移轴）
def update_cam(cam, pitch_deg):
    """对焦在镜头中心看到的地面上。镜头拉近、或者换长焦时景深会变得很浅（结算特写里人都糊了），按距离和焦距把光圈收小。"""
    d = cam.data.dof
    d.use_dof = True
    dist = max(1.0, cam.location.z / max(0.2, math.sin(math.radians(pitch_deg))))
    k = max(1.0, 26.0 / dist) ** 2 * max(1.0, cam.data.lens / 50.0) ** 2
    d.aperture_fstop = FSTOP * k
    d.focus_distance = dist


# ---------------------------------------------------------------- 巨构：雾、光柱、灯
def _fog_box(name, x0, x1, y0, y1, z0, z1, density, color, coll, noise=0.0):
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bm.to_mesh(me)
    bm.free()
    ob = bpy.data.objects.new(name, me)
    ob.location = ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2)
    ob.scale = (x1 - x0, y1 - y0, z1 - z0)
    m = bpy.data.materials.new("M_" + name)
    try:
        m.use_nodes = True
    except Exception:
        pass
    nt = m.node_tree
    nt.nodes.clear()
    v = nt.nodes.new("ShaderNodeVolumePrincipled")
    v.inputs["Color"].default_value = color
    v.inputs["Anisotropy"].default_value = 0.35
    v.inputs["Density"].default_value = density
    if noise > 0:
        tc = nt.nodes.new("ShaderNodeTexCoord")
        nz = nt.nodes.new("ShaderNodeTexNoise")
        nz.inputs["Scale"].default_value = 3.0
        nz.inputs["Detail"].default_value = 2.0
        nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
        mr = nt.nodes.new("ShaderNodeMapRange")
        mr.inputs["From Min"].default_value = 0.3
        mr.inputs["From Max"].default_value = 0.7
        mr.inputs["To Min"].default_value = density * (1 - noise)
        mr.inputs["To Max"].default_value = density * (1 + noise)
        nt.links.new(nz.outputs[0], mr.inputs["Value"])
        nt.links.new(mr.outputs[0], v.inputs["Density"])
    o = nt.nodes.new("ShaderNodeOutputMaterial")
    nt.links.new(v.outputs[0], o.inputs["Volume"])
    me.materials.append(m)
    coll.objects.link(ob)
    return ob


def atmosphere(rp, coll, light_az=150.0, light_el=46.0):
    """深渊里的雾（越往下越浓）、甲板上方一层薄雾；太阳和甲板之间一片镜头看不见的格栅，把光切成一道道。"""
    cx, cy = rp.Wm / 2, -rp.Hm / 2
    hz = hexc(PAL["haze"])
    _fog_box("fog_abyss", cx - 75, cx + 75, cy - 62, 21.0, -46.0, -3.0, 0.011 * FOG, hz, coll, noise=0.5)
    _fog_box("fog_air", cx - 40, cx + 40, cy - 34, 21.0, -3.0, 16.0, 0.0028 * FOG, hz, coll, noise=0.35)
    az, el = math.radians(light_az), math.radians(light_el)
    ux, uy = math.cos(az), math.sin(az)                      # 水平面上指向光源的方向
    L = 15.0
    Cx, Cy, Cz = cx + ux * math.cos(el) * L, cy + uy * math.cos(el) * L, math.sin(el) * L
    mb = MeshBuilder()
    col = PR.C("#20252C")
    rng = np.random.default_rng(11)
    off = -20.0
    rot = math.atan2(ux, -uy)                               # 梁的长轴垂直于光的水平方向
    while off < 20.0:
        w = rng.uniform(0.45, 0.85)
        bx, by = Cx + ux * off, Cy + uy * off
        PR.box(mb, bx - 34, bx + 34, by - w / 2, by + w / 2, Cz - 0.4, Cz + 0.4, col, rz=rot)
        off += w + rng.uniform(3.6, 6.2)
    for o2 in (-13.0, -4.0, 6.0, 15.0):                      # 几根横向的细梁，条纹影里带一点格子
        px, py = -uy, ux
        bx, by = Cx + px * o2, Cy + py * o2
        PR.box(mb, bx - 24, bx + 24, by - 0.3, by + 0.3, Cz - 0.4, Cz + 0.4, col, rz=math.atan2(uy, ux))
    ob = mb.build("juice_gobo", PR.mats(), coll)
    for attr, val in (("visible_camera", False), ("visible_diffuse", False), ("visible_glossy", False)):
        try:
            setattr(ob, attr, val)
        except Exception:
            pass
    sun = bpy.data.objects.get("sun")
    if sun is not None:
        sun.data.angle = math.radians(1.6)
        sun.data.energy *= 1.75
    w = bpy.context.scene.world                              # 环境光压低一点，条纹影才显出来
    if w and w.node_tree:
        for n in w.node_tree.nodes:
            if n.type == 'BACKGROUND':
                n.inputs['Strength'].default_value *= 1.12
                break
    return ob


def _plight(name, loc, color, energy, coll, radius=0.15, shadow=False):
    ld = bpy.data.lights.new(name, 'POINT')
    ld.color = hexc(color)[:3]
    ld.energy = energy
    ld.shadow_soft_size = radius
    ld.use_shadow = shadow
    ob = bpy.data.objects.new(name, ld)
    ob.location = loc
    coll.objects.link(ob)
    return ob


def _outside(solid):
    H, W = len(solid), len(solid[0])
    out = [[False] * W for _ in range(H)]
    st = [(x, y) for y in range(H) for x in range(W) if not solid[y][x] and (x in (0, W - 1) or y in (0, H - 1))]
    for (x, y) in st:
        out[y][x] = True
    while st:
        x, y = st.pop()
        for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            X, Y = x + dx, y + dy
            if 0 <= X < W and 0 <= Y < H and not solid[Y][X] and not out[Y][X]:
                out[Y][X] = True
                st.append((X, Y))
    return out


def field(rp, router, attach, coll, rng, rects):
    """场内的小东西：机柜前的小彩灯、反应井的光、地上的线缆、井口导引灯、平台边的警示桩。都很矮很细，不挡镖、不藏人。"""
    C = PR.C
    cs, W, H = rp.cell, rp.W, rp.H
    grid = rp.grid
    solid0 = rp.solid_mask(0)
    out0 = _outside(solid0)
    mbs = {}

    def MB(gid):
        return mbs.setdefault(gid, MeshBuilder())

    def ground(x, y):
        return 0 <= x < W and 0 <= y < H and grid[y][x] == 0

    spawns = list(rp.spawns()) if hasattr(rp, "spawns") else []
    # 1. 机柜：朝镜头那面一盏冷青小灯；每台机器引出一两根线缆
    for i, (x0, y0, w, h) in enumerate(rects):
        gid = router((x0 + w / 2) * cs, (y0 + h / 2) * cs)
        if min(w, h) * cs >= 0.9:
            lg = _plight("jl_m%d" % i, ((x0 + w / 2) * cs, -(y0 + h) * cs - 0.28, 0.55), CYAN if i % 3 else AMBER, 22.0, coll)
            attach(lg, gid)
        starts = [(x0 - 1, y0 + h - 1), (x0 + w, y0), (x0 + w // 2, y0 + h), (x0, y0 - 1)]
        rng.shuffle(starts)
        made = 0
        for (sx, sy) in starts:
            if made >= 2 or not ground(sx, sy):
                continue
            g0 = router((sx + 0.5) * cs, (sy + 0.5) * cs)
            path, cur = [(sx, sy)], (sx, sy)
            for _ in range(int(rng.integers(3, 7))):
                nb = [(cur[0] + dx, cur[1] + dy) for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1))]
                nb = [q for q in nb if ground(*q) and q not in path and router((q[0] + 0.5) * cs, (q[1] + 0.5) * cs) == g0]
                if not nb:
                    break
                cur = nb[int(rng.integers(0, len(nb)))]
                path.append(cur)
            if len(path) < 3:
                continue
            pts = [((x + 0.5 + rng.uniform(-0.25, 0.25)) * cs, (y + 0.5 + rng.uniform(-0.25, 0.25)) * cs) for (x, y) in path]
            for _ in range(2):                                   # 抹圆
                o = [pts[0]]
                for a, b in zip(pts[:-1], pts[1:]):
                    o.append((a[0] * 0.75 + b[0] * 0.25, a[1] * 0.75 + b[1] * 0.25))
                    o.append((a[0] * 0.25 + b[0] * 0.75, a[1] * 0.25 + b[1] * 0.75))
                o.append(pts[-1])
                pts = o
            col = C(["#1B1F25", "#B5622E", "#1B1F25", "#2A3A44"][int(rng.integers(0, 4))])
            PR.tube(MB(g0), [(x, -y, 0.035) for (x, y) in pts], 0.032, col, seg=6)
            ex, ey = pts[-1]
            PR.box(MB(g0), ex - 0.09, ex + 0.09, -ey - 0.09, -ey + 0.09, 0.0, 0.07, C("#333A43"), top=C("#59626C"))
            PR.box(MB(g0), ex - 0.03, ex + 0.03, -ey - 0.03, -ey + 0.03, 0.07, 0.085, C(CYAN), mat=PR.M_GLOW)
            made += 1
    # 2. 井口导引灯：场内的井（不通到场外的坑）周围一圈贴地的小灯
    pit_in = [[(grid[y][x] == 2 and not out0[y][x]) for x in range(W)] for y in range(H)]
    big = None
    seen = set()
    for y in range(H):
        for x in range(W):
            if pit_in[y][x] and (x, y) not in seen:
                st, comp = [(x, y)], []
                seen.add((x, y))
                while st:
                    q = st.pop()
                    comp.append(q)
                    for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                        r = (q[0] + dx, q[1] + dy)
                        if 0 <= r[0] < W and 0 <= r[1] < H and pit_in[r[1]][r[0]] and r not in seen:
                            seen.add(r)
                            st.append(r)
                if big is None or len(comp) > len(big):
                    big = comp
    for y in range(H):
        for x in range(W):
            if grid[y][x] not in (0, 3) or (x + y) % 2:
                continue
            near = any(0 <= x + dx < W and 0 <= y + dy < H and pit_in[y + dy][x + dx] for dx in (-1, 0, 1) for dy in (-1, 0, 1))
            if not near:
                continue
            mx, my = (x + 0.5) * cs, (y + 0.5) * cs
            gid = router(mx, my)
            PR.box(MB(gid), mx - 0.075, mx + 0.075, -my - 0.075, -my + 0.075, 0.0, 0.016, C("#22262E"))
            PR.box(MB(gid), mx - 0.05, mx + 0.05, -my - 0.05, -my + 0.05, 0.016, 0.026, C(AMBER), mat=PR.M_GLOW)
    if big:                                                  # 反应井：井里一盏琥珀色的灯，把井沿和旁边的机器从下往上打亮
        bx = sum(c[0] + 0.5 for c in big) / len(big) * cs
        by = sum(c[1] + 0.5 for c in big) / len(big) * cs
        _plight("jl_reactor", (bx, -by, -0.75), AMBER, 170.0, coll, radius=0.5, shadow=True)
        _plight("jl_reactor_up", (bx, -by, 0.9), AMBER, 25.0, coll, radius=0.6)
    # 3. 平台边的警示桩：细细一根，顶上一粒红灯
    placed = []
    edge = [(x, y) for y in range(H) for x in range(W) if ground(x, y) and any(
        not (0 <= x + dx < W and 0 <= y + dy < H) or out0[y + dy][x + dx] for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)))]
    rng.shuffle(edge)
    for (x, y) in edge:
        mx, my = (x + 0.5) * cs, (y + 0.5) * cs
        if any((mx - a) ** 2 + (my - b) ** 2 < 2.6 ** 2 for a, b in placed):
            continue
        if any((mx - a) ** 2 + (my - b) ** 2 < 1.3 ** 2 for a, b in spawns):
            continue
        placed.append((mx, my))
        gid = router(mx, my)
        PR.box(MB(gid), mx - 0.035, mx + 0.035, -my - 0.035, -my + 0.035, 0.0, 0.4, C("#2A2F37"))
        PR.box(MB(gid), mx - 0.055, mx + 0.055, -my - 0.055, -my + 0.055, 0.4, 0.47, C(RED), mat=PR.M_GLOW)
    for gid, mb in mbs.items():
        if mb.n:
            attach(mb.build("juice_field_%d" % gid, PR.mats(), coll), gid)


def side_decor(mb, solid, k):
    """平台侧面（每个塌陷状态各算一遍，和井底建在同一个网格里）：朝镜头的立面上一条琥珀灯带、一圈深色检修带、零星垂下的线缆；
    左右两个侧面也有灯带。场内井口朝镜头的那面是冷青色的灯带。"""
    C = PR.C
    H, W = len(solid), len(solid[0])
    out = _outside(solid)
    cs = side_decor.cell

    def free(x, y):
        return not (0 <= x < W and 0 <= y < H) or not solid[y][x]

    def outer(x, y):
        return not (0 <= x < W and 0 <= y < H) or out[y][x]

    e = 0.012
    for y in range(H):
        for x in range(W):
            if not solid[y][x]:
                continue
            X0, X1 = x * cs, (x + 1) * cs
            if free(x, y + 1):                               # 朝南（朝镜头）的立面
                Y = -(y + 1) * cs - e
                ext = outer(x, y + 1)
                gc = C(AMBER if ext else CYAN)
                PR.quad(mb, [(X0, Y, -0.36), (X1, Y, -0.36), (X1, Y, -0.27), (X0, Y, -0.27)], gc, mat=PR.M_GLOW)
                if ext:
                    PR.quad(mb, [(X0, Y, -1.25), (X1, Y, -1.25), (X1, Y, -0.55), (X0, Y, -0.55)], C("#2B323B"))
                    PR.quad(mb, [(X0 + 0.04, Y - e, -1.15), (X0 + 0.1, Y - e, -1.15), (X0 + 0.1, Y - e, -0.65), (X0 + 0.04, Y - e, -0.65)],
                            C("#454D57"))
                    hsh = (x * 73856093) ^ (y * 19349663) ^ (k * 83492791)
                    if hsh % 11 == 0:                        # 垂缆
                        L = 1.4 + (hsh >> 4) % 23 / 10.0
                        cxm = (X0 + X1) / 2
                        PR.tube(mb, [(cxm, Y - 0.05, -0.5), (cxm + 0.03, Y - 0.07, -0.5 - L * 0.5), (cxm - 0.02, Y - 0.05, -0.5 - L)],
                                0.03, C("#15181D"), seg=5)
                    elif hsh % 11 == 5:                      # 小检修灯
                        PR.quad(mb, [(X0 + 0.18, Y - e, -0.98), (X1 - 0.18, Y - e, -0.98), (X1 - 0.18, Y - e, -0.86), (X0 + 0.18, Y - e, -0.86)],
                                C(CYAN), mat=PR.M_GLOW)
            Y0, Y1 = -(y + 1) * cs, -y * cs
            if free(x + 1, y) and outer(x + 1, y):
                X = X1 + e
                PR.quad(mb, [(X, Y0, -0.36), (X, Y1, -0.36), (X, Y1, -0.27), (X, Y0, -0.27)], C(AMBER), mat=PR.M_GLOW)
            if free(x - 1, y) and outer(x - 1, y):
                X = X0 - e
                PR.quad(mb, [(X, Y1, -0.36), (X, Y0, -0.36), (X, Y0, -0.27), (X, Y1, -0.27)], C(AMBER), mat=PR.M_GLOW)


side_decor.cell = 0.5
