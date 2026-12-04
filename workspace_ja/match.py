"""手元での対戦ツール：自分の逆刃（NIREN）のプログラムを、ほかのプログラムや練習相手と戦わせて集計する。試合は arena.exe（本戦と同じ審判）が行う。

プログラムの書き方：
  template        template.cpp（いちばん簡単な正しいプログラム。とても弱い）
  weak、weak2     bots\\weak.exe、weak2.exe（弱の練習相手2体、実行ファイルのみ。weak は template.cpp をコンパイルしたもの）
  mid、mid2       bots\\mid.exe、mid2.exe（中の練習相手2体）
  strong、strong2、strong3、strong4
                  bots\\strong.exe ～ strong4.exe（強の練習相手4体）
  パス.cpp        自動でコンパイル（本戦と同じ方法、結果は build\\ にキャッシュ）
  パス.exe        そのまま使う

2種目（--mode）：0 duel 1対1（2人）  1 ffa 4人バトルロイヤル（4人）

コマンド：
  python match.py check <プログラム>
      コンパイルし、weak と1対1を2試合（自分が0番と1番の席で1回ずつ）、4人戦（自分 + weak 3体）を1試合、
      本番と同じ時間計測で行う。勝敗、時間超過、不正な出力、クラッシュ、各ステップの時間（第0ステップを含む）を表示。
  python match.py duel <A> <B> [--games 20] [--seed-base 1] [--workers K] [--cfg K=V ...] [--map 名前 ...] [--replays]
      1対1：マップを順番に使い、マップとシードごとに2試合（A が0番で1回、B が0番で1回）。--games は合計試合数（偶数に切り上げ）。
      シードは出現位置の小さなずれを決める（同じマップでも違う試合になる）。
      A の勝ち / B の勝ち / 引き分け、平均時間（秒）、それぞれの脱落のしかた、投げ・蹴り・ダッシュ・呼び戻し・巻き戻しの平均回数、異常、1ステップの最大 CPU、
      さらに1試合あたりの得点（キル点 + 順位点）と、キルの決め方ごとの回数を表示。本戦で競うのは得点。
  python match.py ffa <A> [<B> <C> <D>] [--fill mid] [--games 20] ...
      4人バトルロイヤル：4体に足りなければ --fill で補う。4試合ごとに同じマップ・同じシードで席を回す（--games は4の倍数で、どのプログラムも全部の席に座る）。
      プログラムごとに表示（同名は mid#1 のように番号を付ける）：平均順位、各順位の回数、平均キル数、脱落のしかた、1試合あたりの得点（キル点 + 順位点、計算方法は RULES.md 第2節）。
      「旧方式のスコア」の欄は古い計算方法（順位 3/2/1/0 + 1キル1点）なので見なくてよい。「1試合あたりの得点」を見ること。
  python match.py play <プログラム...>（数 = その種目の人数）[--mode 0|1] [--map 名前] [--seed 1] [--cfg K=V ...]
      1試合行ってリプレイを保存し（replays\\）、各人の結果を表にする。--mode を書かなければプログラムの数で決まる（2 → 0、4 → 1）。
      --map を書かなければ、maps\\ の中でその種目に対応する最初のマップを使う（名前順）。
  共通オプション：--step-ms（既定は 10、本番の値） --no-stderr（プログラムの標準エラーを保存しない） --workers K（並列に行う試合数）
            duel / ffa は既定でリプレイを保存せず、--replays を付けると保存する（replays\\ の下に試合番号で）。check / play は既定で保存し、--no-replay で保存しない。
  時間はすべて秒で表示（ステップ数 ÷ 20、小数1桁）。
"""
import argparse
import datetime
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

KIT = Path(__file__).resolve().parent
sys.path.insert(0, str(KIT))
import build  # noqa: E402

# 4人戦の点数表（1～4位。同順位はその順位分の点数を分け合う）と1キルの点数（旧方式）。
FFA_POINTS = [3, 2, 1, 0]
KILL_POINTS = 1

TICK = 20                                   # 1秒あたりのステップ数
MODE_N = [2, 4, 8]                          # 各種目の人数
MODE_NAME = ['duel', 'ffa', 'team']
MODE_CN = ['1対1', '4人バトルロイヤル', '4v4']
ARENA = KIT / 'arena.exe'
REPLAYS = KIT / 'replays'
BUILD_HINT = '審判または練習相手がありません：1つ上のフォルダで python build_engine.py --lang ja を実行してください'
BUILTIN = {'template': KIT / 'template.cpp', 'weak': KIT / 'bots' / 'weak.exe', 'weak2': KIT / 'bots' / 'weak2.exe',
           'mid': KIT / 'bots' / 'mid.exe', 'mid2': KIT / 'bots' / 'mid2.exe',
           'strong': KIT / 'bots' / 'strong.exe', 'strong2': KIT / 'bots' / 'strong2.exe',
           'strong3': KIT / 'bots' / 'strong3.exe', 'strong4': KIT / 'bots' / 'strong4.exe'}  # 練習相手は実行ファイルだけ
STATUS_CN = {'crash': '終了・クラッシュ', 'lost': '応答なしで終了させられた', 'timeout_limit': '時間超過が多すぎて終了させられた',
             'start_fail': '起動失敗', 'output_limit': '出力が多すぎて終了させられた'}
CAUSE_CN = {'none': '生存', 'knife': 'ナイフ', 'fall': '落下'}
CAUSES = ['none', 'knife', 'fall']
ACTS = [('throws', '投げ'), ('kicks', '蹴り'), ('dashes', 'ダッシュ'), ('recalls', '呼び戻し'), ('rewinds', '巻き戻し')]
MAPS = KIT / 'maps'


def map_modes(path):
    for ln in Path(path).read_text(encoding='utf-8', errors='replace').splitlines():
        w = ln.split()
        if w and w[0] == 'MODES':
            return {int(x) for x in w[1:] if x in ('0', '1', '2')}
    return set()


def resolve_maps(a, mode):
    """--map の名前かファイル（複数可）→ マップファイルのリスト。書かなければ maps\\ の中でその種目に対応する全マップ（名前順）"""
    names = getattr(a, 'map', None) or []
    out = []
    if not names:
        out = [p for p in sorted(MAPS.glob('*.txt')) if mode in map_modes(p)]
        if not out:
            raise build.BuildError(f'maps\\ に種目 {mode}（{MODE_NAME[mode]}）に対応するマップがありません')
        return out
    for nm in names:
        p = Path(nm)
        if not p.suffix:
            p = MAPS / f'{nm}.txt'
        if not p.is_file():
            raise build.BuildError(f'マップが見つかりません：{nm}（maps\\ の中の名前、たとえば catwalk か、マップファイルのパスを書いてください）')
        if mode not in map_modes(p):
            raise build.BuildError(f'マップ {nm} は種目 {mode}（{MODE_NAME[mode]}）に対応していません：マップファイルの MODES の行を見てください')
        out.append(p.resolve())
    return out


def map_label(p):
    return Path(p).stem


class ArenaError(Exception):
    """arena が失敗したか、結果が不完全。partial = それまでに受け取った結果（欠けていることがある）。"""

    def __init__(self, msg, partial=None):
        super().__init__(msg)
        self.partial = partial or []


def warn_stale_engine():
    """開発用フォルダの場合（パックの隣に engine\\ がある）：パックの ninja.hpp / arena.cpp がそちらと違えば知らせる。"""
    eng = KIT.parent / 'engine'
    for f in ('ninja.hpp', 'arena.cpp'):
        a, b = KIT / f, eng / f
        if a.is_file() and b.is_file() and a.read_bytes() != b.read_bytes():
            print(f'注意：パックの {f} と engine\\{f} が違います')


def arena_exe():
    srcs = [KIT / 'arena.cpp', KIT / 'ninja.hpp']
    if ARENA.is_file():
        # arena.exe にはルールエンジンが組み込まれている：arena.cpp / ninja.hpp より古ければまず作り直し、できなければ古いものを使って知らせる
        mt = ARENA.stat().st_mtime
        if all(s.is_file() for s in srcs) and any(s.stat().st_mtime > mt + 1 for s in srcs):
            try:
                return compile_arena()
            except build.BuildError as e:
                print(f'注意：arena.exe が arena.cpp / ninja.hpp より古く、作り直しにも失敗したので、古いものを使います（{str(e)[:200]}）')
        return ARENA
    return compile_arena()


def compile_arena():
    # ソースから arena.exe を作る（g++ が必要）。英字だけの一時フォルダにコピーしてからコンパイルし、パスの中の日本語を避ける
    cxx = build.find_compiler()
    if not cxx:
        raise build.BuildError('arena.exe がなく、作るための g++ も見つかりません。' + BUILD_HINT)
    for f in ('arena.cpp', 'ninja.hpp'):
        if not (KIT / f).is_file():
            raise build.BuildError(f'arena.exe がなく、{f} もないので、審判プログラムを作れません。' + BUILD_HINT)
    print('審判プログラム arena.exe をコンパイル中 ...')
    work = Path(tempfile.mkdtemp(prefix='arena-'))
    try:
        for f in ('arena.cpp', 'ninja.hpp'):
            shutil.copyfile(KIT / f, work / f)
        env = dict(os.environ)
        env['PATH'] = str(Path(cxx).resolve().parent) + os.pathsep + env.get('PATH', '')
        r = subprocess.run([cxx, '-std=c++17', '-O2', '-static', 'arena.cpp', '-o', 'arena.exe', '-lshell32', '-luserenv',
                            '-ladvapi32'], cwd=work, capture_output=True, text=True, encoding='utf-8', errors='replace',
                           env=env)
        if r.returncode or not (work / 'arena.exe').is_file():
            raise build.BuildError('arena.cpp のコンパイルに失敗：\n' + (r.stderr or r.stdout)[-3000:])
        shutil.copyfile(work / 'arena.exe', ARENA)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return ARENA


# ---------------------------------------------------------------- プログラム

_resolved = {}
_spec_info = {}     # 書かれたとおりの名前 → 記録用の情報（対戦記録 runs.jsonl に使う）


def _note_spec(key, path):
    """このプログラムファイルの今の内容のハッシュを記録する。同じプログラムか、旧バージョンか、別のプログラムかを見分けるため。"""
    try:
        import hashlib
        p = Path(path)
        _spec_info[key] = dict(spec=key, path=str(p.resolve()), sha256=hashlib.sha256(p.read_bytes()).hexdigest())
    except Exception:
        _spec_info[key] = dict(spec=key)


def resolve_prog(spec):
    """書かれたとおりの名前 → (表示名, exe のパス)。同じものは1回しかコンパイルしない。"""
    key = spec.strip()
    if key in _resolved:
        return _resolved[key]
    _note_spec(key, BUILTIN[key.lower()] if key.lower() in BUILTIN else key)
    low = key.lower()
    if low in BUILTIN:
        src = BUILTIN[low]
        if src.suffix.lower() == '.exe':
            if not src.is_file():
                raise build.BuildError(f'練習相手 {low} が見つかりません：{src}\n' + BUILD_HINT)
            res = (low, src.resolve())
        elif src.is_file():
            res = (low, build.compile_cpp(src))
        else:
            raise build.BuildError(f'参考プログラム {low} が見つかりません：{src}')
    else:
        p = Path(key)
        if not p.is_file():
            raise build.BuildError(f'プログラムが見つかりません：{key}（template、weak、weak2、mid、mid2、strong、strong2、strong3、strong4 も使えます）')
        name = p.stem if (p.stem.lower() not in ('player', 'bot', 'main') or not p.parent.name) else f'{p.parent.name}-{p.stem}'
        name = ''.join('_' if c.isspace() or c in ',:#' else c for c in name) or 'bot'
        if p.suffix.lower() in ('.cpp', '.cc', '.cxx'):
            res = (name, build.compile_cpp(p))
        elif p.suffix.lower() == '.exe':
            res = (name, p.resolve())
        else:
            raise build.BuildError(f'プログラムは .cpp か .exe にしてください：{key}')
    _resolved[key] = res
    return res


def label_progs(progs):
    """[(名前, exe)] → 表示名のリスト。同名のものは mid#1 mid#2 ... と番号を付ける"""
    names = [n for n, _ in progs]
    seen = {}
    out = []
    for n in names:
        if names.count(n) > 1:
            seen[n] = seen.get(n, 0) + 1
            out.append(f'{n}#{seen[n]}')
        else:
            out.append(n)
    return out


# ---------------------------------------------------------------- arena の呼び出し

def common_args(a):
    args = ['--step-ms', str(a.step_ms), '--sandbox', a.sandbox]
    for kv in a.cfg or []:
        if kv.upper().startswith('MODE='):
            raise build.BuildError('種目はコマンドで決まります（duel / ffa / team / play --mode）。--cfg MODE=... は書かないでください')
        args += ['--cfg', kv]
    return args


def replay_complete(path, n):
    """リプレイファイルがあり、END 行があり、その後に RESULT がちょうど n 行ある（v0.8 からはさらに SCORE が n 行。arena が最後まで書き終えている）。"""
    try:
        with open(path, 'rb') as f:
            f.seek(0, os.SEEK_END)
            size = f.tell()
            f.seek(max(0, size - 4096))
            tail = f.read().decode('utf-8', errors='replace').rstrip().splitlines()
    except OSError:
        return False
    ends = [i for i, s in enumerate(tail) if s.startswith('END ')]
    rest = tail[ends[-1] + 1:] if ends else []
    res = [s for s in rest if s.startswith('RESULT ')]
    sco = [s for s in rest if s.startswith('SCORE ')]
    return bool(ends) and len(res) == n and len(sco) in (0, n) and len(res) + len(sco) == len(rest)


def check_results(res, planned):
    """planned：{試合番号: 人数}。受け取った試合番号が予定とぴったり同じで、重複がなく、各試合の人数も揃っているか確かめる。問題点のリストを返す（空 = 完全）。"""
    ids = [g.get('id') for g in res]
    probs = []
    if not res:
        probs.append('結果を1試合も受け取っていない')
    dup = sorted({i for i in ids if ids.count(i) > 1})
    if dup:
        probs.append(f'重複した試合番号：{dup}')
    miss = sorted(set(planned) - set(ids))
    if miss:
        probs.append(f'足りない試合番号：{miss}')
    extra = sorted(set(ids) - set(planned), key=str)
    if extra:
        probs.append(f'予定にない試合番号：{extra}')
    short = sorted(g.get('id') for g in res if g.get('id') in planned and len(g.get('players', [])) != planned[g['id']])
    if short:
        probs.append(f'人数が合わない試合：{short}')
    return probs


def good_partial(partial, planned):
    """欠けた結果の中から、予定にあり、重複がなく、人数の揃った試合を選ぶ"""
    seen, out = set(), []
    for g in partial:
        i = g.get('id')
        if i in planned and i not in seen and len(g.get('players', [])) == planned[i]:
            seen.add(i)
            out.append(g)
    return out


def run_batch(entries, games, workers, extra, replay_dir=None, stderr_dir=None):
    """entries: [(名前, exe)]；games: [(試合番号, シード, [entries の添字...], 種目)] → 結果のリスト。
    arena が異常終了した、結果が読めない、試合番号が欠けているか重複している、リプレイが途中までしかない場合：ArenaError（partial に受け取り済みの結果）。"""
    lines = [f'BOT {i} {n} {p}' for i, (n, p) in enumerate(entries)]
    for gid, seed, seats, mode, mp in games:
        lines.append(f'GAME {gid} {seed} ' + ','.join(str(b) for b in seats) + f' MODE={mode} MAP={mp}')
    cmd = [str(arena_exe()), 'batch', '--workers', str(workers), *extra]
    if replay_dir:
        Path(replay_dir).mkdir(parents=True, exist_ok=True)
        cmd += ['--replay-dir', str(replay_dir)]
    if stderr_dir:
        Path(stderr_dir).mkdir(parents=True, exist_ok=True)   # arena が作るのは最後の階層のフォルダだけ
        cmd += ['--stderr-dir', str(stderr_dir)]
    r = subprocess.run(cmd, input='\n'.join(lines) + '\n', capture_output=True, text=True, encoding='utf-8',
                       errors='replace')
    out = []
    bad_json = 0
    fatal = []
    for ln in r.stdout.splitlines():
        if ln.startswith('{'):
            try:
                out.append(json.loads(ln))
            except ValueError:
                bad_json += 1
        elif ln.strip():
            fatal.append(ln)
    if r.returncode:
        msg = '；'.join(fatal) or r.stderr[-2000:].strip()
        raise ArenaError(f'arena のエラー（終了コード {r.returncode}）：{msg}', out)
    if fatal:
        print('arena のその他の出力：' + '；'.join(fatal))
    if r.stderr.strip():
        print('arena：' + r.stderr.strip()[-1000:])
    if bad_json:
        raise ArenaError(f'arena の出力に読めない結果が {bad_json} 行あります', out)
    probs = check_results(out, {g[0]: MODE_N[g[3]] for g in games})
    if probs:
        raise ArenaError('結果が不完全：' + '；'.join(probs), out)
    if replay_dir:
        broken = [g[0] for g in games if not replay_complete(Path(replay_dir) / f'g{g[0]}.txt', MODE_N[g[3]])]
        if broken:
            raise ArenaError(f'次の試合のリプレイファイルがないか、途中までしかありません（END / RESULT 行がない）：{broken}', out)
    return out


def entries_for(progs):
    """[(名前, exe)] → 重複を除いたプログラム表 [(名前, exe)] と、各席に対応する添字"""
    entries, idx, seats = [], {}, []
    for n, exe in progs:
        k = str(exe)
        if k not in idx:
            idx[k] = len(entries)
            entries.append((n, exe))
        seats.append(idx[k])
    return entries, seats


# ---------------------------------------------------------------- 表示

def sec(steps):
    return f'{steps / TICK:.1f}'


def fault_text(p):
    bad = []
    if p['timeouts']:
        bad.append(f"時間超過 {p['timeouts']} 回")
    if p['invalid']:
        bad.append(f"不正な出力 {p['invalid']} 回")
    if p['status'] != 'ok':
        bad.append(STATUS_CN.get(p['status'], p['status']) + f"（第 {p['dead_step']} ステップから何もしない）")
    if not bad:
        return ''
    s = '！' + '、'.join(bad)
    if p['faults']:
        f0 = p['faults'][0]
        s += f'  最初：第 {f0[0]} ステップ {f0[1]} {f0[2]}'
    return s


def p_bad(p):
    return bool(p['timeouts'] or p['invalid'] or p['status'] != 'ok')


def out_text(p):
    """脱落の様子：生存 / 何秒に、誰に、どう倒されたか"""
    if p['alive']:
        return '生存'
    s = f"{sec(p['dead_t'])} 秒 {CAUSE_CN.get(p['cause_name'], p['cause_name'])}"
    if p['killer'] >= 0:
        s += f"（{p['killer']} 番）"
    return s


def winner_text(g, labels=None):
    w = g['winner']
    if w < 0:
        return '引き分け'
    if g['mode'] == 2:
        return f'チーム {w} の勝ち（席 {"0..3" if w == 0 else "4..7"}）'
    return f"{w} 番 {labels[w] if labels else g['players'][w]['name']} の勝ち"


def game_head(g, labels=None):
    return (f"種目 {g['mode_name']}（{MODE_CN[g['mode']]}）シード {g['seed']}  {g['steps']} ステップ = {sec(g['steps'])} 秒  "
            f"{winner_text(g, labels)}")


def show_players(g, labels=None, mark=None):
    """1人1行の結果表。labels[seat] = 表示名、mark =「（自分）」を付ける席の集合"""
    print(game_head(g, labels))
    for p in sorted(g['players'], key=lambda c: (c['rank'], c['seat'])):
        nm = (labels[p['seat']] if labels else p['name']) + ('（自分）' if mark and p['seat'] in mark else '')
        acts = ' '.join(f"{lab}{p[k]}" for k, lab in ACTS)
        line = (f"  {p['rank']} 位  {p['seat']} 番 チーム{p['team']} {nm:<14s} {out_text(p):<16s} キル {p['kills']} "
                f"味方撃ち {p['k_team']}  {acts}  CPU 毎ステップ平均 {p['avg_ms']:.3f} 最大 {p['max_ms']:.3f} ms 第0ステップ {p['first_ms']:.1f} ms")
        f = fault_text(p)
        if f:
            line += '  ' + f
        print(line)


def stamp():
    return datetime.datetime.now().strftime('%m%d-%H%M%S') + f'-{os.getpid()}'


def default_workers(n_games, players_per_game):
    per = max(1, players_per_game)
    return max(1, min(n_games, (os.cpu_count() or 8) // per))


def new_stat():
    return dict(games=0, win=0, loss=0, draw=0, rank=0, ranks=[0, 0, 0, 0], pts=0.0, kills=0, k_team=0, steps=0,
                score=0, kill_pts=0, rank_pts=0, how=[0] * 6,
                causes={c: 0 for c in CAUSES}, acts={k: 0 for k, _ in ACTS}, faults=0, dead=0, maxms=0.0, firstms=0.0)


def accumulate(s, p, g):
    s['games'] += 1
    s['kills'] += p['kills']
    s['k_team'] += p['k_team']
    s['score'] += p.get('score', 0)
    s['kill_pts'] += p.get('kill_pts', 0)
    s['rank_pts'] += p.get('rank_pts', 0)
    for i, v in enumerate(p.get('how', [])):
        s['how'][i] += v
    s['causes'][p['cause_name'] if p['cause_name'] in CAUSES else 'none'] += 1
    for k, _ in ACTS:
        s['acts'][k] += p[k]
    s['faults'] += p['faults_total']
    s['dead'] += p['status'] != 'ok'
    s['maxms'] = max(s['maxms'], p['max_ms'])
    s['firstms'] = max(s['firstms'], p['first_ms'])


HOW_CN = ['投げ', '呼び戻し', '巻き戻し', '奈落落とし', '蹴り→追撃', '蹴り→呼び戻し']


def score_line(s):
    """決め方ごとの集計：1試合あたりの平均得点（= キル点 + 順位点）と、決め方ごとの100試合あたりのキル数"""
    n = max(1, s['games'])
    how = '  '.join(f"{lab} {s['how'][i] * 100 / n:.0f}" for i, lab in enumerate(HOW_CN))
    return f"1試合あたりの得点 {s['score'] / n:.2f}（キル点 {s['kill_pts'] / n:.2f} + 順位点 {s['rank_pts'] / n:.2f}）  100試合あたりのキルの決め方 [{how}]"


def cause_line(s):
    return ' '.join(f"{CAUSE_CN[c]} {s['causes'][c]}" for c in CAUSES)


def act_line(s):
    n = max(1, s['games'])
    return '  '.join(f"{lab} {s['acts'][k] / n:.1f}" for k, lab in ACTS)


def fault_line(s):
    return f"！異常 {s['faults']} 回、途中で終了・クラッシュ {s['dead']} 試合" if s['faults'] or s['dead'] else '異常なし'


def timeup(g):
    """時間切れのとき2組以上が生きている（チーム単位）"""
    return len({p['team'] for p in g['players'] if p['alive']}) >= 2


def pts_for_ranks(players):
    """4人戦の旧方式スコア：順位に応じて FFA_POINTS、同順位の人はその順位分を分け合う。{席: 点} を返す。"""
    out = {}
    byr = {}
    for p in players:
        byr.setdefault(p['rank'], []).append(p['seat'])
    for r, seats in byr.items():
        slots = [FFA_POINTS[i] if i < len(FFA_POINTS) else 0 for i in range(r - 1, r - 1 + len(seats))]
        for s in seats:
            out[s] = sum(slots) / len(seats)
    return out


def execute(entries, games, a, planned_n, tag, workers=None, replays_dir=None):
    """まとめて試合を行い、不完全な場合も処理する：(結果のリスト, 不完全の説明か None, リプレイのフォルダ, stderr のフォルダ) を返す"""
    base = REPLAYS / f'{tag}-{stamp()}'
    rdir = base if a.replays else None
    sdir = None if a.no_stderr else base / 'stderr'
    planned = {g[0]: MODE_N[g[3]] for g in games}
    incomplete = None
    try:
        res = run_batch(entries, games, workers, common_args(a), rdir, sdir)
    except ArenaError as e:
        incomplete = str(e)
        res = good_partial(e.partial, planned)
    return res, incomplete, rdir, sdir


def finish(a, incomplete, rdir, sdir, n_games, n_res, id_label='g<試合番号>'):
    if rdir:
        print(f'リプレイ：{rdir}\\{id_label}.txt')
    if sdir:
        print(f'プログラムの標準エラー：{sdir}\\g<試合番号>_p<席番号>.txt')
    if incomplete:
        print(f'！不完全：{incomplete}')
        print(f'（予定 {n_games} 試合、受け取ったのは {n_res} 試合だけ。上の集計を完全なテストとみなさないこと）')
        return 1
    return 0


# ---------------------------------------------------------------- コマンド

def cmd_check(a):
    me = resolve_prog(a.prog)
    weak = resolve_prog('weak')
    print(f'コンパイル済み / 見つかったプログラム：{me[1]}')
    entries, (mi, wi) = entries_for([me, weak])
    REPLAYS.mkdir(exist_ok=True)
    rdir = REPLAYS / f'check-{stamp()}'
    # (試合番号, シード, 席ごとのプログラム, 種目, 自分の席, 説明)
    m0, m1 = resolve_maps(a, 0)[0], resolve_maps(a, 1)[0]
    plan = [(0, 1, [mi, wi], 0, 0, f'weak と1対1、自分は0番の席、マップ {map_label(m0)}', m0),
            (1, 1, [wi, mi], 0, 1, f'weak と1対1、自分は1番の席、マップ {map_label(m0)}', m0),
            (2, 3, [mi, wi, wi, wi], 1, 0, f'4人戦：自分 + weak 3体、マップ {map_label(m1)}', m1)]
    games = [(i, s, seats, m, mp) for i, s, seats, m, _, _, mp in plan]
    planned = {g[0]: MODE_N[g[3]] for g in games}
    ok = True
    try:
        res = run_batch(entries, games, 2, common_args(a), None if a.no_replay else rdir,
                        None if a.no_stderr else rdir / 'stderr')
    except ArenaError as e:
        print(f'！最後まで終わらなかった試合があります：{e}')
        ok = False
        res = good_partial(e.partial, planned)
    probs = check_results(res, planned)
    if probs:
        print('！' + '；'.join(probs))
        ok = False
    step_avg, step_max, first_max = [], 0.0, 0.0
    for g in sorted(res, key=lambda x: x['id']):
        _, _, seats, m, seat, desc, _ = plan[g['id']]
        print(f"第 {g['id'] + 1} 試合（{desc}）：")
        labels, k = [], 0
        for q in range(MODE_N[m]):
            if q == seat:
                labels.append(me[0])
            else:
                k += 1
                labels.append(f'weak#{k}')
        show_players(g, labels, mark={seat})
        p = g['players'][seat]
        if m == 0:
            won = g['winner'] == seat
        elif m == 1:
            won = p['rank'] == 1 and p['alive']
        else:
            won = g['winner'] == 0
        print(f"  -> あなたの{'勝ち' if won else ('引き分け' if g['winner'] < 0 else '負け')}"
              f"{'（4人戦の順位 %d 位）' % p['rank'] if m == 1 else ''}、キル {p['kills']}、"
              f"毎ステップの CPU 平均 {p['avg_ms']:.3f} / 最大 {p['max_ms']:.3f} ms、第0ステップ {p['first_ms']:.1f} ms")
        step_avg.append(p['avg_ms'])
        step_max = max(step_max, p['max_ms'])
        first_max = max(first_max, p['first_ms'])
        if p_bad(p):
            ok = False
    if res:
        print(f"時間のまとめ：毎ステップ平均 {sum(step_avg) / len(step_avg):.3f} ms、1ステップの最大 {step_max:.3f} ms（予算 {a.step_ms:g} ms）、"
              f"第0ステップの最大 {first_max:.1f} ms")
    if ok and res:
        print('チェック合格：時間超過、不正な出力、クラッシュはありません。（勝敗は参考だけ：相手は weak）')
    else:
        print('問題があります。上の「！」の行を見てください' + ('' if a.no_stderr else f'。デバッグ出力は {rdir / "stderr"} にあります'))
    if not a.no_replay:
        print(f'リプレイ：{rdir}\\g<試合番号>.txt')
    return 0 if ok and res else 1


def games_count(a, per):
    """--games → 実際の試合数（per の倍数に切り上げ）"""
    n = max(1, a.games)
    m = (n + per - 1) // per * per
    if m != n:
        print(f'注意：--games {n} は {per} の倍数ではないので、{m} 試合にします')
    return m


def cmd_duel(a):
    A, B = resolve_prog(a.A), resolve_prog(a.B)
    progs = [A, B]
    labels = label_progs(progs)
    entries, seats = entries_for(progs)
    n = games_count(a, 2)
    maps = resolve_maps(a, 0)
    games, meta = [], {}
    for k in range(n):
        order = [0, 1] if k % 2 == 0 else [1, 0]      # この席に座るのは何番目のプログラムか
        j = k // 2
        games.append((k, a.seed_base + j, [seats[i] for i in order], 0, maps[j % len(maps)]))
        meta[k] = order
    workers = a.workers or default_workers(len(games), 2)
    print(f"1対1：{labels[0]} 対 {labels[1]}、{n} 試合（マップ {'、'.join(map_label(m) for m in maps)} を順番に。マップとシードごとに両者が0番の席に1回ずつ。"
          f"シード {a.seed_base}..{a.seed_base + n // 2 - 1} が出現位置のずれを決める）、並列 {workers}")
    res, incomplete, rdir, sdir = execute(entries, games, a, 2, 'duel', workers)
    if not res:
        print('1試合も終わりませんでした')
        finish(a, incomplete, rdir, sdir, len(games), 0)
        return 1
    st = [new_stat(), new_stat()]
    dr_up = dr_both = 0
    steps = 0
    for g in sorted(res, key=lambda x: x['id']):
        order = meta[g['id']]
        steps += g['steps']
        w = g['winner']
        if w < 0:
            if timeup(g):
                dr_up += 1
            else:
                dr_both += 1
            for i in (0, 1):
                st[i]['draw'] += 1
        else:
            st[order[w]]['win'] += 1
            st[order[1 - w]]['loss'] += 1
        for seat, p in enumerate(g['players']):
            accumulate(st[order[seat]], p, g)
    m = len(res)
    print(f"合計 {m} 試合：{labels[0]} {st[0]['win']} 勝、{labels[1]} {st[1]['win']} 勝、引き分け {st[0]['draw']}"
          f"（時間切れで両方生存 {dr_up}、同時に脱落 {dr_both}）。平均時間 {sec(steps / m)} 秒")
    for i in (0, 1):
        s = st[i]
        print(f"  {labels[i]:<14s} 勝 {s['win']:3d} 負 {s['loss']:3d} 分 {s['draw']:3d}  終わり方 [{cause_line(s)}]  "
              f"1試合平均 {act_line(s)}  キル {s['kills'] / s['games']:.2f}")
        print(f"  {'':<14s} {fault_line(s)}  1ステップの最大 CPU {s['maxms']:.3f} ms（第0ステップ最大 {s['firstms']:.1f} ms）")
        print(f"  {'':<14s} {score_line(s)}")
    return finish(a, incomplete, rdir, sdir, len(games), m)


def cmd_ffa(a):
    if len(a.progs) > 4:
        print(f'ffa のプログラムは最大4つです（今は {len(a.progs)} つ）')
        return 2
    progs = [resolve_prog(p) for p in a.progs]
    if len(progs) < 4:
        fill = resolve_prog(a.fill or 'mid')
        progs += [fill] * (4 - len(progs))
    labels = label_progs(progs)
    entries, seats = entries_for(progs)
    n = games_count(a, 4)
    maps = resolve_maps(a, 1)
    games, meta = [], {}
    for k in range(n):
        r = k % 4
        j = k // 4
        order = [(q + r) % 4 for q in range(4)]        # 席 q に座るのは order[q] 番目のプログラム
        games.append((k, a.seed_base + j, [seats[i] for i in order], 1, maps[j % len(maps)]))
        meta[k] = order
    workers = a.workers or default_workers(len(games), 4)
    print('4人バトルロイヤル：' + '、'.join(labels))
    print(f"{n} 試合（マップ {'、'.join(map_label(m) for m in maps)} を順番に。同じマップ・同じシードで4試合、席を回す）、並列 {workers}。"
          f"旧方式のスコア：1～4位 {'/'.join(map(str, FFA_POINTS))}（同順位は分け合う）+ 1キル {KILL_POINTS}")
    res, incomplete, rdir, sdir = execute(entries, games, a, 4, 'ffa', workers)
    if not res:
        print('1試合も終わりませんでした')
        finish(a, incomplete, rdir, sdir, len(games), 0)
        return 1
    st = [new_stat() for _ in range(4)]
    steps = 0
    nup = 0
    for g in sorted(res, key=lambda x: x['id']):
        order = meta[g['id']]
        steps += g['steps']
        nup += timeup(g)
        pts = pts_for_ranks(g['players'])
        for seat, p in enumerate(g['players']):
            s = st[order[seat]]
            accumulate(s, p, g)
            s['rank'] += p['rank']
            s['ranks'][min(p['rank'], 4) - 1] += 1
            s['pts'] += pts[seat] + KILL_POINTS * p['kills']
    m = len(res)
    print(f"合計 {m} 試合、平均時間 {sec(steps / m)} 秒、時間切れで2人以上生存 {nup} 試合。各プログラム（旧方式のスコア順）：")
    for i in sorted(range(4), key=lambda i: (-st[i]['pts'], st[i]['rank'], i)):
        s = st[i]
        c = s['games']
        ranks = ' '.join(str(x) for x in s['ranks'])
        print(f"  {labels[i]:<14s} 平均順位 {s['rank'] / c:4.2f}  旧方式のスコア {s['pts'] / c:5.2f}  各順位の回数 [{ranks}]  "
              f"平均キル {s['kills'] / c:.2f}  終わり方 [{cause_line(s)}]")
        print(f"  {'':<14s} 1試合平均 {act_line(s)}  {fault_line(s)}  1ステップの最大 CPU {s['maxms']:.3f} ms（第0ステップ最大 {s['firstms']:.1f} ms）")
        print(f"  {'':<14s} {score_line(s)}")
    return finish(a, incomplete, rdir, sdir, len(games), m)


def cmd_team(a):
    if len(a.progs) > 4 or len(a.vs) > 4:
        print('team は1チーム最大4つのプログラムです')
        return 2
    if not a.vs:
        print('team では --vs に相手チームを書いてください')
        return 2
    A = [resolve_prog(p) for p in a.progs]
    B = [resolve_prog(p) for p in a.vs]
    fa = resolve_prog(a.fill_a) if a.fill_a else A[0]
    fb = resolve_prog(a.fill_b or 'mid')
    A += [fa] * (4 - len(A))
    B += [fb] * (4 - len(B))
    allp = A + B                                        # 添字 0..3 = A チーム、4..7 = B チーム
    labels = label_progs(allp)
    entries, seats = entries_for(allp)
    n = games_count(a, 2)
    maps = resolve_maps(a, 2)
    games, meta = [], {}
    for k in range(n):
        order = list(range(8)) if k % 2 == 0 else [4, 5, 6, 7, 0, 1, 2, 3]   # この席に座るのは何番目のプログラムか
        j = k // 2
        games.append((k, a.seed_base + j, [seats[i] for i in order], 2, maps[j % len(maps)]))
        meta[k] = order
    workers = a.workers or default_workers(len(games), 8)
    print('A チーム：' + '、'.join(labels[:4]))
    print('B チーム：' + '、'.join(labels[4:]))
    print(f"{n} 試合（マップ {'、'.join(map_label(m) for m in maps)} を順番に。マップとシードごとに A チームが 0..3 と 4..7 に1回ずつ座る）、並列 {workers}")
    res, incomplete, rdir, sdir = execute(entries, games, a, 8, 'team', workers)
    if not res:
        print('1試合も終わりませんでした')
        finish(a, incomplete, rdir, sdir, len(games), 0)
        return 1
    st = [new_stat() for _ in range(8)]
    wins = [0, 0]
    draws = 0
    steps = 0
    nup = 0
    for g in sorted(res, key=lambda x: x['id']):
        order = meta[g['id']]
        steps += g['steps']
        nup += timeup(g)
        a_team = 0 if order[0] == 0 else 1             # この試合で A チームが何番のチームか
        w = g['winner']
        if w < 0:
            draws += 1
        else:
            wins[0 if w == a_team else 1] += 1
        for seat, p in enumerate(g['players']):
            accumulate(st[order[seat]], p, g)
    m = len(res)
    print(f"合計 {m} 試合：A チーム {wins[0]} 勝 {wins[1]} 敗 {draws} 分。平均時間 {sec(steps / m)} 秒。時間切れで両チームとも生存 {nup} 試合")
    for lab, rng in (('A チーム', range(0, 4)), ('B チーム', range(4, 8))):
        print(f'{lab}の各プログラム：')
        for i in rng:
            s = st[i]
            c = s['games']
            print(f"  {labels[i]:<14s} 平均キル {s['kills'] / c:.2f}  味方への誤射 {s['k_team']} 回（{c} 試合）  "
                  f"終わり方 [{cause_line(s)}]  1試合平均 {act_line(s)}")
            print(f"  {'':<14s} {fault_line(s)}  1ステップの最大 CPU {s['maxms']:.3f} ms（第0ステップ最大 {s['firstms']:.1f} ms）")
            print(f"  {'':<14s} {score_line(s)}")
    return finish(a, incomplete, rdir, sdir, len(games), m)


def cmd_play(a):
    n = len(a.progs)
    if a.mode is None:
        if n not in MODE_N:
            print(f'play には 2、4、8 個のプログラムが必要です（今は {n} 個）。--mode で種目を指定することもできます')
            return 2
        mode = MODE_N.index(n)
    else:
        mode = a.mode
        if n != MODE_N[mode]:
            print(f'--mode {mode}（{MODE_NAME[mode]}）には {MODE_N[mode]} 個のプログラムが必要です（今は {n} 個）')
            return 2
    progs = [resolve_prog(p) for p in a.progs]
    labels = label_progs(progs)
    mp = resolve_maps(a, mode)[0]
    REPLAYS.mkdir(exist_ok=True)
    stem = f"{stamp()}_{MODE_NAME[mode]}_{map_label(mp)}_s{a.seed}"
    rep = REPLAYS / f'{stem}.txt'
    js = REPLAYS / f'{stem}.json'
    cmd = [str(arena_exe()), 'play', *[str(exe) for _, exe in progs], '--seed', str(a.seed), '--mode', str(mode),
           '--names', ','.join(labels), '--json', str(js), '--map', str(mp), *common_args(a)]
    if not a.no_replay:
        cmd += ['--replay', str(rep)]
    if not a.no_stderr:
        (REPLAYS / f'{stem}_stderr').mkdir(parents=True, exist_ok=True)
        cmd += ['--stderr-dir', str(REPLAYS / f'{stem}_stderr')]
    print(f'マップ {map_label(mp)}、シード {a.seed}。席（0番から）：' + '、'.join(f'{i} 番 {lab}' for i, lab in enumerate(labels)))
    r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode or not js.is_file():
        print(f'！arena のエラー（終了コード {r.returncode}）：', r.stdout.strip(), r.stderr.strip())
        return 1
    try:
        g = json.loads(js.read_text(encoding='utf-8', errors='replace'))
    except (OSError, ValueError) as e:
        print(f'！結果ファイルが読めないか、途中までしかありません：{js}（{e}）')
        return 1
    if len(g.get('players', [])) != n:
        print(f'！結果の人数が違います（正しくは {n}）：{js}')
        return 1
    if not a.no_replay and not replay_complete(rep, n):
        print(f'！リプレイファイルがないか、途中までしかありません（END / RESULT 行がない）：{rep}')
        return 1
    show_players(g, labels)
    if r.stderr.strip():
        print(r.stderr.strip())
    if not a.no_replay:
        print(f'リプレイ：{rep}')
    if not a.no_stderr:
        print(f"プログラムの標準エラー：{REPLAYS / (stem + '_stderr')}\\g0_p<席番号>.txt")
    return 0


def main():
    if hasattr(sys.stdout, 'reconfigure'):
        try:
            sys.stdout.reconfigure(encoding='utf-8')
        except Exception:
            pass
    ap = argparse.ArgumentParser(description='逆刃（NIREN）の手元対戦ツール（詳しくはファイル冒頭の説明）')
    sub = ap.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('check')
    c.add_argument('prog', help='プログラム')
    c.add_argument('--no-replay', action='store_true')
    d = sub.add_parser('duel')
    d.add_argument('A')
    d.add_argument('B')
    f = sub.add_parser('ffa')
    f.add_argument('progs', nargs='+')
    f.add_argument('--fill')
    t = sub.add_parser('team')
    t.add_argument('progs', nargs='+')
    t.add_argument('--vs', nargs='+', default=[])
    t.add_argument('--fill-a')
    t.add_argument('--fill-b')
    p = sub.add_parser('play')
    p.add_argument('progs', nargs='+')
    p.add_argument('--mode', type=int, choices=[0, 1, 2])
    p.add_argument('--seed', type=int, default=1)
    p.add_argument('--no-replay', action='store_true')
    for s in (d, f, t):
        s.add_argument('--games', type=int, default=20)
        s.add_argument('--seed-base', type=int, default=1)
        s.add_argument('--workers', type=int, default=0)
        s.add_argument('--replays', action='store_true')
    for s in (c, d, f, t, p):
        s.add_argument('--map', action='append', metavar='名前かファイル', help='マップ（何度でも書ける）。書かなければ maps\\ の中でその種目に対応する全マップ')
        s.add_argument('--step-ms', type=float, default=10)
        s.add_argument('--sandbox', choices=['none', 'appcontainer'], default='none')
        s.add_argument('--no-stderr', action='store_true')
        s.add_argument('--cfg', action='append', metavar='K=V')
    a = ap.parse_args()
    warn_stale_engine()
    run_log_start()
    code = 1
    try:
        common_args(a)        # 先にパラメータの書き方を調べる（例：--cfg MODE=）。コンパイルや試合が始まってからエラーになるのを防ぐ
        code = {'check': cmd_check, 'duel': cmd_duel, 'ffa': cmd_ffa, 'team': cmd_team, 'play': cmd_play}[a.cmd](a)
    except (build.BuildError, ArenaError) as e:
        print(e)
    except OSError as e:
        print(f'ファイルの読み書きエラー：{e}')
    except KeyboardInterrupt:
        code = 130
        run_log_end(a, code, interrupted=True)
        raise
    run_log_end(a, code)
    sys.exit(code)


# ---------------------------------------------------------------- 対戦記録
# match.py を実行するたびに replays\runs.jsonl に1行追記する：開始・終了時刻、コマンド、各プログラムのファイルと内容のハッシュ、
# 試合数、出力の最後の数十行（勝敗、得点、時間はすべてここに入る）。記録だけで試合には影響せず、書けなくてもエラーにはしない。
class _Tee:
    def __init__(self, out):
        self.out = out
        self.buf = []

    def write(self, s):
        self.buf.append(s)
        if len(self.buf) > 4000:
            del self.buf[:2000]
        return self.out.write(s)

    def flush(self):
        return self.out.flush()

    def __getattr__(self, k):
        return getattr(self.out, k)


_run = {}


def run_log_start():
    _run['t0'] = datetime.datetime.now().astimezone()
    try:
        _run['tee'] = sys.stdout = _Tee(sys.stdout)
    except Exception:
        pass


def run_log_end(a, code, interrupted=False):
    try:
        t1 = datetime.datetime.now().astimezone()
        tee = _run.get('tee')
        tail = ''.join(tee.buf).splitlines()[-60:] if tee else []
        rec = dict(start=_run['t0'].isoformat(timespec='seconds'), end=t1.isoformat(timespec='seconds'),
                   seconds=round((t1 - _run['t0']).total_seconds(), 1), cmd=a.cmd, argv=sys.argv[1:], exit=code,
                   interrupted=interrupted, games=getattr(a, 'games', None), maps=getattr(a, 'map', None),
                   programs=list(_spec_info.values()), output_tail=tail)
        REPLAYS.mkdir(exist_ok=True)
        with open(REPLAYS / 'runs.jsonl', 'a', encoding='utf-8') as f:
            f.write(json.dumps(rec, ensure_ascii=False) + '\n')
    except Exception:
        pass


if __name__ == '__main__':
    main()
