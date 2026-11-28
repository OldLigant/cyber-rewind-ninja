// player.cpp —— 回溯忍者 强档陪练程序 v16 (C++17, single file, deterministic)
#include "ninja.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

using namespace ninja;

namespace {

constexpr i64 INF64 = 1LL << 55;
constexpr int SIM_H = 14;
constexpr int SWEEP_H = 6;

// 16 directions (unit vectors scaled to 1000) + stop
constexpr int N_DIRS = 17;
constexpr i64 DIR_X[N_DIRS] = {
    1000,  924,  707,  383,    0, -383, -707, -924,
   -1000, -924, -707, -383,    0,  383,  707,  924,    0
};
constexpr i64 DIR_Y[N_DIRS] = {
       0,  383,  707,  924, 1000,  924,  707,  383,
       0, -383, -707, -924,-1000, -924, -707, -383,    0
};

inline i64 dist2(i64 x0, i64 y0, i64 x1, i64 y1) {
    const i64 dx = x1 - x0, dy = y1 - y0;
    return dx * dx + dy * dy;
}

inline i64 dist_mm(i64 x0, i64 y0, i64 x1, i64 y1) {
    return ilen(x1 - x0, y1 - y0);
}

inline i64 point_seg_dist2(i64 px, i64 py, i64 ax, i64 ay, i64 bx, i64 by) {
    const i64 dx = bx - ax, dy = by - ay;
    const i64 dd = dx * dx + dy * dy;
    if (dd == 0) return dist2(px, py, ax, ay);
    const i64 t = (px - ax) * dx + (py - ay) * dy;
    if (t <= 0) return dist2(px, py, ax, ay);
    if (t >= dd) return dist2(px, py, bx, by);
    const i64 cx = ax + rdiv(dx * t, dd);
    const i64 cy = ay + rdiv(dy * t, dd);
    return dist2(px, py, cx, cy);
}

inline void step_walk_exact(const Config& cf, const Map& M, i64& x, i64& y, i64& vx, i64& vy,
                            i64 mx, i64 my, i64 pct, bool boosted) {
    const i64 run_v = boosted ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
    i64 tvx = 0, tvy = 0;
    if (pct > 0 && (mx || my)) {
        const i64 L = ilen(mx, my);
        const i64 sp = rdiv(run_v * pct * imin(L, 1000), 100 * 1000);
        scale_to(mx, my, sp, tvx, tvy);
    }
    i64 dvx = tvx - vx, dvy = tvy - vy;
    cap_len(dvx, dvy, boosted ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc);
    i64 nvx = vx + dvx, nvy = vy + dvy;
    move_body(M, cf.body_r, x, y, nvx, nvy);
    vx = nvx;
    vy = nvy;
}

inline bool point_in_pit(const Config& cf, const Map& M, i64 x, i64 y, i64 t) {
    if (x <= 0 || y <= 0 || x >= M.width() || y >= M.height()) return true;
    return cell_of_point(cf, M, x, y, t) == C_PIT;
}

inline bool is_standable_safe(const Config& cf, const Map& M, i64 x, i64 y, i64 t) {
    if (point_in_pit(cf, M, x, y, t)) return false;
    return !circle_hits_wall(M, cf.body_r, x, y);
}

inline bool raw_los_visible(const Config& cf, const Map& M, i64 t,
                            i64 vx, i64 vy, i64 tx, i64 ty, bool check_grass = true) {
    const i64 dx = tx - vx, dy = ty - vy;
    const i64 N = ilen(dx, dy) / 100 + 1;
    for (i64 i = 1; i < N; ++i) {
        const i64 x = vx + dx * i / N;
        const i64 y = vy + dy * i / N;
        const int c = cell_of_point(cf, M, x, y, t);
        if (cf.los_wall && c == C_WALL) return false;
        if (check_grass && cf.los_grass && c == C_GRASS) {
            const i64 ex = x - vx, ey = y - vy;
            if (ex * ex + ey * ey > cf.see_r * cf.see_r) return false;
        }
    }
    if (check_grass && cell_of_point(cf, M, tx, ty, t) == C_GRASS) {
        if (dx * dx + dy * dy > cf.see_r * cf.see_r) return false;
    }
    return true;
}

inline bool overload_invuln_at(const Config& cf, i64 amp_now, i64 dt) {
    if (cf.amp_safe <= 0) return false;
    const i64 a = amp_now - dt;
    return a > cf.amp_dur - cf.amp_safe;
}

// ------------------------------------------------------------------ Radius-Aware NavGrid
struct NavGrid {
    int nx = 0, ny = 0;
    int map_ver = -1;
    std::vector<uint8_t> passable;
    std::vector<i64> wx, wy;
    std::vector<int> pit_dist;
    std::vector<int> wall_dist;
    std::vector<int> step_pen;

    struct CacheSlot {
        int gx = -1, gy = -1, ver = -1;
        i64 used_t = -1;
        std::vector<int> dist;
    };
    CacheSlot cache[6];
    std::vector<std::pair<i64, i64>> patrol_pts;

    void rebuild(const Config& cf, const Map& M, i64 t, int ver) {
        nx = M.nx;
        ny = M.ny;
        map_ver = ver;
        const int N = nx * ny;
        passable.assign(N, 0);
        wx.assign(N, 0);
        wy.assign(N, 0);
        pit_dist.assign(N, 999);
        wall_dist.assign(N, 999);
        step_pen.assign(N, 0);
        for (int i = 0; i < 6; ++i) cache[i].ver = -1;

        const i64 r = cf.body_r;
        const i64 pad = r + 12;

        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const int id = y * nx + x;
                const int c = cell_at_step(cf, M, x, y, t);
                if (c != C_FLOOR && c != C_GRASS) continue;
                i64 cx = cell_center(x), cy = cell_center(y);
                if (!circle_hits_wall(M, r, cx, cy) && !point_in_pit(cf, M, cx, cy, t)) {
                    passable[id] = 1; wx[id] = cx; wy[id] = cy;
                    continue;
                }
                const i64 x0 = i64(x) * CELL + 15, x1 = i64(x + 1) * CELL - 15;
                const i64 y0 = i64(y) * CELL + 15, y1 = i64(y + 1) * CELL - 15;
                bool ok = false;
                for (int sy = 0; sy < 3 && !ok; ++sy) {
                    for (int sx = 0; sx < 3 && !ok; ++sx) {
                        i64 tx = (sx == 0) ? cx : (sx == 1 ? x0 : x1);
                        i64 ty = (sy == 0) ? cy : (sy == 1 ? y0 : y1);
                        i64 vx = 0, vy = 0;
                        push_out_walls(M, pad, tx, ty, vx, vy);
                        if (cell_index(tx) == x && cell_index(ty) == y &&
                            !point_in_pit(cf, M, tx, ty, t) && !circle_hits_wall(M, r, tx, ty)) {
                            passable[id] = 1; wx[id] = tx; wy[id] = ty; ok = true;
                        }
                    }
                }
            }
        }

        std::vector<int> q;
        q.reserve(N);
        auto run_bfs = [&](std::vector<int>& d, int target_type, bool include_oob) {
            d.assign(N, 999);
            q.clear();
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x) {
                    const int id = y * nx + x;
                    if (cell_at_step(cf, M, x, y, t) == target_type) { d[id] = 0; q.push_back(id); }
                }
            if (include_oob) {
                for (int y = 0; y < ny; ++y)
                    for (int x = 0; x < nx; ++x) {
                        const int id = y * nx + x;
                        if (d[id] > 1 && (x == 0 || y == 0 || x == nx - 1 || y == ny - 1)) { d[id] = 1; q.push_back(id); }
                    }
            }
            static const int dx4[4] = {1, -1, 0, 0};
            static const int dy4[4] = {0, 0, 1, -1};
            size_t head = 0;
            while (head < q.size()) {
                const int cur = q[head++];
                const int cx = cur % nx, cy = cur / nx;
                const int nd = d[cur] + 1;
                for (int k = 0; k < 4; ++k) {
                    const int ax = cx + dx4[k], ay = cy + dy4[k];
                    if (ax < 0 || ay < 0 || ax >= nx || ay >= ny) continue;
                    const int nid = ay * nx + ax;
                    if (nd < d[nid]) { d[nid] = nd; q.push_back(nid); }
                }
            }
        };
        run_bfs(pit_dist, C_PIT, true);
        run_bfs(wall_dist, C_WALL, false);

        for (int id = 0; id < N; ++id) {
            if (!passable[id]) continue;
            const int cx = id % nx, cy = id / nx;
            if (cell_at_step(cf, M, cx, cy, t + cf.col_warn + 2) == C_PIT) {
                pit_dist[id] = imin(pit_dist[id], 1);
                step_pen[id] = 45;
            } else if (pit_dist[id] == 1 && wall_dist[id] == 1) step_pen[id] = 28;
            else if (pit_dist[id] == 1) step_pen[id] = 8;
            else if (wall_dist[id] == 1) step_pen[id] = 2;
        }

        patrol_pts.clear();
        const i64 cx = M.width() / 2, cy = M.height() / 2;
        auto add_near = [&](i64 px, i64 py) {
            int gx = iclamp(cell_index(px), 0, nx - 1);
            int gy = iclamp(cell_index(py), 0, ny - 1);
            int best_id = -1;
            i64 best_d = INF64;
            for (int y = std::max(0, gy - 6); y <= std::min(ny - 1, gy + 6); ++y)
                for (int x = std::max(0, gx - 6); x <= std::min(nx - 1, gx + 6); ++x) {
                    const int id = y * nx + x;
                    if (!passable[id] || pit_dist[id] <= 1) continue;
                    const i64 d = dist2(wx[id], wy[id], px, py);
                    if (d < best_d) { best_d = d; best_id = id; }
                }
            if (best_id >= 0) patrol_pts.push_back({wx[best_id], wy[best_id]});
        };
        add_near(cx, cy);
        add_near(cx / 2, cy / 2);
        add_near(cx + cx / 2, cy / 2);
        add_near(cx + cx / 2, cy + cy / 2);
        add_near(cx / 2, cy + cy / 2);
        add_near(cx, cy / 3);
        add_near(cx, M.height() - cy / 3);
        add_near(cx / 3, cy);
        add_near(M.width() - cx / 3, cy);
    }

    int nearest_passable_cell(i64 x, i64 y) const {
        int gx = iclamp(cell_index(x), 0, nx - 1);
        int gy = iclamp(cell_index(y), 0, ny - 1);
        if (passable[gy * nx + gx]) return gy * nx + gx;
        int best = -1;
        i64 bd = INF64;
        for (int rad = 1; rad <= 6 && best < 0; ++rad) {
            for (int dy = -rad; dy <= rad; ++dy)
                for (int dx = -rad; dx <= rad; ++dx) {
                    const int ax = gx + dx, ay = gy + dy;
                    if (ax < 0 || ay < 0 || ax >= nx || ay >= ny) continue;
                    const int id = ay * nx + ax;
                    if (!passable[id]) continue;
                    const i64 d = dist2(x, y, wx[id], wy[id]);
                    if (d < bd) { bd = d; best = id; }
                }
        }
        return best;
    }

    const std::vector<int>& get_dist_field(const Config& cf, const Map& M, i64 gx_mm, i64 gy_mm, i64 cur_t) {
        int cid = nearest_passable_cell(gx_mm, gy_mm);
        if (cid < 0) cid = 0;
        const int gx = cid % nx, gy = cid / nx;

        int slot = 0;
        for (int i = 0; i < 6; ++i) {
            if (cache[i].ver == map_ver && cache[i].gx == gx && cache[i].gy == gy) {
                cache[i].used_t = cur_t;
                return cache[i].dist;
            }
            if (cache[i].ver != map_ver || cache[i].used_t < cache[slot].used_t) slot = i;
        }

        CacheSlot& cs = cache[slot];
        cs.gx = gx; cs.gy = gy; cs.ver = map_ver; cs.used_t = cur_t;
        const int N = nx * ny;
        cs.dist.assign(N, -1);
        if (!passable[cid]) return cs.dist;

        std::vector<int> heap;
        heap.reserve(512);
        auto push = [&](int dv, int id) {
            heap.push_back((dv << 12) | id);
            size_t i = heap.size() - 1;
            while (i > 0) {
                size_t par = (i - 1) >> 1;
                if (heap[par] <= heap[i]) break;
                std::swap(heap[par], heap[i]);
                i = par;
            }
        };
        auto pop = [&]() {
            int top = heap[0];
            heap[0] = heap.back();
            heap.pop_back();
            size_t i = 0, sz = heap.size();
            for (;;) {
                size_t l = (i << 1) + 1, r = l + 1, s = i;
                if (l < sz && heap[l] < heap[s]) s = l;
                if (r < sz && heap[r] < heap[s]) s = r;
                if (s == i) break;
                std::swap(heap[s], heap[i]);
                i = s;
            }
            return top;
        };

        cs.dist[cid] = 0;
        push(0, cid);
        while (!heap.empty()) {
            const int top = pop();
            const int dv = top >> 12, id = top & 4095;
            if (dv != cs.dist[id]) continue;
            const int x = id % nx, y = id / nx;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int ax = x + dx, ay = y + dy;
                    if (ax < 0 || ay < 0 || ax >= nx || ay >= ny) continue;
                    const int nid = ay * nx + ax;
                    if (!passable[nid]) continue;
                    if (dx && dy) {
                        const int c1 = y * nx + ax, c2 = ay * nx + x;
                        if (!passable[c1] || !passable[c2]) continue;
                        if (circle_hits_wall(M, cf.body_r, (wx[id] + wx[nid]) / 2, (wy[id] + wy[nid]) / 2)) continue;
                    }
                    const int nd = dv + ((dx && dy) ? 14 : 10) + step_pen[nid];
                    if (cs.dist[nid] < 0 || nd < cs.dist[nid]) {
                        cs.dist[nid] = nd;
                        push(nd, nid);
                    }
                }
        }
        return cs.dist;
    }

    i64 nav_dist_mm(const std::vector<int>& dist, i64 x, i64 y, i64 gx, i64 gy) const {
        const int cid = nearest_passable_cell(x, y);
        if (cid < 0 || dist[cid] < 0) return dist_mm(x, y, gx, gy) + 50000;
        if (dist[cid] == 0) return dist_mm(x, y, gx, gy);
        const int cx = cid % nx, cy = cid / nx;
        int best_nb = cid, best_d = dist[cid];
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int ax = cx + dx, ay = cy + dy;
                if (ax < 0 || ay < 0 || ax >= nx || ay >= ny) continue;
                const int nid = ay * nx + ax;
                if (dist[nid] >= 0 && dist[nid] < best_d) { best_d = dist[nid]; best_nb = nid; }
            }
        return i64(best_d) * 50 + dist_mm(x, y, wx[best_nb], wy[best_nb]);
    }
};

// ------------------------------------------------------------------ Threats & Exact Rewind-Sweep Sim
struct KnifeThreat {
    int owner = -1;
    int slot = -1;
    bool is_back = false;
    bool is_rewind_speed = false; // Flying at ~1500mm/step!
    bool is_imminent = false;
    bool is_primed = false;
    i64 x0[SIM_H] = {}, y0[SIM_H] = {}, x1[SIM_H] = {}, y1[SIM_H] = {};
    uint8_t active[SIM_H] = {};
};

struct EnemySweepSim {
    int owner = -1;
    i64 wcd = 0;
    bool speculative = false;
    i64 x0[SWEEP_H] = {}, y0[SWEEP_H] = {}, x1[SWEEP_H] = {}, y1[SWEEP_H] = {};
    uint8_t active[SWEEP_H] = {};
};

struct EnemyTrack {
    bool alive = false;
    bool vis_now = false;
    i64 x = 0, y = 0;
    i64 vx = 0, vy = 0;
    i64 svx = 0, svy = 0;
    int straight_run_ticks = 0; // Consecutive ticks running in a consistent direction
    i64 st = S_FREE;
    i64 timer = 0;
    i64 ax = 0, ay = 0;
    i64 cd = 0, tcd = 0, rcd = 0, wcd = 0;
    i64 hand = 0;
    i64 safe = 0, expose = 0, amp = 0, hold = 0;
    i64 rw_on = 0, rwx = 0, rwy = 0;
    bool has_rwx = false;
    bool kick_protected_now = false;
    bool wall_dazed = false;
    i64 last_seen_t = -1000;
    i64 last_obs_x = 0, last_obs_y = 0;
    bool has_prev_obs = false;
    i64 est_x = 0, est_y = 0;
    i64 unc_r = 0;
    int hn = 0;
    i64 hx[MAXH] = {}, hy[MAXH] = {};
    i64 prev_kn_st[MAXK] = {};
    i64 kicked_by_me_at = -100;
    i64 kicked_by_me_until = -1;
    i64 kick_init_x = 0, kick_init_y = 0, kick_init_vx = 0, kick_init_vy = 0;
    i64 fx[SIM_H + 1] = {}, fy[SIM_H + 1] = {};
    i64 fst[SIM_H + 1] = {};
    i64 fsafe[SIM_H + 1] = {};
    i64 famp[SIM_H + 1] = {};
    bool f_in_stun[SIM_H + 1] = {};
};

struct ClearanceInfo {
    bool exact_hit = false;
    bool soft_hit = false;
    bool fast_back_near = false;
    i64 min_clear = 10000;
};

struct Bot {
    NavGrid nav;
    EnemyTrack tr[MAXP];
    std::vector<KnifeThreat> threats;
    std::vector<EnemySweepSim> enemy_sweeps;
    bool any_active_enemy_back = false;
    int map_ver = 0;
    i64 prev_whp[MAXOBJ] = {};
    i64 prev_fallen = 0;
    i64 prev_warn = -1;
    bool initialized = false;

    i64 my_hist_x[MAX_DELAY + 4] = {}, my_hist_y[MAX_DELAY + 4] = {};
    int my_hist_n = 0;

    i64 last_kill_t = 0;
    i64 last_combat_t = 0;
    int prev_alive_cnt = 0;
    int patrol_idx = 0;
    i64 prev_amp_on = 0;
    i64 prev_my_hold = 0;

    i64 prev_me_st = S_FREE, prev_me_timer = 0;
    i64 prev_me_x = 0, prev_me_y = 0, prev_me_ax = 0, prev_me_ay = 0;

    void init(const GameInfo& gi) {
        const Map& M = gi.M();
        map_ver = 0;
        for (int i = 0; i < MAXOBJ; ++i) prev_whp[i] = wall_max_hp(gi.cfg, M, i);
        nav.rebuild(gi.cfg, M, 0, map_ver);
        for (int k = 0; k < gi.n; ++k) {
            tr[k] = EnemyTrack();
            tr[k].alive = true;
            tr[k].x = tr[k].est_x = tr[k].last_obs_x = gi.spx[k];
            tr[k].y = tr[k].est_y = tr[k].last_obs_y = gi.spy[k];
            tr[k].rwx = gi.spx[k]; tr[k].rwy = gi.spy[k]; tr[k].has_rwx = true;
            tr[k].wcd = gi.cfg.rewind_start;
            tr[k].hand = gi.cfg.knives;
            tr[k].unc_r = 200;
            for (int i = 0; i < MAXK; ++i) tr[k].prev_kn_st[i] = KN_HAND;
        }
        prev_alive_cnt = gi.n;
        prev_fallen = 0; prev_warn = -1;
        last_kill_t = 0; last_combat_t = 0; patrol_idx = 0;
        prev_amp_on = 0; prev_my_hold = 0; my_hist_n = 0;
        prev_me_st = S_FREE; prev_me_timer = 0;
        initialized = true;
    }

    // ------------------------------------------------------------------ Update World Model
    void update_world(const GameInfo& gi, const Obs& o) {
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        const int KN = int(iclamp(cf.knives, 1, MAXK));

        bool map_changed = false;
        for (int i = 0; i < o.nobj; ++i) {
            if (prev_whp[i] > 0 && o.whp[i] <= 0) map_changed = true;
            prev_whp[i] = o.whp[i];
        }
        i64 cur_fallen = 0, cur_warn = -1;
        collapse_state(cf, M, o.t, cur_fallen, cur_warn);
        if (cur_fallen != prev_fallen || cur_warn != prev_warn) {
            prev_fallen = cur_fallen;
            prev_warn = cur_warn;
            map_changed = true;
        }
        if (map_changed) {
            ++map_ver;
            nav.rebuild(cf, M, o.t, map_ver);
        }

        int alive_cnt = 0;
        for (int k = 0; k < o.n; ++k) alive_cnt += o.p[k].alive ? 1 : 0;
        if (alive_cnt < prev_alive_cnt) {
            last_kill_t = o.t; last_combat_t = o.t; prev_alive_cnt = alive_cnt;
        }

        if (my_hist_n < MAX_DELAY + 2) {
            my_hist_x[my_hist_n] = me.x; my_hist_y[my_hist_n] = me.y; ++my_hist_n;
        } else {
            for (int i = 1; i < my_hist_n; ++i) { my_hist_x[i - 1] = my_hist_x[i]; my_hist_y[i - 1] = my_hist_y[i]; }
            my_hist_x[my_hist_n - 1] = me.x; my_hist_y[my_hist_n - 1] = me.y;
        }
        const int d_idx = std::max(0, my_hist_n - 1 - int(cf.delay));
        const i64 my_delayed_x = my_hist_x[d_idx];
        const i64 my_delayed_y = my_hist_y[d_idx];

        const bool i_just_fired_kick = (prev_me_st == S_KICK && prev_me_timer == 1 && me.st == S_KICKED);
        if (i_just_fired_kick) {
            for (int k = 0; k < o.n; ++k) {
                EnemyTrack& E = tr[k];
                if (!E.alive || !E.vis_now || k == o.seat || is_mate(gi, k)) continue;
                if (E.kick_protected_now || E.st == S_REWIND || E.safe > 0 || overload_invuln_at(cf, E.amp, 0)) continue;
                const i64 ex = E.fx[1], ey = E.fy[1];
                const i64 dx = ex - me.x, dy = ey - me.y;
                const i64 dd = dx * dx + dy * dy;
                if (dd > cf.kick_reach * cf.kick_reach) continue;
                const i64 dl = isqrt(dd);
                if (dl > cf.body_r && (dx * prev_me_ax + dy * prev_me_ay) * 1000 < cf.kick_cos * dl * UNIT) continue;
                if (wall_between(M, me.x, me.y, ex, ey)) continue;
                E.kicked_by_me_at = o.t - 1;
                E.kicked_by_me_until = o.t + cf.kick_stun + cf.wall_daze;
                E.kick_init_x = ex; E.kick_init_y = ey;
                if (!scale_to(dx, dy, cf.kick_v, E.kick_init_vx, E.kick_init_vy))
                    scale_to(prev_me_ax, prev_me_ay, cf.kick_v, E.kick_init_vx, E.kick_init_vy);
            }
        }
        prev_me_st = me.st; prev_me_timer = me.timer;
        prev_me_x = me.x; prev_me_y = me.y; prev_me_ax = me.ax; prev_me_ay = me.ay;

        bool amp_stolen_hidden = (prev_amp_on == 1 && o.amp_on == 0 && me.amp < cf.amp_dur - 2);
        if (amp_stolen_hidden) {
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !o.p[k].alive || !o.p[k].vis) continue;
                if (o.p[k].amp >= cf.amp_dur - cf.delay - 3) amp_stolen_hidden = false;
            }
        }
        prev_amp_on = o.amp_on;

        bool amp_contested_hidden = false;
        if (o.amp_on && dist2(me.x, me.y, M.width() / 2, M.height() / 2) <= cf.amp_r * cf.amp_r &&
            me.st != S_STUN && me.st != S_REWIND && me.hold == prev_my_hold) {
            bool vis_inside = false;
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !o.p[k].alive || !o.p[k].vis) continue;
                if (dist2(o.p[k].x, o.p[k].y, M.width() / 2, M.height() / 2) <= (cf.amp_r + 600) * (cf.amp_r + 600))
                    vis_inside = true;
            }
            if (!vis_inside) amp_contested_hidden = true;
        }
        prev_my_hold = me.hold;

        threats.clear();
        enemy_sweeps.clear();
        any_active_enemy_back = false;
        const i64 delay_steps = imin(o.t, cf.delay);

        for (int k = 0; k < o.n; ++k) {
            EnemyTrack& E = tr[k];
            const Player& P = o.p[k];
            E.alive = (P.alive != 0);
            if (!E.alive || k == o.seat || is_mate(gi, k)) {
                E.vis_now = false;
                continue;
            }

            int kn_hand = 0;
            for (int i = 0; i < KN; ++i)
                if (o.kn[k][i].st == KN_HAND) ++kn_hand;

            if (P.vis) {
                E.vis_now = true;
                E.last_seen_t = o.t;
                E.unc_r = (P.st == S_STUN || P.st == S_REWIND || P.st == S_DASH) ? 0 : 280;

                // Only update running smoothed velocity during normal walking states (avoid dash/stun/rewind corruption!)
                if (P.st == S_FREE || P.st == S_THROW || P.st == S_THROWN) {
                    if (E.has_prev_obs) {
                        const i64 dx = P.x - E.last_obs_x, dy = P.y - E.last_obs_y;
                        const i64 dl = ilen(dx, dy);
                        const i64 sl = ilen(E.svx, E.svy);
                        if (dl <= rdiv(cf.run_v * cf.amp_speed, 100) + 100) {
                            if (dl >= 100 && sl >= 100 && (dx * E.svx + dy * E.svy) * 10 > 8 * dl * sl) {
                                E.straight_run_ticks = std::min(20, E.straight_run_ticks + 1);
                            } else {
                                E.straight_run_ticks = 0;
                            }
                            E.svx = (E.svx * 2 + dx * 3) / 5;
                            E.svy = (E.svy * 2 + dy * 3) / 5;
                        } else {
                            E.svx = P.vx; E.svy = P.vy; E.straight_run_ticks = 0;
                        }
                    } else {
                        E.svx = P.vx; E.svy = P.vy; E.straight_run_ticks = 0;
                    }
                } else {
                    E.svx = 0; E.svy = 0; E.straight_run_ticks = 0;
                }
                E.last_obs_x = P.x; E.last_obs_y = P.y; E.has_prev_obs = true;

                if (P.st != S_REWIND) {
                    if (E.rw_on) E.hn = 0;
                    if (E.hn > cf.rewind_back) {
                        for (int i = 1; i < E.hn; ++i) { E.hx[i - 1] = E.hx[i]; E.hy[i - 1] = E.hy[i]; }
                        --E.hn;
                    }
                    E.hx[E.hn] = P.x; E.hy[E.hn] = P.y; ++E.hn;
                }
                if (P.rwx || P.rwy) {
                    E.rwx = P.rwx; E.rwy = P.rwy; E.has_rwx = true;
                    if (E.hn > 0 && P.rw_on) { E.hx[0] = P.rwx; E.hy[0] = P.rwy; }
                } else if (E.hn >= cf.rewind_back) {
                    E.rwx = E.hx[0]; E.rwy = E.hy[0]; E.has_rwx = true;
                }

                if (P.st == S_STUN && o.t - E.kicked_by_me_at <= cf.delay + 4) {
                    E.kicked_by_me_until = o.t + P.timer + (P.vx == 0 && P.vy == 0 ? 0 : cf.wall_daze);
                }

                i64 px = P.x, py = P.y, pvx = P.vx, pvy = P.vy;
                i64 pst = P.st, ptimer = P.timer, pax = P.ax, pay = P.ay;
                i64 pcd = P.cd, ptcd = P.tcd, prcd = P.rcd, pwcd = P.wcd;
                i64 psafe = P.safe, pexpose = P.expose, pamp = P.amp, phold = P.hold;
                i64 phand = P.hand;
                bool pwall_daze = (pst == S_STUN && pvx == 0 && pvy == 0);

                bool released_in_delay = false;
                i64 rel_x = 0, rel_y = 0, rel_ax = 0, rel_ay = 0;
                int rel_age_at_now = 0;

                const bool synthetic_kick = (E.kicked_by_me_at >= o.t - cf.delay && E.kicked_by_me_at < o.t &&
                                             P.st != S_STUN && P.st != S_REWIND);

                for (i64 s = 0; s < delay_steps; ++s) {
                    const i64 tt = o.t - delay_steps + s;
                    const bool bst = pamp > 0;
                    if (synthetic_kick && tt == E.kicked_by_me_at + 1) {
                        px = E.kick_init_x; py = E.kick_init_y;
                        pvx = E.kick_init_vx; pvy = E.kick_init_vy;
                        pst = S_STUN; ptimer = cf.kick_stun; pax = pay = 0; pwall_daze = false;
                    }
                    if (pst == S_REWIND) {
                        const i64 dur = cf.rewind_dur, i = dur - ptimer + 1;
                        if (E.hn >= 2) {
                            const i64 N = E.hn, num = (N - 1) * (dur - i);
                            const i64 j = iclamp(num / dur, 0, N - 1), r = num % dur;
                            i64 nx = E.hx[j], ny = E.hy[j];
                            if (r && j + 1 < N) {
                                nx += rdiv((E.hx[j + 1] - E.hx[j]) * r, dur);
                                ny += rdiv((E.hy[j + 1] - E.hy[j]) * r, dur);
                            }
                            pvx = nx - px; pvy = ny - py; px = nx; py = ny;
                        } else if (ptimer > 0) {
                            px += rdiv(E.rwx - px, ptimer); py += rdiv(E.rwy - py, ptimer);
                        }
                    } else if (pst == S_DASH && ptimer > cf.dash_post && ptimer <= cf.dash_t + cf.dash_post) {
                        i64 vx = rdiv(pax * cf.dash_v, UNIT), vy = rdiv(pay * cf.dash_v, UNIT);
                        move_body(M, cf.body_r, px, py, vx, vy);
                        if (ptimer == cf.dash_post + 1) {
                            pvx = rdiv(vx * cf.run_v, imax(1, cf.dash_v));
                            pvy = rdiv(vy * cf.run_v, imax(1, cf.dash_v));
                        } else { pvx = vx; pvy = vy; }
                    } else if (pst == S_STUN) {
                        i64 vx = pvx, vy = pvy;
                        const i64 vx0 = vx, vy0 = vy;
                        move_body(M, cf.body_r, px, py, vx, vy);
                        if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
                            pvx = pvy = 0; ptimer = imax(ptimer, cf.wall_daze + 1); pwall_daze = true;
                        } else {
                            pvx = rdiv(vx * cf.kick_keep, 1000); pvy = rdiv(vy * cf.kick_keep, 1000);
                        }
                    } else if (pst == S_THROW || pst == S_THROWN) {
                        i64 nx = px, ny = py, nvx = pvx, nvy = pvy;
                        step_walk_exact(cf, M, nx, ny, nvx, nvy, E.svx * 4, E.svy * 4, cf.throw_move, bst);
                        if (!point_in_pit(cf, M, nx, ny, tt)) { px = nx; py = ny; pvx = nvx; pvy = nvy; }
                    } else if (pst == S_FREE) {
                        i64 nx = px, ny = py, nvx = pvx, nvy = pvy;
                        i64 mx = (ilen(E.svx, E.svy) > 30) ? E.svx * 5 : 0;
                        i64 my = (ilen(E.svx, E.svy) > 30) ? E.svy * 5 : 0;
                        step_walk_exact(cf, M, nx, ny, nvx, nvy, mx, my, 100, bst);
                        if (!point_in_pit(cf, M, nx, ny, tt)) { px = nx; py = ny; pvx = nvx; pvy = nvy; }
                    } else {
                        step_walk_exact(cf, M, px, py, pvx, pvy, 0, 0, 0, bst);
                    }

                    if (pst != S_FREE && --ptimer <= 0) {
                        if (pst == S_REWIND) {
                            px = E.rwx; py = E.rwy; pvx = pvy = 0; psafe = cf.rewind_safe + 1;
                            pwcd = (bst ? (cf.rewind_cd * cf.amp_cd + 99) / 100 : cf.rewind_cd) + 1;
                            pst = S_FREE; ptimer = 0; pax = pay = 0;
                        } else if (pst == S_THROW) {
                            // NOTE: S_THROW release happens in pass==0 BEFORE S_KICK in pass==1!
                            // So even if our kick fired on the SAME step tt == kicked_by_me_at, this knife STILL released!
                            if (phand > 0 && !circle_hits_wall(M, cf.body_r, px, py)) {
                                released_in_delay = true;
                                rel_x = px; rel_y = py; rel_ax = pax; rel_ay = pay;
                                rel_age_at_now = int(delay_steps - 1 - s);
                                --phand; pst = S_THROWN; ptimer = cf.throw_post;
                                if (ptimer <= 0) { pst = S_FREE; pax = pay = 0; }
                            } else { pst = S_FREE; ptimer = 0; pax = pay = 0; }
                        } else if (pst == S_KICK) {
                            pst = S_KICKED; ptimer = cf.kick_post;
                            if (ptimer <= 0) { pst = S_FREE; pax = pay = 0; }
                        } else if (pst == S_STUN) {
                            pst = S_FREE; ptimer = 2; pax = pay = 0; pwall_daze = false;
                        } else { pst = S_FREE; ptimer = 0; pax = pay = 0; }
                    }
                    if (pst == S_FREE && ptimer > 0) --ptimer;
                    if (pexpose > 0) --pexpose;
                    if (pcd > 0) --pcd;
                    if (ptcd > 0) --ptcd;
                    if (prcd > 0) --prcd;
                    if (pwcd > 0 && pwcd < REWIND_SPENT) --pwcd;
                    if (psafe > 0) --psafe;
                    if (pamp > 0) --pamp;
                }

                if (synthetic_kick && E.kicked_by_me_at == o.t - 1) {
                    px = E.kick_init_x; py = E.kick_init_y;
                    pvx = E.kick_init_vx; pvy = E.kick_init_vy;
                    pst = S_STUN; ptimer = cf.kick_stun; pax = pay = 0; pwall_daze = false;
                }

                E.x = E.est_x = px; E.y = E.est_y = py; E.vx = pvx; E.vy = pvy;
                E.st = pst; E.timer = ptimer; E.ax = pax; E.ay = pay;
                E.cd = pcd; E.tcd = ptcd; E.rcd = prcd; E.wcd = pwcd; E.hand = phand;
                E.safe = psafe; E.expose = pexpose; E.amp = pamp; E.hold = phold;
                E.rw_on = (pst == S_REWIND) ? 1 : 0;
                E.kick_protected_now = (pst == S_STUN || (pst == S_FREE && ptimer > 0));
                E.wall_dazed = pwall_daze;
                if (pst != S_STUN && o.t > E.kicked_by_me_at + cf.delay + 1) E.kicked_by_me_until = -1;

                // Always keep imminent knife released during delay (even if our kick fired on the exact same tick!)
                if (released_in_delay) {
                    KnifeThreat kt;
                    kt.owner = k; kt.slot = -1; kt.is_imminent = true;
                    i64 kx = rel_x, ky = rel_y, kleft = cf.range;
                    bool alive_k = true;
                    for (int a = 0; a < rel_age_at_now && alive_k; ++a) {
                        const i64 m1 = imin(cf.knife_v, kleft);
                        i64 nx = kx + rdiv(rel_ax * m1, UNIT), ny = ky + rdiv(rel_ay * m1, UNIT);
                        kleft -= m1;
                        i64 hx, hy;
                        if (seg_wall(M, kx, ky, nx, ny, hx, hy) || kleft <= 0) alive_k = false;
                        kx = nx; ky = ny;
                    }
                    if (alive_k) {
                        for (int s = 0; s < SIM_H; ++s) {
                            const i64 m1 = imin(cf.knife_v, kleft);
                            i64 nx = kx + rdiv(rel_ax * m1, UNIT), ny = ky + rdiv(rel_ay * m1, UNIT);
                            kleft -= m1;
                            i64 hx, hy;
                            bool hitw = seg_wall(M, kx, ky, nx, ny, hx, hy);
                            if (hitw) { nx = hx; ny = hy; }
                            kt.active[s] = 1; kt.x0[s] = kx; kt.y0[s] = ky; kt.x1[s] = nx; kt.y1[s] = ny;
                            kx = nx; ky = ny;
                            if (hitw || kleft <= 0) break;
                        }
                        threats.push_back(kt);
                    }
                }

                // Forecast enemy trajectory s = 0..SIM_H
                {
                    i64 fx = E.x, fy = E.y, fvx = E.vx, fvy = E.vy;
                    i64 fst = E.st, ftimer = E.timer, fax = E.ax, fay = E.ay;
                    i64 fsafe = E.safe, famp = E.amp;
                    bool imminent_added = false;
                    for (int s = 0; s <= SIM_H; ++s) {
                        E.fx[s] = fx; E.fy[s] = fy; E.fst[s] = fst; E.fsafe[s] = fsafe; E.famp[s] = famp;
                        if (s == SIM_H) break;
                        const bool bst = famp > 0;
                        if (fst == S_REWIND) {
                            const i64 dur = cf.rewind_dur, i = dur - ftimer + 1;
                            if (E.hn >= 2) {
                                const i64 N = E.hn, num = (N - 1) * (dur - i);
                                const i64 j = iclamp(num / dur, 0, N - 1), r = num % dur;
                                i64 nx = E.hx[j], ny = E.hy[j];
                                if (r && j + 1 < N) {
                                    nx += rdiv((E.hx[j + 1] - E.hx[j]) * r, dur);
                                    ny += rdiv((E.hy[j + 1] - E.hy[j]) * r, dur);
                                }
                                fvx = nx - fx; fvy = ny - fy; fx = nx; fy = ny;
                            } else if (ftimer > 0) {
                                fx += rdiv(E.rwx - fx, ftimer); fy += rdiv(E.rwy - fy, ftimer);
                            }
                        } else if (fst == S_DASH && ftimer > cf.dash_post && ftimer <= cf.dash_t + cf.dash_post) {
                            i64 vx = rdiv(fax * cf.dash_v, UNIT), vy = rdiv(fay * cf.dash_v, UNIT);
                            move_body(M, cf.body_r, fx, fy, vx, vy);
                            if (ftimer == cf.dash_post + 1) {
                                fvx = rdiv(vx * cf.run_v, imax(1, cf.dash_v));
                                fvy = rdiv(vy * cf.run_v, imax(1, cf.dash_v));
                            } else { fvx = vx; fvy = vy; }
                        } else if (fst == S_STUN) {
                            i64 vx = fvx, vy = fvy;
                            const i64 vx0 = vx, vy0 = vy;
                            move_body(M, cf.body_r, fx, fy, vx, vy);
                            if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
                                fvx = fvy = 0; ftimer = imax(ftimer, cf.wall_daze + 1);
                            } else {
                                fvx = rdiv(vx * cf.kick_keep, 1000); fvy = rdiv(vy * cf.kick_keep, 1000);
                            }
                        } else if (fst == S_THROW || fst == S_THROWN) {
                            i64 nx = fx, ny = fy, nvx = fvx, nvy = fvy;
                            step_walk_exact(cf, M, nx, ny, nvx, nvy, E.svx * 4, E.svy * 4, cf.throw_move, bst);
                            if (!point_in_pit(cf, M, nx, ny, o.t + s)) { fx = nx; fy = ny; fvx = nvx; fvy = nvy; }
                        } else if (fst == S_FREE) {
                            const i64 damp = std::max<i64>(0, 10 - s);
                            i64 nx = fx, ny = fy, nvx = fvx, nvy = fvy;
                            i64 mx = (ilen(E.svx, E.svy) > 30) ? E.svx * damp : 0;
                            i64 my = (ilen(E.svx, E.svy) > 30) ? E.svy * damp : 0;
                            step_walk_exact(cf, M, nx, ny, nvx, nvy, mx, my, 100, bst);
                            if (!point_in_pit(cf, M, nx, ny, o.t + s)) { fx = nx; fy = ny; fvx = nvx; fvy = nvy; }
                        } else {
                            step_walk_exact(cf, M, fx, fy, fvx, fvy, 0, 0, 0, bst);
                        }

                        if (fst != S_FREE && --ftimer <= 0) {
                            if (fst == S_REWIND) {
                                fx = E.rwx; fy = E.rwy; fvx = fvy = 0; fsafe = cf.rewind_safe + 1;
                                fst = S_FREE; ftimer = 0; fax = fay = 0;
                            } else if (fst == S_THROW) {
                                if (!imminent_added && E.hand > 0 && !circle_hits_wall(M, cf.body_r, fx, fy)) {
                                    imminent_added = true;
                                    KnifeThreat kt;
                                    kt.owner = k; kt.slot = -1; kt.is_imminent = true;
                                    i64 kx = fx, ky = fy, kleft = cf.range;
                                    for (int ks = s + 1; ks < SIM_H; ++ks) {
                                        const i64 m1 = imin(cf.knife_v, kleft);
                                        i64 nx = kx + rdiv(fax * m1, UNIT), ny = ky + rdiv(fay * m1, UNIT);
                                        kleft -= m1;
                                        i64 hx, hy;
                                        bool hitw = seg_wall(M, kx, ky, nx, ny, hx, hy);
                                        if (hitw) { nx = hx; ny = hy; }
                                        kt.active[ks] = 1; kt.x0[ks] = kx; kt.y0[ks] = ky; kt.x1[ks] = nx; kt.y1[ks] = ny;
                                        kx = nx; ky = ny;
                                        if (hitw || kleft <= 0) break;
                                    }
                                    threats.push_back(kt);
                                }
                                fst = S_THROWN; ftimer = cf.throw_post;
                                if (ftimer <= 0) { fst = S_FREE; fax = fay = 0; }
                            } else if (fst == S_KICK) {
                                fst = S_KICKED; ftimer = cf.kick_post;
                                if (ftimer <= 0) { fst = S_FREE; fax = fay = 0; }
                            } else if (fst == S_STUN) {
                                fst = S_FREE; ftimer = 2; fax = fay = 0;
                            } else { fst = S_FREE; ftimer = 0; fax = fay = 0; }
                        }
                        E.f_in_stun[s] = (fst == S_STUN);
                        if (fst == S_FREE && ftimer > 0) --ftimer;
                        if (fsafe > 0) --fsafe;
                        if (famp > 0) --famp;
                    }
                }
            } else {
                E.vis_now = false; E.has_prev_obs = false; E.hand = kn_hand;
                E.st = S_FREE; E.timer = 0; E.straight_run_ticks = 0;
                E.safe = imax(0, E.safe - 1); E.cd = imax(0, E.cd - 1);
                E.tcd = imax(0, E.tcd - 1); E.rcd = imax(0, E.rcd - 1);
                if (E.wcd > 0 && E.wcd < REWIND_SPENT) --E.wcd;
                E.amp = imax(0, E.amp - 1);
                E.unc_r = imin(9000, E.unc_r + 180);

                for (int i = 0; i < KN; ++i) {
                    const Knife& D = o.kn[k][i];
                    if (D.st == KN_OUT && (E.prev_kn_st[i] == KN_HAND || D.age <= 2)) {
                        const i64 back_d = D.age * cf.knife_v;
                        i64 ox = D.x - rdiv(D.vx * back_d, UNIT), oy = D.y - rdiv(D.vy * back_d, UNIT);
                        int cid = nav.nearest_passable_cell(ox, oy);
                        if (cid >= 0) { E.est_x = nav.wx[cid]; E.est_y = nav.wy[cid]; E.unc_r = 700; E.last_seen_t = o.t; }
                    } else if (D.st == KN_BACK && (D.vx || D.vy)) {
                        i64 ux = 0, uy = 0;
                        if (scale_to(D.vx, D.vy, 1000, ux, uy)) {
                            i64 best_x = E.est_x, best_y = E.est_y, best_score = INF64;
                            for (i64 dist = 1000; dist <= 16000; dist += 500) {
                                const i64 rx = D.x + rdiv(ux * dist, 1000), ry = D.y + rdiv(uy * dist, 1000);
                                if (rx <= 0 || ry <= 0 || rx >= M.width() || ry >= M.height()) break;
                                if (!is_standable_safe(cf, M, rx, ry, o.t)) continue;
                                if (!raw_los_visible(cf, M, o.t, my_delayed_x, my_delayed_y, rx, ry, false)) {
                                    const i64 sc = dist_mm(rx, ry, E.est_x, E.est_y);
                                    if (sc < best_score) { best_score = sc; best_x = rx; best_y = ry; }
                                }
                            }
                            if (best_score < INF64) { E.est_x = best_x; E.est_y = best_y; E.unc_r = 900; E.last_seen_t = o.t; }
                        }
                    }
                }
                if (amp_stolen_hidden || amp_contested_hidden) {
                    E.est_x = M.width() / 2; E.est_y = M.height() / 2; E.unc_r = 800; E.last_seen_t = o.t;
                }
                if (raw_los_visible(cf, M, o.t, my_delayed_x, my_delayed_y, E.est_x, E.est_y, true) &&
                    dist_mm(my_delayed_x, my_delayed_y, E.est_x, E.est_y) < 12000) {
                    const int gx = iclamp(cell_index(E.est_x), 0, M.nx - 1);
                    const int gy = iclamp(cell_index(E.est_y), 0, M.ny - 1);
                    int best_id = -1;
                    i64 best_d = INF64;
                    for (int y = std::max(0, gy - 8); y <= std::min(M.ny - 1, gy + 8); y += 2)
                        for (int x = std::max(0, gx - 8); x <= std::min(M.nx - 1, gx + 8); x += 2) {
                            const int id = y * M.nx + x;
                            if (!nav.passable[id] || nav.pit_dist[id] <= 1) continue;
                            if (!raw_los_visible(cf, M, o.t, my_delayed_x, my_delayed_y, nav.wx[id], nav.wy[id], true)) {
                                const i64 d = dist2(nav.wx[id], nav.wy[id], E.est_x, E.est_y);
                                if (d < best_d) { best_d = d; best_id = id; }
                            }
                        }
                    if (best_id >= 0 && o.t - E.last_seen_t < 80) { E.est_x = nav.wx[best_id]; E.est_y = nav.wy[best_id]; }
                    else if (!nav.patrol_pts.empty()) {
                        if (dist_mm(me.x, me.y, nav.patrol_pts[patrol_idx].first, nav.patrol_pts[patrol_idx].second) < 2500)
                            patrol_idx = (patrol_idx + 1) % int(nav.patrol_pts.size());
                        E.est_x = nav.patrol_pts[patrol_idx].first; E.est_y = nav.patrol_pts[patrol_idx].second;
                    }
                }
                E.x = E.est_x; E.y = E.est_y; E.vx = E.vy = 0;
                for (int s = 0; s <= SIM_H; ++s) {
                    E.fx[s] = E.x; E.fy[s] = E.y; E.fst[s] = S_FREE; E.fsafe[s] = 0; E.famp[s] = 0; E.f_in_stun[s] = false;
                }
            }

            // Exact 6-tick simulation of what happens IF enemy k presses SK_REWIND right now!
            // Always run even if enemy has been hidden > 25 ticks (using est_x/est_y), and include KN_BACK too!
            if (E.wcd <= 12 && E.st != S_REWIND) {
                i64 ehx[MAXH], ehy[MAXH];
                i64 ehn = E.hn;
                if (ehn >= 2) {
                    for (int idx = 0; idx < ehn; ++idx) { ehx[idx] = E.hx[idx]; ehy[idx] = E.hy[idx]; }
                    if (E.has_rwx) { ehx[0] = E.rwx; ehy[0] = E.rwy; }
                    if ((ehx[ehn - 1] != E.x || ehy[ehn - 1] != E.y) && ehn < MAXH) {
                        ehx[ehn] = E.x; ehy[ehn] = E.y; ++ehn;
                    }
                } else {
                    ehx[0] = E.has_rwx ? E.rwx : E.x; ehy[0] = E.has_rwx ? E.rwy : E.y;
                    ehx[1] = E.x; ehy[1] = E.y; ehn = 2;
                }
                i64 erx[SWEEP_H], ery[SWEEP_H];
                const i64 dur = cf.rewind_dur;
                for (int s = 0; s < SWEEP_H; ++s) {
                    const i64 num = (ehn - 1) * (dur - (s + 1));
                    const i64 j = iclamp(num / dur, 0, ehn - 1), r = num % dur;
                    i64 nx = ehx[j], ny = ehy[j];
                    if (r && j + 1 < ehn) {
                        nx += rdiv((ehx[j + 1] - ehx[j]) * r, dur);
                        ny += rdiv((ehy[j + 1] - ehy[j]) * r, dur);
                    }
                    erx[s] = nx; ery[s] = ny;
                }

                for (int i = 0; i < KN; ++i) {
                    const Knife& D = o.kn[k][i];
                    if (D.st != KN_GROUND && D.st != KN_OUT && D.st != KN_BACK) continue;
                    i64 kx = D.x, ky = D.y;
                    if (D.st == KN_OUT) {
                        const i64 m1 = imin(D.left, cf.knife_v * delay_steps);
                        i64 nx = kx + rdiv(D.vx * m1, UNIT), ny = ky + rdiv(D.vy * m1, UNIT);
                        i64 hx, hy;
                        if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { nx = hx; ny = hy; }
                        kx = nx; ky = ny;
                    } else if (D.st == KN_BACK) {
                        // Advance KN_BACK forward delay_steps at recall_v
                        for (i64 ds = 0; ds < delay_steps; ++ds) {
                            const i64 gx = E.x - kx, gy = E.y - ky, gl = ilen(gx, gy);
                            if (gl <= cf.recall_v) { kx = E.x; ky = E.y; break; }
                            i64 nx = kx + rdiv(gx * cf.recall_v, gl), ny = ky + rdiv(gy * cf.recall_v, gl);
                            i64 hx, hy;
                            if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { kx = hx; ky = hy; break; }
                            kx = nx; ky = ny;
                        }
                    }
                    EnemySweepSim sw;
                    sw.owner = k; sw.wcd = E.wcd;
                    bool any_seg = false;
                    const i64 rv = imax(cf.rewind_kv, cf.recall_v);
                    for (int s = 0; s < SWEEP_H; ++s) {
                        const i64 gx = erx[s] - kx, gy = ery[s] - ky;
                        const i64 gl = ilen(gx, gy);
                        i64 nx, ny;
                        bool reach = false;
                        if (gl <= rv) { nx = erx[s]; ny = ery[s]; reach = true; }
                        else { nx = kx + rdiv(gx * rv, gl); ny = ky + rdiv(gy * rv, gl); }
                        i64 hx, hy;
                        bool hitw = seg_wall(M, kx, ky, nx, ny, hx, hy);
                        if (hitw) { nx = hx; ny = hy; reach = false; }
                        sw.active[s] = 1; sw.x0[s] = kx; sw.y0[s] = ky; sw.x1[s] = nx; sw.y1[s] = ny;
                        any_seg = true;
                        kx = nx; ky = ny;
                        if (hitw || reach || gl <= cf.catch_r) break;
                    }
                    if (any_seg) enemy_sweeps.push_back(sw);
                    // If enemy was partly occluded (incomplete E.hn) and anchor E.rwx differs from E.x,
                    // also guard the straight-line anchor interpolation sweep so early/occluded rewinds don't ambush us!
                    if (E.wcd <= 6 && E.has_rwx && E.hn < cf.rewind_back - 10 &&
                        dist_mm(E.x, E.y, E.rwx, E.rwy) > 1500) {
                        i64 akx = D.x, aky = D.y;
                        EnemySweepSim sw2;
                        sw2.owner = k; sw2.wcd = E.wcd; sw2.speculative = true;
                        bool any2 = false;
                        for (int s = 0; s < 4; ++s) {
                            const i64 tx = E.x + rdiv((E.rwx - E.x) * (s + 1), dur);
                            const i64 ty = E.y + rdiv((E.rwy - E.y) * (s + 1), dur);
                            const i64 gx = tx - akx, gy = ty - aky, gl = ilen(gx, gy);
                            i64 nx = (gl <= rv) ? tx : (akx + rdiv(gx * rv, gl));
                            i64 ny = (gl <= rv) ? ty : (aky + rdiv(gy * rv, gl));
                            i64 hx, hy;
                            bool hitw = seg_wall(M, akx, aky, nx, ny, hx, hy);
                            if (hitw) { nx = hx; ny = hy; }
                            sw2.active[s] = 1; sw2.x0[s] = akx; sw2.y0[s] = aky; sw2.x1[s] = nx; sw2.y1[s] = ny;
                            any2 = true;
                            akx = nx; aky = ny;
                            if (hitw || gl <= cf.catch_r) break;
                        }
                        if (any2) enemy_sweeps.push_back(sw2);
                    }
                    // If enemy is HIDDEN with wcd <= 6, also guard a 2000mm bubble around their grounded knife
                    // (since we don't know their exact angle of pull!)
                    if (!E.vis_now && E.wcd <= 6 && D.st == KN_GROUND) {
                        EnemySweepSim bubble;
                        bubble.owner = k; bubble.wcd = E.wcd;
                        bubble.active[0] = 1;
                        bubble.x0[0] = D.x; bubble.y0[0] = D.y;
                        bubble.x1[0] = D.x; bubble.y1[0] = D.y;
                        enemy_sweeps.push_back(bubble);
                    }
                }
            }

            // Project observed enemy knives forward delay_steps + SIM_H (with DUAL-RAY for fast/occluded KN_BACK!)
            for (int i = 0; i < KN; ++i) {
                const Knife& D = o.kn[k][i];
                E.prev_kn_st[i] = D.st;
                if (D.st == KN_HAND || D.st == KN_GONE) continue;
                if (D.st == KN_GROUND && D.prime == 0) continue;

                // Detect true speed directly from KN_BACK velocity (works even when owner is occluded behind a wall!)
                const i64 obs_v = (D.st == KN_BACK) ? ilen(D.vx, D.vy) : 0;
                const bool fast_back = (D.st == KN_BACK) && (E.st == S_REWIND || obs_v > cf.recall_v + 120);
                if (D.st == KN_BACK) any_active_enemy_back = true;

                // RAY A (Velocity extrapolation ray for fast KN_BACK OR hidden owner KN_BACK!)
                // Eliminates misses when enemy rewind trail curves differently from partial E.hx or when enemy is hidden behind wall!
                if (D.st == KN_BACK && obs_v >= 200 && (fast_back || !E.vis_now)) {
                    i64 ux = 0, uy = 0;
                    if (scale_to(D.vx, D.vy, 1000, ux, uy)) {
                        const i64 spd = fast_back ? imax(cf.rewind_kv, cf.recall_v) : cf.recall_v;
                        i64 kx = D.x, ky = D.y;
                        bool alive_ray = true;
                        for (i64 s = 0; s < delay_steps && alive_ray; ++s) {
                            i64 nx = kx + rdiv(ux * spd, 1000), ny = ky + rdiv(uy * spd, 1000);
                            i64 hx, hy;
                            if (seg_wall(M, kx, ky, nx, ny, hx, hy)) alive_ray = false;
                            kx = nx; ky = ny;
                        }
                        if (alive_ray) {
                            KnifeThreat kt;
                            kt.owner = k; kt.slot = i; kt.is_back = true; kt.is_rewind_speed = fast_back;
                            const int ray_h = fast_back ? 5 : 6;
                            for (int s = 0; s < ray_h; ++s) {
                                i64 nx = kx + rdiv(ux * spd, 1000), ny = ky + rdiv(uy * spd, 1000);
                                i64 hx, hy;
                                bool hitw = seg_wall(M, kx, ky, nx, ny, hx, hy);
                                if (hitw) { nx = hx; ny = hy; }
                                kt.active[s] = 1; kt.x0[s] = kx; kt.y0[s] = ky; kt.x1[s] = nx; kt.y1[s] = ny;
                                kx = nx; ky = ny;
                                if (hitw) break;
                            }
                            threats.push_back(kt);
                        }
                    }
                }

                // RAY B (Standard owner-tracking projection)
                i64 kst = D.st, kx = D.x, ky = D.y, kvx = D.vx, kvy = D.vy, kleft = D.left, kprime = D.prime;
                bool dead_k = false;

                for (i64 s = 0; s < delay_steps && !dead_k; ++s) {
                    if (kprime > 0 && --kprime == 0 && (kst == KN_OUT || kst == KN_GROUND)) {
                        kst = KN_BACK; kleft = 0;
                    }
                    if (kst == KN_OUT) {
                        const i64 m1 = imin(cf.knife_v, kleft);
                        i64 nx = kx + rdiv(kvx * m1, UNIT), ny = ky + rdiv(kvy * m1, UNIT);
                        kleft -= m1;
                        i64 hx, hy;
                        if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { kx = hx; ky = hy; kst = KN_GROUND; kleft = 0; }
                        else { kx = nx; ky = ny; if (kleft <= 0) { kst = KN_GROUND; kleft = 0; } }
                    } else if (kst == KN_BACK) {
                        i64 tx = E.x, ty = E.y;
                        const i64 gx = tx - kx, gy = ty - ky;
                        const i64 gl = ilen(gx, gy);
                        const i64 rv = fast_back ? imax(cf.rewind_kv, cf.recall_v) : cf.recall_v;
                        i64 nx, ny;
                        // On last delay step, don't prematurely mark dead if caught near owner: allow s=0 segment check!
                        if (gl <= rv) {
                            if (s + 1 < delay_steps) { nx = tx; ny = ty; dead_k = true; }
                            else { break; }
                        } else {
                            nx = kx + rdiv(gx * rv, gl); ny = ky + rdiv(gy * rv, gl);
                        }
                        i64 hx, hy;
                        if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { kx = hx; ky = hy; kst = KN_GROUND; dead_k = true; }
                        else { kx = nx; ky = ny; if (gl <= cf.catch_r && s + 1 < delay_steps) dead_k = true; }
                    }
                }
                if (dead_k || (kst == KN_GROUND && kprime <= 0)) continue;

                KnifeThreat kt;
                kt.owner = k; kt.slot = i;
                kt.is_back = (kst == KN_BACK || kprime > 0);
                kt.is_rewind_speed = fast_back;
                kt.is_primed = (kprime > 0);
                bool any_active = false;
                for (int s = 0; s < SIM_H; ++s) {
                    if (kprime > 0 && --kprime == 0 && (kst == KN_OUT || kst == KN_GROUND)) {
                        kst = KN_BACK; kleft = 0;
                    }
                    if (!knife_flying(kst)) continue;
                    i64 nx = kx, ny = ky;
                    bool stop_after = false;
                    if (kst == KN_OUT) {
                        const i64 m1 = imin(cf.knife_v, kleft);
                        nx = kx + rdiv(kvx * m1, UNIT); ny = ky + rdiv(kvy * m1, UNIT);
                        kleft -= m1;
                        if (kleft <= 0) stop_after = true;
                    } else {
                        const i64 ox = E.fx[s + 1], oy = E.fy[s + 1];
                        const i64 gx = ox - kx, gy = oy - ky;
                        const i64 gl = ilen(gx, gy);
                        const i64 rv = (E.fst[s] == S_REWIND || (fast_back && s <= 3)) ? imax(cf.rewind_kv, cf.recall_v) : cf.recall_v;
                        if (gl <= rv) { nx = ox; ny = oy; stop_after = true; }
                        else { nx = kx + rdiv(gx * rv, gl); ny = ky + rdiv(gy * rv, gl); }
                    }
                    i64 hx, hy;
                    bool hitw = seg_wall(M, kx, ky, nx, ny, hx, hy);
                    if (hitw) { nx = hx; ny = hy; stop_after = true; }
                    kt.active[s] = 1; kt.x0[s] = kx; kt.y0[s] = ky; kt.x1[s] = nx; kt.y1[s] = ny;
                    any_active = true;
                    kx = nx; ky = ny;
                    if (stop_after) {
                        if (kst == KN_OUT && kprime > 0) kst = KN_GROUND;
                        else break;
                    }
                }
                if (any_active) threats.push_back(kt);
            }
        }
    }

    i64 enemy_rewind_sweep_danger(const Config& cf, const Player& me, i64 x, i64 y, bool include_spec = true) const {
        if (overload_invuln_at(cf, me.amp, 4)) return 0;
        const i64 R = cf.body_r + cf.knife_r;
        i64 danger = 0;
        for (const auto& sw : enemy_sweeps) {
            if (sw.speculative && !include_spec) continue;
            const i64 urgency = (sw.wcd == 0) ? 100 : imax(i64(25), 100 - sw.wcd * 6);
            const i64 spec_w = sw.speculative ? 60 : 100;
            for (int s = 0; s < SWEEP_H; ++s) {
                if (!sw.active[s]) break;
                const i64 pad = (s <= 2) ? 520 : (s == 3 ? 380 : 220);
                const i64 zone = R + pad;
                const i64 d = isqrt(point_seg_dist2(x, y, sw.x0[s], sw.y0[s], sw.x1[s], sw.y1[s]));
                if (d < zone) {
                    const i64 base = (s <= 2 ? 6400 : (s == 3 ? 4400 : 2400));
                    // Strictly monotonic gradient all the way from d=0 to d=zone (NO flat plateau!)
                    const i64 core = R + 140;
                    i64 frac = 0;
                    if (d <= core) {
                        frac = 100 + (core - d) * 60 / imax(i64(1), core);
                    } else {
                        frac = 100 * (zone - d) / imax(i64(1), zone - core);
                    }
                    const i64 sc = base * frac / 100 * urgency / 100 * spec_w / 100;
                    if (sc > danger) danger = sc;
                }
            }
        }
        return danger;
    }

    ClearanceInfo check_knife_clearance(const Config& cf, const Player& me, int s,
                                        i64 px, i64 py, i64 x, i64 y, bool ignore_invuln = false) const {
        ClearanceInfo ci;
        if (!ignore_invuln) {
            if (me.st == S_REWIND && s < me.timer) return ci;
            if (me.safe > s) return ci;
            if (overload_invuln_at(cf, me.amp, s)) return ci;
        }
        const i64 R_base = cf.body_r + cf.knife_r;
        for (const auto& kt : threats) {
            if (!kt.active[s]) continue;
            const i64 pad = kt.is_rewind_speed ? (280 + imin(i64(s) * 45, i64(260)))
                          : (kt.is_back ? (180 + imin(i64(s) * 28, i64(220)))
                          : (kt.is_imminent ? 80 : 35));
            const i64 ax = kt.x0[s] - px, ay = kt.y0[s] - py;
            const i64 bx = kt.x1[s] - x,  by = kt.y1[s] - y;
            if (seg_near_origin(ax, ay, bx, by, R_base + (kt.is_rewind_speed ? 90 : 20))) {
                ci.exact_hit = true; ci.soft_hit = true; ci.min_clear = -200;
                if (kt.is_rewind_speed) ci.fast_back_near = true;
                return ci;
            }
            if (seg_near_origin(ax, ay, bx, by, R_base + pad)) {
                ci.soft_hit = true;
                if (kt.is_rewind_speed) ci.fast_back_near = true;
                if (ci.min_clear > -40) ci.min_clear = -40;
                continue;
            }
            const i64 d = isqrt(point_seg_dist2(0, 0, ax, ay, bx, by)) - R_base;
            if (d < ci.min_clear) ci.min_clear = d;
        }
        return ci;
    }

    // ------------------------------------------------------------------ Self-Rewind Sweep Kill Evaluator
    struct RewindEval {
        bool valid = false;
        bool safe_land = false;
        int hits_guaranteed = 0;
        int hits_likely = 0;
        int best_pts = 0;
        int best_hit_tick = 99;
        int caught_cnt = 0;
    };

    RewindEval eval_self_rewind(const GameInfo& gi, const Obs& o) const {
        RewindEval res;
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        const int KN = int(iclamp(cf.knives, 1, MAXK));
        if (me.wcd > 0 || me.rw_on || me.hn < 1) return res;
        if (me.st != S_FREE && !(cf.rewind_back > 0 && cf.rewind_any)) return res;
        if (me.st == S_REWIND) return res;

        res.valid = true;
        const i64 lx = me.hx[0], ly = me.hy[0];
        res.safe_land = !point_in_pit(cf, M, lx, ly, o.t + cf.rewind_dur);
        if (!res.safe_land) return res;

        i64 hx[MAXH], hy[MAXH];
        i64 hn = me.hn;
        for (i64 i = 0; i < hn; ++i) { hx[i] = me.hx[i]; hy[i] = me.hy[i]; }
        if (hx[hn - 1] != me.x || hy[hn - 1] != me.y) {
            if (hn < MAXH) { hx[hn] = me.x; hy[hn] = me.y; ++hn; }
        }

        struct MyK { bool on = false; i64 x = 0, y = 0; };
        MyK mk[MAXK];
        bool any_k = false;
        for (int i = 0; i < KN; ++i) {
            const Knife& D = o.my_knives()[i];
            if (D.st == KN_OUT || D.st == KN_GROUND || D.st == KN_BACK) {
                mk[i].on = true; mk[i].x = D.x; mk[i].y = D.y; any_k = true;
            }
        }
        if (!any_k) return res;

        i64 mx = me.x, my = me.y;
        const i64 dur = cf.rewind_dur;
        const i64 R = cf.body_r + cf.knife_r;
        bool enemy_hit[MAXP] = {};

        for (i64 s = 0; s < dur && s < SIM_H; ++s) {
            const i64 pmx = mx, pmy = my;
            const i64 i = s + 1;
            const i64 num = (hn - 1) * (dur - i);
            const i64 j = num / dur, r = num % dur;
            i64 nx = hx[j], ny = hy[j];
            if (r && j + 1 < hn) {
                nx += rdiv((hx[j + 1] - hx[j]) * r, dur);
                ny += rdiv((hy[j + 1] - hy[j]) * r, dur);
            }
            if (s == dur - 1) { nx = lx; ny = ly; }
            mx = nx; my = ny;
            const i64 rv = (s < dur - 1 && cf.rewind_kv > cf.recall_v) ? cf.rewind_kv : cf.recall_v;

            for (int ki = 0; ki < KN; ++ki) {
                if (!mk[ki].on) continue;
                const i64 x0 = mk[ki].x, y0 = mk[ki].y;
                const i64 gx = mx - x0, gy = my - y0;
                const i64 gl = ilen(gx, gy);
                i64 x1, y1;
                bool reach = false;
                if (gl <= rv) { x1 = mx; y1 = my; reach = true; }
                else { x1 = x0 + rdiv(gx * rv, gl); y1 = y0 + rdiv(gy * rv, gl); }
                i64 wallx, wally;
                bool hitw = seg_wall(M, x0, y0, x1, y1, wallx, wally);
                if (hitw) { x1 = wallx; y1 = wally; reach = false; }

                for (int e = 0; e < o.n; ++e) {
                    if (!tr[e].alive || !tr[e].vis_now || enemy_hit[e]) continue;
                    if (tr[e].fst[s] == S_REWIND || tr[e].fsafe[s] > 0 || overload_invuln_at(cf, tr[e].famp[s], 0)) continue;
                    const i64 ex0 = tr[e].fx[s], ey0 = tr[e].fy[s];
                    const i64 ex1 = tr[e].fx[s + 1], ey1 = tr[e].fy[s + 1];
                    const bool immobile = (tr[e].f_in_stun[s] || tr[e].fst[s] == S_KICK || tr[e].fst[s] == S_KICKED ||
                                           tr[e].fst[s] == S_THROW || tr[e].fst[s] == S_THROWN || tr[e].fst[s] == S_DASH);
                    const bool enemy_boosted = (tr[e].famp[s] > 0);
                    const bool enemy_can_rw = (tr[e].wcd <= s);

                    i64 guar_r = 0;
                    if (immobile || s <= cf.delay) {
                        guar_r = R - 30;
                    } else if (s == cf.delay + 1) {
                        guar_r = R - (enemy_boosted ? 310 : 180);
                    } else if (s == cf.delay + 2 && !enemy_can_rw) {
                        guar_r = R - (enemy_boosted ? 450 : 330);
                    } else if (s == cf.delay + 3 && !enemy_can_rw && !enemy_boosted) {
                        guar_r = R - 460;
                    }

                    if (guar_r > 80 && seg_near_origin(x0 - ex0, y0 - ey0, x1 - ex1, y1 - ey1, guar_r)) {
                        enemy_hit[e] = true;
                        const bool kicked_by_me = tr[e].f_in_stun[s] && (o.t + s <= tr[e].kicked_by_me_until);
                        const int pts = int(cf.score_kill + (kicked_by_me ? cf.score_kickback : cf.score_sweep));
                        if (s <= cf.delay || (immobile && !enemy_can_rw) || (s == cf.delay + 1 && !enemy_can_rw))
                            ++res.hits_guaranteed;
                        else
                            ++res.hits_likely;
                        res.best_pts = std::max(res.best_pts, pts);
                        res.best_hit_tick = std::min(res.best_hit_tick, int(s));
                    }
                }

                mk[ki].x = x1; mk[ki].y = y1;
                if (hitw) mk[ki].on = false;
                else if (reach || seg_near_origin(x0 - pmx, y0 - pmy, x1 - mx, y1 - my, cf.catch_r)) {
                    mk[ki].on = false; ++res.caught_cnt;
                }
            }
        }
        return res;
    }

    bool is_stun_doomed(const GameInfo& gi, const Obs& o) const {
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        if (me.st != S_STUN) return false;
        if (enemy_rewind_sweep_danger(cf, me, me.x, me.y, false) >= 2200) return true;
        i64 x = me.x, y = me.y, vx = me.vx, vy = me.vy;
        i64 rem = me.timer;
        if (vx == 0 && vy == 0 && rem >= 6) {
            for (int k = 0; k < o.n; ++k) {
                if (tr[k].alive && tr[k].vis_now && dist_mm(x, y, tr[k].x, tr[k].y) < 10000 &&
                    !wall_between(M, x, y, tr[k].x, tr[k].y))
                    return true;
            }
        }
        for (int s = 0; s < rem && s < SIM_H; ++s) {
            const i64 px = x, py = y;
            const i64 vx0 = vx, vy0 = vy;
            move_body(M, cf.body_r, x, y, vx, vy);
            if (check_knife_clearance(cf, me, s, px, py, x, y).exact_hit) return true;
            if (s <= 3 && enemy_rewind_sweep_danger(cf, me, x, y) >= 2800) return true;
            if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
                for (int k = 0; k < o.n; ++k) {
                    if (tr[k].alive && tr[k].vis_now && dist_mm(x, y, tr[k].x, tr[k].y) < 10500) return true;
                }
                vx = vy = 0; break;
            }
            vx = rdiv(vx * cf.kick_keep, 1000); vy = rdiv(vy * cf.kick_keep, 1000);
        }
        if (point_in_pit(cf, M, x, y, o.t + rem)) return true;
        return false;
    }

    bool in_enemy_lethal_kick_range(const GameInfo& gi, const Obs& o, i64 x, i64 y) const {
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        const int KN = int(iclamp(cf.knives, 1, MAXK));
        if (overload_invuln_at(cf, me.amp, 2) || me.safe >= 2) return false;
        for (int k = 0; k < o.n; ++k) {
            const EnemyTrack& E = tr[k];
            if (!E.alive || !E.vis_now) continue;
            if (E.st == S_STUN || E.st == S_REWIND || E.st == S_KICKED || E.st == S_THROW) continue;
            const i64 d = dist_mm(x, y, E.x, E.y);
            const i64 reach_pad = (E.amp > 0) ? 750 : 580;
            if (d > cf.kick_reach + reach_pad) continue;
            if (wall_between(M, E.x, E.y, x, y)) continue;
            i64 ux = 0, uy = 0;
            if (!scale_to(x - E.x, y - E.y, cf.kick_v, ux, uy)) continue;
            i64 sx = x, sy = y, vx = ux, vy = uy;
            for (int s = 1; s <= cf.kick_stun; ++s) {
                const i64 vx0 = vx, vy0 = vy;
                move_body(M, cf.body_r, sx, sy, vx, vy);
                if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) return true;
                vx = rdiv(vx * cf.kick_keep, 1000); vy = rdiv(vy * cf.kick_keep, 1000);
            }
            if (point_in_pit(cf, M, sx, sy, o.t + cf.kick_stun + 2)) return true;
            // Also lethal if kicking us sends us into an enemy primed / returning / rewind-ready knife!
            const i64 mid_x = (x + sx) / 2, mid_y = (y + sy) / 2;
            for (int i = 0; i < KN; ++i) {
                const Knife& ED = o.kn[k][i];
                if (ED.st == KN_BACK || ED.prime > 0 || (E.wcd <= 10 && (ED.st == KN_GROUND || ED.st == KN_OUT))) {
                    if (isqrt(point_seg_dist2(sx, sy, ED.x, ED.y, E.x, E.y)) < 1400 ||
                        isqrt(point_seg_dist2(mid_x, mid_y, ED.x, ED.y, E.x, E.y)) < 1300) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    // ------------------------------------------------------------------ Kick Simulator
    struct KickResult {
        bool hits = false;
        bool kills_pit = false;
        bool triggers_daze = false;
        bool hits_recall_knife = false;
        bool hits_rewind_combo = false;
        bool interrupts_throw = false;
        bool interrupts_amp = false;
        int daze_step = -1;
        int combo_recall_slot = -1;
        i64 end_x = 0, end_y = 0;
        i64 score = -100000;
        i64 ax = 0, ay = 0;
    };

    KickResult eval_kick_target(const GameInfo& gi, const Obs& o, int k, bool is_dash_kick) const {
        KickResult res;
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        const EnemyTrack& E = tr[k];
        if (!E.alive || !E.vis_now) return res;

        i64 mx = me.x, my = me.y, mvx = me.vx, mvy = me.vy;
        const bool bst = me.amp > 0;
        for (int s = 0; s < cf.kick_pre; ++s) {
            const i64 px = mx, py = my;
            step_walk_exact(cf, M, mx, my, mvx, mvy, 0, 0, 0, bst);
            if (point_in_pit(cf, M, mx, my, o.t + s)) return res;
            if (check_knife_clearance(cf, me, s, px, py, mx, my).soft_hit) return res;
        }
        // Check safety through kick_post + 2 extra ticks (catches primed enemy knives right next to us!)
        bool safe_post = true;
        for (int s = int(cf.kick_pre); s < cf.kick_pre + cf.kick_post + 2 && s < SIM_H; ++s) {
            const i64 px = mx, py = my;
            step_walk_exact(cf, M, mx, my, mvx, mvy, 0, 0, 0, bst);
            const ClearanceInfo ci = check_knife_clearance(cf, me, s, px, py, mx, my);
            if (ci.exact_hit || (s <= cf.kick_pre + cf.kick_post && ci.soft_hit)) safe_post = false;
        }

        const int fire_s = int(cf.kick_pre) - 1;
        if (E.fst[fire_s] == S_STUN || E.fst[fire_s] == S_REWIND || E.fsafe[fire_s] > 0 ||
            overload_invuln_at(cf, E.famp[fire_s], 0)) return res;
        if (fire_s == 0 && E.kick_protected_now) return res;

        const i64 ex = E.fx[cf.kick_pre], ey = E.fy[cf.kick_pre];
        const i64 dx = ex - mx, dy = ey - my;
        const i64 d = ilen(dx, dy);
        const i64 d_now = dist_mm(mx, my, E.x, E.y);
        const i64 d_raw = dist_mm(mx, my, o.p[k].x, o.p[k].y);
        // Never kick while standing on a razor-thin pit lip where enemy walking in can bump us into the pit!
        if (point_in_pit(cf, M, mx - 200, my, o.t) || point_in_pit(cf, M, mx + 200, my, o.t) ||
            point_in_pit(cf, M, mx, my - 200, o.t) || point_in_pit(cf, M, mx, my + 200, o.t)) {
            if (d_now < 1400) return res;
        }
        // Velocity-aware anti-whiff reach check: generous when enemy is immobile/closing/cornered, tight when retreating!
        const bool enemy_immobile = (E.st == S_KICK || E.st == S_KICKED || (E.st == S_DASH && E.timer <= cf.dash_post + 2));
        const bool enemy_slow = (E.st == S_THROW || E.st == S_THROWN || (o.amp_on && E.hold >= 3));
        if (enemy_immobile) {
            if (d > cf.kick_reach - 60 || d_now > cf.kick_reach - 20 || d_raw > cf.kick_reach + 100) return res;
        } else if (enemy_slow) {
            if (d > cf.kick_reach - 110 || d_now > cf.kick_reach - 40 || d_raw > cf.kick_reach + 180) return res;
        } else {
            i64 bux = 0, buy = 0;
            bool backed_wall = false;
            i64 v_away = 0;
            if (scale_to(E.x - mx, E.y - my, 1000, bux, buy)) {
                backed_wall = wall_between(M, E.x, E.y, E.x + rdiv(bux * 750, 1000), E.y + rdiv(buy * 750, 1000)) ||
                              point_in_pit(cf, M, E.x + rdiv(bux * 650, 1000), E.y + rdiv(buy * 650, 1000), o.t + 2);
                v_away = (E.svx * bux + E.svy * buy) / 1000;
            }
            // Balanced kick reach (decisive vs strong2/mid2/strong while curbing long-range whiffs)
            const i64 max_d_now  = backed_wall ? (cf.kick_reach - 100) : (v_away > 70 ? (cf.kick_reach - 360) : (cf.kick_reach - 170));
            const i64 max_d_pred = backed_wall ? (cf.kick_reach - 90)  : (v_away > 70 ? (cf.kick_reach - 280) : (cf.kick_reach - 150));
            const i64 max_d_raw  = backed_wall ? (cf.kick_reach + 80)  : (v_away > 70 ? (cf.kick_reach + 0)   : (cf.kick_reach + 80));
            if (d_now > max_d_now || d > max_d_pred || d_raw > max_d_raw) return res;
        }
        if (wall_between(M, mx, my, ex, ey) || wall_between(M, mx, my, E.x, E.y)) return res;

        res.hits = true;
        res.ax = dx ? dx : 1000;
        res.ay = dy;
        scale_to(res.ax, res.ay, 1000, res.ax, res.ay);

        i64 kvx = 0, kvy = 0;
        if (!scale_to(dx, dy, cf.kick_v, kvx, kvy)) scale_to(res.ax, res.ay, cf.kick_v, kvx, kvy);
        i64 slide_x[28], slide_y[28];
        int slide_n = 0;
        i64 sx = ex, sy = ey;
        slide_x[0] = sx; slide_y[0] = sy;
        i64 st_rem = cf.kick_stun;
        for (int s = 1; s <= st_rem && s < 27; ++s) {
            const i64 vx0 = kvx, vy0 = kvy;
            move_body(M, cf.body_r, sx, sy, kvx, kvy);
            if (cf.wall_daze > 0 && ilen(vx0 - kvx, vy0 - kvy) >= cf.daze_v) {
                res.triggers_daze = true; res.daze_step = s;
                kvx = kvy = 0; st_rem = imax(st_rem, s + cf.wall_daze);
            } else if (!res.triggers_daze) {
                kvx = rdiv(kvx * cf.kick_keep, 1000); kvy = rdiv(kvy * cf.kick_keep, 1000);
            }
            slide_x[s] = sx; slide_y[s] = sy; slide_n = s;
        }
        res.end_x = sx; res.end_y = sy;
        if (!res.triggers_daze && point_in_pit(cf, M, sx, sy, o.t + cf.kick_pre + cf.kick_stun)) res.kills_pit = true;

        const int KN = int(iclamp(cf.knives, 1, MAXK));
        const i64 R = cf.body_r + cf.knife_r;

        for (int i = 0; i < KN && !res.hits_recall_knife; ++i) {
            const Knife& D = o.my_knives()[i];
            if (D.st != KN_BACK && D.prime == 0) continue;
            i64 kx = D.x, ky = D.y, kp = D.prime, kst = D.st, kleft = D.left;
            for (int t_s = 0; t_s < cf.kick_pre + slide_n && t_s < 26; ++t_s) {
                if (kp > 0 && --kp == 0) kst = KN_BACK;
                if (kst == KN_BACK) {
                    const i64 gx = mx - kx, gy = my - ky;
                    const i64 gl = ilen(gx, gy);
                    i64 nkx = (gl <= cf.recall_v) ? mx : (kx + rdiv(gx * cf.recall_v, gl));
                    i64 nky = (gl <= cf.recall_v) ? my : (ky + rdiv(gy * cf.recall_v, gl));
                    i64 hx, hy;
                    bool hw = seg_wall(M, kx, ky, nkx, nky, hx, hy);
                    if (hw) { nkx = hx; nky = hy; }
                    if (t_s >= cf.kick_pre) {
                        const int si = int(t_s - cf.kick_pre);
                        if (si + 1 < slide_n && seg_near_origin(kx - slide_x[si], ky - slide_y[si],
                                                                nkx - slide_x[si + 1], nky - slide_y[si + 1], R - 40)) {
                            res.hits_recall_knife = true; break;
                        }
                    }
                    kx = nkx; ky = nky;
                    if (hw || gl <= cf.catch_r) break;
                } else if (kst == KN_OUT) {
                    const i64 m1 = imin(cf.knife_v, kleft);
                    i64 nkx = kx + rdiv(D.vx * m1, UNIT), nky = ky + rdiv(D.vy * m1, UNIT);
                    kleft -= m1;
                    i64 hx, hy;
                    if (seg_wall(M, kx, ky, nkx, nky, hx, hy) || kleft <= 0) kst = KN_GROUND;
                    kx = nkx; ky = nky;
                }
            }
        }

        // Open-space & Wall-Daze SIMULTANEOUS A_KICK + SK_RECALL(slot) 5-pt combo!
        // If we press SK_RECALL on the same tick as A_KICK, knife launches at t + recall_delay (= stun tick 8)
        // and still catches victim during stun ticks 8..10 (or 8..25 if wall-dazed)!
        if (!res.hits_recall_knife && !is_dash_kick && me.rcd == 0) {
            for (int i = 0; i < KN && res.combo_recall_slot < 0; ++i) {
                const Knife& D = o.my_knives()[i];
                if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;
                i64 kx = D.x, ky = D.y, kp = cf.recall_delay, kst = D.st, kleft = D.left;
                for (int t_s = 0; t_s < cf.kick_pre + slide_n && t_s < 26; ++t_s) {
                    if (kp > 0 && --kp == 0) kst = KN_BACK;
                    if (kst == KN_BACK) {
                        const i64 gx = mx - kx, gy = my - ky;
                        const i64 gl = ilen(gx, gy);
                        i64 nkx = (gl <= cf.recall_v) ? mx : (kx + rdiv(gx * cf.recall_v, gl));
                        i64 nky = (gl <= cf.recall_v) ? my : (ky + rdiv(gy * cf.recall_v, gl));
                        i64 hx, hy;
                        bool hw = seg_wall(M, kx, ky, nkx, nky, hx, hy);
                        if (hw) { nkx = hx; nky = hy; }
                        if (t_s >= cf.kick_pre) {
                            const int si = int(t_s - cf.kick_pre);
                            // Note: stun bonus applies while si < slide_n - 1 (last tick flips S_FREE before hit!)
                            if (si + 1 < slide_n && seg_near_origin(kx - slide_x[si], ky - slide_y[si],
                                                                    nkx - slide_x[si + 1], nky - slide_y[si + 1], R - 50)) {
                                res.hits_recall_knife = true;
                                res.combo_recall_slot = i;
                                break;
                            }
                        }
                        kx = nkx; ky = nky;
                        if (hw || gl <= cf.catch_r) break;
                    } else if (kst == KN_OUT) {
                        const i64 m1 = imin(cf.knife_v, kleft);
                        i64 nkx = kx + rdiv(D.vx * m1, UNIT), nky = ky + rdiv(D.vy * m1, UNIT);
                        kleft -= m1;
                        i64 hx, hy;
                        if (seg_wall(M, kx, ky, nkx, nky, hx, hy)) { nkx = hx; nky = hy; kst = KN_GROUND; kleft = 0; }
                        else if (kleft <= 0) { kst = KN_GROUND; }
                        kx = nkx; ky = nky;
                    }
                }
            }
        }

        if (me.wcd <= cf.kick_pre + 2 && me.hn >= 1 && !point_in_pit(cf, M, me.hx[0], me.hy[0], o.t + cf.kick_pre + cf.rewind_dur)) {
            i64 mhx[MAXH], mhy[MAXH];
            i64 mhn = me.hn;
            for (i64 h = 0; h < mhn; ++h) { mhx[h] = me.hx[h]; mhy[h] = me.hy[h]; }
            if ((mhx[mhn - 1] != mx || mhy[mhn - 1] != my) && mhn < MAXH) { mhx[mhn] = mx; mhy[mhn] = my; ++mhn; }
            for (int i = 0; i < KN && !res.hits_rewind_combo; ++i) {
                const Knife& D = o.my_knives()[i];
                if (D.st != KN_GROUND && D.st != KN_OUT && D.st != KN_BACK) continue;
                i64 kx = D.x, ky = D.y;
                if (D.st == KN_OUT) {
                    const i64 m1 = imin(D.left, cf.knife_v * cf.kick_pre);
                    i64 nx = kx + rdiv(D.vx * m1, UNIT), ny = ky + rdiv(D.vy * m1, UNIT);
                    i64 hx, hy;
                    if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { nx = hx; ny = hy; }
                    kx = nx; ky = ny;
                } else if (D.st == KN_BACK) {
                    for (int ks = 0; ks < cf.kick_pre; ++ks) {
                        const i64 gx = mx - kx, gy = my - ky, gl = ilen(gx, gy);
                        if (gl <= cf.recall_v) { kx = mx; ky = my; break; }
                        i64 nx = kx + rdiv(gx * cf.recall_v, gl), ny = ky + rdiv(gy * cf.recall_v, gl);
                        i64 hx, hy;
                        if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { kx = hx; ky = hy; break; }
                        kx = nx; ky = ny;
                    }
                }
                const i64 dur = cf.rewind_dur;
                for (int rs = 0; rs < dur - 1 && rs + 1 < slide_n; ++rs) {
                    const i64 num = (mhn - 1) * (dur - (rs + 1));
                    const i64 j = iclamp(num / dur, 0, mhn - 1), r = num % dur;
                    i64 rmx = mhx[j], rmy = mhy[j];
                    if (r && j + 1 < mhn) {
                        rmx += rdiv((mhx[j + 1] - mhx[j]) * r, dur);
                        rmy += rdiv((mhy[j + 1] - mhy[j]) * r, dur);
                    }
                    const i64 gx = rmx - kx, gy = rmy - ky;
                    const i64 gl = ilen(gx, gy);
                    const i64 rv = imax(cf.rewind_kv, cf.recall_v);
                    i64 nkx = (gl <= rv) ? rmx : (kx + rdiv(gx * rv, gl));
                    i64 nky = (gl <= rv) ? rmy : (ky + rdiv(gy * rv, gl));
                    i64 hx, hy;
                    bool hw = seg_wall(M, kx, ky, nkx, nky, hx, hy);
                    if (hw) { nkx = hx; nky = hy; }
                    if (seg_near_origin(kx - slide_x[rs], ky - slide_y[rs], nkx - slide_x[rs + 1], nky - slide_y[rs + 1], R - 60)) {
                        res.hits_rewind_combo = true; break;
                    }
                    kx = nkx; ky = nky;
                    if (hw || gl <= cf.catch_r) break;
                }
            }
        }

        // Only interrupts throw if enemy timer > kick_pre (if timer <= kick_pre, throw releases BEFORE kick!)
        if (E.st == S_THROW && E.timer > cf.kick_pre + 1) res.interrupts_throw = true;
        if (o.amp_on && E.hold >= 6) res.interrupts_amp = true;

        // Never kick into an enemy throw that will release point-blank during our kick_pre/kick_post!
        if (!overload_invuln_at(cf, me.amp, 2)) {
            if (!safe_post) return KickResult();
            if (E.st == S_THROW && E.timer <= cf.kick_pre + 1 &&
                dist_mm(mx, my, E.x, E.y) < 2200) return KickResult();
        }
        if (me.wcd > 0 && enemy_rewind_sweep_danger(cf, me, mx, my, false) >= 2400) return KickResult();
        // Don't kick while standing right on top of a primed enemy knife!
        for (int i = 0; i < KN; ++i) {
            const Knife& ED = o.kn[k][i];
            if (ED.prime > 0 && ED.prime <= cf.kick_pre + cf.kick_post + 3 &&
                dist_mm(mx, my, ED.x, ED.y) < 1100 && me.wcd > 0)
                return KickResult();
        }

        // Check whether OUR OWN back is to a pit/map-border if enemy counter-kicks simultaneously!
        bool my_back_pit = false;
        if (!overload_invuln_at(cf, me.amp, 2)) {
            i64 mux = 0, muy = 0;
            if (scale_to(mx - E.x, my - E.y, 1000, mux, muy)) {
                i64 bsx = mx, bsy = my, bvx = rdiv(mux * cf.kick_v, 1000), bvy = rdiv(muy * cf.kick_v, 1000);
                bool hit_w = false;
                for (int s = 1; s <= cf.kick_stun; ++s) {
                    const i64 vx0 = bvx, vy0 = bvy;
                    move_body(M, cf.body_r, bsx, bsy, bvx, bvy);
                    if (cf.wall_daze > 0 && ilen(vx0 - bvx, vy0 - bvy) >= cf.daze_v) { hit_w = true; break; }
                    bvx = rdiv(bvx * cf.kick_keep, 1000); bvy = rdiv(bvy * cf.kick_keep, 1000);
                }
                if (!hit_w && point_in_pit(cf, M, bsx, bsy, o.t + cf.kick_pre + cf.kick_stun + 2)) my_back_pit = true;
            }
        }
        if (my_back_pit && me.wcd > 0 && !res.kills_pit && !res.hits_recall_knife && !res.hits_rewind_combo) {
            return KickResult();
        }

        const bool enemy_no_rewind = (E.wcd > 14);
        i64 sc = 0;
        if (res.hits_recall_knife || res.hits_rewind_combo) sc += enemy_no_rewind ? 3850 : 2400;
        if (res.kills_pit) sc += enemy_no_rewind ? 2800 : 1450;
        if (res.triggers_daze) {
            const bool have_followup = (me.hand > 0 && me.tcd <= cf.kick_pre + cf.kick_post + 4) ||
                                       (me.rcd <= 6 && me.hand < KN) || (me.wcd <= 6 && me.hand < KN);
            if (have_followup) sc += enemy_no_rewind ? 2650 : 1350;
            else sc += 650;
        }
        if (res.interrupts_throw) sc += 1050;
        if (res.interrupts_amp) sc += 950;
        if (!my_back_pit && in_enemy_lethal_kick_range(gi, o, me.x, me.y)) sc += 900;
        if ((me.hand == 0 || me.tcd > 4) && d_now <= cf.kick_reach - 260) sc += 750;
        else if (sc == 0 && me.hand > 0 && me.tcd <= 4 && enemy_no_rewind && d_now <= cf.kick_reach - 340) sc += 550;
        else if (is_dash_kick && sc == 0 && d < 1400) sc += 320;
        else if (sc == 0) sc -= 250;

        res.score = sc;
        return res;
    }

    // ------------------------------------------------------------------ Throw Evaluator (Adaptive Lead!)
    struct ThrowResult {
        bool valid = false;
        i64 ax = 0, ay = 0;
        i64 safe_mx = 0, safe_my = 0;
        i64 score = -100000;
        int target = -1;
        bool wall_break = false;
    };

    ThrowResult eval_best_throw(const GameInfo& gi, const Obs& o, int primary_target, i64 stale_ticks,
                                int preferred_dir) const {
        ThrowResult best;
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        if (me.st != S_FREE || me.safe > 0 || me.tcd > 0 || me.hand <= 0) return best;

        const i64 sw_danger_now = enemy_rewind_sweep_danger(cf, me, me.x, me.y, false);
        const bool kick_danger_here = in_enemy_lethal_kick_range(gi, o, me.x, me.y);
        const i64 req_clear = any_active_enemy_back ? 250 : 150;

        const bool bst = me.amp > 0;
        i64 best_rel_x = me.x, best_rel_y = me.y;
        i64 best_smx = DIR_X[preferred_dir], best_smy = DIR_Y[preferred_dir];
        i64 best_dir_cl = -10000;
        bool can_survive_throw = false;
        for (int idx = 0; idx < N_DIRS; ++idx) {
            const int di = (idx == 0) ? preferred_dir : (idx - 1 < preferred_dir ? idx - 1 : idx);
            i64 x = me.x, y = me.y, vx = me.vx, vy = me.vy;
            bool ok = true;
            i64 rx = x, ry = y, mcl = 10000;
            for (int s = 0; s < cf.throw_pre + cf.throw_post && s < SIM_H; ++s) {
                const i64 px = x, py = y;
                step_walk_exact(cf, M, x, y, vx, vy, DIR_X[di], DIR_Y[di], cf.throw_move, bst);
                const ClearanceInfo ci = check_knife_clearance(cf, me, s, px, py, x, y);
                if (point_in_pit(cf, M, x, y, o.t + s) || ci.soft_hit || ci.min_clear <= req_clear) { ok = false; break; }
                if (ci.min_clear < mcl) mcl = ci.min_clear;
                if (s == cf.throw_pre - 1) {
                    if (circle_hits_wall(M, cf.body_r, x, y)) { ok = false; break; }
                    rx = x; ry = y;
                }
            }
            if (ok) {
                const i64 bonus = (di == preferred_dir) ? 200 : 0;
                if (!can_survive_throw || mcl + bonus > best_dir_cl) {
                    can_survive_throw = true; best_dir_cl = mcl + bonus;
                    best_rel_x = rx; best_rel_y = ry;
                    best_smx = DIR_X[di]; best_smy = DIR_Y[di];
                }
                if (di == preferred_dir && mcl >= 520) break;
            }
        }
        if (!can_survive_throw) return best;
        best.safe_mx = best_smx; best.safe_my = best_smy;
        const i64 sw_danger = imax(sw_danger_now, enemy_rewind_sweep_danger(cf, me, best_rel_x, best_rel_y, false));

        const i64 R_hit = cf.body_r + cf.knife_r;
        const int KN = int(iclamp(cf.knives, 1, MAXK));
        const int my_cid = nav.nearest_passable_cell(me.x, me.y);
        const bool on_narrow_bridge = (my_cid >= 0 && nav.pit_dist[my_cid] <= 1);

        for (int k = 0; k < o.n; ++k) {
            const EnemyTrack& E = tr[k];
            if (!E.alive || !E.vis_now) continue;

            i64 d_est = dist_mm(best_rel_x, best_rel_y, E.x, E.y);
            if (d_est > cf.range + 1500) continue;

            int t_arr = int(cf.throw_pre + (d_est + cf.knife_v / 2) / cf.knife_v);
            i64 aim_x = E.x, aim_y = E.y;
            for (int it = 0; it < 3; ++it) {
                int s_idx = int(iclamp(t_arr, 0, SIM_H));
                if (E.st == S_STUN || E.st == S_REWIND || E.st == S_DASH || E.st == S_THROW ||
                    E.st == S_THROWN || E.st == S_KICK || E.st == S_KICKED) {
                    aim_x = E.fx[s_idx]; aim_y = E.fy[s_idx];
                } else {
                    // Adaptive lead: high lead if running straight consistently, conservative lead if juking/strafing!
                    const i64 lead_steps = imin(i64(t_arr), i64(8));
                    i64 lead_w = 50;
                    if (E.straight_run_ticks >= 5) lead_w = (d_est < 4000) ? 78 : 62;
                    else if (E.straight_run_ticks >= 2) lead_w = (d_est < 3500) ? 58 : 44;
                    else lead_w = 30;
                    i64 ldx = rdiv(E.svx * lead_steps * lead_w, 100);
                    i64 ldy = rdiv(E.svy * lead_steps * lead_w, 100);
                    cap_len(ldx, ldy, E.straight_run_ticks >= 5 ? 1400 : 950);
                    i64 tx = E.x + ldx, ty = E.y + ldy;
                    i64 hx, hy;
                    if (seg_wall(M, E.x, E.y, tx, ty, hx, hy)) { tx = hx; ty = hy; }
                    if (point_in_pit(cf, M, tx, ty, o.t + s_idx)) { tx = E.x; ty = E.y; }
                    aim_x = tx; aim_y = ty;
                }
                d_est = dist_mm(best_rel_x, best_rel_y, aim_x, aim_y);
                t_arr = int(cf.throw_pre + (d_est + cf.knife_v / 2) / cf.knife_v);
            }

            if (d_est > cf.range + R_hit - 300 || d_est < 10) continue;
            if (wall_between(M, best_rel_x, best_rel_y, aim_x, aim_y)) continue;

            const int s_arr = int(iclamp(t_arr, 0, SIM_H));
            if (E.fst[s_arr] == S_REWIND || E.fsafe[s_arr] > 0 || overload_invuln_at(cf, E.famp[s_arr], 0)) continue;

            i64 ux = 0, uy = 0;
            scale_to(aim_x - best_rel_x, aim_y - best_rel_y, 1000, ux, uy);
            const i64 px1 = -uy, py1 = ux, px2 = uy, py2 = -ux;
            auto blocked_side = [&](i64 dx, i64 dy) -> bool {
                for (i64 dist = 450; dist <= 900; dist += 450) {
                    const i64 tx = aim_x + rdiv(dx * dist, 1000), ty = aim_y + rdiv(dy * dist, 1000);
                    if (point_in_pit(cf, M, tx, ty, o.t + s_arr) || circle_hits_wall(M, cf.body_r, tx, ty)) return true;
                }
                return false;
            };
            const bool blk_l = blocked_side(px1, py1), blk_r = blocked_side(px2, py2);
            if (E.st == S_FREE && blk_l != blk_r && d_est > 2000) {
                const i64 bx = blk_l ? px2 : px1, by = blk_l ? py2 : py1;
                const i64 nax = aim_x + rdiv(bx * 220, 1000), nay = aim_y + rdiv(by * 220, 1000);
                if (!wall_between(M, best_rel_x, best_rel_y, nax, nay)) { aim_x = nax; aim_y = nay; }
            }

            i64 sc = 0;
            const bool stunned_at_hit = E.f_in_stun[s_arr];
            const bool committed_at_hit = (E.fst[std::max(0, s_arr - 2)] == S_THROW ||
                                           E.fst[std::max(0, s_arr - 2)] == S_THROWN ||
                                           E.fst[std::max(0, s_arr - 2)] == S_KICK ||
                                           E.fst[std::max(0, s_arr - 2)] == S_KICKED ||
                                           E.fst[std::max(0, s_arr - 2)] == S_DASH ||
                                           (E.st == S_DASH && E.timer >= 3 && d_est < 5200));
            const bool post_rewind_ambush = (E.st == S_REWIND || E.safe > 0) && (E.fsafe[s_arr] == 0);

            if (stunned_at_hit) {
                const bool my_kick = (o.t + s_arr <= E.kicked_by_me_until);
                sc += my_kick ? 3600 : 2900;
            } else if (post_rewind_ambush && d_est < 6500) {
                sc += 2500;
            } else if (committed_at_hit && d_est < 7200) {
                sc += 2000 - d_est / 8;
            } else {
                sc += 1250 - d_est / 5;
                if (blk_l && blk_r) sc += 900;
                else if (blk_l || blk_r) sc += 350;
                if (o.amp_on && E.hold > 0) sc += 650;
                if (E.hand == 0) sc += 280;
                if (me.wcd <= 12 && me.hand >= 2 && d_est < 5600) sc += 260;
            }

            if ((sw_danger >= 1750 || (any_active_enemy_back && sw_danger >= 950)) && !stunned_at_hit) sc -= 2800;
            if (kick_danger_here && !stunned_at_hit && me.wcd > 0) sc -= 2400;
            if (on_narrow_bridge && !stunned_at_hit && !committed_at_hit && E.hand > 0 && E.tcd <= 4 && d_est < 5500)
                sc -= 700;

            if (me.hand == 1 && me.rcd > 10 && me.wcd > 10) {
                if (!stunned_at_hit && !committed_at_hit && !post_rewind_ambush) {
                    if (d_est > 3400 && !(blk_l && blk_r) && stale_ticks < 240) sc -= 1400;
                    else if (d_est > 4800) sc -= 1000;
                }
            } else if (me.hand == 2 && me.rcd > 18) {
                if (!stunned_at_hit && !committed_at_hit && d_est > 5800 && stale_ticks < 200) sc -= 600;
            }

            if (k == primary_target) sc += 80;
            if (stale_ticks > 180) sc += 260;

            const i64 fire_thresh = (d_est < 3600) ? 240 : 310;
            if (sc > fire_thresh && sc > best.score) {
                best.valid = true; best.score = sc;
                best.ax = aim_x - best_rel_x; best.ay = aim_y - best_rel_y;
                scale_to(best.ax, best.ay, 1000, best.ax, best.ay);
                best.target = k; best.wall_break = false;
            }
        }

        // Wall-Breaking Shot
        if (!best.valid && sw_danger < 1500 && !kick_danger_here && (me.hand >= 2 || (me.hand == 1 && me.rcd <= 12))) {
            for (int k = 0; k < o.n; ++k) {
                const EnemyTrack& E = tr[k];
                if (!E.alive || o.t - E.last_seen_t > 60) continue;
                const i64 d = dist_mm(best_rel_x, best_rel_y, E.est_x, E.est_y);
                if (d > cf.range || d < 1200) continue;
                i64 hx, hy;
                if (seg_wall(M, best_rel_x, best_rel_y, E.est_x, E.est_y, hx, hy)) {
                    int wids[4];
                    int nw = objects_at(M, hx, hy, wids, 4);
                    bool one_hp = false;
                    for (int i = 0; i < nw; ++i)
                        if (wids[i] >= 0 && wids[i] < o.nobj && o.whp[wids[i]] == 1) one_hp = true;
                    bool chip_stall = (me.hand == KN && stale_ticks > 160 && nw > 0 &&
                                       wids[0] >= 0 && wids[0] < o.nobj && o.whp[wids[0]] <= 2);
                    if (one_hp || chip_stall) {
                        const i64 sc = one_hp ? (550 + (stale_ticks > 120 ? 300 : 0)) : 320;
                        if (sc > best.score) {
                            best.valid = true; best.score = sc;
                            best.ax = E.est_x - best_rel_x; best.ay = E.est_y - best_rel_y;
                            scale_to(best.ax, best.ay, 1000, best.ax, best.ay);
                            best.target = k; best.wall_break = true;
                        }
                    }
                }
            }
        }
        return best;
    }

    // ------------------------------------------------------------------ Knife Recall Evaluator (with Kick+Recall Combo!)
    int eval_best_recall(const GameInfo& gi, const Obs& o, int kick_target,
                         bool kick_daze, i64 kick_end_x, i64 kick_end_y) const {
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        const int KN = int(iclamp(cf.knives, 1, MAXK));
        if (me.st != S_FREE || me.rcd > 0) return -1;

        int best_slot = -1;
        i64 best_sc = 0;

        for (int i = 0; i < KN; ++i) {
            const Knife& D = o.my_knives()[i];
            if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;

            i64 kx = D.x, ky = D.y;
            if (D.st == KN_OUT) {
                i64 rem = imin(D.left, cf.knife_v * cf.recall_delay);
                i64 nx = kx + rdiv(D.vx * rem, UNIT), ny = ky + rdiv(D.vy * rem, UNIT);
                i64 hx, hy;
                if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { nx = hx; ny = hy; }
                kx = nx; ky = ny;
            }

            const bool clear_back = !wall_between(M, kx, ky, me.x, me.y);
            bool breaks_1hp_wall = false;
            if (!clear_back) {
                i64 hx, hy;
                if (seg_wall(M, kx, ky, me.x, me.y, hx, hy)) {
                    int wids[4];
                    int nw = objects_at(M, hx, hy, wids, 4);
                    for (int w = 0; w < nw; ++w)
                        if (wids[w] >= 0 && wids[w] < o.nobj && o.whp[wids[w]] == 1) breaks_1hp_wall = true;
                }
            }

            i64 sc = 0;
            bool threatens_enemy = false;
            for (int e = 0; e < o.n; ++e) {
                const EnemyTrack& E = tr[e];
                if (!E.alive || !E.vis_now) continue;
                const int s_chk = int(imin(cf.recall_delay, i64(SIM_H)));
                const i64 ex = (e == kick_target && kick_daze) ? kick_end_x : E.fx[s_chk];
                const i64 ey = (e == kick_target && kick_daze) ? kick_end_y : E.fy[s_chk];
                if (wall_between(M, kx, ky, ex, ey)) continue;
                const i64 d_seg = isqrt(point_seg_dist2(ex, ey, kx, ky, me.x, me.y));
                const i64 dk_e = dist_mm(kx, ky, ex, ey);
                const i64 dk_m = dist_mm(kx, ky, me.x, me.y);
                if (dk_e < dk_m + 650) {
                    const i64 d_me = dist_mm(me.x, me.y, ex, ey);
                    if (e == kick_target && kick_daze && d_seg < 1400 && dk_e < 5600) {
                        sc += 3200; threatens_enemy = true; // Simultaneous Kick->Wall-Daze->Recall 5-pt combo!
                    } else if (E.f_in_stun[s_chk] && d_seg < 1400) {
                        sc += 2600; threatens_enemy = true;
                    } else if (e == kick_target && d_seg < 2000) {
                        sc += 2100; threatens_enemy = true;
                    } else if (D.st == KN_GROUND && d_me <= 2500 && dk_e <= 4000 && d_seg < 950 &&
                               (me.hand <= 1 || (d_me <= 2100 && dk_e <= 3300 && E.wcd > 10))) {
                        // Pre-prime Recall Trap! Sets up a 5-pt Kick-into-Recall kill without wasting CD!
                        sc += 1350 - d_seg / 3; threatens_enemy = true;
                    } else if (d_seg < 1100) {
                        sc += 1150 - d_seg / 2; threatens_enemy = true;
                    } else if (d_seg < 2200) {
                        sc += 480; threatens_enemy = true;
                    }
                }
            }

            if (clear_back) {
                if (me.hand == 0) sc += 1600;
                else if (me.hand == 1) sc += 820;
                else if (me.hand == 2 && D.st == KN_GROUND) {
                    if (me.wcd <= 15 && !threatens_enemy) sc += 50;
                    else sc += 300;
                }
                if (D.st == KN_OUT && D.left <= 5200 && me.hand <= 1) sc += 400;
            } else {
                if (breaks_1hp_wall && me.hand <= 1) sc += 350;
                else sc -= 500;
            }

            if (clear_back) sc += imax(i64(0), 200 - dist_mm(kx, ky, me.x, me.y) / 60);
            if (sc > 280 && sc > best_sc) { best_sc = sc; best_slot = i; }
        }
        return best_slot;
    }

    // ------------------------------------------------------------------ Disciplined Dash Evaluator
    struct DashResult {
        bool valid = false;
        i64 ax = 0, ay = 0;
        i64 score = -100000;
        bool defensive = false;
    };

    bool sim_dash(const Config& cf, const Map& M, const Player& me, i64 t, i64 ux, i64 uy,
                  i64& end_x, i64& end_y, bool& crossed_pit, i64& min_clear, bool allow_sweep_risk) const {
        i64 x = me.x, y = me.y, vx = me.vx, vy = me.vy;
        const bool bst = me.amp > 0;
        min_clear = 10000;
        crossed_pit = false;
        const i64 total = cf.dash_pre + cf.dash_t + cf.dash_post;
        for (i64 s = 0; s < total && s < SIM_H; ++s) {
            const i64 px = x, py = y;
            const i64 rem = total - s;
            const bool moving = (rem > cf.dash_post && rem <= cf.dash_t + cf.dash_post);
            const bool last_move = (rem == cf.dash_post + 1);
            if (moving) {
                i64 dvx = rdiv(ux * cf.dash_v, UNIT), dvy = rdiv(uy * cf.dash_v, UNIT);
                move_body(M, cf.body_r, x, y, dvx, dvy);
                if (point_in_pit(cf, M, x, y, t + s)) {
                    if (last_move) return false;
                    crossed_pit = true;
                }
                if (last_move) {
                    vx = rdiv(dvx * cf.run_v, imax(1, cf.dash_v));
                    vy = rdiv(dvy * cf.run_v, imax(1, cf.dash_v));
                } else { vx = dvx; vy = dvy; }
            } else {
                step_walk_exact(cf, M, x, y, vx, vy, 0, 0, 0, bst);
                if (point_in_pit(cf, M, x, y, t + s)) return false;
            }
            const ClearanceInfo ci = check_knife_clearance(cf, me, int(s), px, py, x, y);
            if (ci.soft_hit) return false;
            if (!allow_sweep_risk && enemy_rewind_sweep_danger(cf, me, x, y) >= 2000) return false;
            if (ci.min_clear < min_clear) min_clear = ci.min_clear;
        }
        for (i64 s = total; s < total + 3 && s < SIM_H; ++s) {
            const ClearanceInfo ci = check_knife_clearance(cf, me, int(s), x, y, x, y);
            if (ci.soft_hit) return false;
            if (ci.min_clear < min_clear) min_clear = ci.min_clear;
        }
        end_x = x; end_y = y;
        return !point_in_pit(cf, M, end_x, end_y, t + total);
    }

    DashResult eval_dash(const GameInfo& gi, const Obs& o, int primary_target,
                         const std::vector<int>& goal_dist, i64 goal_x, i64 goal_y,
                         bool need_defensive_dodge, i64 stale_ticks) const {
        DashResult best;
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        if (me.st != S_FREE || me.cd > 0) return best;

        const i64 cur_nav = nav.nav_dist_mm(goal_dist, me.x, me.y, goal_x, goal_y);

        auto unsafe_enemy_landing = [&](i64 ex, i64 ey, i64 rad) -> bool {
            if (overload_invuln_at(cf, me.amp, 0)) return false;
            for (int k = 0; k < o.n; ++k) {
                const EnemyTrack& E = tr[k];
                if (!E.alive || !E.vis_now) continue;
                if (E.st == S_STUN || E.st == S_REWIND) continue;
                if ((dist_mm(ex, ey, E.fx[7], E.fy[7]) < rad || dist_mm(ex, ey, E.x, E.y) < rad) &&
                    !wall_between(M, ex, ey, E.fx[7], E.fy[7]))
                    return true;
            }
            return false;
        };

        if (need_defensive_dodge) {
            for (int di = 0; di < 16; ++di) {
                i64 ex, ey, mcl;
                bool cpit;
                if (!sim_dash(cf, M, me, o.t, DIR_X[di], DIR_Y[di], ex, ey, cpit, mcl, true)) continue;
                const int cid = nav.nearest_passable_cell(ex, ey);
                i64 sc = 5000 + imin(mcl, i64(800));
                if (cid >= 0 && nav.pit_dist[cid] <= 1) sc -= 400;
                if (unsafe_enemy_landing(ex, ey, 2400)) sc -= 800;
                sc -= enemy_rewind_sweep_danger(cf, me, ex, ey) / 3;
                if (sc > best.score) {
                    best.valid = true; best.score = sc;
                    best.ax = DIR_X[di]; best.ay = DIR_Y[di]; best.defensive = true;
                }
            }
            if (best.valid) return best;
        }

        if (cur_nav > dist_mm(me.x, me.y, goal_x, goal_y) + 4200) {
            for (int di = 0; di < 16; ++di) {
                i64 ex, ey, mcl;
                bool cpit;
                if (!sim_dash(cf, M, me, o.t, DIR_X[di], DIR_Y[di], ex, ey, cpit, mcl, false)) continue;
                if (!cpit || mcl < 260 || unsafe_enemy_landing(ex, ey, 3500)) continue;
                const i64 new_nav = nav.nav_dist_mm(goal_dist, ex, ey, goal_x, goal_y);
                const i64 saved = cur_nav - new_nav;
                if (saved > 4500) {
                    const i64 sc = 650 + saved / 12;
                    if (sc > best.score) { best.valid = true; best.score = sc; best.ax = DIR_X[di]; best.ay = DIR_Y[di]; }
                }
            }
        }

        if (primary_target >= 0 && tr[primary_target].alive && tr[primary_target].vis_now && me.safe == 0) {
            const EnemyTrack& E = tr[primary_target];
            const i64 d = dist_mm(me.x, me.y, E.x, E.y);
            const bool my_invuln = overload_invuln_at(cf, me.amp, 2);
            // Only offensive-dash if we're invuln OR enemy is genuinely locked long enough & doesn't hold rewind!
            const bool enemy_locked = (E.st == S_STUN && E.timer >= 8) ||
                                      (E.wcd > 12 && me.hand > 0 &&
                                       ((E.st == S_KICKED && E.timer >= 5) ||
                                        (E.st == S_THROW && E.timer >= 4) ||
                                        (o.amp_on && E.hold >= 10)));
            if (d >= 2000 && d <= 3600 && !wall_between(M, me.x, me.y, E.x, E.y) &&
                (my_invuln || enemy_locked || (stale_ticks > 280 && me.wcd == 0 && me.hand > 0 && E.wcd > 10))) {
                i64 ux = 0, uy = 0;
                scale_to(E.fx[4] - me.x, E.fy[4] - me.y, 1000, ux, uy);
                i64 ex, ey, mcl;
                bool cpit;
                if (sim_dash(cf, M, me, o.t, ux, uy, ex, ey, cpit, mcl, false) && mcl >= 350) {
                    const i64 behind_x = E.fx[5] + rdiv(ux * 2500, 1000);
                    const i64 behind_y = E.fy[5] + rdiv(uy * 2500, 1000);
                    const bool kick_pit = point_in_pit(cf, M, behind_x, behind_y, o.t + 12);
                    const bool kick_wall = !kick_pit && wall_between(M, E.fx[5], E.fy[5],
                                           E.fx[5] + rdiv(ux * 2000, 1000), E.fy[5] + rdiv(uy * 2000, 1000));
                    if (my_invuln || kick_pit || kick_wall || (o.amp_on && E.hold >= 10)) {
                        const i64 sc = 600 + (my_invuln ? 900 : 0) + (kick_pit ? 550 : 0) + (kick_wall ? 400 : 0);
                        if (sc > best.score) { best.valid = true; best.score = sc; best.ax = ux; best.ay = uy; }
                    }
                }
            }
        }
        return best;
    }

    int select_primary_target(const GameInfo& gi, const Obs& o) const {
        const Player& me = o.me();
        const Map& M = gi.M();
        int best_k = -1;
        i64 best_sc = -INF64;
        for (int k = 0; k < o.n; ++k) {
            if (!tr[k].alive || k == o.seat || is_mate(gi, k)) continue;
            const EnemyTrack& E = tr[k];
            const i64 d = dist_mm(me.x, me.y, E.x, E.y);
            i64 sc = -d;
            if (E.vis_now) sc += 5000;
            if (E.st == S_STUN) sc += 4800;
            if (E.st == S_THROW || E.st == S_THROWN || E.st == S_KICKED) sc += 1500;
            if (E.hand == 0) sc += 1200;
            if (o.amp_on && E.hold > 0) sc += 2500;
            if (E.vis_now && !wall_between(M, me.x, me.y, E.x, E.y)) sc += 1000;
            if (sc > best_sc) { best_sc = sc; best_k = k; }
        }
        return best_k;
    }

    // ------------------------------------------------------------------ Main Decide
    Action decide(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        Action a;
        if (!me.alive) return a;
        if (!initialized) init(gi);

        update_world(gi, o);

        int alive_enemies = 0, visible_enemies = 0;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !tr[k].alive || is_mate(gi, k)) continue;
            ++alive_enemies;
            if (tr[k].vis_now) ++visible_enemies;
        }
        const int target = select_primary_target(gi, o);
        if (target >= 0 && tr[target].vis_now && dist_mm(me.x, me.y, tr[target].x, tr[target].y) < 3500) {
            last_combat_t = o.t;
        }
        const i64 stale_ticks = imin(o.t - last_kill_t, o.t - last_combat_t + 120);

        if (me.st == S_REWIND) return a;

        // 1. Emergency Rewind when stunned & doomed!
        if (me.st == S_STUN && is_stun_doomed(gi, o)) {
            if (me.wcd == 0 && !me.rw_on && me.hn >= 1 && !point_in_pit(cf, M, me.hx[0], me.hy[0], o.t + cf.rewind_dur)) {
                a.skill = SK_REWIND;
                return a;
            }
            return a;
        }

        // 2. Offensive Rewind-Sweep Kill!
        const RewindEval rw = eval_self_rewind(gi, o);
        if (rw.valid && rw.safe_land && (rw.hits_guaranteed > 0 || (rw.hits_likely > 0 && rw.best_hit_tick <= 4))) {
            a.skill = SK_REWIND;
            return a;
        }

        // 3. Dash-Kick mid-dash!
        if (cf.dash_kick && me.st == S_DASH && me.timer > cf.dash_post && me.timer <= cf.dash_t + cf.dash_post && me.safe == 0) {
            KickResult best_dk;
            for (int k = 0; k < o.n; ++k) {
                if (!tr[k].alive || !tr[k].vis_now) continue;
                KickResult kr = eval_kick_target(gi, o, k, true);
                if (kr.hits && kr.score > best_dk.score) best_dk = kr;
            }
            if (best_dk.hits && best_dk.score >= 300) {
                a.act = A_KICK; a.ax = best_dk.ax; a.ay = best_dk.ay;
                return a;
            }
        }

        // 4. Strategic Navigation Goal (NEVER blindly walk into an enemy's kick trap before Amp spawns!)
        const i64 amp_x = M.width() / 2, amp_y = M.height() / 2;
        const bool amp_active_or_soon = (o.amp_on == 1) || (o.amp_next > 0 && o.amp_next - o.t <= 55);
        bool want_amp = false;
        if (amp_active_or_soon) {
            const i64 my_amp_d = dist_mm(me.x, me.y, amp_x, amp_y);
            bool stunned_kill_near = (target >= 0 && tr[target].vis_now && tr[target].st == S_STUN &&
                                      dist_mm(me.x, me.y, tr[target].x, tr[target].y) < 4200);
            bool enemy_camping_amp_pree = false;
            if (o.amp_on == 0 && me.hand == 0 && me.wcd > 15) {
                for (int k = 0; k < o.n; ++k) {
                    if (tr[k].alive && tr[k].vis_now && dist_mm(tr[k].x, tr[k].y, amp_x, amp_y) < 2500 &&
                        dist_mm(me.x, me.y, tr[k].x, tr[k].y) < 3200)
                        enemy_camping_amp_pree = true;
                }
            }
            const bool ffa_crowded = (alive_enemies >= 2 && me.wcd > 20 && my_amp_d > 6500);
            if (!stunned_kill_near && !ffa_crowded && !enemy_camping_amp_pree &&
                (my_amp_d < 15000 || visible_enemies == 0))
                want_amp = true;
            if (o.amp_on && me.hold >= 2) want_amp = true;
        }

        // Check if any close visible enemy is currently in OVERLOAD INVULNERABILITY (amp > amp_dur - amp_safe)!
        bool enemy_invuln_rush = false;
        for (int k = 0; k < o.n; ++k) {
            if (tr[k].alive && tr[k].vis_now && overload_invuln_at(cf, tr[k].amp, 0) &&
                dist_mm(me.x, me.y, tr[k].x, tr[k].y) < 7000) {
                enemy_invuln_rush = true;
            }
        }

        i64 goal_x = amp_x, goal_y = amp_y;
        if (want_amp) { goal_x = amp_x; goal_y = amp_y; }
        else if (target >= 0) { goal_x = tr[target].est_x; goal_y = tr[target].est_y; }

        if (me.hand == 0 && me.rcd <= 15 && !want_amp) {
            const int KN = int(iclamp(cf.knives, 1, MAXK));
            i64 best_kd = INF64, kx = goal_x, ky = goal_y;
            bool any_blocked = false;
            for (int i = 0; i < KN; ++i) {
                const Knife& D = o.my_knives()[i];
                if (D.st == KN_GROUND && wall_between(M, D.x, D.y, me.x, me.y)) {
                    const i64 d = dist_mm(me.x, me.y, D.x, D.y);
                    if (d < best_kd) { best_kd = d; kx = D.x; ky = D.y; any_blocked = true; }
                }
            }
            if (any_blocked && visible_enemies == 0) { goal_x = kx; goal_y = ky; }
        }

        const std::vector<int>& goal_dist = nav.get_dist_field(cf, M, goal_x, goal_y, o.t);

        // 5. Active Knife Steering (active KN_BACK OR proactive Rewind-Sweep lineup!)
        bool steer_back = false;
        i64 sb_kx = 0, sb_ky = 0, sb_ex = 0, sb_ey = 0;
        i64 sb_weight = 4;
        {
            const int KN = int(iclamp(cf.knives, 1, MAXK));
            for (int i = 0; i < KN && !steer_back; ++i) {
                const Knife& D = o.my_knives()[i];
                if (D.st != KN_BACK && (D.prime == 0 || D.prime > 3)) continue;
                for (int k = 0; k < o.n; ++k) {
                    if (!tr[k].alive || !tr[k].vis_now) continue;
                    if (wall_between(M, D.x, D.y, tr[k].x, tr[k].y)) continue;
                    const i64 d_ke = dist_mm(D.x, D.y, tr[k].x, tr[k].y);
                    const i64 d_km = dist_mm(D.x, D.y, me.x, me.y);
                    if (d_ke < d_km + 1200 && isqrt(point_seg_dist2(tr[k].x, tr[k].y, D.x, D.y, me.x, me.y)) < 2800) {
                        steer_back = true;
                        sb_kx = D.x; sb_ky = D.y; sb_ex = tr[k].fx[2]; sb_ey = tr[k].fy[2];
                        sb_weight = 3; break;
                    }
                }
            }
            if (!steer_back && me.wcd <= 8 && me.hn >= 1) {
                for (int i = 0; i < KN && !steer_back; ++i) {
                    const Knife& D = o.my_knives()[i];
                    if (D.st != KN_GROUND && D.st != KN_OUT) continue;
                    for (int k = 0; k < o.n; ++k) {
                        if (!tr[k].alive || !tr[k].vis_now) continue;
                        if (wall_between(M, D.x, D.y, tr[k].x, tr[k].y)) continue;
                        const i64 d_ke = dist_mm(D.x, D.y, tr[k].x, tr[k].y);
                        const i64 d_me = dist_mm(me.x, me.y, tr[k].x, tr[k].y);
                        if (d_ke <= 6200 && d_me <= 6200) {
                            const i64 d_seg = isqrt(point_seg_dist2(tr[k].x, tr[k].y, D.x, D.y, me.x, me.y));
                            if (d_seg < 2800 && dist_mm(D.x, D.y, me.x, me.y) > d_ke - 500) {
                                steer_back = true;
                                sb_kx = D.x; sb_ky = D.y; sb_ex = tr[k].fx[2]; sb_ey = tr[k].fy[2];
                                sb_weight = 3; break;
                            }
                        }
                    }
                }
            }
        }

        // 6. Evaluate all 17 Movement Directions
        const bool bst = me.amp > 0;
        const i64 move_pct = (me.st == S_FREE) ? 100 : ((me.st == S_THROW || me.st == S_THROWN) ? cf.throw_move : 0);

        int best_dir = N_DIRS - 1;
        i64 best_move_sc = -INF64;
        bool best_move_exact_lethal = true;
        bool best_move_soft_lethal = true;
        bool best_move_fast_back = false;
        int earliest_exact_tick = 99;
        int earliest_soft_tick = 99;

        // Check if we have a primed/returning knife positioned BEHIND our primary target for a 5-pt Kick-into-Recall!
        bool my_kick_trap_ready = false;
        if (target >= 0 && tr[target].alive && tr[target].vis_now && !enemy_invuln_rush &&
            (me.wcd == 0 || tr[target].hand == 0 || tr[target].st == S_STUN || tr[target].st == S_KICKED) &&
            dist_mm(me.x, me.y, tr[target].x, tr[target].y) < 3600) {
            const int KN = int(iclamp(cf.knives, 1, MAXK));
            for (int i = 0; i < KN; ++i) {
                const Knife& D = o.my_knives()[i];
                if (D.st != KN_BACK && D.prime == 0) continue;
                const i64 d_ke = dist_mm(D.x, D.y, tr[target].x, tr[target].y);
                const i64 d_km = dist_mm(D.x, D.y, me.x, me.y);
                if (d_ke < d_km && d_ke <= 4600 && !wall_between(M, D.x, D.y, tr[target].x, tr[target].y) &&
                    isqrt(point_seg_dist2(tr[target].x, tr[target].y, D.x, D.y, me.x, me.y)) < 1450) {
                    my_kick_trap_ready = true;
                    break;
                }
            }
        }

        i64 ideal_dist = 3200;
        if (enemy_invuln_rush) ideal_dist = 6800;
        else if (overload_invuln_at(cf, me.amp, 2)) ideal_dist = 1350;
        else if (my_kick_trap_ready && !in_enemy_lethal_kick_range(gi, o, me.x, me.y)) ideal_dist = 1520;
        else if (me.amp > 0) ideal_dist = 2500;
        else if (me.hand == 0 && !(target >= 0 && tr[target].vis_now && tr[target].st == S_STUN))
            ideal_dist = (me.rcd > 8) ? 5300 : 3800;
        else if (target >= 0 && tr[target].vis_now && (tr[target].st == S_STUN || tr[target].hand == 0)) ideal_dist = 1900;
        else if (alive_enemies >= 2 && me.wcd > 10) ideal_dist = 4400; // FFA early/no-rewind discipline!
        else if (me.wcd > 20 && target >= 0 && tr[target].vis_now && tr[target].hand > 0 && stale_ticks < 140) ideal_dist = 3600;
        else if (target >= 0 && tr[target].vis_now && me.wcd == 0 && tr[target].wcd > 25 && me.hand >= 1) ideal_dist = 2500;
        else if (stale_ticks > 200 || (alive_enemies == 1 && o.t > 700)) ideal_dist = 2300;
        else if (stale_ticks > 100) ideal_dist = 2800;

        for (int di = 0; di < N_DIRS; ++di) {
            i64 x = me.x, y = me.y, vx = me.vx, vy = me.vy;
            bool pit_dead = false;
            bool hit_exact = false, hit_soft = false, fast_back = false;
            int first_exact_s = 99, first_soft_s = 99;
            i64 near_pen = 0;
            i64 x1 = x, y1 = y, x3 = x, y3 = y;

            for (int s = 0; s < 8; ++s) {
                const i64 px = x, py = y;
                i64 cur_pct = move_pct;
                if (me.st != S_FREE && me.st != S_THROW && me.st != S_THROWN) {
                    if (me.st == S_DASH && me.timer - s > cf.dash_post && me.timer - s <= cf.dash_t + cf.dash_post) {
                        i64 dvx = rdiv(me.ax * cf.dash_v, UNIT), dvy = rdiv(me.ay * cf.dash_v, UNIT);
                        move_body(M, cf.body_r, x, y, dvx, dvy);
                        vx = dvx; vy = dvy;
                    } else {
                        step_walk_exact(cf, M, x, y, vx, vy, 0, 0, (s >= me.timer) ? 100 : 0, bst);
                    }
                } else {
                    if (me.st == S_THROW || me.st == S_THROWN) {
                        cur_pct = (s < me.timer + (me.st == S_THROW ? cf.throw_post : 0)) ? cf.throw_move : 100;
                    }
                    step_walk_exact(cf, M, x, y, vx, vy, DIR_X[di], DIR_Y[di], cur_pct, bst);
                }

                if (s == 0) { x1 = x; y1 = y; }
                if (s == 2) { x3 = x; y3 = y; }

                if (point_in_pit(cf, M, x, y, o.t + s)) {
                    if (s == 0) { pit_dead = true; break; }
                    if (s == 1) {
                        i64 bx = x1, by = y1, bvx = vx, bvy = vy;
                        step_walk_exact(cf, M, bx, by, bvx, bvy, 0, 0, 0, bst);
                        if (point_in_pit(cf, M, bx, by, o.t + 1)) { pit_dead = true; break; }
                    }
                    x = px; y = py; vx = vy = 0;
                }

                const ClearanceInfo ci = check_knife_clearance(cf, me, s, px, py, x, y);
                if (ci.exact_hit && !hit_exact) { hit_exact = true; first_exact_s = s; }
                if (ci.soft_hit && !hit_soft) { hit_soft = true; first_soft_s = s; }
                if (ci.fast_back_near && s <= 2) fast_back = true;
                if (ci.min_clear < 380) {
                    const i64 w = (s <= 2) ? 16 : (s <= 4 ? 9 : 4);
                    near_pen += (380 - imax(i64(0), ci.min_clear)) * w;
                }
            }

            if (pit_dead) continue;
            if (me.st == S_THROW && me.timer == 1 && circle_hits_wall(M, cf.body_r, x1, y1)) continue;

            i64 sc = -near_pen;
            if (hit_exact) sc -= 20000000LL / (first_exact_s + 1);
            else if (hit_soft) sc -= 4000000LL / (first_soft_s + 1);

            sc -= enemy_rewind_sweep_danger(cf, me, x1, y1);
            sc -= enemy_rewind_sweep_danger(cf, me, x3, y3) * 3 / 4;

            const int cid3 = nav.nearest_passable_cell(x3, y3);
            if (cid3 >= 0) {
                if (nav.pit_dist[cid3] == 1) sc -= 260;
                else if (nav.pit_dist[cid3] == 2) sc -= 45;
            }
            // Get off any collapsing warning ring promptly!
            if (prev_warn >= 0 && point_in_pit(cf, M, x3, y3, o.t + cf.col_warn + 2)) sc -= 2200;

            // Anti-push-into-pit guard: never linger within 220mm of a pit lip when an enemy is close!
            const bool on_pit_lip = point_in_pit(cf, M, x1 - 220, y1, o.t) || point_in_pit(cf, M, x1 + 220, y1, o.t) ||
                                    point_in_pit(cf, M, x1, y1 - 220, o.t) || point_in_pit(cf, M, x1, y1 + 220, o.t);

            for (int k = 0; k < o.n; ++k) {
                const EnemyTrack& E = tr[k];
                if (!E.alive) continue;
                const int KN = int(iclamp(cf.knives, 1, MAXK));
                // Gentle primed-knife proximity repulsion (only when prime <= 4 so it never shoves into rewind-sweeps!)
                if (!overload_invuln_at(cf, me.amp, 2)) {
                    for (int ki = 0; ki < KN; ++ki) {
                        const Knife& ED = o.kn[k][ki];
                        if (ED.prime > 0 && ED.prime <= 4) {
                            const i64 d_pk = dist_mm(x3, y3, ED.x, ED.y);
                            if (d_pk < 1650 && !wall_between(M, ED.x, ED.y, x3, y3)) {
                                sc -= (1650 - d_pk) / 2;
                            }
                        }
                    }
                }
                if (!E.vis_now) {
                    // Wide-angle corner clearing against recently hidden armed enemies ("提防掩体后面出手")
                    if (E.hand > 0 && E.tcd <= 5 && o.t - E.last_seen_t <= 35 &&
                        me.wcd > 0 && !overload_invuln_at(cf, me.amp, 2)) {
                        const i64 d_h = dist_mm(x3, y3, E.est_x, E.est_y);
                        if (d_h < 4200 && cid3 >= 0 && nav.wall_dist[cid3] == 1) sc -= 360;
                    }
                    continue;
                }
                const i64 d_e = dist_mm(x1, y1, E.x, E.y);
                if (on_pit_lip && d_e < 2000 && E.st != S_STUN) sc -= 3400;
                if (E.st == S_KICK && d_e <= cf.kick_reach + 260 && !wall_between(M, E.x, E.y, x1, y1)) {
                    sc -= 3000 - d_e;
                }
                if (E.st == S_DASH && E.timer > cf.dash_post && d_e < 4500 && !overload_invuln_at(cf, me.amp, 0)) {
                    const i64 d_end_x = E.x + rdiv(E.ax * 3200, 1000), d_end_y = E.y + rdiv(E.ay * 3200, 1000);
                    const i64 d_line = isqrt(point_seg_dist2(x3, y3, E.x, E.y, d_end_x, d_end_y));
                    if (d_line < 1900) sc -= (1900 - d_line) * 2;
                }
                // Enemy in overload invulnerability (amp > 280) at 375mm/step: KITE hard, don't get wall-dazed!
                if (overload_invuln_at(cf, E.amp, 0) && d_e < 4500 && !overload_invuln_at(cf, me.amp, 0)) {
                    sc -= (4500 - d_e) * 2 / 3;
                }
                if (d_e < 3250 && E.st != S_STUN && !overload_invuln_at(cf, me.amp, 2)) {
                    i64 ux = 0, uy = 0;
                    if (scale_to(x3 - E.x, y3 - E.y, 1000, ux, uy)) {
                        const i64 mult = (me.wcd > 0 || E.amp > 0) ? 2 : 1;
                        // Smooth proximity weight 0..100 from d_e=3250 down to 1700 (no harsh cliff!)
                        const i64 prox = iclamp((3250 - d_e) * 100 / 1550, i64(0), i64(100));
                        // Exact 12-step kick endpoint (~2780mm, truncated by any wall)!
                        i64 end_x = x3 + rdiv(ux * 2820, 1000), end_y = y3 + rdiv(uy * 2820, 1000);
                        i64 whx = end_x, why = end_y;
                        const bool wall_stops = seg_wall(M, x3, y3, end_x, end_y, whx, why);
                        if (!wall_stops) {
                            const bool pit_end = point_in_pit(cf, M, end_x, end_y, o.t + 14) ||
                                                 point_in_pit(cf, M, x3 + rdiv(ux * 2650, 1000), y3 + rdiv(uy * 2650, 1000), o.t + 14) ||
                                                 point_in_pit(cf, M, x3 + rdiv(ux * 2450, 1000), y3 + rdiv(uy * 2450, 1000), o.t + 14);
                            if (pit_end) sc -= (d_e < 2600 ? 2600 : 1300) * mult;
                        } else {
                            end_x = whx; end_y = why;
                            const i64 wall_d = dist_mm(x3, y3, whx, why);
                            if (wall_d < 2100) {
                                sc -= (1050 * prox / 100) * mult;
                                if (me.st == S_FREE && me.timer > 0 && d_e < 2450) sc -= 900; // Stun-wakeup escape!
                            }
                        }

                        // Back-to-Primed / Returning / Rewind-Ready Enemy Knife Kick-Trap Avoidance
                        // Must verify clear line-of-flight from knife to our slide (ignore knives blocked by walls!)
                        const i64 mid_x = (x3 + end_x) / 2, mid_y = (y3 + end_y) / 2;
                        i64 ktrap_pen = 0;
                        for (int ki = 0; ki < KN; ++ki) {
                            const Knife& ED = o.kn[k][ki];
                            const bool active_pull = (ED.st == KN_BACK || ED.prime > 0);
                            const bool rewind_pull = (E.wcd <= 12 && (ED.st == KN_GROUND || ED.st == KN_OUT));
                            if (!active_pull && !rewind_pull) continue;
                            if (wall_between(M, ED.x, ED.y, mid_x, mid_y) && wall_between(M, ED.x, ED.y, end_x, end_y)) continue;
                            const i64 d_line_end = isqrt(point_seg_dist2(end_x, end_y, ED.x, ED.y, E.x, E.y));
                            const i64 d_line_mid = isqrt(point_seg_dist2(mid_x, mid_y, ED.x, ED.y, E.x, E.y));
                            const i64 d_kn_slide = isqrt(point_seg_dist2(ED.x, ED.y, x3, y3, end_x, end_y));
                            const i64 d_min = imin(d_kn_slide, imin(d_line_end, d_line_mid));
                            if (active_pull && d_min < 1500) {
                                const i64 p = (1700 * prox / 100) * mult;
                                if (p > ktrap_pen) ktrap_pen = p;
                            } else if (rewind_pull && d_min < 1300) {
                                const i64 p = (1100 * prox / 100) * mult;
                                if (p > ktrap_pen) ktrap_pen = p;
                            }
                        }
                        sc -= ktrap_pen;
                    }
                }
            }

            if (alive_enemies >= 2) {
                int close_cnt = 0;
                i64 sx_v = 0, sy_v = 0;
                for (int k = 0; k < o.n; ++k) {
                    if (!tr[k].alive || !tr[k].vis_now) continue;
                    const i64 d_e = dist_mm(x3, y3, tr[k].x, tr[k].y);
                    if (d_e < 8000) {
                        i64 ux = 0, uy = 0;
                        if (scale_to(tr[k].x - x3, tr[k].y - y3, 1000, ux, uy)) { sx_v += ux; sy_v += uy; ++close_cnt; }
                    }
                }
                if (close_cnt >= 2) {
                    const i64 sum_len = ilen(sx_v, sy_v);
                    if (sum_len < 1250) sc -= (1250 - sum_len);
                }
            }

            // Discourage standing dead still when enemy is visible and we aren't holding Amp!
            if (di == N_DIRS - 1 && visible_enemies > 0 && !(want_amp && o.amp_on && dist_mm(me.x, me.y, amp_x, amp_y) <= cf.amp_r)) {
                sc -= 140;
            }

            if (steer_back) {
                i64 ux = 0, uy = 0;
                if (scale_to(sb_ex - sb_kx, sb_ey - sb_ky, 1000, ux, uy)) {
                    const i64 d_km = imax(dist_mm(sb_kx, sb_ky, me.x, me.y), dist_mm(sb_kx, sb_ky, sb_ex, sb_ey) + 900);
                    const i64 rx = sb_kx + rdiv(ux * d_km, 1000), ry = sb_ky + rdiv(uy * d_km, 1000);
                    sc -= dist_mm(x3, y3, rx, ry) / sb_weight;
                }
            }

            if (want_amp) {
                const i64 d_amp = dist_mm(x3, y3, amp_x, amp_y);
                if (o.amp_on && d_amp <= cf.amp_r - 80) sc += 1800 - d_amp / 4;
                else sc -= nav.nav_dist_mm(goal_dist, x3, y3, amp_x, amp_y) / 5;
            } else if (target >= 0) {
                const EnemyTrack& E = tr[target];
                const i64 d_t = dist_mm(x3, y3, E.x, E.y);
                const i64 nd = nav.nav_dist_mm(goal_dist, x3, y3, goal_x, goal_y);

                if (!E.vis_now || wall_between(M, x3, y3, E.x, E.y)) {
                    sc -= nd / 4;
                    if (!E.vis_now && cell_of_point(cf, M, x3, y3, o.t) == C_GRASS) sc += 90;
                } else {
                    sc -= iabs(d_t - ideal_dist) / 4;
                    if (E.st != S_STUN && d_t < 6500) {
                        const i64 move_len = dist_mm(me.x, me.y, x3, y3);
                        sc += imin(move_len, i64(700)) / 5;
                        i64 ux = 0, uy = 0;
                        if (scale_to(E.x - x3, E.y - y3, 1000, ux, uy)) {
                            const i64 behind_x = E.x + rdiv(ux * 2200, 1000), behind_y = E.y + rdiv(uy * 2200, 1000);
                            if (point_in_pit(cf, M, behind_x, behind_y, o.t + 8)) sc += 280;
                            else if (wall_between(M, E.x, E.y, behind_x, behind_y)) sc += 160;
                        }
                    }
                    if ((me.hand == 0 || me.tcd > 8) && cell_of_point(cf, M, x3, y3, o.t) == C_GRASS) sc += 140;
                }
            }

            if (di < 16) {
                const i64 dot = (DIR_X[di] * me.vx + DIR_Y[di] * me.vy) / 1000;
                sc += dot / 15;
            }

            if (sc > best_move_sc) {
                best_move_sc = sc; best_dir = di;
                best_move_exact_lethal = hit_exact; best_move_soft_lethal = hit_soft;
                best_move_fast_back = fast_back;
                earliest_exact_tick = first_exact_s; earliest_soft_tick = first_soft_s;
            }
        }

        a.mx = DIR_X[best_dir];
        a.my = DIR_Y[best_dir];

        // 7. Emergency Survival Layer (Handles both normal lethal hits AND 1500mm/step curving rewind knives!)
        const bool urgent_threat = (best_move_exact_lethal && earliest_exact_tick <= 3) ||
                                   (best_move_soft_lethal && earliest_soft_tick <= 1) ||
                                   (best_move_fast_back && best_move_soft_lethal && earliest_soft_tick <= 2);
        if (urgent_threat) {
            if (me.st == S_FREE && me.cd == 0 && earliest_exact_tick >= 2 && !best_move_fast_back) {
                DashResult dd = eval_dash(gi, o, target, goal_dist, goal_x, goal_y, true, stale_ticks);
                if (dd.valid && dd.defensive) {
                    a.act = A_DASH; a.ax = dd.ax; a.ay = dd.ay;
                    return a;
                }
            }
            if (rw.valid && rw.safe_land &&
                (earliest_exact_tick <= 2 || earliest_soft_tick == 0 ||
                 (best_move_fast_back && earliest_soft_tick <= 1) ||
                 (me.st != S_FREE && earliest_soft_tick <= 1))) {
                a.skill = SK_REWIND;
                return a;
            }
        }

        if (me.st != S_FREE) return a;

        // 8. Action & Skill Selection
        KickResult best_kick;
        int kick_target = -1;
        if (me.safe == 0) {
            for (int k = 0; k < o.n; ++k) {
                if (!tr[k].alive || !tr[k].vis_now) continue;
                KickResult kr = eval_kick_target(gi, o, k, false);
                if (kr.hits && kr.score > best_kick.score) { best_kick = kr; kick_target = k; }
            }
        }

        ThrowResult best_throw = eval_best_throw(gi, o, target, stale_ticks, best_dir);
        DashResult best_dash = eval_dash(gi, o, target, goal_dist, goal_x, goal_y, false, stale_ticks);

        // Pick Action first so Recall knows whether we're actually firing a Wall-Daze Kick this tick!
        i64 act_sc = 0;
        bool chosen_kick = false;
        if (best_kick.hits && best_kick.score > act_sc) {
            act_sc = best_kick.score; chosen_kick = true;
            a.act = A_KICK; a.ax = best_kick.ax; a.ay = best_kick.ay;
        }
        if (best_throw.valid && best_throw.score > act_sc) {
            act_sc = best_throw.score; chosen_kick = false;
            a.act = A_THROW; a.ax = best_throw.ax; a.ay = best_throw.ay;
            a.mx = best_throw.safe_mx; a.my = best_throw.safe_my;
        }
        if (best_dash.valid && best_dash.score > act_sc) {
            act_sc = best_dash.score; chosen_kick = false;
            a.act = A_DASH; a.ax = best_dash.ax; a.ay = best_dash.ay;
        }

        int recall_slot = -1;
        if (chosen_kick && best_kick.combo_recall_slot >= 0 && me.rcd == 0) {
            recall_slot = best_kick.combo_recall_slot;
        } else {
            recall_slot = eval_best_recall(gi, o, chosen_kick ? kick_target : -1,
                                           chosen_kick && best_kick.triggers_daze,
                                           best_kick.end_x, best_kick.end_y);
        }
        if (recall_slot >= 0) {
            a.skill = SK_RECALL;
            a.arg = recall_slot;
        }

        return a;
    }
};

}  // namespace

NINJA_MAIN(Bot)
