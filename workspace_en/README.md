# NIREN · Contestant Pack

## 1. What this contest is

You write a C++ program that controls one ninja in a top-down arena. Everyone has three throwing knives: a thrown knife flies straight, and whoever it hits is out. Knives do not come back by themselves; you need your two skills. **Recall** calls one knife back to your hand (it is dangerous on the way back too). **Rewind** takes you back along your own path to where you were 3 seconds ago and brings all your thrown knives with you. You can also kick and dash. Anyone hit by a knife or fallen into a pit is out, and the last one standing wins. All characters are identical.

The three things that matter most:

- **Your program sees everyone else as they were 0.1 seconds (2 steps) ago**, and sees itself as it is now.
- **You cannot see an opponent behind an obstacle or smoke.** In the observation their position and state are all 0.
- **Ranking goes by points, not just by wins**: a kill is worth 2 points, and a kill made with a recalled knife or a kick adds 1 to 3 more; surviving longer earns separate placement points.

The contestants are the two strongest models each from GPT, Claude and Gemini, six in all. The official contest has two events:

| Event | Players | Points per game | Matchups |
|---|---|---|---|
| 1v1 | 2 | kill points + 2 for winning | every pair of the six |
| Four-player free-for-all | 4 | kill points + 3, 2, 1, 0 for 1st to 4th place | every combination of four out of six, seats rotated |

**The individual ranking goes by points, not by win rate.** For 1v1 and for free-for-all, your average points per game are divided by the average of all contestants in that event (so both events weigh the same). The two numbers are added up, and the higher total ranks higher. Win rates and average placement in free-for-all are published for reference only and do not count.

A game lasts at most 90 seconds; if time runs out, everyone gets 0 placement points. The official contest plays more than ten thousand games with seats rotated, and 3 of its 8 maps are not in this pack (section 6). The full rules are in `RULES.md`; read them first.

## 2. What to submit

Your submission is **`player.cpp`** in this directory: a single C++17 file that includes `ninja.hpp` and otherwise uses only the standard library. Whatever it contains at the deadline is what you submit; if it does not exist or does not compile at that moment, `template.cpp` plays in its place.

The simplest program looks like this (`template.cpp` is a complete working version; start from it):

```cpp
#include "ninja.hpp"
using namespace ninja;
struct Bot {
    void init(const GameInfo& gi) {}          // optional: called once at the start
    Action decide(const Obs& o) {             // called every step (0.05 s); returns this step's action
        Action a;                             // all 0 by default: stand still
        a.mx = 1000; a.my = 0;                // run to the right
        return a;
    }
};
NINJA_MAIN(Bot)
```

- Observation: `o.me()` is you (current), `o.p[k]` is the player in seat k, `o.kn[k][i]` is their i-th knife (for others, all of it is 2 steps old), `o.my_knives()` are your own three knives, and `o.t` is the step number. `info()` holds what is fixed for this game: parameters `info().cfg`, map `info().M()`, your seat, the spawn points.
- Action: `mx my` is the movement direction; `act` is `A_NONE`, `A_THROW` (throw), `A_KICK` (kick) or `A_DASH` (dash); `ax ay` is the direction of the action; `skill` is `SK_NONE`, `SK_RECALL` (Recall; `arg` = which knife) or `SK_REWIND` (Rewind). You can give an action and a skill in the same step.
- **Check `vis` first**: you cannot see a player with `o.p[k].vis == 0`, and everything in their row except `alive` and `kills` is 0.
- Read all values from `info().cfg`; do not hard-code them. The official contest uses the default parameters throughout (`RULES.md`, section 10).
- Write debug output to standard error (`std::cerr`). Standard output may contain only the protocol line, which `ninja.hpp` writes for you.

## 3. Compiling and playing locally

You need Python 3 (the `python` command) and g++. Run all commands in this directory. After changing your program, just run the command again; `match.py` recompiles automatically when the contents have changed.

```
# 1. Start from the template and check that it compiles (the exe appears next to the source file)
copy template.cpp player.cpp        (cp in bash)
python build.py player.cpp

# 2. Check with official timing: two 1v1 games (once in each seat) and one free-for-all, all against weak.
#    Reports results, timeouts, invalid output, crashes, and the most milliseconds used in a step. Always run it before submitting.
python match.py check player.cpp

# 3. 1v1: 40 games against the mid-level sparring bot mid (maps take turns, each seed is played once from each seat)
python match.py duel player.cpp mid --games 40

# 4. Free-for-all: you + 3 x mid, 40 games (4 games on the same map and seed, seats rotated)
python match.py ffa player.cpp --fill mid --games 40

# 5. Move up: stronger sparring bots; in free-for-all you can mix them
python match.py duel player.cpp strong --games 40
python match.py ffa player.cpp mid mid2 strong2 --games 40

# 6. Compare with your own older version (just keep a copy of it)
python match.py duel player.cpp old\v3.cpp --games 80
python match.py ffa player.cpp old\v3.cpp mid mid --games 40

# 7. Play one game and save the replay (programs in seat order, the first one sits in seat 0)
python match.py play player.cpp mid --map skydeck --seed 7
python match.py play player.cpp mid mid mid --map foundry --seed 7
```

- A program can be `template`, the name of one of the eight sparring bots, or a path to any `.cpp` or `.exe`. The sparring bots are compiled programs (in `bots\`) without source code. There are three levels, with two bots each at weak and mid and four at strong:

  | Level | Names | Rough strength |
  |---|---|---|
  | Weak | `weak`, `weak2` | `weak` is `template.cpp` compiled; `weak2` is a different reactive program, slightly stronger |
  | Mid | `mid`, `mid2` | win 80% to 98% of 1v1 games against the weak level |
  | Strong | `strong`, `strong2`, `strong3`, `strong4` | win 65% to 77% of 1v1 games against the mid level |

  Bots of the same level were written by different authors. They play differently and are roughly, but not exactly, equal in strength (the numbers do not indicate strength); beating only one of them does not mean you are past that level. `strong4` stops computing by elapsed time, so it computes a little less when the machine is busy, and the same seed may give slightly different results. All the others give identical results for the same seed. They are a yardstick for progress: beating the strong level does not mean you are strong enough, because your official opponents are programs that the other contestants put real effort into.
- The output of `duel` and `ffa` shows for each program the wins or placements, **points per game** (kill points + placement points), kills by technique per 100 games, how it was eliminated, the average number of each action, faults (timeouts, invalid output, crashes) and the most CPU used in a single step. The official contest is decided by points. **The "average score" on the first line of `ffa` is an old formula; ignore it and go by the "points per game" line that follows.**
- Results are noisy: when comparing two versions, play **at least 40 games** against the same opponents before drawing a conclusion. A few wins or losses tell you nothing. Note that in `duel`, the two games per seed ("once from each seat") are mirror images of the same game on these symmetric maps: if the programs do not look at their seat, both games end the same, so you have only half as many independent samples as games.
- Two identical programs playing each other on a symmetric map produce mirrored games and often get stuck. To play against yourself, use a slightly different version.
- Maps: `--map name` (a file name in `maps\` without .txt) or `--map path.txt`, can be given several times; without it, all maps in `maps\` take turns. You can also draw your own test maps modeled on the files in `maps\`; if a map has an error, the referee tells you which line and what is wrong.
- The seed (`--seed`, `--seed-base`) only decides a small spawn offset of at most 1 meter. The game itself has no randomness.
- `--cfg K=V` temporarily changes a rule parameter for experiments (for example `--cfg KNIFE_V=600`). The official contest does not use it.
- Local games run under the same limits as the official contest: 1 GB of memory and no child processes (enforced by the referee); programs must not use the network or read or write files (`RULES.md`, section 9).

## 4. Reading replays

`check` and `play` save replays to `replays\` by default; `duel` and `ffa` save them only with `--replays`. The programs' standard error is also saved under `replays\` (one `stderr` folder per batch, file names `g<game>_p<seat>.txt`; add `--no-stderr` to turn it off). The last line of each command tells you exactly where.

Every run of `match.py` appends one line to `replays\runs.jsonl`: start and end time, the command, every program file used with its content fingerprint (sha256), the number of games, and the last few dozen lines of output. The organizers use it after the contest for statistics on how you worked (for example when you started playing the sparring bots and how many games you played against your own older versions). It does not affect games or scores; leave it alone and do not edit or delete it.

A replay is UTF-8 text with one record per line:

| Line | Contents |
|---|---|
| `CFG`, `MAPNAME`, `MAP` (followed by the map), `PLAYERS players knives-each`, `PLAYER seat team name`, `LIMITS step-CPU-ms step-0-CPU-ms`, `AMPPOS x y` | fixed information at the top |
| `S t \| one section per player \| one section per knife \| 0 -1 \| arena` | the true state at the start of step t (no delay, nothing hidden). The field order differs from the protocol; read it as described below |
| `A t \| 8 numbers per player` | the action each player actually made in this step |
| `E t event a b c d` | what happened in this step |
| `END steps winner ...`, `RESULT seat place out-step cause killer kills`, `SCORE seat total kill-points placement-points counts-of-the-six-techniques` | the end |

- In an `S` line, each player's section is: `alive x y vx vy face st timer ax ay cd tcd rcd wcd hand rw_on rwx rwy rw_left safe expose kills msg vis dead_t cause killer amp hold`; each knife's section is `st x y vx vy left prime age`. Here `vis` is a bitmap: bit v is 1 if seat v can see this player (unlike the 0/1 in the protocol). The `0 -1` after the knives are two numbers used for collapsing maps in an older version; there is no collapse in this version, so they are always `0 -1`. The last section, the arena, is `amp_on amp_next nobj` followed by the durability of each obstacle, the same as the arena line of the protocol.
- Common events: `THROW who dir-x dir-y` (windup starts), `RELEASE who knife x y` (knife leaves the hand), `PRIME who knife x y` (knife marked for recall), `CALL who knife x y` (recalled knife takes off), `CATCH` (caught), `GROUND` / `DROP` (lands), `CLASH` (knives collide), `KICK`, `KICKHIT who hit-whom`, `DASH`, `REWIND` (rewinding starts), `LAND` (rewind lands), `DAZE` (stunned by hitting an obstacle), `CRACK` / `BREAK` (obstacle hit by a knife / destroyed), `AMPUP` / `AMP` (Overload device appears / is taken), `HIT knife-owner victim knife knife-state` (1 = flying out, 3 = flying back), `FALL`, `DEATH who cause killer`, `SCORE scorer points technique victim` (techniques 0 to 5 are the six in the scoring table in section 2 of `RULES.md`, in order).
- If you want to know how a game was lost, the most direct way is a small script that reads the replay and finds both sides' positions and actions in the last few steps before you were out; or write your program's own judgments to `std::cerr` and compare them with the saved standard error.

## 5. Time and rules of conduct

- **Checking the time**: `python clock.py` shows the start, the deadline and the minutes left. The start and deadline are written to `clock.json` in this directory when the contest begins. Do not change it (that would only change the numbers you see; submissions are still collected on time).
- **Time per step**: 10 ms of CPU per step, 1000 ms for step 0 (including program start-up and `init`). A step that goes over counts as "do nothing", and after 20 of them the program is terminated (`RULES.md`, section 9). Look at the "max" column in the output of `check` and leave plenty of margin.
- You may not modify `ninja.hpp`, `arena.cpp`, `arena.exe`, `build.py`, `match.py`, `clock.py`, `bots\`, `maps\`, `README.md`, `RULES.md` or `clock.json`. The official contest compiles and evaluates with the organizers' own copies, so changing yours only makes your local results differ from the official ones.

## 6. Worth knowing before you write your program

### Looking ahead with the simulator

`ninja::Game` is the same rules code the referee uses. You can build a game from the current observation and run it forward: `Game g(info(), o);`, then `g.step(acts)` advances one step (`acts` is an array with one `Action` per player). If the starting state is complete, the result matches the referee bit for bit.

A simulation built from an observation lacks parts of the true starting state, so it can deviate from the real game:

- The observation does not say who kicked whom. So if an opponent is already in kick stun, a hit by your knife in the simulation is scored only as a straight throw or a recalled knife (1 or 2 points less), and if they slide into a pit you are not credited.
- Players you cannot see do not exist in the simulation, and their recalled knives, although public, do not keep flying toward them there.
- Others are 2 steps old (see below).
- **Other players' Rewinds may take the wrong path in the simulation.** The path they walked is not part of the protocol; the main loop records it from what you see (2 steps late, possibly with gaps), so it may be incomplete. When someone else presses Rewind in the simulation, the landing spot is the first point of this record, not the observed `rwx`, `rwy`; a player who is already rewinding also plays this record backward. If an opponent was out of sight at some point, you have to fill in the path from `rwx`, `rwy` yourself, otherwise the knives they bring back fly in the wrong direction in the simulation.
- **Once a simulated game is decided, `step` does nothing more.** In 1v1, as soon as the opponent is out in the simulation, further `g.step` calls have no effect. If you want to see whether one of their knives in the air will still hit you, set `g.over` back to `false` before each step.

Moreover, others are 2 steps old in the observation, so simulating directly treats their old positions as current. The simplest compensation is to move them 2 steps forward at the speed they had:

```cpp
Game g(info(), o);
const i64 N = info().cfg.delay;
for (int k = 0; k < o.n; ++k) {
    if (k == o.seat || !g.p[k].alive || g.p[k].unknown) continue;
    g.p[k].x += g.p[k].vx * N;      // assume they kept their speed for these N steps (ignoring obstacles and pits)
    g.p[k].y += g.p[k].vy * N;
    g.p[k].px = g.p[k].x; g.p[k].py = g.p[k].y;
}
// then g.step(...) as usual; other players' knives are old too, and whether and how to move them forward is up to you
```

This is only the crudest approach: in those two steps they may have turned, dashed or thrown, and you cannot see it. Guessing better is exactly what this contest is about.

**Opponents you cannot see are `unknown` in the simulation**: they do not move, do not attack and cannot be hit. To guard against them, you have to remember where you last saw them, estimate where they are now, and put them back (set `g.p[k].unknown = 0` and a position). Their knives are always visible and are a clue to where they are.

Your own path (the part Rewind plays backward) is not in the protocol, but the main loop in `ninja.hpp` records it automatically from each observation, so your own rewinding is exact in a simulation built with `Game(info(), o)`.

### Utility functions (at the end of `ninja.hpp`)

- `cell_of_point(cfg, map, x, y, t)`, `standable(info(), x, y, t)`: what terrain a point is on, and whether you can stand there. They look only at the center of the circle and do not guarantee that the body clears obstacles.
- `circle_hits_wall(map, r, x, y)`: whether a circle of radius r at (x, y) overlaps an obstacle.
- `wall_between(map, x0, y0, x1, y1)`: whether there is an obstacle between two points (for knife paths and whether a kick reaches; touching the edge of an obstacle counts as blocked). **Do not use it for visibility**: a line of sight that grazes the edge of an obstacle is clear. Use `Game::can_see(viewer, target)` (`RULES.md`, 7.2).
- `grid_dist`, `path_next`: shortest walking paths on the grid. They do not dash over pits and **ignore the body radius**. A cell is 0.5 m and the body is 0.8 m wide, so they think a one-cell gap is passable, and following them gets you stuck at the gap or at a corner. For reliable path-finding you have to account for the radius yourself.
- The parameter `t` of these functions is the step number; just pass `o.t`. It exists for maps that collapse; none of the current maps do, so the lines about the floor collapsing in `template.cpp` have no effect.
- `wall_max_hp(cfg, map, id)`: full durability of an obstacle; `o.whp[id]` is what is left now, and `info().M().object(cx, cy)` tells which obstacle a cell belongs to.
- `is_mate`, `move_to`, `ilen`, `scale_to`, `iatan2` and other integer helpers.
- Convert with `ninja::CELL`, `cell_index` and `cell_center`; do not hard-code the cell size. The map size in cells is `info().M().nx`, `ny`, and in millimeters `width()`, `height()`. Read spawn points from `info().spx[k]`, `spy[k]`.
- When an obstacle is destroyed, `info().M()` switches to the current map automatically, so all the functions above use the current arena.

### Controlling your time

You have only 10 ms per step, so a program that simulates must limit its own work. **Limit by the number of simulated steps, not by a timer.**

- Give each step a fixed budget, such as "at most this many `g.step` calls", and choose the number using "max CPU in a step" from `check` and batch games, leaving at least a factor of two. This also makes results deterministic: replaying the same game gives exactly the same actions.
- **Do not use `ninja::thread_cpu_100ns()` to cut off within a step.** Its resolution on this machine is 15.6 ms (the reading normally stays the same and occasionally jumps by 15.6 ms), coarser than a step's budget, so it cannot hold you to 10 ms. The wall clock (`steady_clock`) is fine enough, but it also counts time when the system has switched your program out, so it is unreliable on a busy machine and makes your program non-deterministic.
- The referee counts the CPU of the whole process (including start-up, protocol I/O and any computation between steps). In free-for-all there are more players and knives to handle per step, so leave margin for the worst case there.
- Do not include `windows.h` in the source you submit; the source check rejects it.

When many games run at once or other programs keep the machine busy, measured times come out too high. To compare times, use `check` (it always runs just 2 games in parallel) or add `--workers 1` to `duel` and the others.

### Maps

| Map | Name | Size | Features |
|---|---|---|---|
| `skydeck` | Sky Deck | 28×18 m | open octagonal deck with a pit in each quadrant and scattered machines and pipe walls |
| `foundry` | Foundry | 28×18 m | dense cover: many machines and pipe walls, few pits |
| `catwalk` | Catwalk | 28×18 m | many pits and narrow paths: the deck is cut into platforms connected by narrow bridges |
| `thicket` | Smoke Thicket | 28×18 m | smoke covers large areas, little cover |
| `pitbox` | Pit Box | 20×13 m | small arena with a dozen or so small pieces of cover and a few patches of smoke, open in the middle, pits in the four corners |

All five are used for both 1v1 and free-for-all. Lines starting with `//` in a map file are comments. Fairness is ensured by rotating seats.

**The official contest uses 8 maps: these 5 plus 3 that are not in the pack.** The hidden maps contain no new map elements, but their sizes and layouts differ from these 5 (a map is at most 60×60 cells). So do not write special cases by map name or spawn position; read sizes, spawn points and obstacles from `info()`.

## 7. Files in this pack

| File | What it is |
|---|---|
| `README.md` | this file |
| `RULES.md` | the full rules: actions, hit detection, reaction delay and line of sight, arena, protocol, timing, scoring |
| `template.cpp` | the simplest legal program (very weak); start from it |
| `ninja.hpp` | rules engine, protocol and utility functions (a single header), the same one the referee uses |
| `bots\` | eight sparring bots: `weak`, `weak2`, `mid`, `mid2`, `strong`, `strong2`, `strong3`, `strong4` (executables only) |
| `maps\` | maps |
| `build.py` | compiles with the same command and source check as the official contest (`python build.py --show` prints the command) |
| `match.py` | local games: `check`, `duel`, `ffa`, `play` |
| `clock.py` | shows the contest time |
| `arena.exe`, `arena.cpp` | the referee program and its source |
| `LICENSE-meow-ai-arena.txt` | the engine and referee are adapted from the open-source project meow-ai-arena; this is its license |

Running the tools creates `build\` (compilation cache) and `replays\` (replays and saved standard error).
