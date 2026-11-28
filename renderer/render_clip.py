"""节选渲染：只渲某一次击杀前后的一小段（成片的"对决节选"用）。

    python renderer/render_clip.py <回放.txt> --list
        列出这局里每一次得分的出局：谁杀了谁、手法、致命动作从第几步开始、对应成片的第几帧。
    python renderer/render_clip.py <回放.txt> -o 片段.mp4 [--kill 序号 | --victim 座位 | 默认最后一击]
                                   [--before 3] [--after 2] [--dry-run] [其余参数原样交给 render_game.py]

范围怎么算：致命动作开始的那一步（直线刀的出刀前摇、回溯刀这一程起飞、之前 2 秒内的踢中，取最早的）往前 --before 秒，
到出局那一步往后 --after 秒，按游戏时间（每秒 20 步）算；再换成成片的帧号（成片里有慢放和顿帧，帧号不是线性的），
交给渲染器的 --frames。--dry-run 只打印范围不渲染。和 render.cmd 一样要先设好 Blender、ffmpeg 的路径。
"""
import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'src'))
STEPS_PER_SEC = 20.0
HOW = {0: '直线刀', 1: '飞刀回溯', 2: '回位带刀', 3: '踢下坑', 4: '踢中后补刀', 5: '踢到回溯刀上'}


def act_start(L):
    c = [L['td']]
    for k in ('throw_t', 'fly0', 'kick_t'):
        if L.get(k) is not None:
            c.append(L[k])
    return min(c)


def frame_range(tl, g0, g1):
    gts = tl.gts
    fa = next((f for f, g in enumerate(gts) if g >= g0), 0)
    fb = next((f for f in range(len(gts) - 1, -1, -1) if gts[f] <= g1), len(gts) - 1) + 1
    return fa, max(fa + 1, fb)


def main():
    ap = argparse.ArgumentParser(description='回溯忍者：按击杀自动取范围渲一小段')
    ap.add_argument('replay')
    ap.add_argument('-o', '--out')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--kill', type=int, help='--list 里的序号')
    ap.add_argument('--victim', type=int, help='出局者的座位号')
    ap.add_argument('--before', type=float, default=3.0, help='致命动作前多少秒（游戏时间）')
    ap.add_argument('--after', type=float, default=2.0, help='出局后多少秒（游戏时间）')
    ap.add_argument('--dry-run', action='store_true')
    a, rest = ap.parse_known_args()
    import replay
    import timeline as TLM
    import ninja_replay
    rp = replay.load(os.path.abspath(a.replay))
    if not getattr(rp, 'lethal', None):
        sys.exit('这局没有得分的出局（或者不是回溯忍者的回放）')
    tl = TLM.Timeline(rp, None)
    names = {}
    with open(a.replay, encoding='utf-8') as f:
        for ln in f:
            if ln.startswith('PLAYER '):
                q = ln.split()
                names[int(q[1])] = q[3] if len(q) > 3 else q[1]
            elif ln.startswith('S '):
                break
    rows = []
    for i, L in enumerate(rp.lethal):
        h = rp.how_of(L['victim'])
        s0 = act_start(L)
        g0, g1 = s0 - a.before * STEPS_PER_SEC, L['td'] + a.after * STEPS_PER_SEC
        fa, fb = frame_range(tl, g0, g1)
        rows.append(dict(i=i, L=L, how=HOW.get(h[2], str(h[2])) if h else '?', pts=h[1] if h else 0, s0=s0, fa=fa, fb=fb))
    if a.list or not a.out:
        print('成片一共 %d 帧（%.1f 秒）。范围按致命动作前 %.1f 秒到出局后 %.1f 秒：' % (tl.n, tl.n / 30.0, a.before, a.after))
        for r in rows:
            L = r['L']
            print('  [%d] 第 %d 步（%.1f 秒）%s(%d) → %s(%d)，%s %d 分%s；致命动作从第 %d 步开始；帧 %d:%d（%.1f 秒）' % (
                r['i'], L['td'], L['td'] / STEPS_PER_SEC, names.get(L['killer'], L['killer']), L['killer'], names.get(L['victim'], L['victim']),
                L['victim'], r['how'], r['pts'], '，最后一击' if L['final'] else '', r['s0'], r['fa'], r['fb'], (r['fb'] - r['fa']) / 30.0))
        if not a.out:
            return
    if a.kill is not None:
        pick = rows[a.kill]
    elif a.victim is not None:
        pick = next((r for r in rows if r['L']['victim'] == a.victim), None)
        if pick is None:
            sys.exit('座位 %d 不是被人打出局的' % a.victim)
    else:
        pick = next((r for r in rows if r['L']['final']), rows[-1])
    fr = '%d:%d' % (pick['fa'], pick['fb'])
    print('渲染 [%d] %s，帧 %s（%.1f 秒）→ %s' % (pick['i'], pick['how'], fr, (pick['fb'] - pick['fa']) / 30.0, a.out))
    if a.dry_run:
        return
    cmd = [sys.executable, os.path.join(HERE, 'render_game.py'), a.replay, '-o', a.out, '--frames', fr] + rest
    sys.exit(subprocess.call(cmd))


if __name__ == '__main__':
    main()
