"""第 11 集的对局回放一条命令出片：按回放里的选手名自动选体素小人和顶栏名字，再交给 src/make_video.py。

    python renderer/render_game.py replays/g428.txt [-o g428.mp4] [其余参数原样传给 make_video.py，例如 --procs 3 --samples 12]

回放里的选手名是比赛时的席位名（astra、carbon、hydrogen……）。两位 Gemini 共用 Gemini 家的造型：
Carbon 用大的 `gemini`，Hydrogen 用小的 `gemini_s`，顶栏分别写 Carbon、Hydrogen（和视频里一样）。
名单里没有的名字（例如自己写的程序）按座位轮流借用 12 位的造型。
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
# 本项目（回溯忍者）只用自己做的角色（yt_*，照 art\v6 定稿立绘做的）。原仓库的角色形象来自小叶子XIYZ 的设计，
# 用户 2026-11-26 定"角色美术和声音用我们自己的"，所以默认不再映射到原仓库的角色，也不借用原仓库的角色凑数。
# 正赛回放里写的是席位名：gemini1 = Gemini 4 Carbon、gemini2 = Gemini 4 Neon（11-26 定，见 ops\ops_config.json）。
KEY = {'astra': 'yt_astra', 'sol': 'yt_sol', 'fable': 'yt_fable', 'opus': 'yt_opus', 'carbon': 'yt_carbon', 'neon': 'yt_neon',
       'gemini1': 'yt_carbon', 'gemini2': 'yt_neon'}
# B 站中文版（11-27 用户定）：角色换成 art\bili_v1 那一套（原片的人 + v6 的衣服画法），设 DART_CHARSET=bili 时用 bl_*。
# 不设就是日语版的 yt_*，两套互不影响。
if os.environ.get('DART_CHARSET', '').strip().lower() == 'bili':
    KEY = {k: v.replace('yt_', 'bl_') for k, v in KEY.items()}
# 原仓库的映射，只在设了 DART_ALLOW_REPO_CHARS=1 时用（调试、看旧回放）
REPO_KEY = {'astra': 'astra', 'sol': 'sol', 'fable': 'fable', 'opus': 'opus', 'carbon': 'gemini', 'hydrogen': 'gemini_s',
            'grok': 'grok', 'glm': 'glm', 'deepseek': 'deepseek', 'kimi': 'kimi', 'qwen': 'qwen', 'mimo': 'mimo', 'doubao': 'doubao'}
SPARE = ['opus', 'astra', 'deepseek', 'grok', 'kimi', 'qwen', 'glm', 'mimo']


def players(path):
    names = {}
    with open(path, encoding='utf-8') as f:
        for ln in f:
            if ln.startswith('PLAYER '):
                p = ln.split()
                names[int(p[1])] = p[3] if len(p) > 3 else ''
            elif ln.startswith('S '):
                break
    return [names[k] for k in sorted(names)]


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    rp = sys.argv[1]
    rest = sys.argv[2:]
    roster = []
    repo = os.environ.get('DART_ALLOW_REPO_CHARS') == '1'
    missing = []
    for i, n in enumerate(players(rp)):
        k = (REPO_KEY if repo else KEY).get(n.lower())
        if k and k not in roster:
            roster.append(k)
        elif repo:
            roster.append(SPARE[i % len(SPARE)])
        else:
            missing.append(n)
    if missing and '--roster' not in rest:
        sys.exit('这些选手还没有自制角色：' + '、'.join(missing) + '。用 --roster 指定（自制角色名以 yt_ 开头），'
                 '或者先做好角色。调试时要借用原仓库的角色，设 DART_ALLOW_REPO_CHARS=1。')
    env = dict(os.environ)
    env.setdefault('DART_LABELS', 'gemini=Carbon,gemini_s=Hydrogen')
    cmd = [os.environ.get('DART_PYTHON') or sys.executable, os.path.join(HERE, 'src', 'make_video.py'), rp]
    if '--roster' not in rest:
        cmd += ['--roster', ','.join(roster)]
    print('角色：' + ' / '.join(roster))
    sys.exit(subprocess.call(cmd + rest, env=env))


if __name__ == '__main__':
    main()
