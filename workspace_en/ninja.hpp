// ninja.hpp: the NIREN rules engine (the only authoritative implementation of the rules) + map files + I/O protocol + replays + utility functions and main loop for contestants
//
// Adapted from dart.hpp in episode 11 (a boomerang game) of meow-ai-arena (MIT license, https://github.com/chen-006/meow-ai-arena):
// integer helpers, maps, wall collision, movement, kicks, dashes, collapse and reaction delay are kept; the boomerang became three throwing knives each, the skills Recall and Rewind were added, and slashing and picking up were removed.
// This file is assembled from several source parts by src/build_header.py; rule changes belong in those parts.
//
// C++17, the core depends only on the standard library, a single header. Both the referee arena.exe and the contestants' programs #include it:
//   a contestant writes a struct with decide(const Obs&) and puts NINJA_MAIN(StructName) at the end of the file; the main loop and protocol I/O are all here.
//   Contestants can also use ninja::Game to simulate in their own program (Game(info(), obs) builds one from the current situation); the rules are the same code as the referee's
//   (except for opponents you cannot see: they do not exist in the simulation and you have to add them yourself).
//
// Coordinates: x goes right, y goes down (like the columns and rows of the map text), integers, length 1000 = 1 meter, cell side CELL = 500.
// Time: 20 steps per second. Speed: distance per step (250 = 0.25 m per step = 5 m/s).
// Angles (only for the facing, face): 36000 = full circle, 0 = +x, 9000 = +y. Directions are always integer vectors.
//
// Integer conventions: everything is a signed 64-bit integer; rdiv rounds to nearest (.5 away from zero), isqrt rounds down.
// No floating point and no randomness within a game (the seed is used only for the spawn offset). The same seed, parameters and actions give bit-identical results.
//
// Reaction delay: every program sees others (teammates included) and their knives as they were DELAY steps ago; itself and its own knives are current (Game::observe).
//
// Order of resolution in each step (Game::step):
//   1 those whose Rewind is due start rewinding -> use skills, start new actions -> 2 characters move (walls, dashes, sliding from kicks, rewinding) -> 3 characters push each other apart, paths are recorded
//   -> 4 actions whose timer is up take effect (release, kick, landing from Rewind) -> 5 knives (marked ones count down and take off, movement, knife collisions, hits, landing, catching)
//   -> 5c obstacles hit by knives lose durability and break (no longer in the way from the next step on) -> 6 those who were kicked start sliding -> 7 falling into pits -> 8 eliminations take effect together
//   -> 9 timers, taking the Overload device, the device appearing, checking for the end
//
// Kicking someone into an obstacle (v0.5): if someone sliding from a kick hits an obstacle (losing speed >= DAZE_V), they are stunned on the spot for WALL_DAZE steps: they cannot move or attack, knives hit them, and they cannot be kicked again.
// Destructible arena (v0.4): connected wall cells form one obstacle with WALL_HP durability (+ WALL_THIN if thin, + WALL_BIG for every further 4 cells beyond 4); a flying knife (going out or coming back) that hits it drops as usual,
// the obstacle loses 1 point, and at 0 it breaks completely and becomes floor. Grass (smoke) cannot be destroyed. No collapse by default (only if the map file has COLLAPSE).
// Overload device (v0.4 / v0.5): from step AMP_START on, a device appears at the center of the map; whoever stands alone within AMP_R of it for AMP_HOLD steps takes it (no progress while others are in range) and enters Overload: first invincible for AMP_SAFE steps, and for AMP_DUR steps running speed x AMP_SPEED%,
// cooldowns of Recall, Rewind and dash x AMP_CD% (v0.7). AMP_DUR + AMP_RESPAWN steps after it was taken, another appears. If the game is undecided at step STEPS, it is a draw.
//
// One hit is enough: anyone hit by someone else's knife, or whose center stops on a pit (including collapsed areas and outside the arena), is out.
// Rewind combo (v0.7): in the step rewinding starts, all the owner's knives that are not in hand (on the ground, flying, marked) turn into returning knives that chase them (REWIND_KNIVES),
// without using the Recall cooldown and without delay; while the owner is rewinding, returning knives fly REWIND_KV per step (faster than the normal RECALL_V, to keep up).
// Rewind (st = 7): invincible while rewinding and for REWIND_SAFE steps after landing (knives and kicks do not hit); during those steps after landing you cannot throw or kick.
//
// Note: this file deliberately avoids names such as min / max / near / far / small that clash with macros in <windows.h>.

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#pragma push_macro("near")
#pragma push_macro("far")
#pragma push_macro("small")
#include <windows.h>
#pragma pop_macro("small")
#pragma pop_macro("far")
#pragma pop_macro("near")
#endif

namespace ninja {

using i64 = long long;
using u64 = unsigned long long;

// CPU time of the current thread (100 ns). Only a help for contestants to limit their own search, not part of the game physics; returns -1 on failure / outside Windows.
inline i64 thread_cpu_100ns() {
#ifdef _WIN32
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return -1;
    auto ticks=[](FILETIME f) { return (u64(f.dwHighDateTime)<<32)|f.dwLowDateTime; };
    return i64(ticks(kernel)+ticks(user));
#else
    return -1;
#endif
}

constexpr const char* ENGINE_VERSION = "ninja-v0.8";
constexpr int MAXOBJ = 64;         // maximum number of obstacles on a map (connected wall cells count as one)
constexpr int MAX_DELAY = 20;      // upper limit of DELAY (steps)
constexpr int MAXP = 8;            // maximum number of players in a game
constexpr int MAXK = 5;            // maximum number of knives each (upper limit of KNIVES)
constexpr int MAXH = 128;          // maximum number of path points recorded for Rewind (upper limit of REWIND_T + 2)
constexpr i64 TICKS = 20;          // steps per second
constexpr i64 FULL = 36000;        // full circle
constexpr i64 CELL = 500;          // cell side (mm); do not hard-code the cell size in your program
constexpr i64 UNIT = 1000;         // length of a unit vector

// ------------------------------------------------------------------ integer helpers

inline i64 iabs(i64 v) { return v < 0 ? -v : v; }
inline i64 imin(i64 a, i64 b) { return a < b ? a : b; }
inline i64 imax(i64 a, i64 b) { return a > b ? a : b; }
inline i64 iclamp(i64 v, i64 lo, i64 hi) { return v < lo ? lo : (v > hi ? hi : v); }
// rounding division (b > 0; exact halves away from zero)
inline i64 rdiv(i64 a, i64 b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }
// division rounding down (b > 0)
inline i64 fdiv(i64 a, i64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
// square root rounding down
inline i64 isqrt(i64 n) {
    if (n <= 0) return 0;
    i64 r = 0, bit = 1LL << 62;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= r + bit) {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}
inline i64 ilen(i64 x, i64 y) { return isqrt(x * x + y * y); }
// scale a vector to length len (rounded); returns false for a zero vector
inline bool scale_to(i64 x, i64 y, i64 len, i64& ox, i64& oy) {
    if (iabs(x) < 100000 && iabs(y) < 100000) {  // enlarge short vectors 1000 times first, so that rounding in isqrt does not distort direction and length
        x *= 1000;
        y *= 1000;
    }
    const i64 L = ilen(x, y);
    if (L == 0) {
        ox = oy = 0;
        return false;
    }
    ox = rdiv(x * len, L);
    oy = rdiv(y * len, L);
    return true;
}
// shrink a vector to cap if it is longer than cap
inline void cap_len(i64& x, i64& y, i64 cap) {
    const i64 L = ilen(x, y);
    if (L > cap) {
        x = rdiv(x * cap, L);
        y = rdiv(y * cap, L);
    }
}

// Sine table: 0..9000 (steps of 0.01 degrees) -> sin x 1000000. Computed with an integer Taylor series in 1e9 fixed point, independent of the machine. Used only for the facing angle.
struct TrigTable {
    int s[9001];
    TrigTable() {
        const i64 S = 1000000000LL;
        for (int k = 0; k <= 9000; ++k) {
            const i64 x = rdiv(i64(k) * 3141592654LL, 18000);
            const i64 x2 = rdiv(x * x, S);
            i64 term = x, sum = x;
            for (int m = 1; m <= 12; ++m) {
                term = rdiv(term * x2, S);
                term = rdiv(term, i64(2 * m) * (2 * m + 1));
                sum += (m & 1) ? -term : term;
            }
            s[k] = int(rdiv(sum, 1000));
        }
        s[0] = 0;
        s[9000] = 1000000;
    }
};
inline const TrigTable& trig_table() {
    static const TrigTable t;
    return t;
}
inline i64 norm_angle(i64 a) {
    a %= FULL;
    return a < 0 ? a + FULL : a;
}
// direction angle of the vector (x, y), 0..35999; (0,0) returns 0
inline i64 iatan2(i64 y, i64 x) {
    if (x == 0 && y == 0) return 0;
    i64 ax = iabs(x), ay = iabs(y);
    while (ax > (1LL << 40) || ay > (1LL << 40)) {
        ax >>= 1;
        ay >>= 1;
    }
    const TrigTable& t = trig_table();
    int lo = 0, hi = 9000;
    while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (i64(t.s[mid]) * ax <= i64(t.s[9000 - mid]) * ay) lo = mid;
        else hi = mid - 1;
    }
    if (lo < 9000) {
        const i64 f0 = i64(t.s[9000 - lo]) * ay - i64(t.s[lo]) * ax;
        const i64 f1 = i64(t.s[lo + 1]) * ax - i64(t.s[9000 - lo - 1]) * ay;
        if (f1 < f0) ++lo;
    }
    i64 a = lo;
    if (x < 0 && y >= 0) a = 18000 - a;
    else if (x < 0 && y < 0) a = 18000 + a;
    else if (x >= 0 && y < 0) a = 36000 - a;
    return norm_angle(a);
}

struct SplitMix64 {
    u64 s;
    explicit SplitMix64(u64 seed) : s(seed) {}
    u64 next() {
        u64 z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    i64 range(i64 lo, i64 hi) { return lo + i64(next() % u64(hi - lo + 1)); }  // including both ends
};

// ------------------------------------------------------------------ parameters

enum Mode { M_DUEL = 0, M_FFA = 1, M_TEAM = 2 };
constexpr const char* MODE_NAME[3] = {"duel", "ffa", "team"};
constexpr int MODE_PLAYERS[3] = {2, 4, 8};

struct Config {
    // match
    i64 mode = 0;            // 0 = 1v1, 1 = four-player free-for-all, 2 = 4v4
    i64 steps = 1800;        // maximum steps per game (90 seconds); undecided by then = draw
    i64 delay = 2;           // reaction delay: how many steps ago you see others (0.1 s; since v0.7, 4 before)
    // character
    i64 body_r = 400;        // body radius
    i64 run_v = 250;         // maximum running speed (per step)
    i64 acc = 250;           // maximum change of speed per step (250 = full speed in one step, turn around in two)
    // knives
    i64 knives = 3;          // knives each (1..MAXK)
    i64 knife_r = 250;       // knife radius: hit = knife center within BODY_R + KNIFE_R of a body center; knife collision = knife centers within 2 x KNIFE_R
    i64 knife_v = 750;       // flight speed (per step), constant (15 m/s; since v0.8, 550 before)
    i64 range = 9000;        // distance flown before it drops
    i64 throw_pre = 5;       // windup steps (the step that accepts the action is the first, the knife is released at the end of the last). 0.25 s: longer than the reaction delay, so the windup is visible even at close range
    i64 throw_post = 2;      // recovery steps after the release
    i64 throw_move = 50;     // maximum speed during windup and recovery, in percent of running speed
    i64 throw_cd = 20;       // throw cooldown: steps from the step that accepts a throw until you can throw again
    i64 clash = 1;           // 1 = knives collide: two flying knives (different owners) that meet both drop
    // skill one: Recall
    i64 recall_delay = 10;   // steps after use until the knife takes off
    i64 recall_v = 700;      // return speed (per step), constant, toward the owner's current position every step
    i64 recall_cd = 60;      // cooldown, counted from the step it is used
    i64 catch_r = 600;       // how close to the owner a returning knife is caught (back in hand)
    // skill two: Rewind
    i64 rewind_t = 80;       // steps after use until rewinding starts by itself (4 s)
    i64 rewind_dur = 10;     // steps rewinding takes (playing the path backward)
    i64 rewind_min = 40;     // once a landing spot has been set for this many steps (2 s), using Rewind again starts rewinding at once (active return); 0 = only when the time is up
    i64 rewind_pre = 0;      // warning before an active return: steps from pressing until rewinding starts (the countdown changes to this number and others can see it); 0 = at once
    i64 rewind_safe = 6;     // steps of invincibility after landing (you cannot throw or kick during them)
    i64 rewind_back = 60;    // Since v0.8 the default is 60 (3 s). > 0 = Rewind goes back to where you were this many steps ago at any time: no landing spot to set, pressing it plays back the path of the last steps;
                             // the cooldown REWIND_CD is still counted from landing. REWIND_T, REWIND_MIN and REWIND_PRE have no effect then
    i64 rewind_any = 1;      // Since v0.8 the default is 1. Only with REWIND_BACK > 0: 1 = can also be used during throw recovery, dashes, sliding and stuns (0 = only while free)
    i64 rewind_uses = 0;     // maximum uses of Rewind per player and game (0 = unlimited). Once used up, the cooldown wcd stays at REWIND_SPENT, which others can see too
    i64 rewind_start = 100;  // Rewind starts the game with a cooldown of this many steps (v0.8: 5 s; 0 = usable from the start)
    i64 rewind_cd = 200;     // cooldown, counted from the landing step (v0.8: 10 s, 6 s before)
    i64 rewind_knives = 1;   // 1 = in the step rewinding starts, all your knives that are not in hand start flying back at once (no Recall cooldown, no delay); 0 = off
    i64 rewind_kv = 1500;    // > 0: while the owner is rewinding, knives on their way back fly at this speed (the larger of this and RECALL_V); 0 = off
    // kick
    i64 kick_pre = 2;
    i64 kick_post = 5;
    i64 kick_reach = 1700;
    i64 kick_cos = 500;      // cosine of half the kick angle x 1000 (500 = 60 degrees to each side)
    i64 kick_v = 600;        // speed given to the person kicked (per step)
    i64 kick_keep = 800;     // speed kept per step while sliding, in thousandths
    i64 kick_stun = 12;      // steps of kick stun
    // dash
    i64 dash_v = 750;        // dash speed (per step)
    i64 dash_pre = 2;        // dash windup steps (the accepting step is the first; no control over movement; the direction is fixed when accepted)
    i64 dash_t = 4;          // dash movement steps
    i64 dash_post = 2;       // dash recovery steps
    i64 dash_cd = 20;        // cooldown, counted from the start of the dash
    i64 dash_kick = 1;       // 1 = you can kick directly while moving in a dash (the dash ends there and the kick's windup starts in that step)
    // grass (smoke)
    i64 see_r = 2500;        // how close you must be to see someone in grass (smoke)
    i64 expose = 20;         // steps exposed after acting
    i64 los_wall = 1;        // On by default since v0.8. 1 = obstacles block sight: with an obstacle on the line between two centers, neither sees the other (acting or rewinding does not expose them)
    i64 los_grass = 1;       // On by default since v0.8. 1 = smoke blocks sight: with smoke on the line more than SEE_R away from you, you cannot see who is behind it (they are still exposed after acting)
    // destructible arena
    i64 wall_hp = 1;         // hits until an obstacle (connected wall cells) breaks; 0 = indestructible
    i64 wall_thin = 1;       // extra durability of thin obstacles (containing no 2x2 square, such as pipe walls)
    i64 wall_big = 1;        // extra durability for every 4 cells (or part of them) beyond 4
    // kicking someone into an obstacle
    i64 wall_daze = 15;      // steps stunned on the spot when hitting an obstacle while sliding from a kick (0 = no such rule)
    i64 daze_v = 125;        // it counts only if at least this much speed (per step) is lost; grazing does not count
    // Overload device: appears at the center of the map from step AMP_START on; taken within AMP_R of it
    i64 amp_start = 200;     // step in which the first one appears (10 s; since v0.8, 15 s before); 0 = no device
    i64 amp_hold = 20;       // steps you must stand alone within AMP_R without a break to get it (no progress while others are in range, reset when you leave)
    i64 amp_dur = 300;       // steps of Overload after getting it (15 s)
    i64 amp_speed = 150;     // running speed during Overload, in percent of normal (dash speed does not change)
    i64 amp_cd = 50;         // skill cooldowns during Overload, in percent of normal (cooldowns still running when you get it are shortened by the same ratio): Recall, Rewind, and those selected in the next two
    i64 amp_dash = 1;        // 1 = the dash cooldown is shortened by AMP_CD too
    i64 amp_throw = 1;       // 1 = the throw cooldown is shortened by AMP_CD too
    i64 amp_vision = 0;      // 1 = one-way vision of the whole map during Overload: sees all opponents (through obstacles and smoke), while others see them as usual
    // Scoring by technique: each kill = SCORE_KILL + technique bonus (only the highest); the bonus applies to kills only; placement points are added at the end of the game
    i64 score_kill = 2;      // base points per kill (no bonus for a straight throw)
    i64 score_recall = 1;    // bonus: kill with a knife on its way back from Recall
    i64 score_sweep = 1;     // bonus: kill with a knife brought along by Rewind
    i64 score_pit = 1;       // bonus: kick into a pit
    i64 score_kick = 2;      // bonus: kill with a straight throw while the opponent is still in the stun from your own kick (including being stunned by an obstacle)
    i64 score_kickback = 3;  // bonus: the same, but with a returning knife (from Recall or Rewind)
    i64 score_win = 2;       // placement points: winning a 1v1 (0 for losing)
    i64 score_r1 = 3;        // placement points: 1st in free-for-all
    i64 score_r2 = 2;        //         2nd place
    i64 score_r3 = 1;        //         3rd place (4th gets 0); players out in the same step tie and each gets the average of the places they occupy (rounded down)
    i64 score_time = 0;      // when time runs out, the percentage of placement points everyone gets (0 = none: stalling until time runs out helps nobody)
    i64 score_self = 0;      // anyone who fell on their own (pit or outside, with nobody scoring for it) gets only this percentage of the placement points (0 = none: jumping into a pit just before time runs out earns nothing)
    i64 amp_safe = 20;       // steps of invincibility after getting it (knives and kicks do not hit; you can act and attack as usual); 0 = none
    i64 amp_respawn = 100;   // steps after the effect ends until another appears (whether or not the holder is still in)
    i64 amp_r = 800;         // how close the center must be to the device
    // Collapse (none by default: only if the map file has COLLAPSE). The order is given by the map's collapse chart (wave w) and the time by these two parameters
    i64 col_start = 400;     // wave 0 collapses in this step
    i64 col_every = 40;      // steps between the following waves
    i64 col_warn = 30;       // steps of warning before a collapse (display only)
    // teammate messages
    i64 msg_max = 65535;
    // spawn offset
    i64 spawn_jit = 1000;

    bool set(const std::string& key, const std::string& val);
    std::string cfg_line() const;
    int nplayers() const { return MODE_PLAYERS[iclamp(mode, 0, 2)]; }
    i64 cstart() const { return col_start; }
    i64 cevery() const { return col_every; }
};

struct CfgItem { const char* name; i64 Config::*f; };
inline const std::vector<CfgItem>& cfg_items() {
    static const std::vector<CfgItem> v = {
        {"MODE", &Config::mode}, {"STEPS", &Config::steps}, {"DELAY", &Config::delay},
        {"BODY_R", &Config::body_r}, {"RUN_V", &Config::run_v}, {"ACC", &Config::acc},
        {"KNIVES", &Config::knives}, {"KNIFE_R", &Config::knife_r}, {"KNIFE_V", &Config::knife_v}, {"RANGE", &Config::range},
        {"THROW_PRE", &Config::throw_pre}, {"THROW_POST", &Config::throw_post}, {"THROW_MOVE", &Config::throw_move},
        {"THROW_CD", &Config::throw_cd}, {"CLASH", &Config::clash},
        {"RECALL_DELAY", &Config::recall_delay}, {"RECALL_V", &Config::recall_v}, {"RECALL_CD", &Config::recall_cd},
        {"CATCH_R", &Config::catch_r},
        {"REWIND_T", &Config::rewind_t}, {"REWIND_DUR", &Config::rewind_dur}, {"REWIND_SAFE", &Config::rewind_safe},
        {"REWIND_CD", &Config::rewind_cd}, {"REWIND_KNIVES", &Config::rewind_knives}, {"REWIND_MIN", &Config::rewind_min}, {"REWIND_PRE", &Config::rewind_pre}, {"REWIND_BACK", &Config::rewind_back}, {"REWIND_ANY", &Config::rewind_any}, {"REWIND_USES", &Config::rewind_uses}, {"REWIND_START", &Config::rewind_start}, {"REWIND_KV", &Config::rewind_kv},
        {"KICK_PRE", &Config::kick_pre}, {"KICK_POST", &Config::kick_post}, {"KICK_REACH", &Config::kick_reach},
        {"KICK_COS", &Config::kick_cos}, {"KICK_V", &Config::kick_v}, {"KICK_KEEP", &Config::kick_keep},
        {"KICK_STUN", &Config::kick_stun},
        {"DASH_V", &Config::dash_v}, {"DASH_PRE", &Config::dash_pre}, {"DASH_T", &Config::dash_t}, {"DASH_POST", &Config::dash_post},
        {"DASH_CD", &Config::dash_cd}, {"DASH_KICK", &Config::dash_kick},
        {"SEE_R", &Config::see_r}, {"EXPOSE", &Config::expose}, {"LOS_WALL", &Config::los_wall}, {"LOS_GRASS", &Config::los_grass},
        {"WALL_HP", &Config::wall_hp}, {"WALL_THIN", &Config::wall_thin}, {"WALL_BIG", &Config::wall_big},
        {"WALL_DAZE", &Config::wall_daze}, {"DAZE_V", &Config::daze_v}, {"AMP_HOLD", &Config::amp_hold},
        {"AMP_START", &Config::amp_start}, {"AMP_DUR", &Config::amp_dur}, {"AMP_SPEED", &Config::amp_speed}, {"AMP_CD", &Config::amp_cd},
        {"AMP_DASH", &Config::amp_dash}, {"AMP_THROW", &Config::amp_throw}, {"AMP_VISION", &Config::amp_vision},
        {"SCORE_KILL", &Config::score_kill}, {"SCORE_RECALL", &Config::score_recall}, {"SCORE_SWEEP", &Config::score_sweep},
        {"SCORE_PIT", &Config::score_pit}, {"SCORE_KICK", &Config::score_kick}, {"SCORE_KICKBACK", &Config::score_kickback},
        {"SCORE_WIN", &Config::score_win}, {"SCORE_R1", &Config::score_r1}, {"SCORE_R2", &Config::score_r2}, {"SCORE_R3", &Config::score_r3},
        {"SCORE_TIME", &Config::score_time}, {"SCORE_SELF", &Config::score_self}, {"AMP_SAFE", &Config::amp_safe},
        {"AMP_RESPAWN", &Config::amp_respawn}, {"AMP_R", &Config::amp_r},
        {"COL_START", &Config::col_start}, {"COL_EVERY", &Config::col_every}, {"COL_WARN", &Config::col_warn},
        {"MSG_MAX", &Config::msg_max}, {"SPAWN_JIT", &Config::spawn_jit},
    };
    return v;
}
inline bool Config::set(const std::string& key, const std::string& val) {
    char* end = nullptr;
    const long long v = std::strtoll(val.c_str(), &end, 10);
    if (val.empty() || !end || *end) return false;
    for (const CfgItem& it : cfg_items())
        if (key == it.name) {
            this->*(it.f) = v;
            return true;
        }
    return false;
}
inline std::string Config::cfg_line() const {
    std::string o;
    for (const CfgItem& it : cfg_items()) {
        if (!o.empty()) o += ' ';
        o += std::string(it.name) + "=" + std::to_string(this->*(it.f));
    }
    return o;
}
// Whether the parameters are consistent (checked when the referee starts). Returns an empty string if there is no problem.
inline std::string cfg_problem(const Config& cf) {
    if (cf.mode < 0 || cf.mode > 2) return "MODE must be in 0..2";
    if (cf.steps < 20 || cf.steps > 100000) return "STEPS must be in 20..100000";
    if (cf.delay < 0 || cf.delay > MAX_DELAY) return "DELAY must be in 0..20";
    if (cf.body_r < 100 || cf.body_r > CELL) return "BODY_R must be in 100..CELL (500 mm)";
    if (cf.run_v < 1 || cf.run_v > 900 || cf.acc < 1 || cf.acc > 2000) return "RUN_V must be in 1..900, ACC in 1..2000";
    if (cf.knives < 1 || cf.knives > MAXK) return "KNIVES must be in 1..5";
    if (cf.knife_r < 1 || cf.knife_r > 900) return "KNIFE_R must be in 1..900";
    if (cf.knife_v < 1 || cf.knife_v > 3000 || cf.recall_v < 1 || cf.recall_v > 3000) return "KNIFE_V and RECALL_V must be in 1..3000";
    if (cf.range < 0 || cf.range > 100000) return "RANGE must be in 0..100000";
    if (cf.catch_r < 0) return "CATCH_R must not be negative";
    if (cf.throw_pre < 1 || cf.kick_pre < 1 || cf.dash_t < 1) return "windup steps and DASH_T must be at least 1";
    if (cf.throw_post < 0 || cf.kick_post < 0 || cf.dash_post < 0 || cf.dash_cd < 0 || cf.throw_cd < 0 || cf.kick_stun < 1)
        return "recovery / cooldown steps must not be negative, KICK_STUN must be at least 1";
    if (cf.dash_pre < 0 || cf.dash_pre > 100 || cf.dash_t > 100 || cf.dash_post > 100) return "DASH_PRE must be in 0..100, DASH_T and DASH_POST at most 100";
    if (cf.dash_v < 0 || cf.dash_v > 2000) return "DASH_V must be in 0..2000";
    if (cf.throw_move < 0 || cf.throw_move > 100) return "THROW_MOVE must be in 0..100";
    if (cf.kick_cos < -1000 || cf.kick_cos > 1000) return "KICK_COS must be in -1000..1000";
    if (cf.kick_keep < 0 || cf.kick_keep > 999 || cf.kick_v < 0 || cf.kick_v > 990) return "KICK_KEEP must be in 0..999, KICK_V in 0..990";
    if (cf.recall_delay < 0 || cf.recall_delay > 200 || cf.recall_cd < 0) return "RECALL_DELAY must be in 0..200, RECALL_CD must not be negative";
    if (cf.rewind_t < 1 || cf.rewind_t > MAXH - 2) return "REWIND_T must be in 1..126";
    if (cf.rewind_dur < 1 || cf.rewind_dur > 100 || cf.rewind_safe < 0 || cf.rewind_safe > 200 || cf.rewind_cd < 0)
        return "REWIND_DUR must be in 1..100, REWIND_SAFE in 0..200, REWIND_CD must not be negative";
    if (cf.rewind_min < 0 || cf.rewind_min > cf.rewind_t) return "REWIND_MIN must be in 0..REWIND_T";
    if (cf.rewind_pre < 0 || cf.rewind_pre > 40) return "REWIND_PRE must be in 0..40";
    if (cf.rewind_back < 0 || cf.rewind_back > MAXH - 4 || cf.rewind_any < 0 || cf.rewind_any > 1) return "REWIND_BACK must be in 0..124, REWIND_ANY must be 0 or 1";
    if (cf.rewind_knives < 0 || cf.rewind_knives > 1 || cf.rewind_kv < 0 || cf.rewind_kv > 3000) return "REWIND_KNIVES must be 0 or 1, REWIND_KV in 0..3000";
    if (cf.see_r < 0 || cf.expose < 0) return "SEE_R and EXPOSE must not be negative";
    if (cf.los_wall < 0 || cf.los_wall > 1 || cf.los_grass < 0 || cf.los_grass > 1) return "LOS_WALL and LOS_GRASS must be 0 or 1";
    if (cf.wall_hp < 0 || cf.wall_hp > 1000) return "WALL_HP must be in 0..1000";
    if (cf.wall_thin < 0 || cf.wall_thin > 100 || cf.wall_big < 0 || cf.wall_big > 100) return "WALL_THIN and WALL_BIG must be in 0..100";
    if (cf.wall_daze < 0 || cf.wall_daze > 200 || cf.daze_v < 1) return "WALL_DAZE must be in 0..200, DAZE_V at least 1";
    if (cf.amp_hold < 1 || cf.amp_hold > 1000) return "AMP_HOLD must be in 1..1000";
    if (cf.amp_start < 0 || cf.amp_dur < 1 || cf.amp_dur > 100000 || cf.amp_respawn < 0 || cf.amp_r < 1) return "AMP_START and AMP_RESPAWN must not be negative, AMP_DUR and AMP_R must be at least 1";
    if (cf.amp_dash < 0 || cf.amp_dash > 1 || cf.amp_throw < 0 || cf.amp_throw > 1 || cf.amp_safe < 0 || cf.amp_safe > cf.amp_dur)
        return "AMP_DASH and AMP_THROW must be 0 or 1, AMP_SAFE in 0..AMP_DUR";
    if (cf.amp_speed < 10 || cf.amp_speed > 300 || cf.amp_cd < 0 || cf.amp_cd > 1000) return "AMP_SPEED must be in 10..300, AMP_CD in 0..1000";
    if (cf.col_start < 0 || cf.col_every < 1 || cf.col_warn < 0) return "collapse parameters out of range (COL_START >= 0, COL_EVERY >= 1)";
    if (cf.clash < 0 || cf.clash > 1 || cf.dash_kick < 0 || cf.dash_kick > 1) return "CLASH and DASH_KICK must be 0 or 1";
    if (cf.msg_max < 0 || cf.msg_max > 1000000000) return "MSG_MAX must be in 0..1e9";
    if (cf.spawn_jit < 0 || cf.spawn_jit > 5000) return "SPAWN_JIT must be in 0..5000";
    return "";
}

// ------------------------------------------------------------------ maps

enum CellType { C_FLOOR = 0, C_WALL = 1, C_PIT = 2, C_GRASS = 3 };
constexpr char CELL_CHAR[4] = {'.', '#', '~', '"'};  // characters in map files: floor, wall, pit, grass (smoke)

// Map (designed by hand, read from a map file; format in RULES section 4 / parse_map). Since the third version it may be rectangular: nx columns x ny rows.
struct Map {
    int nx = 0, ny = 0;                        // width (columns, x) and height (rows, y); the map is nx x ny cells of 0.5 m x 0.5 m
    std::string name;                          // map name
    std::vector<signed char> c;                // c[y * nx + x]: the cell at the start (collapse handled separately)
    std::vector<signed char> w;                // w[y * nx + x]: the wave in which this cell collapses (from 0); -1 = never
    int nwave = 0;                             // number of waves (highest wave number + 1)
    std::vector<short> obj;                    // obj[y * nx + x]: which obstacle this cell belongs to (connected wall cells count as one); -1 = not a wall
    int nobj = 0;                              // number of obstacles
    std::vector<short> osize;                  // cells of each obstacle
    std::vector<char> othin;                   // whether each obstacle is thin (contains no 2x2 square)
    bool modes[3] = {false, false, false};     // which events this map supports
    i64 spx[3][MAXP] = {}, spy[3][MAXP] = {};  // spawn points of each event (mm)
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < nx && y < ny; }
    int at(int x, int y) const { return inside(x, y) ? c[size_t(y) * nx + x] : C_PIT; }
    // wave in which it collapses; -1 = never; -2 outside the map (always a pit)
    int wave(int x, int y) const { return inside(x, y) ? w[size_t(y) * nx + x] : -2; }
    // which obstacle this cell belongs to; -1 = not a wall (or outside the map). The number stays the same after it breaks; see Obs::whp / Game::whp for whether it is broken
    int object(int x, int y) const { return inside(x, y) && !obj.empty() ? obj[size_t(y) * nx + x] : -1; }
    i64 width() const { return i64(nx) * CELL; }   // width (mm)
    i64 height() const { return i64(ny) * CELL; }  // height (mm)
};

// step in which wave w collapses (a pit from that step on); -1 = never; returns 0 outside the map (w = -2)
inline i64 wave_fall_step(const Config& cf, int w) {
    if (w == -2) return 0;
    if (w < 0) return -1;
    return cf.cstart() + i64(w) * cf.cevery();
}
// type of cell (x, y) when step t is resolved (collapsed cells are pits)
inline int cell_at_step(const Config& cf, const Map& M, int x, int y, i64 t) {
    if (!M.inside(x, y)) return C_PIT;
    const i64 f = wave_fall_step(cf, M.wave(x, y));
    if (f >= 0 && t >= f) return C_PIT;
    return M.at(x, y);
}
inline int cell_index(i64 v) { return int(fdiv(v, CELL)); }
// Cells touched by the point (x, y) (closed intervals): usually 1; 2 if exactly on a grid line; 4 at a grid corner. Returns the count.
inline int point_cells(i64 x, i64 y, int* gx, int* gy) {
    const int ax = cell_index(x), ay = cell_index(y);
    const bool ex = x % CELL == 0, ey = y % CELL == 0;
    int k = 0;
    for (int i = 0; i <= (ex ? 1 : 0); ++i)
        for (int j = 0; j <= (ey ? 1 : 0); ++j) {
            gx[k] = ax - i;
            gy[k] = ay - j;
            ++k;
        }
    return k;
}
// Terrain of the point (x, y) in step t: if all cells it touches are the same kind, that is the terrain; if they differ (exactly on the border between two kinds), it counts as floor.
// So standing on a pit = all cells the center touches are pits; in grass (smoke) = all are grass. (Defined this way it does not depend on seats or rotation)
inline int cell_of_point(const Config& cf, const Map& M, i64 x, i64 y, i64 t) {
    int gx[4], gy[4];
    const int k = point_cells(x, y, gx, gy);
    const int c0 = cell_at_step(cf, M, gx[0], gy[0], t);
    for (int i = 1; i < k; ++i)
        if (cell_at_step(cf, M, gx[i], gy[i], t) != c0) return C_FLOOR;
    return c0;
}
// The map in step t (collapsed cells are pits, and the walls and grass on them are gone). Blocking of people and knives follows this map.
inline Map live_map(const Config& cf, const Map& M, i64 t) {
    Map L = M;
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) L.c[size_t(y) * M.nx + x] = (signed char)cell_at_step(cf, M, x, y, t);
    return L;
}
// waves already collapsed (waves 0..fallen-1 are pits); the wave now being warned about (-1 = none)
inline void collapse_state(const Config& cf, const Map& M, i64 t, i64& fallen, i64& warn) {
    fallen = 0;
    warn = -1;
    for (int k = 0; k < M.nwave; ++k) {
        const i64 f = wave_fall_step(cf, k);
        if (t >= f) fallen = k + 1;
        else if (t >= f - cf.col_warn && warn < 0) warn = k;
    }
}

// Symmetry (third version: maps may be rectangular). k is a bit mask: bit0 = flip left-right (x -> width - x), bit1 = flip top-bottom (y -> height - y);
// k = 3, both flips = rotation by 180 degrees around the center. 1v1 and 4v4 maps must be unchanged by a 180 degree rotation; free-for-all maps by both flips.
inline void sym_cell(const Map& M, int k, int x, int y, int& ox, int& oy) {
    ox = (k & 1) ? M.nx - 1 - x : x;
    oy = (k & 2) ? M.ny - 1 - y : y;
}
// point (mm): W, H = width and height of the map (mm); W = H = 0 to transform only a vector
inline void sym_point(i64 W, i64 H, int k, i64 x, i64 y, i64& ox, i64& oy) {
    ox = (k & 1) ? W - x : x;
    oy = (k & 2) ? H - y : y;
}
// Which symmetry (mask) turns the base seat into seat k:
//   1v1: seat 0 unchanged, seat 1 rotated 180 degrees; free-for-all: seat 0 top left, 1 top right (left-right flip), 2 bottom right (180 degrees), 3 bottom left (top-bottom flip);
//   4v4: seats 0 to 3 unchanged, 4 to 7 rotated 180 degrees.
inline int seat_sym(int mode, int k) {
    if (mode == 1) {
        static const int f[4] = {0, 1, 3, 2};
        return f[k & 3];
    }
    if (mode == 0) return k == 1 ? 3 : 0;
    return k >= 4 ? 3 : 0;
}
// free-for-all: symmetry mask -> seat (inverse of seat_sym)
inline int ffa_seat_of_sym(int k) {
    static const int f[4] = {0, 1, 3, 2};
    return f[k & 3];
}

// Number the obstacles: wall cells connected up, down, left or right are one obstacle, numbered in the order first met from top to bottom and left to right.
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
// Which obstacles touch the point (hx, hy) where a segment hits a wall (given by seg_wall, already moved back by 1 mm). Usually 1; 2 if it hits exactly the seam between two obstacles.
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
// (NIREN has no collapse by default: only if the map file has COLLAPSE.) Collapse in the original game when COLLAPSE is not given: ring by ring from the outside (the outermost ring is wave 0); the innermost rings (distance from the edge >= short side / 2 - 1) do not collapse
inline void default_waves(Map& M) {
    M.w.assign(size_t(M.nx) * M.ny, -1);
    const int keep = int(imin(M.nx, M.ny) * CELL / 2000) - 1;
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) {
            const int r = int(imin(imin(x, y), imin(M.nx - 1 - x, M.ny - 1 - y)) * CELL / 1000);
            M.w[size_t(y) * M.nx + x] = (signed char)(r >= keep ? -1 : r);
        }
    M.nwave = 0;
    for (signed char v : M.w) M.nwave = int(imax(M.nwave, i64(v) + 1));
}
// Default map (used when no map file is given; for testing): nx x ny open floor; spawn points for all three events.
inline Map default_map(int nx = 32, int ny = -1) {
    if (ny < 0) ny = nx;
    Map M;
    M.nx = nx;
    M.ny = ny;
    M.name = "open";
    M.c.assign(size_t(nx) * ny, C_FLOOR);
    M.w.assign(size_t(nx) * ny, -1);
    index_objects(M);
    const i64 W = M.width(), H = M.height();
    M.modes[0] = M.modes[1] = M.modes[2] = true;
    M.spx[0][0] = 2500; M.spy[0][0] = 2500;
    M.spx[0][1] = W - 2500; M.spy[0][1] = H - 2500;
    for (int k = 0; k < 4; ++k) sym_point(W, H, seat_sym(1, k), 2500, 2500, M.spx[1][k], M.spy[1][k]);
    const i64 off[4] = {W / 2 - 4500, W / 2 - 1500, W / 2 + 1500, W / 2 + 4500};
    for (int k = 0; k < 4; ++k) {
        M.spx[2][k] = off[k]; M.spy[2][k] = 2500;
        sym_point(W, H, 3, off[k], 2500, M.spx[2][k + 4], M.spy[2][k + 4]);
    }
    return M;
}

inline int wave_char_value(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'z') return 10 + (ch - 'a');
    return -1;  // '.' or '-': never collapses
}
inline char wave_char(int w) { return w < 0 ? '.' : w < 10 ? char('0' + w) : char('a' + (w - 10)); }

// read meters such as "3.5" -> mm (at most 3 decimals)
inline bool parse_meters(const std::string& s, i64& out) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
    i64 ip = 0, fp = 0, fd = 0;
    bool any = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ip = ip * 10 + (s[i++] - '0'), any = true;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            if (fd >= 3) return false;
            fp = fp * 10 + (s[i++] - '0');
            ++fd;
            any = true;
        }
    }
    if (!any || i != s.size() || ip > 1000) return false;
    while (fd < 3) fp *= 10, ++fd;
    out = (ip * 1000 + fp) * (neg ? -1 : 1);
    return true;
}

// Map file (UTF-8 text). See RULES section 4.1:
//   // comment (whole line)
//   NAME name
//   MODES 0 1 2                     supported events (0 = 1v1, 1 = free-for-all, 2 = 4v4)
//   SPAWN <event> x y x y ...       spawn point of each seat in this event (meters, decimals allowed), by seat
//   GRID <width> <height>           followed by height lines of width characters: . floor  # wall  ~ pit  " grass (smoke) (a single number = square)
//   COLLAPSE                        (optional) followed by the same number of lines: 0-9 a-z = wave in which it collapses, . = never; left out = no collapse
// Returns an empty string if there is no problem, otherwise a description of the error.
inline std::string parse_map(const std::string& text, Map& M) {
    M = Map();
    std::vector<std::string> lines;
    {
        std::string cur;
        for (char ch : text) {
            if (ch == '\n') {
                lines.push_back(cur);
                cur.clear();
            } else if (ch != '\r') {
                cur += ch;
            }
        }
        if (!cur.empty()) lines.push_back(cur);
    }
    auto words = [](const std::string& s) {
        std::vector<std::string> v;
        std::string cur;
        for (char ch : s) {
            if (ch == ' ' || ch == '\t') {
                if (!cur.empty()) v.push_back(cur), cur.clear();
            } else {
                cur += ch;
            }
        }
        if (!cur.empty()) v.push_back(cur);
        return v;
    };
    bool have_grid = false, have_wave = false, have_spawn[3] = {false, false, false};
    for (size_t li = 0; li < lines.size(); ++li) {
        const std::string& L = lines[li];
        const std::vector<std::string> wd = words(L);
        if (wd.empty() || (L.size() >= 2 && wd[0].compare(0, 2, "//") == 0)) continue;
        const std::string& key = wd[0];
        const std::string where = "Line " + std::to_string(li + 1) + "";
        if (key == "NAME") {
            M.name = wd.size() > 1 ? wd[1] : "";
        } else if (key == "MODES") {
            for (size_t i = 1; i < wd.size(); ++i) {
                if (wd[i] != "0" && wd[i] != "1" && wd[i] != "2") return where + ": MODES may only contain 0 1 2";
                M.modes[wd[i][0] - '0'] = true;
            }
        } else if (key == "SPAWN") {
            if (wd.size() < 2 || (wd[1] != "0" && wd[1] != "1" && wd[1] != "2")) return where + ": SPAWN must be followed by the event 0 / 1 / 2";
            const int md = wd[1][0] - '0';
            if (int(wd.size()) != 2 + 2 * MODE_PLAYERS[md]) return where + ": event " + wd[1] + " needs " + std::to_string(MODE_PLAYERS[md]) + " spawn points (x y in pairs)";
            for (int k = 0; k < MODE_PLAYERS[md]; ++k)
                if (!parse_meters(wd[size_t(2 + 2 * k)], M.spx[md][k]) || !parse_meters(wd[size_t(3 + 2 * k)], M.spy[md][k]))
                    return where + ": spawn coordinates must be in meters (for example 3.5)";
            have_spawn[md] = true;
        } else if (key == "CELL") {
            if (wd.size() != 2 || wd[1] != std::to_string(CELL)) return where + ": this engine supports only CELL 500; convert old maps with the map tool first";
        } else if (key == "GRID") {
            if (wd.size() != 2 && wd.size() != 3) return where + ": GRID must be followed by width and height (or one side length)";
            const int nx = std::atoi(wd[1].c_str()), ny = wd.size() == 3 ? std::atoi(wd[2].c_str()) : nx;
            if (nx < 6 || nx > 60 || ny < 6 || ny > 60) return where + ": width and height must be in 6..60";
            M.nx = nx;
            M.ny = ny;
            M.c.assign(size_t(nx) * ny, C_FLOOR);
            for (int y = 0; y < ny; ++y) {
                if (li + 1 + size_t(y) >= lines.size()) return "GRID has too few lines";
                const std::string& row = lines[li + 1 + size_t(y)];
                if (int(row.size()) != nx) return "Line " + std::to_string(li + 2 + y) + ": every GRID line must have exactly " + std::to_string(nx) + " characters";
                for (int x = 0; x < nx; ++x) {
                    int t = -1;
                    for (int c = 0; c < 4; ++c)
                        if (row[size_t(x)] == CELL_CHAR[c]) t = c;
                    if (t < 0) return "Line " + std::to_string(li + 2 + y) + ": unknown character '" + std::string(1, row[size_t(x)]) + "' (only . # ~ \" are allowed)";
                    M.c[size_t(y) * nx + x] = (signed char)t;
                }
            }
            li += size_t(ny);
            have_grid = true;
        } else if (key == "COLLAPSE") {
            if (!have_grid) return where + ": COLLAPSE must come after GRID";
            const int nx = M.nx, ny = M.ny;
            M.w.assign(size_t(nx) * ny, -1);
            for (int y = 0; y < ny; ++y) {
                if (li + 1 + size_t(y) >= lines.size()) return "COLLAPSE has too few lines";
                const std::string& row = lines[li + 1 + size_t(y)];
                if (int(row.size()) != nx) return "Line " + std::to_string(li + 2 + y) + ": every COLLAPSE line must have exactly " + std::to_string(nx) + " characters";
                for (int x = 0; x < nx; ++x) {
                    const char ch = row[size_t(x)];
                    if (!(ch == '.' || ch == '-' || (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z')))
                        return "Line " + std::to_string(li + 2 + y) + ": COLLAPSE may only contain 0-9 a-z . -";
                    M.w[size_t(y) * nx + x] = (signed char)wave_char_value(ch);
                }
            }
            li += size_t(ny);
            have_wave = true;
        } else {
            return where + ": unknown keyword " + key;
        }
    }
    if (!have_grid) return "no GRID";
    if (!have_wave) M.w.assign(size_t(M.nx) * M.ny, -1);  // NIREN: no COLLAPSE = no collapse
    index_objects(M);
    if (M.nobj > MAXOBJ) return "too many obstacles (connected wall cells count as one, at most " + std::to_string(MAXOBJ) + ")";
    M.nwave = 0;
    for (signed char v : M.w) M.nwave = int(imax(M.nwave, i64(v) + 1));
    bool any = false;
    for (int md = 0; md < 3; ++md) {
        if (!M.modes[md]) continue;
        any = true;
        if (!have_spawn[md]) return "MODES contains event " + std::to_string(md) + " but there is no SPAWN for it";
        for (int k = 0; k < MODE_PLAYERS[md]; ++k) {
            const i64 x = M.spx[md][k], y = M.spy[md][k];
            const int ct = M.at(cell_index(x), cell_index(y));
            if (x <= 0 || y <= 0 || x >= M.width() || y >= M.height() || ct == C_WALL || ct == C_PIT)
                return "event " + std::to_string(md) + ": seat " + std::to_string(k) + " spawns on a cell where nobody can stand";
        }
    }
    if (!any) return "MODES must contain at least one event";
    return "";
}
// write a map file (parse_map can read it back)
inline std::string map_file_text(const Map& M) {
    std::string o = "CELL " + std::to_string(CELL) + "\nNAME " + M.name + "\nMODES";
    for (int md = 0; md < 3; ++md)
        if (M.modes[md]) o += " " + std::to_string(md);
    o += "\n";
    char buf[64];
    for (int md = 0; md < 3; ++md) {
        if (!M.modes[md]) continue;
        o += "SPAWN " + std::to_string(md);
        for (int k = 0; k < MODE_PLAYERS[md]; ++k) {
            std::snprintf(buf, sizeof buf, " %lld.%03lld %lld.%03lld", M.spx[md][k] / 1000, M.spx[md][k] % 1000, M.spy[md][k] / 1000, M.spy[md][k] % 1000);
            o += buf;
        }
        o += "\n";
    }
    o += "GRID " + std::to_string(M.nx) + " " + std::to_string(M.ny) + "\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += CELL_CHAR[M.at(x, y)];
        o += "\n";
    }
    o += "COLLAPSE\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += wave_char(M.wave(x, y));
        o += "\n";
    }
    return o;
}
// Strict check of geometric symmetry (not a criterion of fairness; official maps may have only 180 degree symmetry or an asymmetry verified with data): 1v1 and 4v4 unchanged by a 180 degree rotation with spawn points moving to the opposite seat (1v1: 0<->1; 4v4: k <-> k+4);
// free-for-all unchanged by both flips, with spawn points corresponding by seat_sym (left-right: 0<->1, 2<->3; top-bottom: 0<->3, 1<->2). Returns an empty string if symmetric.
inline std::string map_sym_problem(const Map& M, int md) {
    const int nk = md == 1 ? 2 : 1;
    const int ks[2] = {md == 1 ? 1 : 3, 2};
    for (int ki = 0; ki < nk; ++ki) {
        const int k = ks[ki];
        const char* nm = k == 1 ? "the left-right flip" : k == 2 ? "the top-bottom flip" : "the 180 degree rotation";
        for (int y = 0; y < M.ny; ++y)
            for (int x = 0; x < M.nx; ++x) {
                int ox, oy;
                sym_cell(M, k, x, y, ox, oy);
                if (M.at(x, y) != M.at(ox, oy)) return "cell (" + std::to_string(x) + "," + std::to_string(y) + ") " + nm + " changes it";
                if (M.wave(x, y) != M.wave(ox, oy)) return "collapse (" + std::to_string(x) + "," + std::to_string(y) + ") " + nm + " changes it";
            }
        const int np = MODE_PLAYERS[md];
        for (int s = 0; s < np; ++s) {
            const int ns = md == 0 ? 1 - s : md == 2 ? (s + 4) % 8 : ffa_seat_of_sym(seat_sym(1, s) ^ k);
            i64 ox, oy;
            sym_point(M.width(), M.height(), k, M.spx[md][s], M.spy[md][s], ox, oy);
            if (ox != M.spx[md][ns] || oy != M.spy[md][ns]) return std::string("spawn point ") + std::to_string(s) + " " + nm + " does not move to seat " + std::to_string(ns) + "";
        }
    }
    return "";
}

// Where the segment (x0,y0)->(x1,y1) first touches a wall cell (a closed square; grazing an edge or corner counts). Returns true if it does,
// (hx, hy) = the point of contact moved back by 1 mm (outside the edge / corner touched). A wall touched by the starting point itself does not count (this does not happen).
// Looks only at walls, not at pits or outside the map. Exact comparison of rational numbers, independent of direction and rotation.
inline bool seg_wall(const Map& M, i64 x0, i64 y0, i64 x1, i64 y1, i64& hx, i64& hy) {
    const i64 dx = x1 - x0, dy = y1 - y0;
    if (dx == 0 && dy == 0) return false;
    const int gx0 = int(imax(0, cell_index(imin(x0, x1)) - 1)), gx1 = int(imin(M.nx - 1, cell_index(imax(x0, x1)) + 1));
    const int gy0 = int(imax(0, cell_index(imin(y0, y1)) - 1)), gy1 = int(imin(M.ny - 1, cell_index(imax(y0, y1)) + 1));
    bool found = false;
    i64 bn = 0, bd = 1;
    int baxes = 0;
    // entry / exit parameters on one axis (numerator / denominator, denominator > 0); inf = this axis sets no limit
    struct Slab { bool ok, inf; i64 en, ed, xn, xd; };
    auto slab = [](i64 p0, i64 d, i64 b0, i64 b1) {
        Slab s{true, false, 0, 1, 0, 1};
        if (d == 0) {
            if (p0 < b0 || p0 > b1) s.ok = false;
            s.inf = true;
        } else if (d > 0) {
            s.en = b0 - p0; s.ed = d; s.xn = b1 - p0; s.xd = d;
        } else {
            s.en = p0 - b1; s.ed = -d; s.xn = p0 - b0; s.xd = -d;
        }
        return s;
    };
    auto less = [](i64 an, i64 ad, i64 cn, i64 cd) { return an * cd < cn * ad; };
    for (int gy = gy0; gy <= gy1; ++gy)
        for (int gx = gx0; gx <= gx1; ++gx) {
            if (M.at(gx, gy) != C_WALL) continue;
            const i64 bx0 = i64(gx) * CELL, by0 = i64(gy) * CELL;
            const Slab sx = slab(x0, dx, bx0, bx0 + CELL), sy = slab(y0, dy, by0, by0 + CELL);
            if (!sx.ok || !sy.ok) continue;
            // entry = the later of the two entries, exit = the earlier of the two exits
            i64 inn, ind, outn, outd;
            int axes;
            if (sx.inf) { inn = sy.en; ind = sy.ed; outn = sy.xn; outd = sy.xd; axes = 2; }
            else if (sy.inf) { inn = sx.en; ind = sx.ed; outn = sx.xn; outd = sx.xd; axes = 1; }
            else {
                if (less(sx.en, sx.ed, sy.en, sy.ed)) { inn = sy.en; ind = sy.ed; axes = 2; }
                else if (less(sy.en, sy.ed, sx.en, sx.ed)) { inn = sx.en; ind = sx.ed; axes = 1; }
                else { inn = sx.en; ind = sx.ed; axes = 3; }
                if (less(sx.xn, sx.xd, sy.xn, sy.xd)) { outn = sx.xn; outd = sx.xd; }
                else { outn = sy.xn; outd = sy.xd; }
            }
            if (inn <= 0) continue;                    // the starting point already touches it (or is inside): does not count
            if (less(1, 1, inn, ind)) continue;        // the entry point is beyond the end of the segment
            if (less(outn, outd, inn, ind)) continue;  // does not pass through
            if (!found || less(inn, ind, bn, bd)) {
                found = true;
                bn = inn; bd = ind; baxes = axes;
            } else if (!less(bn, bd, inn, ind)) {
                baxes |= axes;  // touches several wall cells at once: combine the directions for moving back
            }
        }
    if (!found) return false;
    hx = x0 + rdiv(dx * bn, bd);
    hy = y0 + rdiv(dy * bn, bd);
    if (baxes & 1) hx -= dx > 0 ? 1 : -1;
    if (baxes & 2) hy -= dy > 0 ? 1 : -1;
    return true;
}
// whether a wall is between two points (used for knives and kicks)
inline bool wall_between(const Map& M, i64 x0, i64 y0, i64 x1, i64 y1) {
    i64 hx, hy;
    return seg_wall(M, x0, y0, x1, y1, hx, hy);
}

// A circle (center x,y, radius r) is pushed out of wall cells: in each round find the wall cell it is deepest in (closest to the center) and push along it until it just touches;
// several equally deep cells push together (identical pushes count once); then search again, at most 4 rounds. The parts of vx, vy toward the wall are removed.
// The result does not depend on the order in which wall cells are visited (rotate the map and the result rotates with it).
inline void push_out_walls(const Map& M, i64 r, i64& x, i64& y, i64& vx, i64& vy) {
    for (int round = 0; round < 4; ++round) {
        const int cx = cell_index(x), cy = cell_index(y);
        i64 d2s[9];
        i64 best = -1;
        for (int i = 0; i < 9; ++i) {
            d2s[i] = -1;
            const int gx = cx - 1 + i % 3, gy = cy - 1 + i / 3;
            if (!M.inside(gx, gy) || M.at(gx, gy) != C_WALL) continue;
            const i64 qx = iclamp(x, i64(gx) * CELL, i64(gx + 1) * CELL), qy = iclamp(y, i64(gy) * CELL, i64(gy + 1) * CELL);
            const i64 d2 = (x - qx) * (x - qx) + (y - qy) * (y - qy);
            if (d2 >= r * r) continue;
            d2s[i] = d2;
            if (best < 0 || d2 < best) best = d2;
        }
        if (best < 0) break;
        i64 pxs[9], pys[9], nxs[9], nys[9];
        int np = 0;
        for (int i = 0; i < 9; ++i) {
            if (d2s[i] != best) continue;
            const int gx = cx - 1 + i % 3, gy = cy - 1 + i / 3;
            const i64 bx0 = i64(gx) * CELL, by0 = i64(gy) * CELL, bx1 = bx0 + CELL, by1 = by0 + CELL;
            // the center touches / is inside a wall cell (only when pushed in very hard): push out along the shallowest side; if several sides are equally shallow, along all of them
            auto add = [&](i64 nx, i64 ny, i64 pen) {
                const i64 px = rdiv(nx * pen, UNIT), py = rdiv(ny * pen, UNIT);
                for (int j = 0; j < np; ++j)
                    if (pxs[j] == px && pys[j] == py && nxs[j] == nx && nys[j] == ny) return;
                pxs[np] = px; pys[np] = py; nxs[np] = nx; nys[np] = ny; ++np;
            };
            if (best == 0) {
                const i64 l = x - bx0, rr = bx1 - x, u = y - by0, dn = by1 - y;
                const i64 m = imin(imin(l, rr), imin(u, dn));
                if (m == l) add(-UNIT, 0, l + r);
                if (m == rr) add(UNIT, 0, rr + r);
                if (m == u) add(0, -UNIT, u + r);
                if (m == dn) add(0, UNIT, dn + r);
            } else {
                const i64 qx = iclamp(x, bx0, bx1), qy = iclamp(y, by0, by1);
                i64 nx, ny;
                scale_to(x - qx, y - qy, UNIT, nx, ny);
                add(nx, ny, r - isqrt(best));
            }
        }
        for (int j = 0; j < np; ++j) {
            x += pxs[j];
            y += pys[j];
        }
        for (int j = 0; j < np; ++j) {
            const i64 vn = vx * nxs[j] + vy * nys[j];
            if (vn < 0) {
                vx -= rdiv(vn * nxs[j], UNIT * UNIT);
                vy -= rdiv(vn * nys[j], UNIT * UNIT);
            }
        }
    }
}
// Move a circle by the velocity (vx, vy), at most 250 mm at a time with a push out of walls after each (so fast movement does not enter walls). The parts of vx, vy that hit walls are removed.
inline void move_body(const Map& M, i64 r, i64& x, i64& y, i64& vx, i64& vy) {
    const i64 L = ilen(vx, vy);
    const i64 ns = imax(1, (L + 249) / 250);
    for (i64 i = 1; i <= ns; ++i) {
        x += rdiv(vx * i, ns) - rdiv(vx * (i - 1), ns);
        y += rdiv(vy * i, ns) - rdiv(vy * (i - 1), ns);
        push_out_walls(M, r, x, y, vx, vy);
    }
}
// whether a circle touches a wall
inline bool circle_hits_wall(const Map& M, i64 r, i64 x, i64 y) {
    const int cx = cell_index(x), cy = cell_index(y);
    for (int gy = cy - 1; gy <= cy + 1; ++gy)
        for (int gx = cx - 1; gx <= cx + 1; ++gx) {
            if (!M.inside(gx, gy) || M.at(gx, gy) != C_WALL) continue;
            const i64 qx = iclamp(x, i64(gx) * CELL, i64(gx + 1) * CELL), qy = iclamp(y, i64(gy) * CELL, i64(gy + 1) * CELL);
            if ((x - qx) * (x - qx) + (y - qy) * (y - qy) < r * r) return true;
        }
    return false;
}

// Is the squared minimum distance of the segment a0->a1 from the origin <= R^2? (sweep test for relative motion)
inline bool seg_near_origin(i64 ax, i64 ay, i64 bx, i64 by, i64 R) {
    const i64 dx = bx - ax, dy = by - ay;
    const i64 dd = dx * dx + dy * dy;
    const i64 R2 = R * R;
    if (ax * ax + ay * ay <= R2 || bx * bx + by * by <= R2) return true;
    if (dd == 0) return false;
    const i64 tnum = -(ax * dx + ay * dy);  // parameter of the closest point = tnum / dd
    if (tnum <= 0 || tnum >= dd) return false;
    // squared distance of the closest point = |a|^2 - tnum^2/dd; compare (|a|^2 - R^2) * dd <= tnum^2. Ranges: coordinate differences <= about 3e4, squares <= 1e9, products <= 1e18.
    // exact: cross product |a x d|^2 <= R^2 dd (compared with 128-bit integers, no overflow)
    const i64 cr = ax * dy - ay * dx;
    const __int128 l = (__int128)cr * cr, r = (__int128)R2 * dd;
    return l <= r;
}

// ------------------------------------------------------------------ state

enum PState {
    S_FREE = 0,     // free (standing or running)
    S_THROW = 1,    // throw windup
    S_THROWN = 2,   // throw recovery
    S_KICK = 3,     // kick windup
    S_KICKED = 4,   // kick recovery
    S_DASH = 5,     // dash (DASH_PRE steps of windup -> DASH_T steps of movement -> DASH_POST steps of recovery; timer = steps left of all three)
    S_STUN = 6,     // kick stun (sliding)
    S_REWIND = 7,   // Rewind: playing the path backward to the landing spot (not in control, invincible; timer = steps left)
    S_DEAD = 8      // out
};
constexpr const char* PSTATE_NAME[9] = {"free", "throw", "thrown", "kick", "kicked", "dash", "stun", "rewind", "dead"};

// knives: in hand / flying out / on the ground / coming back / gone (owner is out)
enum KState { KN_HAND = 0, KN_OUT = 1, KN_GROUND = 2, KN_BACK = 3, KN_GONE = 4 };
constexpr const char* KSTATE_NAME[5] = {"hand", "out", "ground", "back", "gone"};
inline bool knife_flying(i64 st) { return st == KN_OUT || st == KN_BACK; }

enum Act { A_NONE = 0, A_THROW = 1, A_KICK = 2, A_DASH = 3 };
enum Skill { SK_NONE = 0, SK_RECALL = 1, SK_REWIND = 2 };
enum Cause { K_NONE = 0, K_KNIFE = 1, K_FALL = 2 };
constexpr const char* CAUSE_NAME[3] = {"none", "knife", "fall"};

struct Action {
    i64 mx = 0, my = 0;  // movement direction (length >= 1000 = full speed; shorter = proportionally slower; 0 = stop)
    i64 act = 0;         // 0 none 1 throw 2 kick 3 dash
    i64 ax = 0, ay = 0;  // action direction
    i64 skill = 0;       // 0 none 1 Recall (arg = which of your knives) 2 Rewind. Skills do not take up the action and can be given in the same step as act
    i64 arg = 0;
    i64 msg = 0;         // message to teammates 0..MSG_MAX
    bool ok = true;      // false = no legal action in this step (timeout / invalid output / program terminated)
};
inline bool action_in_range(const Action& a, const Config& cf) {
    const i64 B = 1000000;
    return a.mx >= -B && a.mx <= B && a.my >= -B && a.my <= B && a.act >= 0 && a.act <= 3 && a.ax >= -B && a.ax <= B &&
           a.ay >= -B && a.ay <= B && a.skill >= 0 && a.skill <= 2 && a.arg >= 0 && a.arg < MAXK && a.msg >= 0 && a.msg <= cf.msg_max;
}

struct Player {
    // -- these 26 fields are sent to programs every step (for opponents you cannot see only alive and kills, the rest 0)
    i64 alive = 1;
    i64 vis = 1;             // only meaningful in observations: 1 = I can see them
    i64 x = 0, y = 0;        // position (center)
    i64 vx = 0, vy = 0;      // internal velocity after resolution
    i64 face = 0;            // facing angle
    i64 st = S_FREE;         // PState
    i64 timer = 0;           // steps left in the current state (including the next one); 1 while FREE means immune to kicks in the next step
    i64 ax = 0, ay = 0;      // direction of the current action (unit vector x 1000); 0 while FREE
    i64 cd = 0;              // steps left on the dash cooldown
    i64 tcd = 0;             // throw cooldown
    i64 rcd = 0;             // Recall cooldown
    i64 wcd = 0;             // Rewind cooldown
    i64 hand = 0;            // knives in hand
    i64 rw_on = 0;           // 1 = rewinding (from pressing Rewind until landing)
    i64 rwx = 0, rwy = 0;    // landing spot
    i64 rw_left = 0;         // unused since v0.8, always 0 (steps until rewinding started, in the older rules with a landing spot set beforehand)
    i64 safe = 0;            // steps of invincibility left after landing (cannot throw or kick meanwhile)
    i64 expose = 0;          // steps they remain exposed (visible even in smoke)
    i64 kills = 0;
    i64 msg = 0;
    i64 amp = 0;             // steps of Overload left (> 0 = faster running, shorter skill cooldowns)
    i64 hold = 0;            // steps stood alone at the Overload device (AMP_HOLD steps to get it)
    // -- the path walked (played backward by Rewind). Exact in the referee; in a contestant's program the main loop records it from each observation (see PathTracker)
    i64 hn = 0;
    i64 hx[MAXH] = {}, hy[MAXH] = {};
    i64 hv[MAXH] = {};       // only with REWIND_BACK: who could see this player when each path point was recorded (bitmap by seat)
    // -- the following exist only in the referee and in replays
    i64 team = -1;
    i64 dashing = 0;         // this step is dash movement and not the last one (no falling, no pushing)
    i64 kicked_by = -1;
    i64 kick_t = -1;
    i64 dead_t = -1, cause = K_NONE, killer = -1;
    i64 px = 0, py = 0;      // position at the start of this step
    i64 mvx = 0, mvy = 0;
    i64 retired = 0;
    i64 unknown = 0;         // only in a contestant's simulation: position unknown (cannot be seen), takes no part in the simulation
    i64 dash_pit = 0;
    // statistics
    i64 n_throw = 0, n_kick = 0, n_dash = 0, n_recall = 0, n_rewind = 0, n_catch = 0, n_clash = 0, n_dash_kick = 0;
    i64 k_knife = 0, k_fall = 0, k_team = 0, kick_hits = 0, ret_kills = 0, saves = 0, dodges = 0;
    i64 grass_steps = 0, dash_steps = 0, gap_dash = 0, empty_steps = 0;
    i64 wall_hits = 0, wall_breaks = 0, amps = 0, dazes = 0;
    i64 score = 0;           // kill points (base + technique bonus); placement points are computed at the end of the game, see Game::rank_scores
    i64 how[6] = {};         // kills by technique: 0 straight throw 1 Recall 2 Rewind 3 kick into pit 4 kick then throw 5 kick then recall
};

constexpr i64 REWIND_SPENT = 1000000;   // Player::wcd equal to this = all uses of Rewind in this game are spent (REWIND_USES)

struct Knife {
    i64 st = KN_HAND;
    i64 x = 0, y = 0;       // position (in hand = the owner's position)
    i64 vx = 0, vy = 0;     // flying out: direction (unit vector x 1000); coming back: displacement in this step
    i64 left = 0;           // flying out: distance left to fly
    i64 prime = 0;          // marked for recall: steps until it takes off (0 = not marked)
    i64 age = 0;            // steps flown on this trip
    // only in the referee
    i64 hits = 0;
    i64 orphan = 0;         // owner is out: disappears after finishing this flight
    i64 sweep = 0;          // this trip was started by the owner's Rewind (for scoring)
};

enum EventType {
    EV_THROW, EV_RELEASE, EV_GROUND, EV_DROP, EV_CLASH, EV_PRIME, EV_CALL, EV_CATCH, EV_LOST, EV_KICK, EV_SWING, EV_DASH, EV_STOP,
    EV_HIT, EV_KICKHIT, EV_FALL, EV_DEATH, EV_WARN, EV_COLLAPSE, EV_END, EV_ANCHOR, EV_REWIND, EV_LAND, EV_SAVE,
    EV_CHIP, EV_SMASH, EV_AMPUP, EV_AMP, EV_DAZE, EV_SCORE, EV_COUNT
};
constexpr const char* EV_NAME[EV_COUNT] = {"THROW", "RELEASE", "GROUND", "DROP", "CLASH", "PRIME", "CALL", "CATCH", "LOST", "KICK", "SWING",
                                           "DASH", "STOP", "HIT", "KICKHIT", "FALL", "DEATH", "WARN", "COLLAPSE", "END",
                                           "ANCHOR", "REWIND", "LAND", "SAVE", "CRACK", "BREAK", "AMPUP", "AMP", "DAZE", "SCORE"};
struct Event { i64 t, type, a, b, c, d; };

struct GameInfo {
    Config cfg;
    std::shared_ptr<const Map> map;
    int n = 0;               // players in this game
    int seat = 0;            // my seat
    i64 team[MAXP];
    i64 spx[MAXP], spy[MAXP];
    i64 step_ms = 0, first_ms = 0;
    const Map& M() const { return *map; }
};

struct Obs {
    i64 t = 0;
    int n = 0, seat = 0;
    Player p[MAXP];
    Knife kn[MAXP][MAXK];    // kn[k][i] = knife i of seat k (i < cfg.knives)
    // arena (current, no delay)
    int nobj = 0;
    i64 whp[MAXOBJ] = {};    // durability left of each obstacle (0 = broken); info().M().object(cx, cy) tells which obstacle a cell belongs to
    i64 amp_on = 0;          // 1 = the Overload device is at the center of the map now
    i64 amp_next = -1;       // step in which the next Overload device appears; -1 = not decided yet (one is there now) or none
    const Player& me() const { return p[seat]; }
    const Knife* my_knives() const { return kn[seat]; }
};

// Full durability of obstacle id: WALL_HP, + WALL_THIN if thin, + WALL_BIG for every 4 cells (or part of them) beyond 4. Indestructible if WALL_HP = 0.
inline i64 wall_max_hp(const Config& cf, const Map& M, int id) {
    if (cf.wall_hp <= 0) return 1LL << 40;
    if (id < 0 || id >= M.nobj || size_t(id) >= M.osize.size()) return cf.wall_hp;
    const i64 n = M.osize[size_t(id)];
    return cf.wall_hp + (M.othin[size_t(id)] ? cf.wall_thin : 0) + (n > 4 ? (n - 1) / 4 * cf.wall_big : 0);
}

// ------------------------------------------------------------------ game

struct Game {
    Config cf;
    u64 seed = 0;
    std::shared_ptr<const Map> map;
    int n = 0;
    Player p[MAXP];
    Knife kn[MAXP][MAXK];
    i64 t = 0;
    bool over = false;
    i64 winner = -2;         // after the end: 1v1 = winner's seat, 4v4 = winning team, free-for-all = last one alive; -1 = draw; -2 = not finished
    bool record = false;
    std::vector<Event> events;
    std::shared_ptr<const Map> live;
    i64 live_fallen = -1;
    i64 whp[MAXOBJ] = {};    // durability left of each obstacle (0 = broken, its cells are floor)
    i64 wver = 0, live_wver = -1;  // +1 whenever an obstacle breaks (used to rebuild live)
    i64 amp_on = 0;          // 1 = the Overload device is at the center of the map
    i64 amp_next = -1;       // step in which the next one appears; -1 = none / not decided yet
    struct Snap {
        i64 t = -1;
        Player p[MAXP];
        Knife kn[MAXP][MAXK];
        i64 vis[MAXP];
    };
    std::shared_ptr<std::vector<Snap>> hist;
    i64 spx[MAXP] = {}, spy[MAXP] = {};  // spawn points of this game

    int K() const { return int(iclamp(cf.knives, 1, MAXK)); }
    const Map& M() const { return *map; }
    const Map& LM() {
        i64 fallen, warn;
        collapse_state(cf, M(), t, fallen, warn);
        if (!live || fallen != live_fallen || wver != live_wver) {
            Map L = fallen == 0 ? M() : live_map(cf, M(), t);
            for (size_t q = 0; q < L.obj.size() && q < L.c.size(); ++q)
                if (L.obj[q] >= 0 && L.c[q] == C_WALL && whp[L.obj[q]] <= 0) L.c[q] = C_FLOOR;  // broken obstacle: floor
            live = std::make_shared<const Map>(std::move(L));
            live_fallen = fallen;
            live_wver = wver;
        }
        return *live;
    }
    int nobj() const { return int(imin(M().nobj, MAXOBJ)); }
    // position of the Overload device: the exact center of the map
    i64 amp_x() const { return M().width() / 2; }
    i64 amp_y() const { return M().height() / 2; }
    bool boosted(const Player& P) const { return P.amp > 0; }
    i64 skill_cd(const Player& P, i64 base) const { return boosted(P) ? (base * cf.amp_cd + 99) / 100 : base; }

    Game() {}
    // for the referee: start a game on map m; seed decides the spawn offset (0 = none)
    Game(const Config& cfg, std::shared_ptr<const Map> m, bool rec, u64 seed_ = 0) : cf(cfg), seed(seed_), map(m), record(rec) {
        init_players();
        for (int i = 0; i < nobj(); ++i) whp[i] = wall_max_hp(cf, M(), i);
        amp_next = cf.amp_start > 0 ? cf.amp_start : -1;
        hist = std::make_shared<std::vector<Snap>>(size_t(iclamp(cf.delay, 0, MAX_DELAY) + 1));
        snapshot();
    }
    // For contestants: build one from the current situation and call step yourself. Opponents you cannot see are marked unknown (they do not move, cannot be hit and do not attack).
    // Others are DELAY steps old in the observation and are put in here as they are (if you want to move them forward, do it yourself).
    Game(const GameInfo& gi, const Obs& o) : cf(gi.cfg), map(gi.map), n(gi.n) {
        for (int k = 0; k < n; ++k) { spx[k] = gi.spx[k]; spy[k] = gi.spy[k]; }
        t = o.t;
        for (int k = 0; k < n; ++k) {
            p[k] = o.p[k];
            p[k].team = gi.team[k];
            p[k].px = p[k].x;
            p[k].py = p[k].y;
            p[k].unknown = (p[k].alive && !o.p[k].vis) ? 1 : 0;
            if (p[k].rw_on && p[k].hn == 0) {  // no path recorded: treat it as having only the landing spot
                p[k].hx[0] = p[k].rwx; p[k].hy[0] = p[k].rwy; p[k].hn = 1;
            }
            for (int i = 0; i < MAXK; ++i) kn[k][i] = o.kn[k][i];
        }
        for (int i = 0; i < MAXOBJ; ++i) whp[i] = i < o.nobj ? o.whp[i] : (1LL << 40);
        amp_on = o.amp_on;
        amp_next = o.amp_next;
        over = false;
    }

    static void jitter_spawns(const Config& cf, const Map& m, u64 seed, i64* sx, i64* sy) {
        const int md = int(iclamp(cf.mode, 0, 2));
        const int np = MODE_PLAYERS[md];
        for (int k = 0; k < np; ++k) {
            sx[k] = m.spx[md][k];
            sy[k] = m.spy[md][k];
        }
        if (seed == 0 || cf.spawn_jit <= 0) return;
        SplitMix64 rng(seed * 0x9E3779B97F4A7C15ULL + 0x51ED270B27C6F3A1ULL);
        const i64 W = m.width(), H = m.height();
        for (int attempt = 0; attempt < 32; ++attempt) {
            const i64 dx = rng.range(-cf.spawn_jit, cf.spawn_jit), dy = rng.range(-cf.spawn_jit, cf.spawn_jit);
            i64 tx[MAXP], ty[MAXP];
            bool ok = true;
            for (int k = 0; k < np && ok; ++k) {
                i64 ox, oy;
                sym_point(0, 0, seat_sym(md, k), dx, dy, ox, oy);
                tx[k] = m.spx[md][k] + ox;
                ty[k] = m.spy[md][k] + oy;
                const int c = cell_of_point(cf, m, tx[k], ty[k], 0);
                if ((c != C_FLOOR && c != C_GRASS) || circle_hits_wall(m, cf.body_r, tx[k], ty[k]) || tx[k] <= 0 || ty[k] <= 0 || tx[k] >= W || ty[k] >= H)
                    ok = false;
            }
            if (ok) {
                for (int k = 0; k < np; ++k) {
                    sx[k] = tx[k];
                    sy[k] = ty[k];
                }
                return;
            }
        }
    }

    void init_players() {
        n = cf.nplayers();
        const Map& m = M();
        jitter_spawns(cf, m, seed, spx, spy);
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            P = Player();
            P.x = spx[k];
            P.y = spy[k];
            P.px = P.x;
            P.py = P.y;
            P.team = cf.mode == M_TEAM ? (k < 4 ? 0 : 1) : k;
            P.face = iatan2(m.height() / 2 - P.y, m.width() / 2 - P.x);
            P.hand = K();
            P.wcd = imax(0, cf.rewind_start);
            for (int i = 0; i < MAXK; ++i) {
                kn[k][i] = Knife();
                kn[k][i].st = i < K() ? KN_HAND : KN_GONE;
                kn[k][i].x = P.x;
                kn[k][i].y = P.y;
            }
        }
    }

    void snapshot() {
        if (!hist || hist->empty()) return;
        Snap& S = (*hist)[size_t(t % i64(hist->size()))];
        S.t = t;
        for (int k = 0; k < n; ++k) {
            S.p[k] = p[k];
            for (int i = 0; i < MAXK; ++i) S.kn[k][i] = kn[k][i];
            S.vis[k] = vis_mask(k);
        }
    }

    GameInfo info_for(int seat, i64 step_ms, i64 first_ms) const {
        GameInfo gi;
        gi.cfg = cf;
        gi.map = map;
        gi.n = n;
        gi.seat = seat;
        for (int k = 0; k < MAXP; ++k) {
            gi.team[k] = k < n ? p[k].team : -1;
            gi.spx[k] = spx[k];
            gi.spy[k] = spy[k];
        }
        gi.step_ms = step_ms;
        gi.first_ms = first_ms;
        return gi;
    }

    void ev(i64 type, i64 a, i64 b = 0, i64 c = 0, i64 dd = 0) {
        if (record) events.push_back(Event{t, type, a, b, c, dd});
    }

    bool mates(int a, int b) const { return p[a].team == p[b].team; }
    bool in_grass(int k) const {
        const Player& P = p[k];
        return P.alive && cell_of_point(cf, M(), P.x, P.y, t) == C_GRASS;
    }
    // Invincible: while rewinding or in the protection after landing. Knives and kicks do not hit.
    // also invincible for the first AMP_SAFE steps of Overload (amp counts down from AMP_DUR)
    bool overload_safe(const Player& P) const { return cf.amp_safe > 0 && P.amp > cf.amp_dur - cf.amp_safe; }
    bool invuln(int k) const { return p[k].st == S_REWIND || p[k].safe > 0 || overload_safe(p[k]); }
    bool any_knife_flying(int k) const {
        for (int i = 0; i < K(); ++i)
            if (knife_flying(kn[k][i].st) || kn[k][i].prime > 0) return true;
        return false;
    }
    // whether viewer can see k (at this moment)
    // What is on the line of sight: connect the two centers, take a point about every 0.1 m (not including the ends) and check its cell type.
    // Bit 0 of the result = there is an obstacle; bit 1 = there is smoke at a point more than SEE_R away from viewer (you can see through smoke that is close).
    // Points are always counted from the lower seat to the higher one, so whether there is an obstacle has the same answer for both.
    // terrain for sight: as in cell_of_point (on the border between two kinds counts as floor), but broken obstacles are floor
    int sight_cell(const Map& m, i64 x, i64 y) const {
        int gx[4], gy[4];
        const int kk = point_cells(x, y, gx, gy);
        int c0 = -1;
        for (int i = 0; i < kk; ++i) {
            int c = cell_at_step(cf, m, gx[i], gy[i], t);
            if (c == C_WALL) {
                const int ob = m.object(gx[i], gy[i]);
                if (ob >= 0 && ob < MAXOBJ && whp[ob] <= 0) c = C_FLOOR;
            }
            if (i == 0) c0 = c;
            else if (c != c0) return C_FLOOR;
        }
        return c0;
    }
    int sight_block(int viewer, int k) const {
        const Map& m = M();
        const int a = viewer < k ? viewer : k, b = viewer < k ? k : viewer;
        const i64 x0 = p[a].x, y0 = p[a].y, dx = p[b].x - x0, dy = p[b].y - y0;
        const i64 N = ilen(dx, dy) / 100 + 1;
        int r = 0;
        for (i64 i = 1; i < N && r != 3; ++i) {
            const i64 x = x0 + dx * i / N, y = y0 + dy * i / N;
            const int c = sight_cell(m, x, y);
            if (c == C_WALL) r |= 1;
            else if (c == C_GRASS && !(r & 2)) {
                const i64 ex = x - p[viewer].x, ey = y - p[viewer].y;
                if (ex * ex + ey * ey > cf.see_r * cf.see_r) r |= 2;
            }
        }
        return r;
    }
    bool can_see(int viewer, int k) const {
        if (viewer == k || mates(viewer, k)) return true;
        const Player& P = p[k];
        if (!P.alive) return true;
        if (cf.amp_vision && p[viewer].alive && p[viewer].amp > 0) return true;   // in Overload: one-way vision of the whole map
        const int blk = (cf.los_wall || cf.los_grass) ? sight_block(viewer, k) : 0;
        if (cf.los_wall && (blk & 1)) return false;                // behind an obstacle: never visible
        if (P.expose > 0 || any_knife_flying(k) || P.st == S_REWIND) return true;  // just acted, own knife in the air, or rewinding: exposed all the time
        if (cf.los_grass && (blk & 2)) return false;               // behind smoke
        if (!in_grass(k)) return true;
        const i64 dx = P.x - p[viewer].x, dy = P.y - p[viewer].y;
        return dx * dx + dy * dy <= cf.see_r * cf.see_r;
    }
    i64 vis_mask(int k) const {
        i64 m = 0;
        for (int v = 0; v < n; ++v)
            if (can_see(v, k)) m |= 1LL << v;
        return m;
    }

    // The observation the program in seat receives in this step: itself and its own knives are current; others and their knives are as they were DELAY steps ago,
    // and visibility is judged for that moment too; teammates' messages are current. Paths (hx, hy) are not in the observation.
    Obs observe(int seat) const {
        Obs o;
        o.t = t;
        o.n = n;
        o.seat = seat;
        const Snap* S = nullptr;
        if (hist && !hist->empty() && cf.delay > 0) {
            const i64 tt = imax(0, t - cf.delay);
            const Snap& C = (*hist)[size_t(tt % i64(hist->size()))];
            if (C.t == tt) S = &C;
        }
        for (int k = 0; k < n; ++k) {
            const bool old = S && k != seat;
            const Player& P = old ? S->p[k] : p[k];
            Player& Q = o.p[k];
            Q = Player();
            Q.alive = P.alive;
            Q.kills = P.kills;
            Q.team = P.team;
            const bool see = old ? ((S->vis[k] >> seat) & 1) != 0 : can_see(seat, k);
            Q.vis = see ? 1 : 0;
            if (see) {
                Q.x = P.x; Q.y = P.y; Q.vx = P.vx; Q.vy = P.vy; Q.face = P.face; Q.st = P.st; Q.timer = P.timer;
                Q.ax = P.ax; Q.ay = P.ay; Q.cd = P.cd; Q.tcd = P.tcd; Q.rcd = P.rcd; Q.wcd = P.wcd; Q.hand = P.hand;
                Q.rw_on = P.rw_on; Q.rwx = P.rwx; Q.rwy = P.rwy; Q.rw_left = P.rw_left; Q.safe = P.safe; Q.expose = P.expose;
                // REWIND_BACK: the position of others N steps ago (their shadow) is known only to those who could see them then; unknown = 0, 0. For someone rewinding, the landing spot is visible
                if (cf.rewind_back > 0 && k != seat && !mates(seat, k) && !P.rw_on && !(P.hn > 0 && ((P.hv[0] >> seat) & 1))) Q.rwx = Q.rwy = 0;
                Q.amp = P.amp;
                Q.hold = P.hold;
            } else {
                Q.st = S_FREE;
                // the landing spot is public to everyone: even if a person is hidden in smoke, the landing spot and the countdown are visible
                if (cf.rewind_back <= 0) { Q.rw_on = P.rw_on; Q.rwx = P.rwx; Q.rwy = P.rwy; Q.rw_left = P.rw_left; }   // with REWIND_BACK nothing is public for someone you cannot see
            }
            Q.msg = (mates(seat, k) || k == seat) ? p[k].msg : 0;
            for (int i = 0; i < MAXK; ++i) {
                const Knife& D = old ? S->kn[k][i] : kn[k][i];
                Knife& E = o.kn[k][i];
                E = Knife();
                E.st = D.st;
                if (D.st == KN_HAND && !see) {
                    E.x = E.y = 0;
                } else {
                    E.x = D.x; E.y = D.y; E.vx = D.vx; E.vy = D.vy; E.left = D.left; E.prime = D.prime; E.age = D.age;
                }
            }
        }
        o.nobj = nobj();
        for (int i = 0; i < o.nobj; ++i) o.whp[i] = whp[i];
        o.amp_on = amp_on;
        o.amp_next = amp_next;
        return o;
    }

    int alive_count() const {
        int c = 0;
        for (int k = 0; k < n; ++k) c += p[k].alive ? 1 : 0;
        return c;
    }

    // program terminated: no new input from now on; a dash / Rewind under way is kept, an action not yet released is cancelled
    void retire(int k) {
        Player& P = p[k];
        P.retired = 1;
        if (P.st == S_THROW || P.st == S_KICK) {
            P.st = S_FREE; P.timer = 0; P.ax = P.ay = 0;
        }
        if (P.st != S_DASH && P.st != S_STUN && P.st != S_REWIND) P.vx = P.vy = 0;
    }

    bool dash_moving(const Player& P) const {
        return P.st == S_DASH && P.timer > cf.dash_post && P.timer <= cf.dash_t + cf.dash_post;
    }

    static i64 icos_face(i64 a) { return isin_raw(a + 9000); }
    static i64 isin_face(i64 a) { return isin_raw(a); }
    static i64 isin_raw(i64 a) {  // sin × 1000
        a = norm_angle(a);
        const TrigTable& T = trig_table();
        i64 v;
        if (a <= 9000) v = T.s[a];
        else if (a <= 18000) v = T.s[18000 - a];
        else if (a <= 27000) v = -T.s[a - 18000];
        else v = -T.s[36000 - a];
        return rdiv(v, 1000);
    }

    // Skills (do not take up the action). Recall only while free; Rewind also during stuns (REWIND_ANY = 1)
    void cast_skill(int k, const Action& a) {
        Player& P = p[k];
        if (a.skill == SK_NONE) return;
        if (P.st != S_FREE && !(cf.rewind_back > 0 && cf.rewind_any && a.skill == SK_REWIND)) return;
        if (a.skill == SK_RECALL) {
            if (P.rcd > 0 || a.arg < 0 || a.arg >= K()) return;
            Knife& D = kn[k][a.arg];
            if ((D.st != KN_OUT && D.st != KN_GROUND) || D.prime > 0) return;
            D.prime = cf.recall_delay + 1;  // the knife phase of this step subtracts 1 first: takes off after RECALL_DELAY full steps
            P.rcd = skill_cd(P, cf.recall_cd);
            P.expose = imax(P.expose, cf.expose);
            ++P.n_recall;
            ev(EV_PRIME, k, a.arg, D.x, D.y);
        } else if (a.skill == SK_REWIND) {
            if (cf.rewind_back > 0) {  // Go back to where you were REWIND_BACK steps ago at any time. Landing spot = the earliest point of the recorded path; playback starts in the step it is pressed
                if (P.wcd > 0 || P.rw_on || P.hn < 1) return;
                P.rw_on = 1;
                P.rwx = P.hx[0];
                P.rwy = P.hy[0];
                P.rw_left = 0;
                ev(EV_ANCHOR, k, P.rwx, P.rwy);
                begin_rewind(k);
                return;
            }
            if (P.rw_on) {  // landing spot already set: an active return is possible after REWIND_MIN steps
                if (cf.rewind_min > 0 && cf.rewind_t - P.rw_left >= cf.rewind_min) {
                    if (cf.rewind_pre <= 0) begin_rewind(k);
                    else if (P.rw_left > cf.rewind_pre) P.rw_left = cf.rewind_pre;  // warning: the countdown becomes REWIND_PRE steps and it starts by itself when the time is up
                }
                return;
            }
            if (P.wcd > 0) return;
            P.rw_on = 1;
            P.rwx = P.x;
            P.rwy = P.y;
            P.rw_left = cf.rewind_t;
            P.hn = 1;
            P.hx[0] = P.x;
            P.hy[0] = P.y;
            ev(EV_ANCHOR, k, P.x, P.y);
        }
    }

    void start_action(int k, const Action& a) {
        Player& P = p[k];
        // DASH_KICK=1: a kick during dash movement ends the dash, and its windup starts in this step
        if (cf.dash_kick && a.act == A_KICK && P.st == S_DASH && dash_moving(P) && P.safe == 0) {
            P.st = S_FREE;
            P.timer = 0;
            ++P.n_dash_kick;
        }
        if (a.act == A_NONE || P.st != S_FREE) return;
        if (a.act == A_DASH && P.cd > 0) return;
        if ((a.act == A_THROW || a.act == A_KICK) && P.safe > 0) return;  // no attacking in the invincibility after landing
        if (a.act == A_THROW && (P.tcd > 0 || P.hand <= 0)) return;
        i64 ux = 0, uy = 0;
        if (!scale_to(a.ax, a.ay, UNIT, ux, uy)) {
            ux = icos_face(P.face);
            uy = isin_face(P.face);
        }
        P.ax = ux;
        P.ay = uy;
        P.face = iatan2(uy, ux);
        P.expose = imax(P.expose, cf.expose);
        if (a.act == A_THROW) {
            P.st = S_THROW;
            P.timer = cf.throw_pre;
            P.tcd = cf.amp_throw ? skill_cd(P, cf.throw_cd) : cf.throw_cd;
            ++P.n_throw;
            ev(EV_THROW, k, ux, uy);
        } else if (a.act == A_KICK) {
            P.st = S_KICK;
            P.timer = cf.kick_pre;
            ++P.n_kick;
            ev(EV_KICK, k, ux, uy);
        } else if (a.act == A_DASH) {
            P.st = S_DASH;
            P.timer = cf.dash_pre + cf.dash_t + cf.dash_post;
            P.cd = cf.amp_dash ? skill_cd(P, cf.dash_cd) : cf.dash_cd;
            P.dash_pit = 0;
            ++P.n_dash;
            ev(EV_DASH, k, ux, uy);
        }
    }

    // Time is up: start playing the path backward to the landing spot. Interrupts the current action; pulls back someone sliding from a kick too.
    void begin_rewind(int k) {
        Player& P = p[k];
        if (P.st == S_STUN) {
            ++P.saves;
            ev(EV_SAVE, k, P.kicked_by);
        }
        if (P.hn < 1) { P.hx[0] = P.rwx; P.hy[0] = P.rwy; P.hn = 1; }
        if (P.hx[P.hn - 1] != P.x || P.hy[P.hn - 1] != P.y) {  // the last point of the path should be the current position (in a contestant's simulation the path may be incomplete)
            if (P.hn < MAXH) { P.hx[P.hn] = P.x; P.hy[P.hn] = P.y; ++P.hn; }
        }
        P.st = S_REWIND;
        P.timer = cf.rewind_dur;
        P.vx = P.vy = 0;
        P.ax = P.ay = 0;
        P.dashing = 0;
        P.dash_pit = 0;
        P.kicked_by = -1;
        ev(EV_REWIND, k, P.x, P.y);
        if (cf.rewind_knives > 0) {  // bring the knives along: those not in hand start flying back in this step
            for (int i = 0; i < K(); ++i) {
                Knife& D = kn[k][i];
                if ((D.st != KN_OUT && D.st != KN_GROUND) || D.orphan) continue;
                if (D.prime == 0) ev(EV_PRIME, k, i, D.x, D.y);
                D.prime = 0;
                D.st = KN_BACK;
                D.sweep = 1;
                D.age = 0;
                D.hits = 0;
                D.left = 0;
                ev(EV_CALL, k, i, D.x, D.y);
            }
        }
    }

    void step(const Action* acts) {
        if (over) return;
        const Map& m = LM();
        const int KN = K();
        bool kick_protected[MAXP] = {};
        for (int k = 0; k < n; ++k)
            kick_protected[k] = p[k].st == S_STUN || (p[k].st == S_FREE && p[k].timer > 0);
        // 0. record starting points
        for (int k = 0; k < n; ++k) {
            p[k].px = p[k].x;
            p[k].py = p[k].y;
        }
        // 1. take actions: first check whether a Rewind is due, then use skills, then start actions
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            P.mvx = P.mvy = 0;
            if (!P.alive || P.unknown) continue;
            Action a = acts[k];
            if (P.st != S_STUN) P.kicked_by = -1;
            if (P.retired && P.st != S_DASH && P.st != S_STUN && P.st != S_REWIND) P.vx = P.vy = 0;
            if (!a.ok || P.retired || !action_in_range(a, cf)) a = Action();
            P.msg = a.msg;
            if (P.rw_on && P.rw_left <= 0 && P.st != S_REWIND) begin_rewind(k);
            if (P.st == S_REWIND) continue;
            P.mvx = a.mx;
            P.mvy = a.my;
            cast_skill(k, a);
            if (P.st == S_REWIND) continue;  // active return: no other action starts in this step
            start_action(k, a);
        }
        // 2. movement
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive || P.unknown) continue;
            P.dashing = 0;
            if (P.st == S_REWIND) {
                // playing the path backward: in step i (1..DUR) at position (N-1) x (DUR - i) / DUR of the path, exactly at the landing spot in the last step
                const i64 dur = cf.rewind_dur, i = dur - P.timer + 1, N = P.hn;
                const i64 num = (N - 1) * (dur - i);
                const i64 j = num / dur, r = num % dur;
                i64 nx = P.hx[j], ny = P.hy[j];
                if (r && j + 1 < N) {
                    nx += rdiv((P.hx[j + 1] - P.hx[j]) * r, dur);
                    ny += rdiv((P.hy[j + 1] - P.hy[j]) * r, dur);
                }
                P.vx = nx - P.x;
                P.vy = ny - P.y;
                if (P.vx || P.vy) P.face = iatan2(-P.vy, -P.vx);  // walking backward: facing the direction they came from
                P.x = nx;
                P.y = ny;
                continue;
            }
            if (P.st == S_DASH && dash_moving(P)) {
                i64 vx = rdiv(P.ax * cf.dash_v, UNIT), vy = rdiv(P.ay * cf.dash_v, UNIT);
                move_body(m, cf.body_r, P.x, P.y, vx, vy);
                P.dashing = P.timer > cf.dash_post + 1 ? 1 : 0;
                ++P.dash_steps;
                if (cell_of_point(cf, m, P.x, P.y, t) == C_PIT) P.dash_pit = 1;
                if (P.timer == cf.dash_post + 1) {
                    P.vx = rdiv(vx * cf.run_v, imax(1, cf.dash_v));
                    P.vy = rdiv(vy * cf.run_v, imax(1, cf.dash_v));
                    if (P.dash_pit && cell_of_point(cf, m, P.x, P.y, t) != C_PIT) ++P.gap_dash;
                    P.dash_pit = 0;
                    ev(EV_STOP, k, P.x, P.y);
                } else {
                    P.vx = vx;
                    P.vy = vy;
                }
                continue;
            }
            if (P.st == S_STUN) {
                i64 vx = P.vx, vy = P.vy;
                const i64 vx0 = vx, vy0 = vy;
                move_body(m, cf.body_r, P.x, P.y, vx, vy);
                if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
                    // hit an obstacle: stop and be stunned for WALL_DAZE steps (the timer phase of this step subtracts 1 first)
                    P.vx = P.vy = 0;
                    P.timer = imax(P.timer, cf.wall_daze + 1);
                    if (P.kicked_by >= 0) ++p[P.kicked_by].dazes;
                    ev(EV_DAZE, k, P.kicked_by, P.x, P.y);
                    continue;
                }
                P.vx = rdiv(vx * cf.kick_keep, 1000);
                P.vy = rdiv(vy * cf.kick_keep, 1000);
                continue;
            }
            i64 pct = 0;
            const i64 run_v = boosted(P) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;  // Overload: runs faster
            if (P.st == S_FREE) pct = 100;
            else if (P.st == S_THROW || P.st == S_THROWN) pct = cf.throw_move;
            i64 tvx = 0, tvy = 0;
            if (pct > 0 && (P.mvx || P.mvy)) {
                i64 L = ilen(P.mvx, P.mvy);
                const i64 sp = rdiv(run_v * pct * imin(L, 1000), 100 * 1000);
                scale_to(P.mvx, P.mvy, sp, tvx, tvy);
            }
            i64 dvx = tvx - P.vx, dvy = tvy - P.vy;
            cap_len(dvx, dvy, boosted(P) ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc);
            i64 vx = P.vx + dvx, vy = P.vy + dvy;
            move_body(m, cf.body_r, P.x, P.y, vx, vy);
            P.vx = vx;
            P.vy = vy;
            if (P.st == S_FREE && (P.vx || P.vy) && ilen(P.vx, P.vy) >= 20) P.face = iatan2(P.vy, P.vx);
        }
        // 3. push each other apart (the living on the ground; not those moving in a dash or rewinding)
        {
            i64 sx[MAXP] = {}, sy[MAXP] = {};
            bool moved = false;
            const i64 D2 = 2 * cf.body_r;
            for (int a = 0; a < n; ++a) {
                if (!p[a].alive || p[a].unknown || p[a].dashing || p[a].st == S_REWIND) continue;
                for (int b = a + 1; b < n; ++b) {
                    if (!p[b].alive || p[b].unknown || p[b].dashing || p[b].st == S_REWIND) continue;
                    i64 dx = p[b].x - p[a].x, dy = p[b].y - p[a].y;
                    const i64 dd = dx * dx + dy * dy;
                    if (dd >= D2 * D2) continue;
                    if (dd == 0) {
                        dx = p[b].px - p[a].px; dy = p[b].py - p[a].py;
                        if (!dx && !dy) { dx = spx[b] - spx[a]; dy = spy[b] - spy[a]; }
                    }
                    const i64 dl = ilen(dx, dy);
                    if (!dl) continue;
                    const i64 half = (D2 - isqrt(dd) + 1) / 2;
                    const i64 ux = rdiv(dx * half, dl), uy = rdiv(dy * half, dl);
                    sx[a] -= ux; sy[a] -= uy;
                    sx[b] += ux; sy[b] += uy;
                    moved = true;
                }
            }
            if (moved)
                for (int k = 0; k < n; ++k) {
                    if (!sx[k] && !sy[k]) continue;
                    const i64 oldx = p[k].x, oldy = p[k].y;
                    i64 vx = sx[k], vy = sy[k];
                    move_body(m, cf.body_r, p[k].x, p[k].y, vx, vy);
                    if (circle_hits_wall(m, cf.body_r, p[k].x, p[k].y)) {
                        p[k].x = oldx; p[k].y = oldy;
                    }
                }
        }
        // record the path: position at the end of this step of those with a landing spot set who have not started rewinding
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (cf.rewind_back > 0) {
                // Everyone's positions of the last REWIND_BACK steps are always recorded (including this step, REWIND_BACK + 1 points in all);
                // rwx / rwy is always the earliest of them, that is, where they would go if they pressed it now
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                if (P.hn == 0) { P.hx[0] = P.px; P.hy[0] = P.py; P.hv[0] = -2; P.hn = 1; }   // -2 = filled in together below
                if (P.hn > cf.rewind_back) {
                    for (i64 i = 1; i < P.hn; ++i) { P.hx[i - 1] = P.hx[i]; P.hy[i - 1] = P.hy[i]; P.hv[i - 1] = P.hv[i]; }
                    --P.hn;
                }
                P.hx[P.hn] = P.x; P.hy[P.hn] = P.y; P.hv[P.hn] = -2; ++P.hn;
                P.rwx = P.hx[0];
                P.rwy = P.hy[0];
                continue;
            }
            if (!P.alive || P.unknown || !P.rw_on || P.st == S_REWIND) continue;
            if (P.hn < MAXH) { P.hx[P.hn] = P.x; P.hy[P.hn] = P.y; ++P.hn; }
        }
        // Who can see whom at this moment is computed after everyone has moved (everyone knows the spawn points at the start). Only the referee needs it (it has the history snapshots hist);
        // simulations built by contestants do not send observations and skip it: in free-for-all it takes 12 lines of sight per step, which is slow
        if (cf.rewind_back > 0 && hist)
            for (int k = 0; k < n; ++k) {
                Player& P = p[k];
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                const i64 mask = vis_mask(k);
                for (i64 i = 0; i < P.hn; ++i)
                    if (P.hv[i] == -2) P.hv[i] = (t == 0 && i == 0) ? -1 : mask;
            }
        // knives in hand follow the owner
        for (int k = 0; k < n; ++k)
            for (int i = 0; i < KN; ++i)
                if (kn[k][i].st == KN_HAND) {
                    kn[k][i].x = p[k].x;
                    kn[k][i].y = p[k].y;
                    kn[k][i].vx = p[k].x - p[k].px;
                    kn[k][i].vy = p[k].y - p[k].py;
                }
        // 4. timers
        bool dies[MAXP] = {};
        i64 dcause[MAXP] = {}, dkiller[MAXP];
        for (int k = 0; k < MAXP; ++k) dkiller[k] = -1;
        i64 dhow[MAXP] = {};
        auto how_bonus = [&](i64 how) -> i64 {
            const i64 b[6] = {0, cf.score_recall, cf.score_sweep, cf.score_pit, cf.score_kick, cf.score_kickback};
            return b[iclamp(how, 0, 5)];
        };
        auto kill = [&](int victim, i64 cause, i64 killer, i64 how = 0) {
            // Hit in several ways in the same step: knife before falling; within the same kind the lowest killer seat. how = technique (for scoring, follows the killer finally credited)
            if (!dies[victim]) {
                dies[victim] = true;
                dcause[victim] = cause;
                dkiller[victim] = killer;
                dhow[victim] = how;
                return;
            }
            auto rank = [](i64 c) { return c == K_KNIFE ? 0 : 1; };
            if (rank(cause) < rank(dcause[victim]) || (rank(cause) == rank(dcause[victim]) && killer >= 0 && (dkiller[victim] < 0 || killer < dkiller[victim]))) {
                dcause[victim] = cause;
                dkiller[victim] = killer;
                dhow[victim] = how;
            } else if (cause == dcause[victim] && killer == dkiller[victim] && how_bonus(how) > how_bonus(dhow[victim])) {
                dhow[victim] = how;   // another knife of the same person also hits in this step: take the technique with the higher bonus (independent of knife numbers)
            }
        };
        i64 kick_vx[MAXP] = {}, kick_vy[MAXP] = {}, kick_by[MAXP];
        for (int k = 0; k < MAXP; ++k) kick_by[k] = -1;
        int dret[MAXP] = {};
        bool fire[MAXP] = {}, fresh[MAXP][MAXK] = {};
        // two rounds: first releases, landings and so on, then judging kicks (independent of seat numbers)
        for (int pass = 0; pass < 2; ++pass)
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (pass == 0) {
                if (!P.alive || P.unknown || P.st == S_FREE) continue;
                if (--P.timer > 0) continue;
                if (P.st == S_KICK) {
                    fire[k] = true;
                    continue;
                }
            } else if (!fire[k]) {
                continue;
            }
            switch (P.st) {
                case S_REWIND: {
                    // landing: free again; invincibility and cooldown start (both +1: they go down once at the end of this step)
                    P.x = P.rwx;
                    P.y = P.rwy;
                    P.rw_on = 0;
                    P.rw_left = 0;
                    P.hn = 0;
                    P.safe = cf.rewind_safe + 1;
                    P.wcd = skill_cd(P, cf.rewind_cd) + 1;
                    if (cf.rewind_uses > 0 && P.n_rewind + 1 >= cf.rewind_uses) P.wcd = REWIND_SPENT;   // all uses spent: never ready again in this game
                    P.vx = P.vy = 0;
                    ++P.n_rewind;
                    ev(EV_LAND, k, P.x, P.y);
                    set_state(P, S_FREE, 0);
                    break;
                }
                case S_THROW: {
                    int slot = -1;
                    for (int i = 0; i < KN; ++i)
                        if (kn[k][i].st == KN_HAND) { slot = i; break; }
                    if (slot < 0 || circle_hits_wall(m, cf.body_r, P.x, P.y)) {
                        set_state(P, S_FREE, 0);
                        break;
                    }
                    Knife& D = kn[k][slot];
                    D.st = KN_OUT;
                    D.x = P.x;
                    D.y = P.y;
                    D.vx = P.ax;
                    D.vy = P.ay;
                    D.left = cf.range;
                    D.age = 0;
                    D.hits = 0;
                    D.prime = 0;
                    ev(EV_RELEASE, k, slot, D.x, D.y);
                    fresh[k][slot] = true;  // the knife does not move in the release step
                    set_state(P, S_THROWN, cf.throw_post);
                    break;
                }
                case S_KICK: {
                    int nh = 0;
                    for (int q = 0; q < n; ++q) {
                        if (q == k || !p[q].alive || p[q].unknown) continue;
                        if (kick_protected[q] || invuln(q)) continue;
                        const i64 dx = p[q].x - P.x, dy = p[q].y - P.y;
                        const i64 dd = dx * dx + dy * dy;
                        if (dd > cf.kick_reach * cf.kick_reach) continue;
                        const i64 dl = isqrt(dd);
                        if (dl > cf.body_r) {  // point-blank (centers no farther apart than the radius): the angle does not matter
                            if ((dx * P.ax + dy * P.ay) * 1000 < cf.kick_cos * dl * UNIT) continue;
                        }
                        if (wall_between(m, P.x, P.y, p[q].x, p[q].y)) continue;
                        ++nh;
                        i64 ux, uy;
                        if (!scale_to(dx, dy, cf.kick_v, ux, uy)) scale_to(P.ax, P.ay, cf.kick_v, ux, uy);
                        kick_vx[q] += ux;
                        kick_vy[q] += uy;
                        if (kick_by[q] < 0) kick_by[q] = k;
                        ++P.kick_hits;
                        ev(EV_KICKHIT, k, q);
                    }
                    ev(EV_SWING, k, nh);
                    set_state(P, S_KICKED, cf.kick_post);
                    break;
                }
                case S_STUN:
                    set_state(P, S_FREE, 2);  // goes down to 1 at the end of this step: can act in the next step and is immune to kicks throughout it
                    break;
                default:
                    set_state(P, S_FREE, 0);
                    break;
            }
        }
        // 5. Knives. First countdown and take-off; work out where each knife flies from and to in this step (cut short by walls); then knife collisions; finally hits, landing and catching.
        struct KMove { bool on = false; i64 x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool wall = false, reach = false, clash = false; i64 cn = 0, cd = 1;
                       int nw = 0, wobj[4] = {}; };
        i64 wdmg[MAXOBJ] = {}, wby[MAXOBJ], wx[MAXOBJ] = {}, wy[MAXOBJ] = {};
        for (int i = 0; i < MAXOBJ; ++i) wby[i] = -1;
        KMove mv[MAXP][MAXK];
        for (int k = 0; k < n; ++k) {
            const Player& O = p[k];
            for (int i = 0; i < K(); ++i) {
                Knife& D = kn[k][i];
                if (D.prime > 0) {
                    --D.prime;
                    if (D.prime == 0 && (D.st == KN_OUT || D.st == KN_GROUND) && O.alive && !D.orphan) {
                        D.st = KN_BACK;  // takes off: starts flying back in this step
                        D.sweep = 0;
                        D.age = 0;
                        D.hits = 0;
                        D.left = 0;
                        ev(EV_CALL, k, i, D.x, D.y);
                    }
                }
                if (!knife_flying(D.st) || fresh[k][i]) continue;
                if (D.st == KN_BACK && O.unknown) continue;  // in a contestant's simulation: the owner's position is unknown, so a returning knife waits
                KMove& Q = mv[k][i];
                Q.on = true;
                const i64 x0 = D.x, y0 = D.y;
                i64 x1, y1;
                ++D.age;
                if (D.st == KN_OUT) {
                    const i64 m1 = imin(cf.knife_v, D.left);
                    x1 = x0 + rdiv(D.vx * m1, UNIT);
                    y1 = y0 + rdiv(D.vy * m1, UNIT);
                    D.left -= m1;
                } else {
                    // coming back: toward the owner's current position (after their movement in this step)
                    const i64 gx = O.x - x0, gy = O.y - y0;
                    const i64 gl = ilen(gx, gy);
                    const i64 rv = (O.st == S_REWIND && cf.rewind_kv > cf.recall_v) ? cf.rewind_kv : cf.recall_v;
                    if (gl <= rv) {
                        x1 = O.x;
                        y1 = O.y;
                        Q.reach = true;
                    } else {
                        x1 = x0 + rdiv(gx * rv, gl);
                        y1 = y0 + rdiv(gy * rv, gl);
                    }
                }
                i64 hx, hy;
                Q.wall = seg_wall(m, x0, y0, x1, y1, hx, hy);
                if (Q.wall) {
                    x1 = hx;
                    y1 = hy;
                    Q.reach = false;
                    Q.nw = objects_at(m, hx, hy, Q.wobj, 4);
                }
                Q.x0 = x0; Q.y0 = y0; Q.x1 = x1; Q.y1 = y1;
            }
        }
        // 5b. Knife collisions (CLASH=1): two knives flying in this step (different owners) that were > 2 x KNIFE_R apart at its start and come within 2 x KNIFE_R by relative motion collide,
        //     and each stops where it is at the moment they are closest, and drops. A knife colliding with several takes the earliest. The release step (knife not moving) does not count.
        if (cf.clash) {
            const i64 R = 2 * cf.knife_r;
            for (int a = 0; a < n * MAXK; ++a) {
                KMove& A = mv[a / MAXK][a % MAXK];
                if (!A.on) continue;
                for (int b = a + 1; b < n * MAXK; ++b) {
                    if (b / MAXK == a / MAXK) continue;
                    KMove& B = mv[b / MAXK][b % MAXK];
                    if (!B.on) continue;
                    const i64 ax = A.x0 - B.x0, ay = A.y0 - B.y0;
                    const i64 bx = A.x1 - B.x1, by = A.y1 - B.y1;
                    if (ax * ax + ay * ay <= R * R) continue;
                    if (!seg_near_origin(ax, ay, bx, by, R)) continue;
                    const i64 ddx = bx - ax, ddy = by - ay;
                    const i64 dd = ddx * ddx + ddy * ddy;
                    i64 sn = 0, sd = 1;
                    if (dd > 0) {
                        sn = iclamp(-(ax * ddx + ay * ddy), 0, dd);
                        sd = dd;
                    }
                    for (KMove* Q : {&A, &B}) {
                        if (!Q->clash || sn * Q->cd < Q->cn * sd) {
                            Q->clash = true;
                            Q->cn = sn;
                            Q->cd = sd;
                        }
                    }
                }
            }
            for (int k = 0; k < n; ++k)
                for (int i = 0; i < K(); ++i) {
                    KMove& Q = mv[k][i];
                    if (!Q.clash) continue;
                    Q.x1 = Q.x0 + rdiv((Q.x1 - Q.x0) * Q.cn, Q.cd);
                    Q.y1 = Q.y0 + rdiv((Q.y1 - Q.y0) * Q.cn, Q.cd);
                    Q.wall = false;
                    Q.reach = false;
                }
        }
        for (int k = 0; k < n; ++k)
            for (int i = 0; i < K(); ++i) {
                if (!mv[k][i].on) continue;
                Knife& D = kn[k][i];
                Player& O = p[k];
                const KMove& Q5 = mv[k][i];
                const i64 x0 = Q5.x0, y0 = Q5.y0, x1 = Q5.x1, y1 = Q5.y1;
                // Hits: sweep by relative motion (knife x0->x1 in this step, person px->x). The invincible are not hit.
                const i64 R = cf.body_r + cf.knife_r;
                for (int q = 0; q < n; ++q) {
                    if (q == k || !p[q].alive || p[q].unknown) continue;
                    const Player& Q = p[q];
                    if (!seg_near_origin(x0 - Q.px, y0 - Q.py, x1 - Q.x, y1 - Q.y, R)) continue;
                    if (invuln(q)) {
                        ++p[q].dodges;
                        continue;
                    }
                    {   // technique: straight throw 0, Recall 1, Rewind 2; opponent still in the stun from your own kick -> kick then throw 4 / kick then recall 5
                        i64 how = D.st == KN_BACK ? (D.sweep ? 2 : 1) : 0;
                        if (p[q].st == S_STUN && p[q].kicked_by == k) {
                            const i64 hk = how == 0 ? 4 : 5;
                            if (how_bonus(hk) >= how_bonus(how)) how = hk;   // only the highest counts: holds even if the points are changed
                        }
                        kill(q, K_KNIFE, k, how);
                    }
                    if (D.st == KN_BACK) dret[q] = 1;
                    ++D.hits;
                    ev(EV_HIT, k, q, i, D.st);
                }
                if (D.st == KN_BACK) {
                    D.vx = x1 - x0;
                    D.vy = y1 - y0;
                }
                D.x = x1;
                D.y = y1;
                if (Q5.wall || Q5.clash) {
                    D.st = D.orphan ? KN_GONE : KN_GROUND;
                    D.left = 0;
                    D.age = 0;
                    D.vx = D.vy = 0;
                    if (Q5.clash) {
                        ++O.n_clash;
                        ev(EV_CLASH, k, i, D.x, D.y);
                    } else {
                        ev(EV_DROP, k, i, D.x, D.y);
                        for (int w = 0; w < Q5.nw; ++w) {  // hit an obstacle: note one point of damage (all damage of this step is resolved together)
                            const int id = Q5.wobj[w];
                            if (id < 0 || id >= MAXOBJ || whp[id] <= 0) continue;
                            ++wdmg[id];
                            if (wby[id] < 0) { wby[id] = k; wx[id] = D.x; wy[id] = D.y; }
                            ++O.wall_hits;
                        }
                    }
                    continue;
                }
                if (D.st == KN_OUT) {
                    if (D.left <= 0) {
                        D.st = D.orphan ? KN_GONE : KN_GROUND;
                        D.left = 0;
                        D.age = 0;
                        D.vx = D.vy = 0;
                        ev(EV_GROUND, k, i, D.x, D.y);
                    }
                    continue;
                }
                // coming back: caught
                bool caught = Q5.reach;
                if (!caught && O.alive) caught = seg_near_origin(x0 - O.px, y0 - O.py, x1 - O.x, y1 - O.y, cf.catch_r);
                if (caught) {
                    D.st = KN_HAND;
                    D.x = O.x;
                    D.y = O.y;
                    D.vx = D.vy = 0;
                    D.age = 0;
                    ++O.n_catch;
                    ev(EV_CATCH, k, i, D.hits);
                }
            }
        // 5c. obstacles lose durability; at 0 the whole obstacle breaks (its cells are floor from the next step on)
        for (int id = 0; id < nobj(); ++id) {
            if (wdmg[id] <= 0 || whp[id] <= 0 || cf.wall_hp <= 0) continue;
            whp[id] = imax(0, whp[id] - wdmg[id]);
            if (whp[id] == 0) {
                ++wver;
                if (wby[id] >= 0) ++p[wby[id]].wall_breaks;
                ev(EV_SMASH, id, wby[id], wx[id], wy[id]);
            } else {
                ev(EV_CHIP, id, whp[id], wx[id], wy[id]);
            }
        }
        // 6. kicked: the current action is interrupted and sliding starts
        for (int q = 0; q < n; ++q) {
            if (kick_by[q] < 0 || !p[q].alive) continue;
            Player& Q = p[q];
            Q.st = S_STUN;
            Q.dashing = 0;
            Q.dash_pit = 0;
            Q.timer = cf.kick_stun;
            Q.vx = kick_vx[q];
            Q.vy = kick_vy[q];
            cap_len(Q.vx, Q.vy, cf.kick_v);
            Q.ax = Q.ay = 0;
            Q.kicked_by = kick_by[q];
            Q.kick_t = t;
            Q.expose = imax(Q.expose, cf.expose);
        }
        // 7. Falling (not while moving in a dash, in kick stun or rewinding; for those kicked only in the last step of the stun, credited to the kicker;
        //    judged as usual in the landing step of Rewind: if the landing spot has collapsed, they fall)
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive || P.unknown || P.dashing || P.st == S_STUN || P.st == S_REWIND) continue;
            if (cell_of_point(cf, m, P.x, P.y, t) == C_PIT) {
                const i64 who = P.kicked_by;
                kill(k, K_FALL, who, 3);
                ev(EV_FALL, k, who, P.x, P.y);
            }
        }
        // 8. eliminations take effect together
        for (int k = 0; k < n; ++k) {
            if (!dies[k]) continue;
            Player& P = p[k];
            P.alive = 0;
            P.st = S_DEAD;
            P.timer = 0;
            P.vx = P.vy = 0;
            P.ax = P.ay = 0;
            P.cd = P.tcd = P.rcd = P.wcd = 0;
            P.rw_on = 0;
            P.rw_left = 0;
            P.safe = 0;
            P.amp = 0;
            P.hold = 0;
            P.hn = 0;
            P.dead_t = t;
            P.cause = dcause[k];
            P.killer = dkiller[k];
            for (int i = 0; i < KN; ++i) {  // owner is out: knives flying out finish this flight and disappear, the others disappear at once
                Knife& D = kn[k][i];
                D.prime = 0;
                if (D.st == KN_OUT) {
                    D.orphan = 1;
                } else if (D.st != KN_GONE) {
                    if (D.st != KN_HAND) ev(EV_LOST, k, i, D.x, D.y);
                    D.st = KN_GONE;
                    D.vx = D.vy = 0;
                }
            }
            const i64 kr = dkiller[k];
            if (kr >= 0 && kr != k) {
                ++p[kr].kills;
                if (mates(int(kr), k)) ++p[kr].k_team;
                else {
                    const i64 hw = iclamp(dhow[k], 0, 5);
                    const i64 bonus[6] = {0, cf.score_recall, cf.score_sweep, cf.score_pit, cf.score_kick, cf.score_kickback};
                    const i64 pts = cf.score_kill + bonus[hw];
                    p[kr].score += pts;
                    ++p[kr].how[hw];
                    ev(EV_SCORE, kr, pts, hw, k);
                }
                if (dcause[k] == K_KNIFE) {
                    ++p[kr].k_knife;
                    if (dret[k]) ++p[kr].ret_kills;
                } else {
                    ++p[kr].k_fall;
                }
            }
            ev(EV_DEATH, k, dcause[k], dkiller[k]);
        }
        for (int k = 0; k < n; ++k) {
            i64 h = 0;
            for (int i = 0; i < K(); ++i) {
                if (!knife_flying(kn[k][i].st)) kn[k][i].age = 0;
                if (kn[k][i].st == KN_HAND) ++h;
            }
            p[k].hand = p[k].alive ? h : 0;
        }
        // statistics
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive) continue;
            if (in_grass(k)) ++P.grass_steps;
            if (P.hand == 0) ++P.empty_steps;
        }
        // 9. timers, collapse, checking for the end
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (P.st == S_FREE && P.timer > 0) --P.timer;
            if (P.expose > 0) --P.expose;
            if (P.cd > 0) --P.cd;
            if (P.tcd > 0) --P.tcd;
            if (P.rcd > 0) --P.rcd;
            if (P.wcd > 0 && P.wcd < REWIND_SPENT) --P.wcd;
            if (P.safe > 0) --P.safe;
            if (P.amp > 0) --P.amp;
            if (P.rw_on && P.st != S_REWIND && P.rw_left > 0) --P.rw_left;
        }
        for (int r = 0; r < M().nwave; ++r) {
            const i64 f = wave_fall_step(cf, r);
            if (f == t + 1) ev(EV_COLLAPSE, r);
            if (f - cf.col_warn == t + 1) ev(EV_WARN, r);
        }
        // Overload device: taken by whoever stands alone within AMP_R for AMP_HOLD steps without a break. With two or more people in range nobody progresses (and nobody is reset);
        // leaving the range resets it; no progress while in kick stun; those rewinding do not count as being in range.
        if (amp_on) {
            int who = -1, inside = 0;
            bool in[MAXP] = {};
            for (int k = 0; k < n; ++k) {
                const Player& P = p[k];
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                const i64 dx = P.x - amp_x(), dy = P.y - amp_y();
                if (dx * dx + dy * dy > cf.amp_r * cf.amp_r) continue;
                in[k] = true;
                ++inside;
                who = k;
            }
            for (int k = 0; k < n; ++k)
                if (!in[k]) p[k].hold = 0;
            if (inside == 1) {
                Player& P = p[who];
                if (P.st != S_STUN) ++P.hold;
                if (P.hold >= cf.amp_hold) {
                    P.hold = 0;
                    P.amp = cf.amp_dur;
                    P.rcd = (P.rcd * cf.amp_cd + 99) / 100;
                    if (P.wcd < REWIND_SPENT) P.wcd = (P.wcd * cf.amp_cd + 99) / 100;
                    if (cf.amp_dash) P.cd = (P.cd * cf.amp_cd + 99) / 100;
                    if (cf.amp_throw) P.tcd = (P.tcd * cf.amp_cd + 99) / 100;
                    ++P.amps;
                    amp_on = 0;
                    amp_next = t + 1 + cf.amp_dur + cf.amp_respawn;
                    ev(EV_AMP, who, amp_x(), amp_y());
                }
            }
        } else {
            for (int k = 0; k < n; ++k) p[k].hold = 0;
            if (amp_next >= 0 && t + 1 >= amp_next) {
                amp_on = 1;
                amp_next = -1;
                ev(EV_AMPUP, amp_x(), amp_y());
            }
        }
        ++t;
        check_over();
        snapshot();
    }

    static void set_state(Player& P, i64 st, i64 timer) {
        if (timer <= 0) {
            P.st = S_FREE;
            P.timer = 0;
            P.ax = P.ay = 0;
            return;
        }
        P.st = st;
        P.timer = timer;
    }

    void check_over() {
        if (cf.mode == M_TEAM) {
            int alive_t[2] = {0, 0};
            for (int k = 0; k < n; ++k)
                if (p[k].alive) ++alive_t[p[k].team & 1];
            if (alive_t[0] == 0 || alive_t[1] == 0) {
                over = true;
                winner = alive_t[0] ? 0 : alive_t[1] ? 1 : -1;
            } else if (t >= cf.steps) {
                over = true;
                winner = alive_t[0] > alive_t[1] ? 0 : alive_t[1] > alive_t[0] ? 1 : -1;
            }
        } else {
            const int a = alive_count();
            if (a <= 1 || t >= cf.steps) {
                over = true;
                winner = -1;
                if (a == 1)
                    for (int k = 0; k < n; ++k)
                        if (p[k].alive) winner = k;
            }
        }
        if (over && record) events.push_back(Event{t - 1, EV_END, winner, 0, 0, 0});
    }

    // Placement: by order of elimination, those alive at the end tie for first; those out in the same step tie. rank[k] = place (from 1)
    void ranks(int* rank) const {
        for (int k = 0; k < n; ++k) {
            int better = 0;
            const i64 mk = p[k].alive ? (1LL << 40) : p[k].dead_t;
            for (int q = 0; q < n; ++q) {
                const i64 mq = p[q].alive ? (1LL << 40) : p[q].dead_t;
                if (mq > mk) ++better;
            }
            rank[k] = better + 1;
        }
    }

    // Placement points of each player after the game (kill points are in p[k].score, total = the sum of both).
    // 1v1: SCORE_WIN for being the only one alive at the end. Free-for-all: SCORE_R1 / R2 / R3 / 0 by place; players out in the same step tie and each gets the average of the places they occupy (rounded down).
    // Time ran out (two or more alive at the end): everyone gets only SCORE_TIME% of the placement points (0 by default), including those already out:
    // if only the living were reduced, jumping into a pit in the last step would earn more. No placement points in 4v4.
    void rank_scores(i64* out) const {
        int rank[MAXP];
        ranks(rank);
        const bool timeup = alive_count() > 1;
        const i64 slot[MAXP] = {cf.score_r1, cf.score_r2, cf.score_r3};
        for (int k = 0; k < n; ++k) {
            out[k] = 0;
            if (cf.mode == M_TEAM) continue;
            i64 v = 0;
            if (n == 2) {
                v = (p[k].alive && alive_count() == 1) ? cf.score_win : 0;
            } else {
                int tie = 0;
                i64 sum = 0;
                for (int q = 0; q < n; ++q)
                    if (rank[q] == rank[k]) { sum += slot[imin(rank[k] - 1 + tie, MAXP - 1)]; ++tie; }
                v = tie ? sum / tie : 0;
            }
            if (timeup) v = v * cf.score_time / 100;
            if (!p[k].alive && p[k].cause == K_FALL && p[k].killer < 0) v = v * cf.score_self / 100;   // fell on their own
            out[k] = v;
        }
    }

    std::string digest() const {
        u64 h = 1469598103934665603ULL;
        auto mix = [&](i64 v) {
            h ^= u64(v);
            h *= 1099511628211ULL;
        };
        mix(t);
        for (int k = 0; k < n; ++k) {
            const Player& P = p[k];
            for (i64 v : {P.alive, P.x, P.y, P.vx, P.vy, P.face, P.st, P.timer, P.ax, P.ay, P.cd, P.tcd, P.rcd, P.wcd, P.hand, P.rw_on,
                          P.rwx, P.rwy, P.rw_left, P.safe, P.expose, P.kills, P.msg, P.dead_t, P.cause, P.killer, P.amp, P.hold})
                mix(v);
            for (int i = 0; i < MAXK; ++i) {
                const Knife& D = kn[k][i];
                for (i64 v : {D.st, D.x, D.y, D.vx, D.vy, D.left, D.prime, D.age}) mix(v);
            }
        }
        for (int i = 0; i < nobj(); ++i) mix(whp[i]);
        mix(amp_on);
        mix(amp_next);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%016llx", h);
        return buf;
    }
};

// ------------------------------------------------------------------ protocol (text, see RULES.md)

inline std::string map_text(const Map& M) {
    std::string o = "MAP " + std::to_string(M.nx) + " " + std::to_string(M.ny) + " " + std::to_string(CELL) + "\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += char('0' + M.at(x, y));
        o += '\n';
    }
    o += "WAVE\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += wave_char(M.wave(x, y));
        o += '\n';
    }
    return o;
}
inline bool read_map(std::istream& is, Map& M) {
    std::string tok, rest;
    if (!(is >> tok) || tok != "MAP") return false;
    std::getline(is, rest);
    int nx = 0, ny = 0;
    {
        int cell = 0;
        const int got = std::sscanf(rest.c_str(), "%d %d %d", &nx, &ny, &cell);
        if (got != 3 || cell != CELL) return false;
    }
    if (nx < 2 || nx > 200 || ny < 2 || ny > 200) return false;
    M = Map();
    M.nx = nx;
    M.ny = ny;
    M.c.assign(size_t(nx) * ny, 0);
    M.w.assign(size_t(nx) * ny, -1);
    for (int y = 0; y < ny; ++y) {
        std::string row;
        if (!(is >> row) || int(row.size()) != nx) return false;
        for (int x = 0; x < nx; ++x) M.c[size_t(y) * nx + x] = (signed char)(row[size_t(x)] - '0');
    }
    if (!(is >> tok) || tok != "WAVE") return false;
    for (int y = 0; y < ny; ++y) {
        std::string row;
        if (!(is >> row) || int(row.size()) != nx) return false;
        for (int x = 0; x < nx; ++x) M.w[size_t(y) * nx + x] = (signed char)wave_char_value(row[size_t(x)]);
    }
    M.nwave = 0;
    for (signed char v : M.w) M.nwave = int(imax(M.nwave, i64(v) + 1));
    index_objects(M);
    return M.nobj <= MAXOBJ;
}

inline std::string protocol_header(const GameInfo& gi) {
    std::string o = "NINJA 2\nCFG " + gi.cfg.cfg_line() + "\n";
    o += "SEAT " + std::to_string(gi.seat) + " " + std::to_string(gi.n) + " " + std::to_string(gi.step_ms) + " " + std::to_string(gi.first_ms) + "\n";
    o += "TEAMS";
    for (int i = 0; i < gi.n; ++i) o += " " + std::to_string(gi.team[i]);
    o += "\n" + map_text(gi.M());
    o += "SPAWN";
    for (int i = 0; i < gi.n; ++i) o += " " + std::to_string(gi.spx[i]) + " " + std::to_string(gi.spy[i]);
    o += "\n";
    return o;
}

// Every step: one line with the step number; one line of 26 fields per player; one line of 8 fields per knife (the KNIVES of seat 0 first, then seat 1 ...);
// last line, the arena: AMP_ON AMP_NEXT NOBJ followed by the durability of NOBJ obstacles
inline std::string protocol_step(const Obs& ob, int knives) {
    std::string o;
    o.reserve(2048);
    auto num = [&](i64 v) {
        o += std::to_string(v);
        o += ' ';
    };
    auto nl = [&]() { o.back() = '\n'; };
    num(ob.t); nl();
    for (int i = 0; i < ob.n; ++i) {
        const Player& P = ob.p[i];
        for (i64 v : {P.alive, P.vis, P.x, P.y, P.vx, P.vy, P.face, P.st, P.timer, P.ax, P.ay, P.cd, P.tcd, P.rcd, P.wcd, P.hand,
                      P.rw_on, P.rwx, P.rwy, P.rw_left, P.safe, P.expose, P.kills, P.msg, P.amp, P.hold})
            num(v);
        nl();
    }
    for (int i = 0; i < ob.n; ++i)
        for (int j = 0; j < knives; ++j) {
            const Knife& D = ob.kn[i][j];
            for (i64 v : {D.st, D.x, D.y, D.vx, D.vy, D.left, D.prime, D.age}) num(v);
            nl();
        }
    num(ob.amp_on); num(ob.amp_next); num(ob.nobj);
    for (int i = 0; i < ob.nobj; ++i) num(ob.whp[i]);
    nl();
    return o;
}

// Parse a contestant's reply line "MX MY ACT AX AY SKILL ARG MSG": must be exactly 8 decimal integers, separated by spaces or tabs, all in range.
inline Action parse_action(const std::string& line, const Config& cf) {
    Action a;
    a.ok = false;
    if (line.find('\0') != std::string::npos || line.size() > 1000) return a;
    i64 v[8];
    int n = 0;
    const char* s = line.c_str();
    while (*s) {
        while (*s == ' ' || *s == '\t' || *s == '\r') ++s;
        if (!*s) break;
        if (n >= 8) return a;
        bool neg = false;
        if (*s == '-' || *s == '+') {
            neg = *s == '-';
            ++s;
        }
        if (*s < '0' || *s > '9') return a;
        i64 x = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9') {
            if (++digits > 12) return a;
            x = x * 10 + (*s - '0');
            ++s;
        }
        if (*s && *s != ' ' && *s != '\t' && *s != '\r') return a;
        v[n++] = neg ? -x : x;
    }
    if (n != 8) return a;
    a.mx = v[0]; a.my = v[1]; a.act = v[2]; a.ax = v[3]; a.ay = v[4]; a.skill = v[5]; a.arg = v[6]; a.msg = v[7];
    a.ok = action_in_range(a, cf);
    return a;
}

inline bool read_info(std::istream& is, GameInfo& gi) {
    std::string tok, line;
    i64 ver = 0;
    if (!(is >> tok >> ver) || tok != "NINJA") return false;
    if (!(is >> tok) || tok != "CFG") return false;
    std::getline(is, line);
    {
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\r')) ++i;
            size_t j = i;
            while (j < line.size() && line[j] != ' ' && line[j] != '\r') ++j;
            if (j > i) {
                const std::string kv = line.substr(i, j - i);
                const size_t eq = kv.find('=');
                if (eq != std::string::npos) gi.cfg.set(kv.substr(0, eq), kv.substr(eq + 1));
            }
            i = j;
        }
    }
    if (!(is >> tok >> gi.seat >> gi.n >> gi.step_ms >> gi.first_ms) || tok != "SEAT") return false;
    if (gi.n < 1 || gi.n > MAXP) return false;
    if (!(is >> tok) || tok != "TEAMS") return false;
    for (int i = 0; i < MAXP; ++i) gi.team[i] = -1;
    for (int i = 0; i < gi.n; ++i)
        if (!(is >> gi.team[i])) return false;
    auto m = std::make_shared<Map>();
    if (!read_map(is, *m)) return false;
    const int md = int(iclamp(gi.cfg.mode, 0, 2));
    m->modes[md] = true;
    if (!(is >> tok) || tok != "SPAWN") return false;
    for (int i = 0; i < gi.n; ++i) {
        if (!(is >> gi.spx[i] >> gi.spy[i])) return false;
        m->spx[md][i] = gi.spx[i];
        m->spy[md][i] = gi.spy[i];
    }
    gi.map = m;
    return true;
}

inline bool read_obs(std::istream& is, const GameInfo& gi, Obs& o) {
    if (!(is >> o.t)) return false;
    o.n = gi.n;
    o.seat = gi.seat;
    const int KN = int(iclamp(gi.cfg.knives, 1, MAXK));
    for (int i = 0; i < gi.n; ++i) {
        Player& P = o.p[i];
        P = Player();
        if (!(is >> P.alive >> P.vis >> P.x >> P.y >> P.vx >> P.vy >> P.face >> P.st >> P.timer >> P.ax >> P.ay >> P.cd >> P.tcd >> P.rcd >>
              P.wcd >> P.hand >> P.rw_on >> P.rwx >> P.rwy >> P.rw_left >> P.safe >> P.expose >> P.kills >> P.msg >> P.amp >> P.hold))
            return false;
        P.team = gi.team[i];
    }
    for (int i = 0; i < gi.n; ++i)
        for (int j = 0; j < MAXK; ++j) {
            Knife& D = o.kn[i][j];
            D = Knife();
            if (j >= KN) {
                D.st = KN_GONE;
                continue;
            }
            if (!(is >> D.st >> D.x >> D.y >> D.vx >> D.vy >> D.left >> D.prime >> D.age)) return false;
        }
    if (!(is >> o.amp_on >> o.amp_next >> o.nobj) || o.nobj < 0 || o.nobj > MAXOBJ) return false;
    for (int i = 0; i < o.nobj; ++i)
        if (!(is >> o.whp[i])) return false;
    return true;
}

// On the contestant's side: when an obstacle breaks, replace the map in GameInfo with the current one (broken cells become floor, obstacle numbers stay the same),
// so that info().M(), standable, grid_dist, path_next and wall_between all use the current arena. Called by the main loop every step.
inline void sync_map(GameInfo& gi, const Obs& o) {
    const Map& M = gi.M();
    bool stale = false;
    for (size_t q = 0; q < M.obj.size() && !stale; ++q)
        stale = M.obj[q] >= 0 && M.obj[q] < o.nobj && M.c[q] == C_WALL && o.whp[M.obj[q]] <= 0;
    if (!stale) return;
    auto L = std::make_shared<Map>(M);
    for (size_t q = 0; q < L->obj.size(); ++q)
        if (L->obj[q] >= 0 && L->obj[q] < o.nobj && L->c[q] == C_WALL && o.whp[L->obj[q]] <= 0) L->c[q] = C_FLOOR;
    gi.map = L;
}

// On the contestant's side, the path each player walked since setting a landing spot is recorded from the observations and filled into Obs (the referee does not send paths).
// Your own path matches the referee point by point; those of others are recorded from (delayed) observations, and if they were out of sight in between, only the landing spot and the points seen afterward remain.
struct PathTracker {
    bool on[MAXP] = {};
    i64 ax[MAXP] = {}, ay[MAXP] = {};
    i64 hn[MAXP] = {};
    i64 hx[MAXP][MAXH] = {}, hy[MAXP][MAXH] = {};
    // back > 0 (REWIND_BACK): the last back + 1 positions of every visible player (your own match the referee point by point; for others the record starts over after they were out of sight)
    void feed(Obs& o, i64 back = 0) {
        for (int k = 0; k < o.n; ++k) {
            Player& P = o.p[k];
            if (back > 0) {
                if (!P.alive || !P.vis) { hn[k] = 0; on[k] = false; continue; }
                if (P.st == S_REWIND) on[k] = true;                       // on = was rewinding when last seen
                else if (on[k]) { on[k] = false; hn[k] = 0; }              // just landed: the referee has cleared the path, so recording starts over from the landing spot here too
                if (P.st != S_REWIND) {
                    if (hn[k] > back) {
                        for (i64 i = 1; i < hn[k]; ++i) { hx[k][i - 1] = hx[k][i]; hy[k][i - 1] = hy[k][i]; }
                        --hn[k];
                    }
                    hx[k][hn[k]] = P.x; hy[k][hn[k]] = P.y; ++hn[k];
                }
                P.hn = hn[k];
                for (i64 i = 0; i < hn[k]; ++i) { P.hx[i] = hx[k][i]; P.hy[i] = hy[k][i]; }
                continue;
            }
            if (!P.alive || !P.vis || !P.rw_on) {
                on[k] = false;
                hn[k] = 0;
                continue;
            }
            if (!on[k] || ax[k] != P.rwx || ay[k] != P.rwy) {
                on[k] = true;
                ax[k] = P.rwx;
                ay[k] = P.rwy;
                hn[k] = 1;
                hx[k][0] = P.rwx;
                hy[k][0] = P.rwy;
            }
            if (P.st != S_REWIND && hn[k] < MAXH) {  // the path does not change while rewinding
                hx[k][hn[k]] = P.x;
                hy[k][hn[k]] = P.y;
                ++hn[k];
            }
            P.hn = hn[k];
            for (i64 i = 0; i < hn[k]; ++i) {
                P.hx[i] = hx[k][i];
                P.hy[i] = hy[k][i];
            }
        }
    }
};

// ------------------------------------------------------------------ replays (written by the referee, read by viewers and renderers)

inline std::string replay_header(const Game& g, const std::string* names) {
    std::string o = "NINJA-REPLAY 2\nENGINE " + std::string(ENGINE_VERSION) + "\nCFG " + g.cf.cfg_line() + "\nSEED " + std::to_string(g.seed) + "\n";
    o += "MODE " + std::to_string(g.cf.mode) + " " + MODE_NAME[iclamp(g.cf.mode, 0, 2)] + "\n";
    o += "MAPNAME " + (g.M().name.empty() ? std::string("_") : g.M().name) + "\n";
    o += map_text(g.M());
    o += "WAVES " + std::to_string(g.M().nwave);
    for (int r = 0; r < g.M().nwave; ++r) o += " " + std::to_string(wave_fall_step(g.cf, r));
    o += "\n";
    // Obstacles: one line each, OBJ number cells x y x y ... (cell coordinates); position of the Overload device (mm)
    o += "OBJECTS " + std::to_string(g.nobj()) + "\n";
    for (int id = 0; id < g.nobj(); ++id) {
        std::string cells;
        int cnt = 0;
        for (int y = 0; y < g.M().ny; ++y)
            for (int x = 0; x < g.M().nx; ++x)
                if (g.M().object(x, y) == id) cells += " " + std::to_string(x) + " " + std::to_string(y), ++cnt;
        o += "OBJ " + std::to_string(id) + " " + std::to_string(cnt) + cells + "\n";
    }
    o += "AMPPOS " + std::to_string(g.amp_x()) + " " + std::to_string(g.amp_y()) + "\n";
    o += "PLAYERS " + std::to_string(g.n) + " " + std::to_string(g.K()) + "\n";
    for (int k = 0; k < g.n; ++k) o += "PLAYER " + std::to_string(k) + " " + std::to_string(g.p[k].team) + " " + names[k] + "\n";
    return o;
}
// Complete state at the start of step t:
// S t | 29 fields per player | ... | 8 fields per knife (seat 0 first, then seat 1 ...) | ... | 2 fields for collapse | 2 fields for the Overload device + number of obstacles + durability of each
inline std::string replay_state(const Game& g) {
    std::string o = "S ";
    auto num = [&](i64 v) {
        o += std::to_string(v);
        o += ' ';
    };
    num(g.t);
    for (int k = 0; k < g.n; ++k) {
        const Player& P = g.p[k];
        o += "| ";
        for (i64 v : {P.alive, P.x, P.y, P.vx, P.vy, P.face, P.st, P.timer, P.ax, P.ay, P.cd, P.tcd, P.rcd, P.wcd, P.hand, P.rw_on, P.rwx,
                      P.rwy, P.rw_left, P.safe, P.expose, P.kills, P.msg, g.vis_mask(k), P.dead_t, P.cause, P.killer, P.amp, P.hold})
            num(v);
    }
    for (int k = 0; k < g.n; ++k)
        for (int i = 0; i < g.K(); ++i) {
            const Knife& D = g.kn[k][i];
            o += "| ";
            for (i64 v : {D.st, D.x, D.y, D.vx, D.vy, D.left, D.prime, D.age}) num(v);
        }
    i64 fallen, warn;
    collapse_state(g.cf, g.M(), g.t, fallen, warn);
    o += "| ";
    num(fallen);
    num(warn);
    o += "| ";
    num(g.amp_on);
    num(g.amp_next);
    num(g.nobj());
    for (int i = 0; i < g.nobj(); ++i) num(g.whp[i]);
    o.back() = '\n';
    return o;
}
inline std::string replay_actions(i64 t, const Action* a, int n, const Config& cf) {
    std::string o = "A " + std::to_string(t);
    for (int k = 0; k < n; ++k) {
        Action x = a[k];
        if (!x.ok || !action_in_range(x, cf)) x = Action();
        o += " | " + std::to_string(x.mx) + " " + std::to_string(x.my) + " " + std::to_string(x.act) + " " + std::to_string(x.ax) + " " +
             std::to_string(x.ay) + " " + std::to_string(x.skill) + " " + std::to_string(x.arg) + " " + std::to_string(x.msg);
    }
    return o + "\n";
}
inline std::string replay_event(const Event& e) {
    return std::string("E ") + std::to_string(e.t) + " " + EV_NAME[e.type] + " " + std::to_string(e.a) + " " + std::to_string(e.b) + " " +
           std::to_string(e.c) + " " + std::to_string(e.d) + "\n";
}
// The end: END steps winner fingerprint, then one line per player, RESULT seat place out-step cause killer kills,
// then one line per player, SCORE seat total kill-points placement-points kills by the six techniques (straight throw, Recall, Rewind, kick into pit, kick then throw, kick then recall)
inline std::string replay_end(const Game& g) {
    int alive_t[2] = {0, 0};
    for (int k = 0; k < g.n; ++k)
        if (g.p[k].alive) ++alive_t[g.p[k].team & 1];
    const bool ko = g.cf.mode == M_TEAM ? (alive_t[0] == 0 || alive_t[1] == 0) : g.alive_count() <= 1;
    std::string o = "END " + std::to_string(g.t) + " " + std::to_string(g.winner) + " " + g.digest() + (ko ? " ko" : " time") + "\n";
    int rank[MAXP];
    g.ranks(rank);
    for (int k = 0; k < g.n; ++k) {
        const Player& P = g.p[k];
        o += "RESULT " + std::to_string(k) + " " + std::to_string(rank[k]) + " " + std::to_string(P.dead_t) + " " + std::to_string(P.cause) + " " +
             std::to_string(P.killer) + " " + std::to_string(P.kills) + "\n";
    }
    i64 rs[MAXP];
    g.rank_scores(rs);
    for (int k = 0; k < g.n; ++k) {
        const Player& P = g.p[k];
        o += "SCORE " + std::to_string(k) + " " + std::to_string(P.score + rs[k]) + " " + std::to_string(P.score) + " " + std::to_string(rs[k]);
        for (int i = 0; i < 6; ++i) o += " " + std::to_string(P.how[i]);
        o += "\n";
    }
    return o;
}

// ------------------------------------------------------------------ utility functions (for contestants; the referee does not use them)
// Only the basics: reading the map, what a cell is in a given step, whether there is a wall between two points, path-finding on the grid.
// Prediction, dodging and knife trajectories are up to you (you can simulate with Game).

// whether one can stand at the point (x, y) in step t (floor or grass/smoke, not collapsed)
inline bool standable(const GameInfo& gi, i64 x, i64 y, i64 t) {
    const int c = cell_of_point(gi.cfg, gi.M(), x, y, t);
    return c == C_FLOOR || c == C_GRASS;
}
// step in which cell (cx, cy) collapses; -1 = never; returns 0 outside the map
inline i64 cell_fall_step(const GameInfo& gi, int cx, int cy) { return wave_fall_step(gi.cfg, gi.M().wave(cx, cy)); }
inline i64 cell_center(int c) { return i64(c) * CELL + CELL / 2; }

// Walking distance in cells from cell (gx, gy) to every cell one can stand on in step t (four directions + diagonals that do not cut wall or pit corners; a diagonal counts 1.4 cells -> return value x 10).
// Unreachable = -1. dist[y * nx + x].
inline std::vector<int> grid_dist(const GameInfo& gi, int gx, int gy, i64 t) {
    const Map& M = gi.M();
    const int nx = M.nx;
    std::vector<int> dist(size_t(nx) * M.ny, -1);
    auto ok = [&](int x, int y) {
        if (!M.inside(x, y)) return false;
        const int c = cell_at_step(gi.cfg, M, x, y, t);
        return c == C_FLOOR || c == C_GRASS;
    };
    if (!ok(gx, gy)) return dist;
    // small Dijkstra (weights 10 / 14)
    std::vector<int> heap;  // stores (dist << 16) | id
    auto push = [&](int dv, int id) {
        heap.push_back((dv << 12) | id);
        size_t i = heap.size() - 1;
        while (i > 0) {
            const size_t par = (i - 1) / 2;
            if (heap[par] <= heap[i]) break;
            std::swap(heap[par], heap[i]);
            i = par;
        }
    };
    auto pop = [&]() {
        const int top = heap[0];
        heap[0] = heap.back();
        heap.pop_back();
        size_t i = 0;
        for (;;) {
            size_t l = 2 * i + 1, r = l + 1, s = i;
            if (l < heap.size() && heap[l] < heap[s]) s = l;
            if (r < heap.size() && heap[r] < heap[s]) s = r;
            if (s == i) break;
            std::swap(heap[s], heap[i]);
            i = s;
        }
        return top;
    };
    dist[size_t(gy) * nx + gx] = 0;
    push(0, gy * nx + gx);
    while (!heap.empty()) {
        const int top = pop();
        const int dv = top >> 12, id = top & 4095;
        if (dv != dist[size_t(id)]) continue;
        const int x = id % nx, y = id / nx;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy) continue;
                const int a = x + dx, b = y + dy;
                if (!ok(a, b)) continue;
                if (dx && dy && (!ok(x + dx, y) || !ok(x, y + dy))) continue;
                const int nd = dv + ((dx && dy) ? 14 : 10);
                const int nid = b * nx + a;
                if (dist[size_t(nid)] < 0 || nd < dist[size_t(nid)]) {
                    dist[size_t(nid)] = nd;
                    push(nd, nid);
                }
            }
    }
    return dist;
}
// From (x, y) to (gx, gy): returns the point to walk toward next (world coordinates, the center of a neighboring cell or the goal itself). Returns false if unreachable.
// Shortest path by cells only; ignores the body radius, other people and knives.
inline bool path_next(const GameInfo& gi, i64 x, i64 y, i64 gx, i64 gy, i64 t, i64& wx, i64& wy) {
    const Map& M = gi.M();
    const int nx = M.nx;
    const int sx = cell_index(x), sy = cell_index(y), ex = cell_index(gx), ey = cell_index(gy);
    if (sx == ex && sy == ey) {
        wx = gx;
        wy = gy;
        return true;
    }
    const std::vector<int> dist = grid_dist(gi, ex, ey, t);
    if (!M.inside(sx, sy)) return false;
    int best = -1, bx = 0, by = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            const int a = sx + dx, b = sy + dy;
            if (!M.inside(a, b)) continue;
            const int dv = dist[size_t(b) * nx + a];
            if (dv < 0) continue;
            if (dx && dy) {
                const int c1 = dist[size_t(sy) * nx + a], c2 = dist[size_t(b) * nx + sx];
                if (c1 < 0 || c2 < 0) continue;
            }
            const int cost = dv + ((dx && dy) ? 14 : 10);
            if (best < 0 || cost < best) {
                best = cost;
                bx = a;
                by = b;
            }
        }
    if (best < 0) return false;
    if (bx == ex && by == ey) {
        wx = gx;
        wy = gy;
    } else {
        wx = cell_center(bx);
        wy = cell_center(by);
    }
    return true;
}
inline bool is_mate(const GameInfo& gi, int k) { return k != gi.seat && gi.team[k] == gi.team[gi.seat]; }
// an action that does nothing / an action that moves in a direction
inline Action move_to(i64 fromx, i64 fromy, i64 tox, i64 toy) {
    Action a;
    a.mx = tox - fromx;
    a.my = toy - fromy;
    cap_len(a.mx, a.my, 1000000);
    if (ilen(a.mx, a.my) < 1000) scale_to(a.mx, a.my, 1000, a.mx, a.my);
    return a;
}

// ------------------------------------------------------------------ main loop of a contestant's program

template <class Bot>
auto call_init(Bot& b, const GameInfo& gi, int) -> decltype(b.init(gi), void()) { b.init(gi); }
template <class Bot>
void call_init(Bot&, const GameInfo&, long) {}

inline const GameInfo*& current_info() {
    static thread_local const GameInfo* p = nullptr;
    return p;
}
// Fixed information of this game (parameters, map, who is a teammate). Can be called any time in decide().
inline const GameInfo& info() { return *current_info(); }

template <class Bot>
int run_bot() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    static GameInfo gi;
    if (!read_info(std::cin, gi)) return 0;
    current_info() = &gi;
    static Bot bot;
    call_init(bot, gi, 0);
    static Obs o;
    static PathTracker tracker;
    while (read_obs(std::cin, gi, o)) {
        sync_map(gi, o);
        tracker.feed(o, gi.cfg.rewind_back);
        const Action a = bot.decide(o);
        std::cout << a.mx << ' ' << a.my << ' ' << a.act << ' ' << a.ax << ' ' << a.ay << ' ' << a.skill << ' ' << a.arg << ' ' << a.msg
                  << '\n' << std::flush;
    }
    return 0;
}

}  // namespace ninja

#ifndef NINJA_NO_MAIN
#define NINJA_MAIN(BotType) \
    int main() { return ninja::run_bot<BotType>(); }
#else
#define NINJA_MAIN(BotType)
#endif
