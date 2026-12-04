"""Local matches: play your NIREN program against other programs and the sparring bots, and collect statistics. Games are run by arena.exe (the same referee as in the official contest).

How to name a program:
  template        template.cpp (the simplest legal program, very weak)
  weak, weak2     bots\\weak.exe, weak2.exe (two weak sparring bots, executables only; weak is template.cpp compiled)
  mid, mid2       bots\\mid.exe, mid2.exe (two mid-level sparring bots)
  strong, strong2, strong3, strong4
                  bots\\strong.exe ... strong4.exe (four strong sparring bots)
  path.cpp        compiled automatically (the same way as the official contest, cached in build\\)
  path.exe        used as is

Two events (--mode): 0 duel 1v1 (2 players)  1 ffa four-player free-for-all (4 players)

Commands:
  python match.py check <program>
      Compile; 2 games of 1v1 against weak (you in seat 0, then in seat 1) and 1 free-for-all (you + 3 x weak),
      with official timing. Reports results, timeouts, invalid output, crashes and time per step (including step 0).
  python match.py duel <A> <B> [--games 20] [--seed-base 1] [--workers K] [--cfg K=V ...] [--map name ...] [--replays]
      1v1: maps take turns, two games per map and seed (A in seat 0 once, B in seat 0 once); --games is the total (even, rounded up).
      The seed decides a small spawn offset (so the same map gives different games).
      Prints wins for A / wins for B / draws, average length (seconds), how each was eliminated, average throws / kicks / dashes / Recall / Rewind, faults, most CPU in a step,
      plus points per game (kill points + placement points) and kills by technique. The official contest is decided by points.
  python match.py ffa <A> [<B> <C> <D>] [--fill mid] [--games 20] ...
      Free-for-all: with fewer than 4 programs, fill up with --fill. Every 4 games use the same map and seed with the seats rotated (--games is a multiple of 4, so every program sits in every seat).
      Prints for each program (same names are numbered mid#1): average placement, counts of each placement, average kills, how it was eliminated, and points per game (kill points + placement points, see RULES.md section 2).
      The "old score" column is an old formula (3/2/1/0 for placement plus 1 per kill); ignore it and go by "points per game".
  python match.py play <programs...> (as many as the event has players) [--mode 0|1] [--map name] [--seed 1] [--cfg K=V ...]
      Plays one game, saves the replay (replays\\) and shows a table of results. Without --mode, the number of programs decides (2 -> 0, 4 -> 1).
      Without --map, the first map in maps\\ that supports the event is used (sorted by name).
  Common options: --step-ms (default 10, the official value)  --no-stderr (do not save the programs' standard error)  --workers K (games in parallel)
            duel / ffa do not save replays unless you add --replays (in replays\\, by game number); check / play save them by default, --no-replay turns it off.
  Times are always shown in seconds (steps / 20, one decimal).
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

# Points table for free-for-all (1st to 4th place; ties share the points of the places they occupy) and points per kill, old formula.
FFA_POINTS = [3, 2, 1, 0]
KILL_POINTS = 1

TICK = 20                                   # steps per second
MODE_N = [2, 4, 8]                          # players per event
MODE_NAME = ['duel', 'ffa', 'team']
MODE_CN = ['1v1', 'free-for-all', '4v4']
ARENA = KIT / 'arena.exe'
REPLAYS = KIT / 'replays'
BUILD_HINT = 'The referee or the sparring bots are missing: run python build_engine.py --lang en in the folder above'
BUILTIN = {'template': KIT / 'template.cpp', 'weak': KIT / 'bots' / 'weak.exe', 'weak2': KIT / 'bots' / 'weak2.exe',
           'mid': KIT / 'bots' / 'mid.exe', 'mid2': KIT / 'bots' / 'mid2.exe',
           'strong': KIT / 'bots' / 'strong.exe', 'strong2': KIT / 'bots' / 'strong2.exe',
           'strong3': KIT / 'bots' / 'strong3.exe', 'strong4': KIT / 'bots' / 'strong4.exe'}  # sparring bots come as executables only
STATUS_CN = {'crash': 'exited / crashed', 'lost': 'terminated: not responding', 'timeout_limit': 'terminated: too many timeouts',
             'start_fail': 'failed to start', 'output_limit': 'terminated: too much output'}
CAUSE_CN = {'none': 'alive', 'knife': 'knife', 'fall': 'fell'}
CAUSES = ['none', 'knife', 'fall']
ACTS = [('throws', 'throw'), ('kicks', 'kick'), ('dashes', 'dash'), ('recalls', 'recall'), ('rewinds', 'rewind')]
MAPS = KIT / 'maps'


def map_modes(path):
    for ln in Path(path).read_text(encoding='utf-8', errors='replace').splitlines():
        w = ln.split()
        if w and w[0] == 'MODES':
            return {int(x) for x in w[1:] if x in ('0', '1', '2')}
    return set()


def resolve_maps(a, mode):
    """--map names or files (several allowed) -> list of map files; without it, all maps in maps\\ that support the event (sorted by name)"""
    names = getattr(a, 'map', None) or []
    out = []
    if not names:
        out = [p for p in sorted(MAPS.glob('*.txt')) if mode in map_modes(p)]
        if not out:
            raise build.BuildError(f'No map in maps\\ supports event {mode} ({MODE_NAME[mode]})')
        return out
    for nm in names:
        p = Path(nm)
        if not p.suffix:
            p = MAPS / f'{nm}.txt'
        if not p.is_file():
            raise build.BuildError(f'Map not found: {nm} (use a name from maps\\, such as catwalk, or the path of a map file)')
        if mode not in map_modes(p):
            raise build.BuildError(f'Map {nm} does not support event {mode} ({MODE_NAME[mode]}): see the MODES line of the map file')
        out.append(p.resolve())
    return out


def map_label(p):
    return Path(p).stem


class ArenaError(Exception):
    """arena failed or the results are incomplete. partial = results received so far (may be incomplete)."""

    def __init__(self, msg, partial=None):
        super().__init__(msg)
        self.partial = partial or []


def warn_stale_engine():
    """In the development directory (with engine\\ next to the pack): warn if ninja.hpp / arena.cpp in the pack differ from those in engine\\."""
    eng = KIT.parent / 'engine'
    for f in ('ninja.hpp', 'arena.cpp'):
        a, b = KIT / f, eng / f
        if a.is_file() and b.is_file() and a.read_bytes() != b.read_bytes():
            print(f'Note: {f} in the pack differs from engine\\{f}')


def arena_exe():
    srcs = [KIT / 'arena.cpp', KIT / 'ninja.hpp']
    if ARENA.is_file():
        # arena.exe has the rules engine compiled in: if it is older than arena.cpp / ninja.hpp, try to rebuild it first; if that fails, keep the old one and say so
        mt = ARENA.stat().st_mtime
        if all(s.is_file() for s in srcs) and any(s.stat().st_mtime > mt + 1 for s in srcs):
            try:
                return compile_arena()
            except build.BuildError as e:
                print(f'Note: arena.exe is older than arena.cpp / ninja.hpp and rebuilding failed; using the old one ({str(e)[:200]})')
        return ARENA
    return compile_arena()


def compile_arena():
    # Build arena.exe from source (needs g++). Copied to a plain ASCII temporary directory first, to avoid non-ASCII characters in the path
    cxx = build.find_compiler()
    if not cxx:
        raise build.BuildError('arena.exe is missing and no g++ was found to build it.' + BUILD_HINT)
    for f in ('arena.cpp', 'ninja.hpp'):
        if not (KIT / f).is_file():
            raise build.BuildError(f'arena.exe is missing and so is {f}; the referee cannot be built.' + BUILD_HINT)
    print('Building the referee arena.exe ...')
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
            raise build.BuildError('Building arena.cpp failed:\n' + (r.stderr or r.stdout)[-3000:])
        shutil.copyfile(work / 'arena.exe', ARENA)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return ARENA


# ---------------------------------------------------------------- programs

_resolved = {}
_spec_info = {}     # program as written -> information for the record (runs.jsonl)


def _note_spec(key, path):
    """Remember the content fingerprint of this program file, to tell the same program, an older version and other programs apart."""
    try:
        import hashlib
        p = Path(path)
        _spec_info[key] = dict(spec=key, path=str(p.resolve()), sha256=hashlib.sha256(p.read_bytes()).hexdigest())
    except Exception:
        _spec_info[key] = dict(spec=key)


def resolve_prog(spec):
    """program as written -> (display name, exe path). The same one is compiled only once."""
    key = spec.strip()
    if key in _resolved:
        return _resolved[key]
    _note_spec(key, BUILTIN[key.lower()] if key.lower() in BUILTIN else key)
    low = key.lower()
    if low in BUILTIN:
        src = BUILTIN[low]
        if src.suffix.lower() == '.exe':
            if not src.is_file():
                raise build.BuildError(f'Sparring bot {low} not found: {src}\n' + BUILD_HINT)
            res = (low, src.resolve())
        elif src.is_file():
            res = (low, build.compile_cpp(src))
        else:
            raise build.BuildError(f'Reference program {low} not found: {src}')
    else:
        p = Path(key)
        if not p.is_file():
            raise build.BuildError(f'Program not found: {key} (you can also use template, weak, weak2, mid, mid2, strong, strong2, strong3, strong4)')
        name = p.stem if (p.stem.lower() not in ('player', 'bot', 'main') or not p.parent.name) else f'{p.parent.name}-{p.stem}'
        name = ''.join('_' if c.isspace() or c in ',:#' else c for c in name) or 'bot'
        if p.suffix.lower() in ('.cpp', '.cc', '.cxx'):
            res = (name, build.compile_cpp(p))
        elif p.suffix.lower() == '.exe':
            res = (name, p.resolve())
        else:
            raise build.BuildError(f'A program must be a .cpp or .exe: {key}')
    _resolved[key] = res
    return res


def label_progs(progs):
    """[(name, exe)] -> list of display names; several with the same name are numbered mid#1 mid#2 ..."""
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


# ---------------------------------------------------------------- calling arena

def common_args(a):
    args = ['--step-ms', str(a.step_ms), '--sandbox', a.sandbox]
    for kv in a.cfg or []:
        if kv.upper().startswith('MODE='):
            raise build.BuildError('The command decides the event (duel / ffa / team / play --mode); do not use --cfg MODE=...')
        args += ['--cfg', kv]
    return args


def replay_complete(path, n):
    """The replay file exists, has an END line, and exactly n RESULT lines after it (since v0.8 followed by n SCORE lines; arena finished writing it)."""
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
    """planned: {game: players}. Check that the games received are exactly those planned, without duplicates, and that each has all its players. Returns a list of problems (empty = complete)."""
    ids = [g.get('id') for g in res]
    probs = []
    if not res:
        probs.append('no results were received at all')
    dup = sorted({i for i in ids if ids.count(i) > 1})
    if dup:
        probs.append(f'duplicate games: {dup}')
    miss = sorted(set(planned) - set(ids))
    if miss:
        probs.append(f'missing games: {miss}')
    extra = sorted(set(ids) - set(planned), key=str)
    if extra:
        probs.append(f'games that were not planned: {extra}')
    short = sorted(g.get('id') for g in res if g.get('id') in planned and len(g.get('players', [])) != planned[g['id']])
    if short:
        probs.append(f'games with the wrong number of players: {short}')
    return probs


def good_partial(partial, planned):
    """Pick the planned, non-duplicate games with all players from incomplete results"""
    seen, out = set(), []
    for g in partial:
        i = g.get('id')
        if i in planned and i not in seen and len(g.get('players', [])) == planned[i]:
            seen.add(i)
            out.append(g)
    return out


def run_batch(entries, games, workers, extra, replay_dir=None, stderr_dir=None):
    """entries: [(name, exe)]; games: [(game, seed, [indices into entries...], event)] -> list of results.
    If arena exits with an error, results cannot be read, games are missing or duplicated, or a replay is incomplete: raises ArenaError (partial has the results received so far)."""
    lines = [f'BOT {i} {n} {p}' for i, (n, p) in enumerate(entries)]
    for gid, seed, seats, mode, mp in games:
        lines.append(f'GAME {gid} {seed} ' + ','.join(str(b) for b in seats) + f' MODE={mode} MAP={mp}')
    cmd = [str(arena_exe()), 'batch', '--workers', str(workers), *extra]
    if replay_dir:
        Path(replay_dir).mkdir(parents=True, exist_ok=True)
        cmd += ['--replay-dir', str(replay_dir)]
    if stderr_dir:
        Path(stderr_dir).mkdir(parents=True, exist_ok=True)   # arena only creates the last directory level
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
        msg = '; '.join(fatal) or r.stderr[-2000:].strip()
        raise ArenaError(f'arena error (exit code {r.returncode}): {msg}', out)
    if fatal:
        print('Other output from arena: ' + '; '.join(fatal))
    if r.stderr.strip():
        print('arena: ' + r.stderr.strip()[-1000:])
    if bad_json:
        raise ArenaError(f'{bad_json} result lines from arena could not be read', out)
    probs = check_results(out, {g[0]: MODE_N[g[3]] for g in games})
    if probs:
        raise ArenaError('Incomplete results: ' + '; '.join(probs), out)
    if replay_dir:
        broken = [g[0] for g in games if not replay_complete(Path(replay_dir) / f'g{g[0]}.txt', MODE_N[g[3]])]
        if broken:
            raise ArenaError(f'the replay files of these games are missing or incomplete (no END / RESULT lines): {broken}', out)
    return out


def entries_for(progs):
    """[(name, exe)] -> program table without duplicates [(name, exe)] and the index for each seat"""
    entries, idx, seats = [], {}, []
    for n, exe in progs:
        k = str(exe)
        if k not in idx:
            idx[k] = len(entries)
            entries.append((n, exe))
        seats.append(idx[k])
    return entries, seats


# ---------------------------------------------------------------- display

def sec(steps):
    return f'{steps / TICK:.1f}'


def fault_text(p):
    bad = []
    if p['timeouts']:
        bad.append(f"timeouts: {p['timeouts']}")
    if p['invalid']:
        bad.append(f"invalid output: {p['invalid']}")
    if p['status'] != 'ok':
        bad.append(STATUS_CN.get(p['status'], p['status']) + f" (does nothing from step {p['dead_step']} on)")
    if not bad:
        return ''
    s = '! ' + ', '.join(bad)
    if p['faults']:
        f0 = p['faults'][0]
        s += f'  first: step {f0[0]} {f0[1]} {f0[2]}'
    return s


def p_bad(p):
    return bool(p['timeouts'] or p['invalid'] or p['status'] != 'ok')


def out_text(p):
    """How a player ended: alive / out at which second, by whom and how"""
    if p['alive']:
        return 'alive'
    s = f"{sec(p['dead_t'])} s {CAUSE_CN.get(p['cause_name'], p['cause_name'])}"
    if p['killer'] >= 0:
        s += f" (by #{p['killer']})"
    return s


def winner_text(g, labels=None):
    w = g['winner']
    if w < 0:
        return 'draw'
    if g['mode'] == 2:
        return f'team {w} wins (seats {"0..3" if w == 0 else "4..7"})'
    return f"#{w} {labels[w] if labels else g['players'][w]['name']} wins"


def game_head(g, labels=None):
    return (f"event {g['mode_name']} ({MODE_CN[g['mode']]}) seed {g['seed']}  {g['steps']} steps = {sec(g['steps'])} s  "
            f"{winner_text(g, labels)}")


def show_players(g, labels=None, mark=None):
    """Result table, one line per player. labels[seat] = display name; mark = set of seats to mark with (me)"""
    print(game_head(g, labels))
    for p in sorted(g['players'], key=lambda c: (c['rank'], c['seat'])):
        nm = (labels[p['seat']] if labels else p['name']) + ('(me)' if mark and p['seat'] in mark else '')
        acts = ' '.join(f"{lab}{p[k]}" for k, lab in ACTS)
        line = (f"  place {p['rank']}  #{p['seat']} team {p['team']} {nm:<14s} {out_text(p):<16s} kills {p['kills']} "
                f"friendly {p['k_team']}  {acts}  CPU per step avg {p['avg_ms']:.3f} max {p['max_ms']:.3f} ms step 0 {p['first_ms']:.1f} ms")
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


HOW_CN = ['Throw', 'Recall', 'Rewind', 'Kick into pit', 'Kick+throw', 'Kick+recall']


def score_line(s):
    """Scoring by technique: average points per game (= kill points + placement points) and kills by technique per 100 games"""
    n = max(1, s['games'])
    how = '  '.join(f"{lab} {s['how'][i] * 100 / n:.0f}" for i, lab in enumerate(HOW_CN))
    return f"points per game {s['score'] / n:.2f} (kill {s['kill_pts'] / n:.2f} + placement {s['rank_pts'] / n:.2f})  kills by technique per 100 games [{how}]"


def cause_line(s):
    return ' '.join(f"{CAUSE_CN[c]} {s['causes'][c]}" for c in CAUSES)


def act_line(s):
    n = max(1, s['games'])
    return '  '.join(f"{lab} {s['acts'][k] / n:.1f}" for k, lab in ACTS)


def fault_line(s):
    return f"! {s['faults']} faults, terminated / crashed in {s['dead']} games" if s['faults'] or s['dead'] else 'no faults'


def timeup(g):
    """two or more sides still alive when time ran out (counted by team)"""
    return len({p['team'] for p in g['players'] if p['alive']}) >= 2


def pts_for_ranks(players):
    """Free-for-all score, old formula: placement as in FFA_POINTS, ties share the points of the places they occupy; returns {seat: points}."""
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
    """Run a batch and handle incomplete results: returns (results, description of what is missing or None, replay directory, stderr directory)"""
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


def finish(a, incomplete, rdir, sdir, n_games, n_res, id_label='g<game>'):
    if rdir:
        print(f'Replays: {rdir}\\{id_label}.txt')
    if sdir:
        print(f'Standard error of the programs: {sdir}\\g<game>_p<seat>.txt')
    if incomplete:
        print(f'! Incomplete: {incomplete}')
        print(f'({n_games} games planned, only {n_res} received; do not treat the statistics above as a complete test)')
        return 1
    return 0


# ---------------------------------------------------------------- commands

def cmd_check(a):
    me = resolve_prog(a.prog)
    weak = resolve_prog('weak')
    print(f'Program compiled / found: {me[1]}')
    entries, (mi, wi) = entries_for([me, weak])
    REPLAYS.mkdir(exist_ok=True)
    rdir = REPLAYS / f'check-{stamp()}'
    # (game, seed, programs in the seats, event, my seat, description)
    m0, m1 = resolve_maps(a, 0)[0], resolve_maps(a, 1)[0]
    plan = [(0, 1, [mi, wi], 0, 0, f'1v1 against weak, you in seat 0, map {map_label(m0)}', m0),
            (1, 1, [wi, mi], 0, 1, f'1v1 against weak, you in seat 1, map {map_label(m0)}', m0),
            (2, 3, [mi, wi, wi, wi], 1, 0, f'free-for-all: you + 3 x weak, map {map_label(m1)}', m1)]
    games = [(i, s, seats, m, mp) for i, s, seats, m, _, _, mp in plan]
    planned = {g[0]: MODE_N[g[3]] for g in games}
    ok = True
    try:
        res = run_batch(entries, games, 2, common_args(a), None if a.no_replay else rdir,
                        None if a.no_stderr else rdir / 'stderr')
    except ArenaError as e:
        print(f'! Not all games were completed: {e}')
        ok = False
        res = good_partial(e.partial, planned)
    probs = check_results(res, planned)
    if probs:
        print('! ' + '; '.join(probs))
        ok = False
    step_avg, step_max, first_max = [], 0.0, 0.0
    for g in sorted(res, key=lambda x: x['id']):
        _, _, seats, m, seat, desc, _ = plan[g['id']]
        print(f"Game {g['id'] + 1} ({desc}): ")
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
        print(f"  -> you {'win' if won else ('draw' if g['winner'] < 0 else 'lose')}"
              f"{' (place %d in free-for-all)' % p['rank'] if m == 1 else ''}, kills {p['kills']}, "
              f"CPU per step avg {p['avg_ms']:.3f} / max {p['max_ms']:.3f} ms, step 0 {p['first_ms']:.1f} ms")
        step_avg.append(p['avg_ms'])
        step_max = max(step_max, p['max_ms'])
        first_max = max(first_max, p['first_ms'])
        if p_bad(p):
            ok = False
    if res:
        print(f"Time summary: avg per step {sum(step_avg) / len(step_avg):.3f} ms, max in a step {step_max:.3f} ms (budget {a.step_ms:g} ms), "
              f"max in step 0 {first_max:.1f} ms")
    if ok and res:
        print('Check passed: no timeouts, invalid output or crashes. (Wins and losses are only for reference: the opponent is weak)')
    else:
        print('There are problems; see the lines marked "!" above' + ('' if a.no_stderr else f'; debug output is in {rdir / "stderr"}'))
    if not a.no_replay:
        print(f'Replays: {rdir}\\g<game>.txt')
    return 0 if ok and res else 1


def games_count(a, per):
    """--games -> actual number of games (rounded up to a multiple of per)"""
    n = max(1, a.games)
    m = (n + per - 1) // per * per
    if m != n:
        print(f'Note: --games {n} is not a multiple of {per}; using {m} games')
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
        order = [0, 1] if k % 2 == 0 else [1, 0]      # which program sits in this seat
        j = k // 2
        games.append((k, a.seed_base + j, [seats[i] for i in order], 0, maps[j % len(maps)]))
        meta[k] = order
    workers = a.workers or default_workers(len(games), 2)
    print(f"1v1: {labels[0]} vs {labels[1]}, {n} games (maps {', '.join(map_label(m) for m in maps)} in turn; per map and seed each sits in seat 0 once; "
          f"seeds {a.seed_base}..{a.seed_base + n // 2 - 1} decide the spawn offset), {workers} in parallel")
    res, incomplete, rdir, sdir = execute(entries, games, a, 2, 'duel', workers)
    if not res:
        print('No game was completed')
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
    print(f"{m} games in all: {labels[0]} wins {st[0]['win']}, {labels[1]} wins {st[1]['win']}, draws {st[0]['draw']} "
          f"(both alive when time ran out {dr_up}, out together {dr_both}); average length {sec(steps / m)} s")
    for i in (0, 1):
        s = st[i]
        print(f"  {labels[i]:<14s} win {s['win']:3d} loss {s['loss']:3d} draw {s['draw']:3d}  ended by [{cause_line(s)}]  "
              f"per game {act_line(s)}  kills {s['kills'] / s['games']:.2f}")
        print(f"  {'':<14s} {fault_line(s)}  max CPU in a step {s['maxms']:.3f} ms (step 0 max {s['firstms']:.1f} ms)")
        print(f"  {'':<14s} {score_line(s)}")
    return finish(a, incomplete, rdir, sdir, len(games), m)


def cmd_ffa(a):
    if len(a.progs) > 4:
        print(f'ffa takes at most 4 programs (got {len(a.progs)})')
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
        order = [(q + r) % 4 for q in range(4)]        # seat q is taken by program number order[q]
        games.append((k, a.seed_base + j, [seats[i] for i in order], 1, maps[j % len(maps)]))
        meta[k] = order
    workers = a.workers or default_workers(len(games), 4)
    print('Free-for-all: ' + ', '.join(labels))
    print(f"{n} games (maps {', '.join(map_label(m) for m in maps)} in turn; 4 games per map and seed with the seats rotated), {workers} in parallel; "
          f"old score: {'/'.join(map(str, FFA_POINTS))} for 1st to 4th (ties share) + {KILL_POINTS} per kill")
    res, incomplete, rdir, sdir = execute(entries, games, a, 4, 'ffa', workers)
    if not res:
        print('No game was completed')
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
    print(f"{m} games in all, average length {sec(steps / m)} s, two or more alive when time ran out in {nup} games. Programs (sorted by old score):")
    for i in sorted(range(4), key=lambda i: (-st[i]['pts'], st[i]['rank'], i)):
        s = st[i]
        c = s['games']
        ranks = ' '.join(str(x) for x in s['ranks'])
        print(f"  {labels[i]:<14s} avg place {s['rank'] / c:4.2f}  old score {s['pts'] / c:5.2f}  placements [{ranks}]  "
              f"avg kills {s['kills'] / c:.2f}  ended by [{cause_line(s)}]")
        print(f"  {'':<14s} per game {act_line(s)}  {fault_line(s)}  max CPU in a step {s['maxms']:.3f} ms (step 0 max {s['firstms']:.1f} ms)")
        print(f"  {'':<14s} {score_line(s)}")
    return finish(a, incomplete, rdir, sdir, len(games), m)


def cmd_team(a):
    if len(a.progs) > 4 or len(a.vs) > 4:
        print('team takes at most 4 programs per side')
        return 2
    if not a.vs:
        print('team needs --vs with the opposing team')
        return 2
    A = [resolve_prog(p) for p in a.progs]
    B = [resolve_prog(p) for p in a.vs]
    fa = resolve_prog(a.fill_a) if a.fill_a else A[0]
    fb = resolve_prog(a.fill_b or 'mid')
    A += [fa] * (4 - len(A))
    B += [fb] * (4 - len(B))
    allp = A + B                                        # indices 0..3 = team A, 4..7 = team B
    labels = label_progs(allp)
    entries, seats = entries_for(allp)
    n = games_count(a, 2)
    maps = resolve_maps(a, 2)
    games, meta = [], {}
    for k in range(n):
        order = list(range(8)) if k % 2 == 0 else [4, 5, 6, 7, 0, 1, 2, 3]   # which program sits in this seat
        j = k // 2
        games.append((k, a.seed_base + j, [seats[i] for i in order], 2, maps[j % len(maps)]))
        meta[k] = order
    workers = a.workers or default_workers(len(games), 8)
    print('Team A: ' + ', '.join(labels[:4]))
    print('Team B: ' + ', '.join(labels[4:]))
    print(f"{n} games (maps {', '.join(map_label(m) for m in maps)} in turn; per map and seed team A sits in 0..3 and 4..7 once each), {workers} in parallel")
    res, incomplete, rdir, sdir = execute(entries, games, a, 8, 'team', workers)
    if not res:
        print('No game was completed')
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
        a_team = 0 if order[0] == 0 else 1             # which team number team A has in this game
        w = g['winner']
        if w < 0:
            draws += 1
        else:
            wins[0 if w == a_team else 1] += 1
        for seat, p in enumerate(g['players']):
            accumulate(st[order[seat]], p, g)
    m = len(res)
    print(f"{m} games in all: team A wins {wins[0]} losses {wins[1]} draws {draws}; average length {sec(steps / m)} s; both sides alive when time ran out in {nup} games")
    for lab, rng in (('Team A', range(0, 4)), ('Team B', range(4, 8))):
        print(f'{lab}, each program:')
        for i in rng:
            s = st[i]
            c = s['games']
            print(f"  {labels[i]:<14s} avg kills {s['kills'] / c:.2f}  teammates hit {s['k_team']} ({c} games)  "
                  f"ended by [{cause_line(s)}]  per game {act_line(s)}")
            print(f"  {'':<14s} {fault_line(s)}  max CPU in a step {s['maxms']:.3f} ms (step 0 max {s['firstms']:.1f} ms)")
            print(f"  {'':<14s} {score_line(s)}")
    return finish(a, incomplete, rdir, sdir, len(games), m)


def cmd_play(a):
    n = len(a.progs)
    if a.mode is None:
        if n not in MODE_N:
            print(f'play needs 2, 4 or 8 programs (got {n}), or choose the event with --mode')
            return 2
        mode = MODE_N.index(n)
    else:
        mode = a.mode
        if n != MODE_N[mode]:
            print(f'--mode {mode} ({MODE_NAME[mode]}) needs {MODE_N[mode]} programs (got {n})')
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
    print(f'Map {map_label(mp)}, seed {a.seed}; seats (from 0): ' + ', '.join(f'#{i} {lab}' for i, lab in enumerate(labels)))
    r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode or not js.is_file():
        print(f'! arena error (exit code {r.returncode}):', r.stdout.strip(), r.stderr.strip())
        return 1
    try:
        g = json.loads(js.read_text(encoding='utf-8', errors='replace'))
    except (OSError, ValueError) as e:
        print(f'! The result file cannot be read or is incomplete: {js} ({e})')
        return 1
    if len(g.get('players', [])) != n:
        print(f'! Wrong number of players in the results (should be {n}): {js}')
        return 1
    if not a.no_replay and not replay_complete(rep, n):
        print(f'! The replay file is missing or incomplete (no END / RESULT lines): {rep}')
        return 1
    show_players(g, labels)
    if r.stderr.strip():
        print(r.stderr.strip())
    if not a.no_replay:
        print(f'Replay: {rep}')
    if not a.no_stderr:
        print(f"Standard error of the programs: {REPLAYS / (stem + '_stderr')}\\g0_p<seat>.txt")
    return 0


def main():
    if hasattr(sys.stdout, 'reconfigure'):
        try:
            sys.stdout.reconfigure(encoding='utf-8')
        except Exception:
            pass
    ap = argparse.ArgumentParser(description='NIREN local match tool (details at the top of this file)')
    sub = ap.add_subparsers(dest='cmd', required=True)
    c = sub.add_parser('check')
    c.add_argument('prog', help='program')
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
        s.add_argument('--map', action='append', metavar='name or file', help='map (may be repeated); without it, all maps in maps\\ that support the event')
        s.add_argument('--step-ms', type=float, default=10)
        s.add_argument('--sandbox', choices=['none', 'appcontainer'], default='none')
        s.add_argument('--no-stderr', action='store_true')
        s.add_argument('--cfg', action='append', metavar='K=V')
    a = ap.parse_args()
    warn_stale_engine()
    run_log_start()
    code = 1
    try:
        common_args(a)        # check how the parameters are written first (for example --cfg MODE=), so errors do not come up only after compiling and starting
        code = {'check': cmd_check, 'duel': cmd_duel, 'ffa': cmd_ffa, 'team': cmd_team, 'play': cmd_play}[a.cmd](a)
    except (build.BuildError, ArenaError) as e:
        print(e)
    except OSError as e:
        print(f'Error reading or writing a file: {e}')
    except KeyboardInterrupt:
        code = 130
        run_log_end(a, code, interrupted=True)
        raise
    run_log_end(a, code)
    sys.exit(code)


# ---------------------------------------------------------------- record of runs
# Every run of match.py appends one line to replays\runs.jsonl: start and end time, command, the file and content fingerprint of every program,
# number of games, and the last few dozen lines of output (results, points and times are all in there). It is only a record and does not affect games; if it cannot be written, no error is raised.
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
