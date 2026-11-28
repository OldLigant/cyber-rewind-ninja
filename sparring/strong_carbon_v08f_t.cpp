#include "ninja.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

using namespace ninja;

namespace {

constexpr int NDIR = 16;
constexpr int INF_DIST = 1000000000;
constexpr int MAX_SUB = 128; // >= 2 * 60 + 1
constexpr int MAX_NODES = MAX_SUB * MAX_SUB;

struct NavGrid {
    int snx = 0, sny = 0;
    i64 step_mm = 250;
    unsigned char ok[MAX_NODES] = {};
    unsigned char loose[MAX_NODES] = {};
    int dist[MAX_NODES] = {};
    int parent[MAX_NODES] = {};
    int heap[MAX_NODES * 2] = {};
    i64 built_whp[MAXOBJ] = {};
    int built_nobj = -1;
    int built_wave_stg = -1;

    static int wave_stage(const GameInfo& gi, i64 t) {
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        int stg = 0;
        for (int r = 0; r < M.nwave; ++r) {
            const i64 f = wave_fall_step(cf, r);
            if (t >= f) stg += 2;
            else if (t >= f - cf.col_warn) stg += 1;
        }
        return stg;
    }

    int idx(int x, int y) const { return y * snx + x; }
    bool in(int x, int y) const { return x >= 0 && y >= 0 && x < snx && y < sny; }

    void build(const GameInfo& gi, const Obs* o = nullptr) {
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        step_mm = imax(100, CELL / 2);
        snx = int(M.width() / step_mm) + 1;
        sny = int(M.height() / step_mm) + 1;
        if (snx > MAX_SUB) snx = MAX_SUB;
        if (snx < 1) snx = 1;
        if (sny > MAX_SUB) sny = MAX_SUB;
        if (sny < 1) sny = 1;

        built_nobj = o ? o->nobj : M.nobj;
        built_wave_stg = wave_stage(gi, o ? o->t : 0);
        for (int i = 0; i < MAXOBJ; ++i) {
            built_whp[i] = (o && i < o->nobj) ? o->whp[i] : wall_max_hp(cf, M, i);
        }

        const i64 W = M.width(), H = M.height();
        const i64 br_strict = cf.body_r + 15;
        const i64 br_loose = cf.body_r + 2;
        const i64 t_now = o ? o->t : 0;
        const i64 t_future = o ? (o->t + cf.col_warn) : 0;

        for (int iy = 0; iy < sny; ++iy) {
            const i64 py = i64(iy) * step_mm;
            for (int ix = 0; ix < snx; ++ix) {
                const i64 px = i64(ix) * step_mm;
                const int id = idx(ix, iy);
                ok[id] = 0;
                loose[id] = 0;
                if (px <= cf.body_r || py <= cf.body_r || px >= W - cf.body_r || py >= H - cf.body_r) continue;
                if (!standable(gi, px, py, t_now)) continue;
                if (circle_hits_wall(M, br_loose, px, py)) continue;

                bool l_ok = standable(gi, px - 60, py, t_now) && standable(gi, px + 60, py, t_now) &&
                            standable(gi, px, py - 60, t_now) && standable(gi, px, py + 60, t_now);
                if (!l_ok) continue;
                loose[id] = 1;

                if (!standable(gi, px, py, t_future)) continue;
                if (circle_hits_wall(M, br_strict, px, py)) continue;
                const i64 pm = 150;
                bool s_ok = standable(gi, px - pm, py, t_future) && standable(gi, px + pm, py, t_future) &&
                            standable(gi, px, py - pm, t_future) && standable(gi, px, py + pm, t_future) &&
                            standable(gi, px - 110, py - 110, t_future) && standable(gi, px + 110, py - 110, t_future) &&
                            standable(gi, px - 110, py + 110, t_future) && standable(gi, px + 110, py + 110, t_future);
                if (s_ok) ok[id] = 1;
            }
        }
    }

    bool needs_rebuild(const GameInfo& gi, const Obs& o) const {
        if (built_nobj != o.nobj) return true;
        if (built_wave_stg != wave_stage(gi, o.t)) return true;
        for (int i = 0; i < o.nobj; ++i) {
            if ((built_whp[i] > 0) != (o.whp[i] > 0)) return true;
        }
        return false;
    }

    int nearest_node(i64 wx, i64 wy, bool allow_loose = true) const {
        const int cx = int(iclamp(rdiv(wx, step_mm), 0, snx - 1));
        const int cy = int(iclamp(rdiv(wy, step_mm), 0, sny - 1));
        if (ok[idx(cx, cy)]) return idx(cx, cy);
        int best = -1;
        i64 best_d2 = -1;
        for (int pass = 0; pass < (allow_loose ? 2 : 1); ++pass) {
            const unsigned char* arr = (pass == 0) ? ok : loose;
            for (int r = 1; r <= 8; ++r) {
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (iabs(dx) != r && iabs(dy) != r) continue;
                        const int nx = cx + dx, ny = cy + dy;
                        if (!in(nx, ny) || !arr[idx(nx, ny)]) continue;
                        const i64 px = i64(nx) * step_mm, py = i64(ny) * step_mm;
                        const i64 d2 = (px - wx) * (px - wx) + (py - wy) * (py - wy);
                        if (best < 0 || d2 < best_d2) {
                            best = idx(nx, ny);
                            best_d2 = d2;
                        }
                    }
                }
                if (best >= 0) return best;
            }
        }
        return -1;
    }

    bool segment_walkable(i64 x0, i64 y0, i64 x1, i64 y1) const {
        const i64 dx = x1 - x0, dy = y1 - y0;
        const i64 L = ilen(dx, dy);
        const i64 steps = imax(1, L / 125);
        for (i64 i = 1; i <= steps; ++i) {
            const i64 px = x0 + dx * i / steps;
            const i64 py = y0 + dy * i / steps;
            const int ix = int(iclamp(rdiv(px, step_mm), 0, snx - 1));
            const int iy = int(iclamp(rdiv(py, step_mm), 0, sny - 1));
            if (!ok[idx(ix, iy)]) return false;
        }
        return true;
    }

    void compute_from(i64 wx, i64 wy) {
        const int total = snx * sny;
        for (int i = 0; i < total; ++i) {
            dist[i] = INF_DIST;
            parent[i] = -1;
        }
        const int src = nearest_node(wx, wy, true);
        if (src < 0) return;

        int hsz = 0;
        auto push = [&](int d, int u) {
            const int val = (d << 14) | u;
            int i = hsz++;
            heap[i] = val;
            while (i > 0) {
                const int p = (i - 1) >> 1;
                if (heap[p] <= heap[i]) break;
                std::swap(heap[p], heap[i]);
                i = p;
            }
        };
        auto pop = [&]() {
            const int res = heap[0];
            heap[0] = heap[--hsz];
            int i = 0;
            for (;;) {
                int l = (i << 1) + 1, r = l + 1, s = i;
                if (l < hsz && heap[l] < heap[s]) s = l;
                if (r < hsz && heap[r] < heap[s]) s = r;
                if (s == i) break;
                std::swap(heap[s], heap[i]);
                i = s;
            }
            return res;
        };

        dist[src] = 0;
        parent[src] = src;
        push(0, src);

        while (hsz > 0) {
            const int top = pop();
            const int dv = top >> 14;
            const int u = top & 16383;
            if (dv != dist[u]) continue;
            const int ux = u % snx, uy = u / snx;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int vx = ux + dx, vy = uy + dy;
                    if (!in(vx, vy)) continue;
                    const int v = idx(vx, vy);
                    if (!loose[v]) continue;
                    if (dx && dy && (!loose[idx(ux + dx, uy)] || !loose[idx(ux, uy + dy)])) continue;
                    const int extra = ok[v] ? 0 : 18;
                    const int nd = dv + ((dx && dy) ? 14 : 10) + extra;
                    if (nd < dist[v]) {
                        dist[v] = nd;
                        parent[v] = u;
                        push(nd, v);
                    }
                }
            }
        }
    }

    i64 dist_mm_to(i64 tx, i64 ty) const {
        const int dst = nearest_node(tx, ty, true);
        if (dst < 0 || dist[dst] >= INF_DIST) return INF_DIST;
        return i64(dist[dst]) * step_mm / 10;
    }

    bool dir_to(i64 mx0, i64 my0, i64 tx, i64 ty, i64& out_dx, i64& out_dy) const {
        if (segment_walkable(mx0, my0, tx, ty)) {
            out_dx = tx - mx0;
            out_dy = ty - my0;
            return (out_dx != 0 || out_dy != 0);
        }
        const int dst = nearest_node(tx, ty, true);
        if (dst < 0 || dist[dst] >= INF_DIST) return false;

        int path[512];
        int plen = 0;
        int cur = dst;
        while (cur >= 0 && parent[cur] != cur && plen < 510) {
            path[plen++] = cur;
            cur = parent[cur];
        }
        if (plen == 0) {
            const i64 px = i64(dst % snx) * step_mm, py = i64(dst / snx) * step_mm;
            out_dx = px - mx0;
            out_dy = py - my0;
            return (out_dx != 0 || out_dy != 0);
        }
        int best_idx = plen - 1;
        const int limit = imax(0, plen - 9);
        for (int i = plen - 2; i >= limit; --i) {
            const int node = path[i];
            const i64 px = i64(node % snx) * step_mm;
            const i64 py = i64(node / snx) * step_mm;
            if (segment_walkable(mx0, my0, px, py)) {
                best_idx = i;
            } else {
                break;
            }
        }
        const int wp = path[best_idx];
        const i64 wx = i64(wp % snx) * step_mm;
        const i64 wy = i64(wp / snx) * step_mm;
        out_dx = wx - mx0;
        out_dy = wy - my0;
        if (ilen(out_dx, out_dy) < 80 && best_idx > 0) {
            const int wp2 = path[best_idx - 1];
            out_dx = i64(wp2 % snx) * step_mm - mx0;
            out_dy = i64(wp2 / snx) * step_mm - my0;
        }
        return (out_dx != 0 || out_dy != 0);
    }

    bool is_safe_point(i64 x, i64 y) const {
        const int ix = int(iclamp(rdiv(x, step_mm), 0, snx - 1));
        const int iy = int(iclamp(rdiv(y, step_mm), 0, sny - 1));
        return ok[idx(ix, iy)] != 0;
    }
};

struct EnemyTrack {
    bool alive = false;
    bool vis_now = false;
    i64 last_seen_t = -100;
    i64 x = 0, y = 0;
    i64 vx = 0, vy = 0;
    i64 smooth_vx = 0, smooth_vy = 0;
    i64 jitter = 0;
    i64 hand = 3;
    i64 tcd = 0, rcd = 0, wcd = 100, cd = 0, amp = 0, safe = 0;
    i64 st = S_FREE, timer = 0, ax = 0, ay = 0;
    i64 rwx = 0, rwy = 0;
    i64 kicked_by = -1;
    Knife prev_kn[MAXK] = {};
    bool has_prev_kn = false;

    i64 rhx[MAXH] = {}, rhy[MAXH] = {};
    int rhn = 0;
};

static i64 pt_seg_dist2(i64 px, i64 py, i64 ax, i64 ay, i64 bx, i64 by) {
    const i64 dx = bx - ax, dy = by - ay;
    const i64 dd = dx * dx + dy * dy;
    if (dd == 0) return (px - ax) * (px - ax) + (py - ay) * (py - ay);
    const i64 tnum = iclamp((px - ax) * dx + (py - ay) * dy, 0LL, dd);
    const i64 qx = ax + rdiv(dx * tnum, dd);
    const i64 qy = ay + rdiv(dy * tnum, dd);
    return (px - qx) * (px - qx) + (py - qy) * (py - qy);
}

// Minimum squared distance from point (px, py) to the swept fan of a knife at (dx, dy)
// homing onto an owner rewinding from (ex, ey) back to (rx, ry).
static i64 min_sweep_fan_dist2(i64 px, i64 py, i64 dx, i64 dy, i64 ex, i64 ey, i64 rx, i64 ry) {
    i64 best = pt_seg_dist2(px, py, dx, dy, ex, ey);
    if (rx == 0 && ry == 0) return best;
    for (int m = 1; m <= 3; ++m) {
        const i64 sx = ex + (rx - ex) * m / 3;
        const i64 sy = ey + (ry - ey) * m / 3;
        const i64 d2 = pt_seg_dist2(px, py, dx, dy, sx, sy);
        if (d2 < best) best = d2;
    }
    return best;
}

struct Bot {
    static constexpr int HIST_RING = 32;
    NavGrid nav;
    EnemyTrack trk[MAXP];

    Player my_hist_p[HIST_RING];
    Knife my_hist_kn[HIST_RING][MAXK];
    Action my_hist_act[HIST_RING];
    bool my_hist_valid[HIST_RING] = {};

    i64 my_kick_fire_t = -100;
    i64 my_kick_x = 0, my_kick_y = 0;
    int prev_alive_cnt = 0;
    i64 last_kill_any_t = 0;

    i64 dir_x[NDIR] = {}, dir_y[NDIR] = {};

    void init(const GameInfo& gi) {
        nav.build(gi, nullptr);
        for (int k = 0; k < MAXP; ++k) {
            trk[k] = EnemyTrack();
            if (k < gi.n) {
                trk[k].alive = true;
                trk[k].last_seen_t = 0;
                trk[k].x = gi.spx[k];
                trk[k].y = gi.spy[k];
                trk[k].rwx = gi.spx[k];
                trk[k].rwy = gi.spy[k];
                trk[k].hand = gi.cfg.knives;
                trk[k].wcd = gi.cfg.rewind_start;
                trk[k].rhx[0] = gi.spx[k];
                trk[k].rhy[0] = gi.spy[k];
                trk[k].rhn = 1;
            }
        }
        for (int i = 0; i < HIST_RING; ++i) my_hist_valid[i] = false;
        my_kick_fire_t = -100;
        prev_alive_cnt = gi.n;
        last_kill_any_t = 0;

        for (int d = 0; d < NDIR; ++d) {
            const i64 ang = d * (FULL / NDIR);
            dir_x[d] = Game::icos_face(ang);
            dir_y[d] = Game::isin_face(ang);
        }
    }

    void safe_move_dir(const GameInfo& gi, i64 x, i64 y, i64 t, i64& mx, i64& my) const {
        if (mx == 0 && my == 0) {
            if (!nav.is_safe_point(x, y)) {
                const int nd = nav.nearest_node(x, y, true);
                if (nd >= 0) {
                    mx = i64(nd % nav.snx) * nav.step_mm - x;
                    my = i64(nd / nav.snx) * nav.step_mm - y;
                    scale_to(mx, my, UNIT, mx, my);
                }
            }
            return;
        }
        i64 ux, uy;
        if (!scale_to(mx, my, UNIT, ux, uy)) return;

        auto ok_step = [&](i64 dx, i64 dy) {
            const i64 x1 = x + dx / 4, y1 = y + dy / 4;
            const i64 x2 = x + dx / 2, y2 = y + dy / 2;
            return standable(gi, x1, y1, t) && standable(gi, x2, y2, t) &&
                   !circle_hits_wall(gi.M(), gi.cfg.body_r, x1, y1) &&
                   nav.is_safe_point(x2, y2);
        };
        if (ok_step(ux, uy)) {
            mx = ux; my = uy;
            return;
        }
        static const int offs[11] = {1, -1, 2, -2, 3, -3, 4, -4, 6, -6, 8};
        const i64 base_ang = iatan2(uy, ux);
        for (int oi : offs) {
            const i64 ang = norm_angle(base_ang + oi * (FULL / NDIR));
            const i64 rx = Game::icos_face(ang), ry = Game::isin_face(ang);
            if (ok_step(rx, ry)) {
                mx = rx; my = ry;
                return;
            }
        }
        const int nd = nav.nearest_node(x, y, true);
        if (nd >= 0) {
            const i64 nx = i64(nd % nav.snx) * nav.step_mm;
            const i64 ny = i64(nd / nav.snx) * nav.step_mm;
            if (!scale_to(nx - x, ny - y, UNIT, mx, my)) { mx = 0; my = 0; }
        } else {
            mx = 0; my = 0;
        }
    }

    void update_tracks(const GameInfo& gi, const Obs& o) {
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const i64 t_obs = imax(0, o.t - cf.delay);
        const Player& me = o.me();

        int cur_alive = 0;
        for (int k = 0; k < o.n; ++k) if (o.p[k].alive) ++cur_alive;
        if (cur_alive < prev_alive_cnt) {
            last_kill_any_t = o.t;
        }
        prev_alive_cnt = cur_alive;

        if (o.t > 0) {
            const int prev_slot = int((o.t - 1) % HIST_RING);
            if (my_hist_valid[prev_slot]) {
                const Player& pm = my_hist_p[prev_slot];
                if (pm.st == S_KICK && pm.timer == 1 && me.st == S_KICKED) {
                    my_kick_fire_t = o.t - 1;
                    my_kick_x = me.x;
                    my_kick_y = me.y;
                }
            }
        }

        i64 viewer_x = me.x, viewer_y = me.y;
        const int obs_slot = int(t_obs % HIST_RING);
        if (my_hist_valid[obs_slot]) {
            viewer_x = my_hist_p[obs_slot].x;
            viewer_y = my_hist_p[obs_slot].y;
        }

        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || is_mate(gi, k)) continue;
            EnemyTrack& T = trk[k];
            const Player& P = o.p[k];
            T.alive = (P.alive != 0);
            if (!T.alive) {
                T.vis_now = false;
                T.kicked_by = -1;
                continue;
            }

            if (P.vis) {
                i64 nvx = P.vx, nvy = P.vy;
                if (T.vis_now && T.last_seen_t == t_obs - 1) {
                    nvx = P.x - T.x;
                    nvy = P.y - T.y;
                } else {
                    for (int i = 0; i < cf.knives; ++i) {
                        if (o.kn[k][i].st == KN_HAND) {
                            nvx = o.kn[k][i].vx;
                            nvy = o.kn[k][i].vy;
                            break;
                        }
                    }
                }
                if (T.vis_now) {
                    T.smooth_vx = (T.smooth_vx * 2 + nvx * 3) / 5;
                    T.smooth_vy = (T.smooth_vy * 2 + nvy * 3) / 5;
                    if ((T.vx != 0 || T.vy != 0) && (nvx != 0 || nvy != 0)) {
                        const i64 dot = T.vx * nvx + T.vy * nvy;
                        if (dot < 0) T.jitter = imin(100, T.jitter + 32);
                        else T.jitter = imax(0, T.jitter - 8);
                    } else {
                        T.jitter = imax(0, T.jitter - 5);
                    }
                } else {
                    T.smooth_vx = nvx;
                    T.smooth_vy = nvy;
                    T.jitter = imax(0, T.jitter - 5);
                }

                if (P.st == S_STUN) {
                    if (T.st != S_STUN) {
                        if (my_kick_fire_t >= t_obs - 3 && my_kick_fire_t <= t_obs + 1 &&
                            ilen(P.x - my_kick_x, P.y - my_kick_y) <= cf.kick_reach + 800) {
                            T.kicked_by = o.seat;
                        } else {
                            T.kicked_by = -1;
                        }
                    }
                } else {
                    T.kicked_by = -1;
                }

                if (P.st != S_REWIND) {
                    const i64 gap = t_obs - T.last_seen_t;
                    if (T.rhn > 0 && gap > 1 && gap <= 25) {
                        const i64 sx = T.rhx[T.rhn - 1], sy = T.rhy[T.rhn - 1];
                        for (i64 s = 1; s < gap; ++s) {
                            if (T.rhn > cf.rewind_back) {
                                for (int j = 1; j < T.rhn; ++j) { T.rhx[j - 1] = T.rhx[j]; T.rhy[j - 1] = T.rhy[j]; }
                                --T.rhn;
                            }
                            T.rhx[T.rhn] = sx + (P.x - sx) * s / gap;
                            T.rhy[T.rhn] = sy + (P.y - sy) * s / gap;
                            ++T.rhn;
                        }
                    } else if (gap > 25) {
                        T.rhn = 0;
                    }
                    if (T.rhn > cf.rewind_back) {
                        for (int j = 1; j < T.rhn; ++j) { T.rhx[j - 1] = T.rhx[j]; T.rhy[j - 1] = T.rhy[j]; }
                        --T.rhn;
                    }
                    T.rhx[T.rhn] = P.x;
                    T.rhy[T.rhn] = P.y;
                    ++T.rhn;
                    if (P.rwx != 0 || P.rwy != 0) {
                        T.rhx[0] = P.rwx;
                        T.rhy[0] = P.rwy;
                    }
                } else if (P.rwx != 0 || P.rwy != 0) {
                    T.rhx[0] = P.rwx;
                    T.rhy[0] = P.rwy;
                    if (T.rhn < 2) {
                        T.rhx[1] = P.x;
                        T.rhy[1] = P.y;
                        T.rhn = 2;
                    }
                }

                T.vis_now = true;
                T.last_seen_t = t_obs;
                T.x = P.x; T.y = P.y;
                T.vx = nvx; T.vy = nvy;
                T.hand = P.hand;
                T.tcd = P.tcd; T.rcd = P.rcd; T.wcd = P.wcd; T.cd = P.cd;
                T.amp = P.amp; T.safe = P.safe;
                T.st = P.st; T.timer = P.timer; T.ax = P.ax; T.ay = P.ay;
                if (P.rwx != 0 || P.rwy != 0) {
                    T.rwx = P.rwx; T.rwy = P.rwy;
                } else if (T.rhn > 0) {
                    T.rwx = T.rhx[0]; T.rwy = T.rhy[0];
                }
            } else {
                T.vis_now = false;
                T.kicked_by = -1;
                if (T.tcd > 0) --T.tcd;
                if (T.rcd > 0) --T.rcd;
                if (T.wcd > 0 && T.wcd < REWIND_SPENT) --T.wcd;
                if (T.cd > 0) --T.cd;
                if (T.amp > 0) --T.amp;
                if (T.safe > 0) --T.safe;
                T.st = S_FREE; T.timer = 0;
                if (P.rwx != 0 || P.rwy != 0) {
                    T.rwx = P.rwx; T.rwy = P.rwy;
                }

                i64 h = 0;
                for (int i = 0; i < cf.knives; ++i) {
                    if (o.kn[k][i].st == KN_HAND) ++h;
                }
                T.hand = h;

                const i64 unseen = t_obs - T.last_seen_t;
                if (unseen <= 35) {
                    i64 pvx = rdiv(T.vx * 88, 100), pvy = rdiv(T.vy * 88, 100);
                    i64 nx = T.x, ny = T.y;
                    move_body(M, cf.body_r, nx, ny, pvx, pvy);
                    if (standable(gi, nx, ny, t_obs)) {
                        T.x = nx; T.y = ny;
                        T.vx = pvx; T.vy = pvy;
                    } else {
                        T.vx = T.vy = 0;
                    }
                } else {
                    T.vx = T.vy = 0;
                }
                T.smooth_vx = T.vx; T.smooth_vy = T.vy;

                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.kn[k][i];
                    if (D.st == KN_OUT && D.age <= 2) {
                        T.x = D.x - rdiv(D.vx * cf.knife_v * D.age, UNIT);
                        T.y = D.y - rdiv(D.vy * cf.knife_v * D.age, UNIT);
                        T.vx = T.vy = 0;
                        T.last_seen_t = t_obs - D.age;
                        T.tcd = imax(0, cf.throw_cd - 5 - D.age);
                    } else if (D.st == KN_BACK && (D.vx != 0 || D.vy != 0)) {
                        i64 ux, uy;
                        if (scale_to(D.vx, D.vy, UNIT, ux, uy)) {
                            const i64 cur_proj = (T.x - D.x) * ux / UNIT + (T.y - D.y) * uy / UNIT;
                            const i64 proj = iclamp(cur_proj > 400 ? cur_proj : 2400LL, 700LL, 5500LL);
                            T.x = D.x + rdiv(ux * proj, UNIT);
                            T.y = D.y + rdiv(uy * proj, UNIT);
                            T.vx = T.vy = 0;
                            T.last_seen_t = imax(T.last_seen_t, t_obs - 2);
                        }
                    } else if (T.has_prev_kn && T.prev_kn[i].st == KN_BACK && D.st == KN_HAND) {
                        const Knife& PD = T.prev_kn[i];
                        const i64 cx = PD.x + PD.vx, cy = PD.y + PD.vy;
                        if (standable(gi, cx, cy, t_obs)) {
                            T.x = cx; T.y = cy;
                            T.last_seen_t = t_obs;
                        }
                    }
                    if (T.has_prev_kn && T.prev_kn[i].prime == 0 && D.prime > 0) {
                        T.rcd = imax(0, cf.recall_cd - 1);
                    }
                }

                const bool in_gr = (cell_of_point(cf, M, T.x, T.y, t_obs) == C_GRASS);
                const i64 d2v = (T.x - viewer_x) * (T.x - viewer_x) + (T.y - viewer_y) * (T.y - viewer_y);
                if (!wall_between(M, viewer_x, viewer_y, T.x, T.y) && !(in_gr && d2v > cf.see_r * cf.see_r)) {
                    for (int r = 1; r <= 3; ++r) {
                        bool moved = false;
                        for (int d = 0; d < 8; ++d) {
                            const i64 tx = T.x + dir_x[d * 2] * (r * 450) / UNIT;
                            const i64 ty = T.y + dir_y[d * 2] * (r * 450) / UNIT;
                            if (!nav.is_safe_point(tx, ty)) continue;
                            const bool gr2 = (cell_of_point(cf, M, tx, ty, t_obs) == C_GRASS);
                            const i64 dd2 = (tx - viewer_x) * (tx - viewer_x) + (ty - viewer_y) * (ty - viewer_y);
                            if (wall_between(M, viewer_x, viewer_y, tx, ty) || (gr2 && dd2 > cf.see_r * cf.see_r)) {
                                T.x = tx; T.y = ty;
                                moved = true;
                                break;
                            }
                        }
                        if (moved) break;
                    }
                }
            }

            for (int i = 0; i < cf.knives; ++i) T.prev_kn[i] = o.kn[k][i];
            T.has_prev_kn = true;
        }
    }

    void sync_me_now(const GameInfo& gi, const Obs& o, Game& g) const {
        const Config& cf = gi.cfg;
        g.t = o.t;
        g.p[o.seat] = o.me();
        g.p[o.seat].team = gi.team[o.seat];
        g.p[o.seat].px = o.me().x;
        g.p[o.seat].py = o.me().y;
        g.p[o.seat].unknown = 0;
        if (my_kick_fire_t >= o.t - cf.kick_stun - 2) {
            for (int k = 0; k < o.n; ++k) {
                if (k != o.seat && g.p[k].alive && g.p[k].st == S_STUN && trk[k].kicked_by == o.seat) {
                    g.p[k].kicked_by = o.seat;
                }
            }
        }
        for (int i = 0; i < MAXK; ++i) g.kn[o.seat][i] = o.kn[o.seat][i];
        for (int i = 0; i < o.nobj; ++i) g.whp[i] = o.whp[i];
        g.amp_on = o.amp_on;
        g.amp_next = o.amp_next;
        g.over = false;
        g.LM();
    }

    void build_sim_states(const GameInfo& gi, const Obs& o, Game& g_past, Game& g_now) const {
        const Config& cf = gi.cfg;
        const i64 t_obs = imax(0, o.t - cf.delay);
        g_past = Game(gi, o);
        g_past.t = t_obs;

        const int obs_slot = int(t_obs % HIST_RING);
        if (o.t > t_obs && my_hist_valid[obs_slot]) {
            g_past.p[o.seat] = my_hist_p[obs_slot];
            g_past.p[o.seat].team = gi.team[o.seat];
            g_past.p[o.seat].px = g_past.p[o.seat].x;
            g_past.p[o.seat].py = g_past.p[o.seat].y;
            g_past.p[o.seat].unknown = 0;
            for (int i = 0; i < cf.knives; ++i) g_past.kn[o.seat][i] = my_hist_kn[obs_slot][i];
        }

        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || is_mate(gi, k)) continue;
            const EnemyTrack& T = trk[k];
            Player& P = g_past.p[k];
            if (o.p[k].vis) {
                P.kicked_by = T.kicked_by;
                if (T.rhn > P.hn) {
                    P.hn = T.rhn;
                    for (int j = 0; j < T.rhn; ++j) { P.hx[j] = T.rhx[j]; P.hy[j] = T.rhy[j]; }
                }
                if ((T.rwx != 0 || T.rwy != 0) && P.hn > 0) {
                    P.hx[0] = T.rwx; P.hy[0] = T.rwy;
                    P.rwx = T.rwx; P.rwy = T.rwy;
                }
            } else {
                bool has_back_knife = false;
                for (int i = 0; i < cf.knives; ++i) {
                    if (o.kn[k][i].st == KN_BACK || o.kn[k][i].prime > 0) has_back_knife = true;
                }
                if (t_obs - T.last_seen_t <= 3 || has_back_knife) {
                    P.unknown = 0;
                    P.vis = (t_obs - T.last_seen_t <= 3) ? 1 : 0;
                    P.x = T.x; P.y = T.y; P.px = T.x; P.py = T.y;
                    P.vx = T.vx; P.vy = T.vy;
                    P.st = S_FREE; P.timer = 0;
                    P.hand = T.hand;
                    P.tcd = T.tcd; P.rcd = T.rcd; P.wcd = T.wcd; P.cd = T.cd;
                    P.amp = T.amp; P.safe = T.safe;
                    P.rwx = T.rwx; P.rwy = T.rwy;
                    P.hn = 2;
                    P.hx[0] = (T.rwx || T.rwy) ? T.rwx : T.x;
                    P.hy[0] = (T.rwx || T.rwy) ? T.rwy : T.y;
                    P.hx[1] = T.x; P.hy[1] = T.y;
                }
            }
        }
        g_past.LM();

        g_now = g_past;
        for (i64 stp = t_obs; stp < o.t; ++stp) {
            Action acts[MAXP];
            const int s_slot = int(stp % HIST_RING);
            if (my_hist_valid[s_slot]) acts[o.seat] = my_hist_act[s_slot];
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !g_now.p[k].alive || g_now.p[k].unknown) continue;
                const EnemyTrack& T = trk[k];
                i64 mx = T.smooth_vx, my = T.smooth_vy;
                if (T.jitter > 50) { mx /= 2; my /= 2; }
                i64 ddx = 0, ddy = 0;
                if (compute_knife_dodge(gi, g_now, k, ddx, ddy)) {
                    mx = ddx; my = ddy;
                }
                if (mx != 0 || my != 0) {
                    scale_to(mx, my, UNIT, mx, my);
                    if (!standable(gi, g_now.p[k].x + mx / 4, g_now.p[k].y + my / 4, stp)) {
                        safe_move_dir(gi, g_now.p[k].x, g_now.p[k].y, stp, mx, my);
                    }
                }
                acts[k].mx = mx;
                acts[k].my = my;
            }
            g_now.over = false;
            g_now.step(acts);
        }

        sync_me_now(gi, o, g_now);
    }

    // Build an adversarial "Enemy Rewinds" game state when an enemy has wcd <= delay + 3
    // and >= 1 out/ground knife whose sweep fan threatens us!
    bool build_hidden_enemy_rewind_state(const GameInfo& gi, const Obs& o, const Game& g_past, Game& g_erw) const {
        const Config& cf = gi.cfg;
        const i64 t_obs = imax(0, o.t - cf.delay);

        int rw_enemy = -1;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !g_past.p[k].alive || g_past.p[k].unknown || is_mate(gi, k)) continue;
            const Player& E = g_past.p[k];
            if (E.wcd > cf.delay + 3 || E.rw_on || E.st == S_REWIND) continue;
            const i64 rx = (E.rwx || E.rwy) ? E.rwx : (E.hn > 0 ? E.hx[0] : E.x);
            const i64 ry = (E.rwx || E.rwy) ? E.rwy : (E.hn > 0 ? E.hy[0] : E.y);
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = g_past.kn[k][i];
                if (D.st != KN_GROUND && D.st != KN_OUT) continue;
                if (wall_between(gi.M(), D.x, D.y, o.me().x, o.me().y)) continue;
                const i64 d2 = min_sweep_fan_dist2(o.me().x, o.me().y, D.x, D.y, E.x, E.y, rx, ry);
                if (d2 <= 2100LL * 2100LL) {
                    rw_enemy = k;
                    break;
                }
            }
            if (rw_enemy >= 0) break;
        }
        if (rw_enemy < 0) return false;

        g_erw = g_past;
        for (i64 stp = t_obs; stp < o.t; ++stp) {
            Action acts[MAXP];
            const int s_slot = int(stp % HIST_RING);
            if (my_hist_valid[s_slot]) acts[o.seat] = my_hist_act[s_slot];
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !g_erw.p[k].alive || g_erw.p[k].unknown) continue;
                if (k == rw_enemy && g_erw.p[k].wcd == 0 && g_erw.p[k].st != S_REWIND) {
                    acts[k].skill = SK_REWIND;
                } else {
                    acts[k].mx = trk[k].smooth_vx;
                    acts[k].my = trk[k].smooth_vy;
                    if (acts[k].mx != 0 || acts[k].my != 0) {
                        scale_to(acts[k].mx, acts[k].my, UNIT, acts[k].mx, acts[k].my);
                        safe_move_dir(gi, g_erw.p[k].x, g_erw.p[k].y, stp, acts[k].mx, acts[k].my);
                    }
                }
            }
            g_erw.over = false;
            g_erw.step(acts);
        }
        sync_me_now(gi, o, g_erw);
        return true;
    }

    Action sim_enemy_act(const GameInfo& gi, const Game& g, int k, int step_idx, int reaction_step) const {
        Action a;
        const Player& E = g.p[k];
        if (!E.alive || E.unknown) return a;
        const Config& cf = gi.cfg;

        int tgt = -1;
        i64 best_d = -1;
        for (int q = 0; q < g.n; ++q) {
            if (q == k || !g.p[q].alive || g.p[q].unknown || g.mates(k, q)) continue;
            const i64 d = ilen(g.p[q].x - E.x, g.p[q].y - E.y);
            if (best_d < 0 || d < best_d) { best_d = d; tgt = q; }
        }

        // NOTE: Do NOT trigger SK_REWIND inside the main rollout! Triggering SK_REWIND cancels E's S_THROW
        // and reverses E's flying KN_OUT knives into KN_BACK, blinding us to straight knives!
        // Enemy SK_REWIND is tested in its own dedicated adversarial branch (survives_hidden_enemy_rewind).

        // Enemy SK_RECALL on grounded knives behind Q
        if (tgt >= 0 && E.st == S_FREE && E.rcd == 0) {
            const Player& Q = g.p[tgt];
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st == KN_GROUND && D.prime == 0) {
                    if (pt_seg_dist2(Q.x, Q.y, D.x, D.y, E.x, E.y) <= 1200LL * 1200LL || E.hand == 0) {
                        a.skill = SK_RECALL;
                        a.arg = i;
                        break;
                    }
                }
            }
        }

        const bool can_e_kick = (E.st == S_FREE || (cf.dash_kick && g.dash_moving(E))) && E.safe == 0;

        if (step_idx < reaction_step) {
            if (tgt >= 0 && can_e_kick) {
                const Player& Q = g.p[tgt];
                const i64 slide = g.dash_moving(E) ? (g.boosted(E) ? 375 : 750) : 0;
                const i64 ex = E.x + rdiv(E.ax * slide, UNIT);
                const i64 ey = E.y + rdiv(E.ay * slide, UNIT);
                const i64 qx = Q.x + Q.vx * 2, qy = Q.y + Q.vy * 2;
                if (ilen(qx - ex, qy - ey) <= cf.kick_reach - 20 && !wall_between(g.M(), ex, ey, Q.x, Q.y)) {
                    a.act = A_KICK;
                    a.ax = qx - ex;
                    a.ay = qy - ey;
                    return a;
                }
            }
            if (tgt >= 0) {
                const Player& Q = g.p[tgt];
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = g.kn[k][i];
                    if (D.st == KN_BACK && !wall_between(g.M(), D.x, D.y, Q.x, Q.y)) {
                        const i64 dkx = Q.x - D.x, dky = Q.y - D.y;
                        const i64 dkl = ilen(dkx, dky);
                        const i64 del = ilen(E.x - D.x, E.y - D.y);
                        if (dkl > 100 && del > dkl - 400) {
                            const i64 goal_x = D.x + rdiv(dkx * (del + 400), dkl);
                            const i64 goal_y = D.y + rdiv(dky * (del + 400), dkl);
                            a.mx = goal_x - E.x;
                            a.my = goal_y - E.y;
                            safe_move_dir(gi, E.x, E.y, g.t, a.mx, a.my);
                            return a;
                        }
                    }
                }
            }
            i64 mx = E.vx, my = E.vy;
            if (trk[k].jitter > 50) { mx /= 2; my /= 2; }
            if (mx != 0 || my != 0) {
                scale_to(mx, my, UNIT, mx, my);
                safe_move_dir(gi, E.x, E.y, g.t, mx, my);
            }
            a.mx = mx; a.my = my;
            return a;
        }

        i64 dodge_x = 0, dodge_y = 0;
        bool threatened = false;
        if (compute_knife_dodge(gi, g, k, dodge_x, dodge_y)) {
            threatened = true;
        }

        if (threatened) {
            a.mx = dodge_x; a.my = dodge_y;
        } else if (tgt >= 0) {
            const Player& Q = g.p[tgt];
            bool pulling = false;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st == KN_BACK && !wall_between(g.M(), D.x, D.y, Q.x, Q.y)) {
                    const i64 dkx = Q.x - D.x, dky = Q.y - D.y;
                    const i64 dkl = ilen(dkx, dky);
                    const i64 del = ilen(E.x - D.x, E.y - D.y);
                    if (dkl > 100 && del > dkl - 400) {
                        const i64 goal_x = D.x + rdiv(dkx * (del + 400), dkl);
                        const i64 goal_y = D.y + rdiv(dky * (del + 400), dkl);
                        a.mx = goal_x - E.x;
                        a.my = goal_y - E.y;
                        pulling = true;
                        break;
                    }
                }
            }
            if (!pulling) {
                const i64 dx = Q.x - E.x, dy = Q.y - E.y;
                if (best_d < 2500 || Q.st == S_DASH || Q.st == S_KICK) {
                    a.mx = -dx; a.my = -dy;
                } else if (best_d > 4400) {
                    a.mx = dx; a.my = dy;
                } else {
                    a.mx = -dy; a.my = dx;
                }
            }
        }
        safe_move_dir(gi, E.x, E.y, g.t, a.mx, a.my);

        if (tgt >= 0 && can_e_kick) {
            const Player& Q = g.p[tgt];
            const i64 slide = g.dash_moving(E) ? (g.boosted(E) ? 375 : 750) : 0;
            const i64 ex = E.x + rdiv(E.ax * slide, UNIT);
            const i64 ey = E.y + rdiv(E.ay * slide, UNIT);
            const i64 dx = Q.x - ex, dy = Q.y - ey;
            if (ilen(dx, dy) <= cf.kick_reach - 50 && !wall_between(g.M(), ex, ey, Q.x, Q.y)) {
                a.act = A_KICK;
                a.ax = dx; a.ay = dy;
            } else if (E.st == S_FREE && !threatened && E.hand > 0 && E.tcd == 0 && best_d < 5400 && !wall_between(g.M(), E.x, E.y, Q.x, Q.y)) {
                a.act = A_THROW;
                a.ax = (Q.x - E.x) + Q.vx * 3;
                a.ay = (Q.y - E.y) + Q.vy * 3;
            }
        }
        return a;
    }

    int pick_recall_knife(const GameInfo& gi, const Game& g, bool sneaking_in_grass) const {
        const Config& cf = gi.cfg;
        const Player& me = g.p[gi.seat];
        if (me.st != S_FREE || me.rcd > 0) return -1;
        if (sneaking_in_grass && me.hand > 0) return -1;

        int best_i = -1;
        i64 best_val = -100000;
        for (int i = 0; i < cf.knives; ++i) {
            const Knife& D = g.kn[gi.seat][i];
            if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;

            i64 kx = D.x, ky = D.y;
            if (D.st == KN_OUT) {
                if (D.left > 1800) continue;
                const i64 adv = imin(D.left, cf.knife_v * cf.recall_delay);
                kx += rdiv(D.vx * adv, UNIT);
                ky += rdiv(D.vy * adv, UNIT);
                i64 hx, hy;
                if (seg_wall(gi.M(), D.x, D.y, kx, ky, hx, hy)) { kx = hx; ky = hy; }
            }

            i64 hx, hy;
            const bool hit_w = seg_wall(gi.M(), kx, ky, me.x, me.y, hx, hy);
            bool breaks_wall = false;
            if (hit_w) {
                int wids[4];
                int nw = objects_at(gi.M(), hx, hy, wids, 4);
                for (int w = 0; w < nw; ++w) {
                    if (wids[w] >= 0 && wids[w] < MAXOBJ && g.whp[wids[w]] == 1) breaks_wall = true;
                }
            }

            bool hits_corridor = false;
            bool useful_trap_behind_enemy = false;
            i64 val = hit_w ? (breaks_wall ? 400 : -2500) : 800;

            for (int q = 0; q < g.n; ++q) {
                if (q == gi.seat || !g.p[q].alive || g.p[q].unknown || is_mate(gi, q)) continue;
                const Player& E = g.p[q];
                const i64 px = E.x + E.vx * 4;
                const i64 py = E.y + E.vy * 4;
                if (!wall_between(gi.M(), kx, ky, px, py)) {
                    const i64 d2 = pt_seg_dist2(px, py, kx, ky, me.x, me.y);
                    if (d2 <= 1050LL * 1050LL) {
                        hits_corridor = true;
                        val += 8500 - isqrt(d2) * 4;
                        if (E.st == S_STUN) val += 14000;
                    }
                    const i64 dot = (kx - me.x) * (E.x - me.x) + (ky - me.y) * (E.y - me.y);
                    const i64 de2 = (E.x - me.x) * (E.x - me.x) + (E.y - me.y) * (E.y - me.y);
                    if (dot > de2 && ilen(kx - E.x, ky - E.y) < 5800) {
                        useful_trap_behind_enemy = true;
                    }
                }
            }

            if (me.hand >= 1 && !hits_corridor) {
                if (useful_trap_behind_enemy) continue;
                if (hit_w && !breaks_wall) continue;
                if (me.hand >= 2) continue;
            }

            val -= ilen(kx - me.x, ky - me.y) / 10;
            if (me.hand == 0 || hits_corridor || val > 0) {
                if (val > best_val) {
                    best_val = val;
                    best_i = i;
                }
            }
        }
        return best_i;
    }

    struct Cand {
        Action a;
        int dash_kick = 0;
    };

    bool compute_knife_dodge(const GameInfo& gi, const Game& g, int seat, i64& out_dx, i64& out_dy) const {
        const Config& cf = gi.cfg;
        const Player& me = g.p[seat];
        out_dx = 0; out_dy = 0;
        bool danger = false;

        auto pick_best_perp = [&](i64 src_x, i64 src_y, i64 ux, i64 uy, i64 max_along, i64 max_perp, i64 weight) {
            const i64 rx = me.x - src_x, ry = me.y - src_y;
            const i64 along = (rx * ux + ry * uy) / UNIT;
            if (along < -350 || along > max_along) return;
            const i64 perp = (rx * (-uy) + ry * ux) / UNIT;
            if (iabs(perp) >= max_perp) return;

            i64 best_clr = -1000000LL;
            i64 best_sgn = (perp >= 0) ? 1 : -1;
            for (i64 sgn : {1LL, -1LL}) {
                const i64 pdx = (-uy) * sgn, pdy = ux * sgn;
                i64 tx = me.x, ty = me.y;
                bool ok = true;
                for (int st = 0; st < 3; ++st) {
                    i64 vx = rdiv(pdx * cf.run_v, UNIT), vy = rdiv(pdy * cf.run_v, UNIT);
                    move_body(g.M(), cf.body_r, tx, ty, vx, vy);
                    if (!standable(gi, tx, ty, g.t)) { ok = false; break; }
                }
                if (!ok) continue;
                const i64 end_perp = iabs(((tx - src_x) * (-uy) + (ty - src_y) * ux) / UNIT);
                if (end_perp > best_clr) {
                    best_clr = end_perp;
                    best_sgn = sgn;
                }
            }
            out_dx += (-uy) * best_sgn * weight;
            out_dy += ux * best_sgn * weight;
            danger = true;
        };

        for (int k = 0; k < g.n; ++k) {
            if (k == seat || is_mate(gi, k)) continue;
            if (g.p[k].alive && !g.p[k].unknown && g.p[k].st == S_THROW) {
                const Player& E = g.p[k];
                if (!wall_between(g.M(), E.x, E.y, me.x, me.y)) {
                    pick_best_perp(E.x, E.y, E.ax, E.ay, 6800, 1150, 2);
                }
            }
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = g.kn[k][i];
                const bool soon_back = (D.prime > 0 && D.prime <= 5 && g.p[k].alive && !g.p[k].unknown);
                if (!knife_flying(D.st) && !soon_back) continue;
                if (wall_between(g.M(), D.x, D.y, me.x, me.y)) continue;
                i64 kvx = D.vx, kvy = D.vy;
                if (D.st == KN_BACK || soon_back) {
                    if (D.st == KN_BACK && (D.vx != 0 || D.vy != 0) && !g.p[k].vis) {
                        kvx = D.vx; kvy = D.vy;
                    } else {
                        kvx = g.p[k].x - D.x;
                        kvy = g.p[k].y - D.y;
                    }
                }
                i64 ux, uy;
                if (!scale_to(kvx, kvy, UNIT, ux, uy)) continue;
                const bool rw_fast = (D.st == KN_BACK && g.p[k].st == S_REWIND);
                const i64 max_along = rw_fast ? 9500 : ((D.st == KN_BACK || soon_back) ? 6500 : 5200);
                const i64 max_perp = rw_fast ? 1650 : ((D.st == KN_BACK || soon_back) ? 1450 : 1200);
                pick_best_perp(D.x, D.y, ux, uy, max_along, max_perp, rw_fast ? 4 : 3);
            }
        }
        return danger;
    }

    bool has_enemy_rewind_threat(const GameInfo& gi, const Game& g_now, int seat) const {
        const Config& cf = gi.cfg;
        for (int k = 0; k < g_now.n; ++k) {
            if (k == seat || !g_now.p[k].alive || g_now.p[k].unknown || is_mate(gi, k)) continue;
            const Player& E = g_now.p[k];
            if (E.wcd > 6 || E.rw_on || E.st == S_REWIND) continue;
            const i64 rx = (E.rwx || E.rwy) ? E.rwx : (E.hn > 0 ? E.hx[0] : E.x);
            const i64 ry = (E.rwx || E.rwy) ? E.rwy : (E.hn > 0 ? E.hy[0] : E.y);
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = g_now.kn[k][i];
                if (D.st != KN_GROUND && D.st != KN_OUT) continue;
                if (wall_between(gi.M(), D.x, D.y, g_now.p[seat].x, g_now.p[seat].y)) continue;
                const i64 d2 = min_sweep_fan_dist2(g_now.p[seat].x, g_now.p[seat].y, D.x, D.y, E.x, E.y, rx, ry);
                if (d2 <= 2400LL * 2400LL) return true;
            }
        }
        return false;
    }

    int enemy_rewind_death_step(const GameInfo& gi, const Game& g_base, int seat, const Action& act0) const {
        Game g = g_base;
        for (int s = 0; s < 6; ++s) {
            Action acts[MAXP];
            if (s == 0) {
                acts[seat] = act0;
            } else if (g.p[seat].alive) {
                i64 mx = act0.mx, my = act0.my;
                i64 ddx = 0, ddy = 0;
                if (compute_knife_dodge(gi, g, seat, ddx, ddy)) { mx = ddx; my = ddy; }
                safe_move_dir(gi, g.p[seat].x, g.p[seat].y, g.t, mx, my);
                acts[seat].mx = mx; acts[seat].my = my;
            }
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown || is_mate(gi, k)) continue;
                if (g.p[k].wcd == 0 && !g.p[k].rw_on && g.p[k].st != S_REWIND) {
                    acts[k].skill = SK_REWIND;
                } else {
                    acts[k] = sim_enemy_act(gi, g, k, s, 3);
                }
            }
            g.over = false;
            g.step(acts);
            if (!g.p[seat].alive) return s;
        }
        return -1;
    }

    i64 evaluate_cand(const GameInfo& gi, const Obs& o, const Game& g_now, const Cand& cand,
                      int primary_tgt, i64 desired_dist, bool immediate_knife_threat,
                      i64& out_quick_survival, bool& out_landed_kick) const {
        const Config& cf = gi.cfg;
        const int seat = o.seat;
        Game g = g_now;
        int live_enemies = 0;
        for (int q = 0; q < g.n; ++q) {
            if (q != seat && g.p[q].alive && !g.p[q].unknown && !is_mate(gi, q)) ++live_enemies;
        }
        const int H = (live_enemies >= 2) ? 11 : 14;
        const int reaction_step = int(iclamp(cf.delay + 1, 1, 5));

        const i64 start_score = g.p[seat].score;
        const i64 start_amp = g.p[seat].amp;
        const i64 start_hold = g.p[seat].hold;
        const i64 start_clash = g.p[seat].n_clash;

        int my_dead_step = -1;
        int first_kill_step = 100;
        bool victim_had_rewind = false;
        for (int q = 0; q < g.n; ++q) {
            if (q != seat && g.p[q].alive && !g.p[q].unknown && g.p[q].wcd <= 3) victim_had_rewind = true;
        }

        i64 min_knife_d2 = 1000000000LL;
        i64 min_my_knife_to_enemy_d2 = 1000000000LL;
        bool landed_my_kick = false;
        bool landed_wall_daze = false;
        bool got_stunned_by_enemy = false;

        for (int s = 0; s < H; ++s) {
            Action acts[MAXP];
            const Player& me = g.p[seat];

            if (s == 0) {
                acts[seat] = cand.a;
            } else if (me.alive) {
                i64 mx = cand.a.mx, my = cand.a.my;
                if (s >= 5 || cand.a.act != A_NONE) {
                    i64 dx_dodge = 0, dy_dodge = 0;
                    if (compute_knife_dodge(gi, g, seat, dx_dodge, dy_dodge)) {
                        mx = dx_dodge; my = dy_dodge;
                    }
                    safe_move_dir(gi, me.x, me.y, g.t, mx, my);
                } else if (mx != 0 || my != 0) {
                    if (!standable(gi, me.x + mx / 4, me.y + my / 4, g.t)) {
                        safe_move_dir(gi, me.x, me.y, g.t, mx, my);
                    }
                }
                acts[seat].mx = mx;
                acts[seat].my = my;

                // Follow-up combo on enemy stunned by OUR kick (throw or recall!)
                if (acts[seat].act == A_NONE && me.st == S_FREE && me.safe == 0) {
                    for (int q = 0; q < g.n; ++q) {
                        if (q == seat || !g.p[q].alive || g.p[q].unknown || is_mate(gi, q)) continue;
                        if (g.p[q].st == S_STUN && g.p[q].kicked_by == seat && g.p[q].timer >= 2) {
                            if (me.hand > 0 && me.tcd == 0) {
                                const i64 qx = g.p[q].x + g.p[q].vx * 3;
                                const i64 qy = g.p[q].y + g.p[q].vy * 3;
                                if (!wall_between(g.M(), me.x, me.y, qx, qy)) {
                                    acts[seat].act = A_THROW;
                                    acts[seat].ax = qx - me.x;
                                    acts[seat].ay = qy - me.y;
                                    acts[seat].mx = qx - me.x;
                                    acts[seat].my = qy - me.y;
                                    safe_move_dir(gi, me.x, me.y, g.t, acts[seat].mx, acts[seat].my);
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
                acts[k] = sim_enemy_act(gi, g, k, s, reaction_step);
            }

            const i64 prev_sc = g.p[seat].score;
            const i64 prev_st = g.p[seat].st;
            g.over = false;
            g.step(acts);

            if (!g.p[seat].alive && my_dead_step < 0) {
                my_dead_step = s;
            }
            if (g.p[seat].score > prev_sc && first_kill_step > s) {
                first_kill_step = s;
            }
            if (g.p[seat].alive && prev_st != S_STUN && g.p[seat].st == S_STUN) {
                got_stunned_by_enemy = true;
            }

            if (g.p[seat].alive) {
                for (int k = 0; k < g.n; ++k) {
                    if (k == seat || is_mate(gi, k)) continue;
                    if (g.p[k].alive && g.p[k].st == S_STUN && g.p[k].kicked_by == seat) {
                        landed_my_kick = true;
                        if (g.p[k].vx == 0 && g.p[k].vy == 0 && g.p[k].timer >= 10) landed_wall_daze = true;
                    }
                    for (int i = 0; i < cf.knives; ++i) {
                        const Knife& D = g.kn[k][i];
                        if (!knife_flying(D.st)) continue;
                        const i64 d2 = (D.x - g.p[seat].x) * (D.x - g.p[seat].x) + (D.y - g.p[seat].y) * (D.y - g.p[seat].y);
                        if (d2 < min_knife_d2) min_knife_d2 = d2;
                    }
                    if (g.p[k].alive && !g.p[k].unknown) {
                        for (int i = 0; i < cf.knives; ++i) {
                            const Knife& MD = g.kn[seat][i];
                            if (!knife_flying(MD.st)) continue;
                            const i64 ed2 = (MD.x - g.p[k].x) * (MD.x - g.p[k].x) + (MD.y - g.p[k].y) * (MD.y - g.p[k].y);
                            if (ed2 < min_my_knife_to_enemy_d2) min_my_knife_to_enemy_d2 = ed2;
                        }
                    }
                }
            }
        }

        out_landed_kick = landed_my_kick;
        if (my_dead_step >= 0) {
            out_quick_survival = -10000000LL + my_dead_step * 150000LL;
            const i64 gained = g.p[seat].score - start_score;
            return out_quick_survival + gained * 20000LL;
        }
        out_quick_survival = 0;

        i64 total = 0;
        const Player& end_me = g.p[seat];

        if (got_stunned_by_enemy) {
            total -= 48000LL;
        }

        // 1. Exact Score Gained (only count kills on genuinely visible/fresh targets)
        i64 gained_pts = end_me.score - start_score;
        if (gained_pts > 0) {
            bool ghost_kill = false;
            for (int q = 0; q < g.n; ++q) {
                if (q != seat && g_now.p[q].alive && !g.p[q].alive && g_now.p[q].vis == 0) ghost_kill = true;
            }
            if (ghost_kill) {
                gained_pts = 0;
            } else {
                i64 kill_val = gained_pts * 62000LL - first_kill_step * 500LL;
                if (victim_had_rewind && first_kill_step >= reaction_step) kill_val = kill_val * 78 / 100;
                total += kill_val;
            }
        }

        // Don't start 5-step A_THROW right inside or on the edge of a free enemy's kick cone!
        if (cand.a.act == A_THROW) {
            for (int q = 0; q < g.n; ++q) {
                if (q == seat || !g_now.p[q].alive || g_now.p[q].unknown || is_mate(gi, q)) continue;
                const Player& E = g_now.p[q];
                if (E.st == S_FREE && E.safe == 0 && ilen(E.x - o.me().x, E.y - o.me().y) <= cf.kick_reach + 350 &&
                    !wall_between(g_now.M(), E.x, E.y, o.me().x, o.me().y)) {
                    total -= 22000LL;
                }
            }
        }

        // 2. Verified Kick Hit / Wall Daze Combo Setup
        if (landed_my_kick && gained_pts == 0 && !got_stunned_by_enemy) {
            total += landed_wall_daze ? 42000LL : 22000LL;
        }

        // 3. Knife Clearance & Locking-Under-Fire Safety (extra margin for enemy drift during S_THROW + DELAY!)
        if (min_knife_d2 < 1450LL * 1450LL) {
            const i64 md = isqrt(min_knife_d2);
            if (md < 950) {
                total -= 18000LL + (950 - md) * 110;
            } else {
                total -= (1450 - md) * 28;
            }
        }
        if (immediate_knife_threat && gained_pts == 0) {
            if (cand.a.act == A_THROW || cand.a.act == A_KICK) {
                total -= 26000LL;
            }
        }

        // 4. Overload Device (AMP) Control (using obstacle-aware NavGrid routing when walls/pits intervene!)
        auto amp_progress_score = [&](i64 weight) -> i64 {
            const i64 ax = g.amp_x(), ay = g.amp_y();
            if (nav.segment_walkable(end_me.x, end_me.y, ax, ay)) {
                return -imin(ilen(end_me.x - ax, end_me.y - ay), 12000LL) * weight;
            }
            i64 ndx = 0, ndy = 0;
            if (nav.dir_to(o.me().x, o.me().y, ax, ay, ndx, ndy)) {
                i64 ux = 0, uy = 0;
                if (scale_to(ndx, ndy, UNIT, ux, uy)) {
                    const i64 prog = ((end_me.x - o.me().x) * ux + (end_me.y - o.me().y) * uy) / UNIT;
                    return -8000LL * weight + prog * weight * 2;
                }
            }
            return -12000LL * weight;
        };
        if (end_me.amp > start_amp && start_amp == 0) {
            total += 58000LL;
        } else if (g.amp_on) {
            if (end_me.hold > start_hold) {
                total += end_me.hold * 1800LL;
            }
            int crowd = 0;
            for (int k = 0; k < o.n; ++k) {
                if (k != seat && trk[k].alive && ilen(trk[k].x - g.amp_x(), trk[k].y - g.amp_y()) < 2200) ++crowd;
            }
            if (crowd <= 1) {
                total += amp_progress_score(3);
            }
        } else if (o.amp_next >= 0 && o.amp_next - o.t <= 65) {
            total += amp_progress_score(2);
        }

        // 5. Strict Dash Discipline, Ammo Management, & Active Pincer Pressure!
        bool any_my_returning = false;
        for (int i = 0; i < cf.knives; ++i) {
            if (g.kn[seat][i].st == KN_BACK || g.kn[seat][i].prime > 0) any_my_returning = true;
        }
        if (end_me.hand == 0 && !any_my_returning && end_me.rcd > 12) {
            total -= 8000LL;
        } else if (end_me.hand >= 1) {
            total += 1200LL + end_me.hand * 300LL;
        }

        if (cand.a.act == A_DASH) {
            bool safe_inv_dash = g_now.overload_safe(o.me()) && (o.me().safe >= 10);
            if (safe_inv_dash) {
                for (int q = 0; q < o.n; ++q) {
                    if (q != seat && trk[q].alive && !is_mate(gi, q) &&
                        ilen(trk[q].x - end_me.x, trk[q].y - end_me.y) < cf.kick_reach + 650) {
                        safe_inv_dash = false;
                    }
                }
            }
            if (safe_inv_dash) {
                total -= 6000LL;
            } else {
                total -= 500000LL;
            }
        }
        if (cand.a.act == A_KICK && !landed_my_kick && gained_pts == 0) {
            total -= 26000LL;
        }
        if (cand.a.act == A_THROW && gained_pts == 0 && !landed_my_kick) {
            if (end_me.n_clash > start_clash) {
                total -= 9000LL;
            } else {
                bool keep_reserve = (o.me().hand == 1 && o.me().rcd > 14 && o.me().wcd > 16 && !any_my_returning && o.me().amp == 0);
                bool enemy_punishable = false;
                if (primary_tgt >= 0 && g_now.p[primary_tgt].alive && !g_now.p[primary_tgt].unknown) {
                    const Player& E = g_now.p[primary_tgt];
                    const i64 d = ilen(E.x - o.me().x, E.y - o.me().y);
                    if (E.st != S_FREE || d < 2600) enemy_punishable = true;
                }
                if (keep_reserve && !enemy_punishable) {
                    total -= 9500LL;
                } else if (!immediate_knife_threat && !got_stunned_by_enemy) {
                    const i64 min_ed = isqrt(min_my_knife_to_enemy_d2);
                    if (min_ed < 1850) {
                        total += 4400LL - min_ed * 2;
                        if (any_my_returning) total += 2400LL; // Reward simultaneous front+back pincer!
                    } else {
                        total -= 2000LL;
                    }
                } else {
                    total -= 3500LL;
                }
            }
        }
        if (cand.a.skill == SK_REWIND && gained_pts == 0) {
            if (o.me().st == S_STUN && o.me().timer >= 4) {
                total -= 4000LL;
            } else {
                total -= 36000LL;
            }
        }

        // Our knives: avoid stranding behind walls, reward pincer, homing pull, & offensive rewind sweep setup!
        const bool my_rw_soon = (end_me.wcd <= 12 && !end_me.rw_on);
        for (int i = 0; i < cf.knives; ++i) {
            const Knife& D = g.kn[seat][i];
            if (D.st == KN_GROUND) {
                if (wall_between(g.M(), D.x, D.y, end_me.x, end_me.y)) {
                    total -= 1200LL;
                } else if (primary_tgt >= 0 && trk[primary_tgt].alive) {
                    const EnemyTrack& T = trk[primary_tgt];
                    const i64 d2 = pt_seg_dist2(T.x, T.y, D.x, D.y, end_me.x, end_me.y);
                    if (d2 < 1600LL * 1600LL) total += 1500LL;
                    if (my_rw_soon && !wall_between(g.M(), D.x, D.y, T.x, T.y)) {
                        const i64 fan_d2 = min_sweep_fan_dist2(T.x, T.y, D.x, D.y, end_me.x, end_me.y, end_me.rwx, end_me.rwy);
                        if (fan_d2 < 1000LL * 1000LL) total += 2800LL;
                    }
                }
            } else if (D.st == KN_BACK || D.prime > 0) {
                if (wall_between(g.M(), D.x, D.y, end_me.x, end_me.y)) {
                    total -= 1500LL;
                }
                for (int q = 0; q < o.n; ++q) {
                    if (q == seat || !trk[q].alive || is_mate(gi, q)) continue;
                    if (!wall_between(g.M(), D.x, D.y, trk[q].x, trk[q].y)) {
                        const i64 d2 = pt_seg_dist2(trk[q].x, trk[q].y, D.x, D.y, end_me.x, end_me.y);
                        if (d2 < 1300LL * 1300LL) total += 3000LL;
                    }
                }
            }
        }

        // 6. Terrain Safety & Anti-Pit-Kick / Anti-Wall-Daze Positioning!
        if (!nav.is_safe_point(end_me.x, end_me.y)) {
            total -= 15000LL;
        }
        for (int k = 0; k < o.n; ++k) {
            if (k == seat || !trk[k].alive || is_mate(gi, k)) continue;
            const i64 edx = end_me.x - trk[k].x, edy = end_me.y - trk[k].y;
            const i64 ed = ilen(edx, edy);
            if (ed > 0 && ed < 3100) {
                i64 kux, kuy;
                if (scale_to(edx, edy, UNIT, kux, kuy)) {
                    for (i64 d_s : {650LL, 1250LL, 1850LL, 2450LL}) {
                        const i64 sx = end_me.x + rdiv(kux * d_s, UNIT);
                        const i64 sy = end_me.y + rdiv(kuy * d_s, UNIT);
                        if (circle_hits_wall(g.M(), cf.body_r, sx, sy)) break;
                        if (!standable(gi, sx, sy, g.t + 6)) {
                            total -= (ed < 2200) ? 20000LL : 10000LL;
                            break;
                        }
                    }
                }
            }
            if (g_now.p[k].alive && !g_now.p[k].unknown && g_now.p[k].st == S_REWIND) {
                const i64 drw = ilen(end_me.x - trk[k].rwx, end_me.y - trk[k].rwy);
                if (drw < 1650) {
                    total -= (1650 - drw) * 16;
                }
            }
        }

        // 7. Continuous Gradient Sweep-Fan & Recall Tripwire Avoidance!
        for (int k = 0; k < o.n; ++k) {
            if (k == seat || !trk[k].alive || is_mate(gi, k)) continue;
            const EnemyTrack& T = trk[k];
            const bool recall_ready = (T.rcd <= 18);
            const bool rewind_ready = (T.wcd <= 30);
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st != KN_GROUND && D.st != KN_OUT && D.prime == 0) continue;
                if (wall_between(g.M(), D.x, D.y, end_me.x, end_me.y)) continue;
                const i64 line_d2 = pt_seg_dist2(end_me.x, end_me.y, D.x, D.y, T.x, T.y);
                if (D.prime > 0 && line_d2 < 1400LL * 1400LL) {
                    total -= (1400 - isqrt(line_d2)) * 18;
                } else if (recall_ready && line_d2 < 1150LL * 1150LL) {
                    total -= (1150 - isqrt(line_d2)) * 9;
                }
                if (rewind_ready) {
                    const i64 fan_d2 = min_sweep_fan_dist2(end_me.x, end_me.y, D.x, D.y, T.x, T.y, T.rwx, T.rwy);
                    if (fan_d2 < 1650LL * 1650LL) {
                        const i64 fd = isqrt(fan_d2);
                        total -= (1650 - fd) * (T.wcd <= 8 ? 22 : 10);
                    }
                    // Extra claymore-zone repulsion within 2200mm of an enemy grounded knife when wcd <= 6!
                    if (T.wcd <= 6 && D.st == KN_GROUND) {
                        const i64 kd = ilen(end_me.x - D.x, end_me.y - D.y);
                        if (kd < 2150 && fan_d2 < 1200LL * 1200LL) {
                            total -= (2150 - kd) * 14;
                        }
                    }
                }
            }
        }

        // 8. Positioning, Navigation, Cover, & Anti-Stall!
        if (primary_tgt >= 0 && trk[primary_tgt].alive) {
            const EnemyTrack& T = trk[primary_tgt];
            const i64 direct_d = ilen(end_me.x - T.x, end_me.y - T.y);
            const bool blocked = !nav.segment_walkable(end_me.x, end_me.y, T.x, T.y);

            if (blocked && direct_d > 1800) {
                i64 nav_dx, nav_dy;
                if (nav.dir_to(o.me().x, o.me().y, T.x, T.y, nav_dx, nav_dy)) {
                    i64 ux, uy;
                    if (scale_to(nav_dx, nav_dy, UNIT, ux, uy)) {
                        const i64 prog = ((end_me.x - o.me().x) * ux + (end_me.y - o.me().y) * uy) / UNIT;
                        total += prog * 3 / 2;
                    }
                }
            } else {
                const i64 diff = iabs(direct_d - desired_dist);
                total -= diff;
                // Extra repulsion if we wander inside a free, un-stunned enemy's kick cone without overload!
                if (T.st == S_FREE && T.safe == 0 && end_me.amp == 0 && direct_d < cf.kick_reach + 350 &&
                    !wall_between(g.M(), end_me.x, end_me.y, T.x, T.y)) {
                    total -= (cf.kick_reach + 350 - direct_d) * 5;
                }
            }

            if ((end_me.tcd > 6 || direct_d > 3800) && T.hand > 0 && T.tcd <= 6) {
                if (wall_between(g.M(), end_me.x, end_me.y, T.x, T.y)) {
                    total += 1500LL;
                } else if (cell_of_point(cf, g.M(), end_me.x, end_me.y, g.t) == C_GRASS &&
                           direct_d > cf.see_r && end_me.expose == 0) {
                    total += 1700LL;
                }
            }

            if (!T.vis_now && (o.t - T.last_seen_t) <= 45 && direct_d < 3200) {
                if (circle_hits_wall(g.M(), cf.body_r + 350, end_me.x, end_me.y)) {
                    total -= 2400LL;
                }
            }
        }

        // 9. FFA Anti-Sandwich
        int enemies_alive = 0;
        for (int k = 0; k < o.n; ++k) if (k != seat && trk[k].alive && !is_mate(gi, k)) ++enemies_alive;
        if (enemies_alive >= 2) {
            for (int a = 0; a < o.n; ++a) {
                if (a == seat || !trk[a].alive || is_mate(gi, a)) continue;
                const i64 dax = trk[a].x - end_me.x, day = trk[a].y - end_me.y;
                const i64 la = ilen(dax, day);
                if (la > 5800 || la == 0) continue;
                for (int b = a + 1; b < o.n; ++b) {
                    if (b == seat || !trk[b].alive || is_mate(gi, b)) continue;
                    const i64 dbx = trk[b].x - end_me.x, dby = trk[b].y - end_me.y;
                    const i64 lb = ilen(dbx, dby);
                    if (lb > 5800 || lb == 0) continue;
                    if (dax * dbx + day * dby < -la * lb * 35 / 100) {
                        if (!wall_between(g.M(), end_me.x, end_me.y, trk[a].x, trk[a].y) &&
                            !wall_between(g.M(), end_me.x, end_me.y, trk[b].x, trk[b].y)) {
                            total -= 7500LL;
                        }
                    }
                }
            }
        }

        return total;
    }

    int eval_throw_dual_dodge(const GameInfo& gi, const Game& g_now, const Action& throw_act) const {
        const Config& cf = gi.cfg;
        const int seat = gi.seat;
        const int reaction_step = int(iclamp(cf.delay + 1, 1, 5));

        // Safety check 0: Can a nearby enemy simply step forward (or dash-kick if already dashing) and kick-interrupt our 5-step S_THROW?!
        {
            Game gk = g_now;
            bool close_enemy = false;
            for (int k = 0; k < gk.n; ++k) {
                if (k == seat || !gk.p[k].alive || gk.p[k].unknown || !gk.p[k].vis || is_mate(gi, k)) continue;
                if (ilen(gk.p[k].x - gk.p[seat].x, gk.p[k].y - gk.p[seat].y) <= cf.kick_reach + 950) close_enemy = true;
            }
            if (close_enemy) {
                for (int s = 0; s < cf.throw_pre; ++s) {
                    Action acts[MAXP];
                    if (s == 0) acts[seat] = throw_act;
                    else { acts[seat].mx = throw_act.mx; acts[seat].my = throw_act.my; }
                    for (int k = 0; k < gk.n; ++k) {
                        if (k == seat || !gk.p[k].alive || gk.p[k].unknown || is_mate(gi, k)) continue;
                        const Player& E = gk.p[k];
                        const i64 dx = gk.p[seat].x - E.x, dy = gk.p[seat].y - E.y;
                        acts[k].mx = dx; acts[k].my = dy;
                        if ((E.st == S_FREE || (cf.dash_kick && gk.dash_moving(E))) && E.safe == 0) {
                            const i64 slide = gk.dash_moving(E) ? (gk.boosted(E) ? 375 : 750) : 0;
                            const i64 ex = E.x + rdiv(E.ax * slide, UNIT), ey = E.y + rdiv(E.ay * slide, UNIT);
                            const i64 qx = gk.p[seat].x + gk.p[seat].vx, qy = gk.p[seat].y + gk.p[seat].vy;
                            if (ilen(qx - ex, qy - ey) <= cf.kick_reach - 20 && !wall_between(gk.M(), ex, ey, qx, qy)) {
                                acts[k].act = A_KICK;
                                acts[k].ax = qx - ex; acts[k].ay = qy - ey;
                            }
                        }
                    }
                    gk.over = false;
                    gk.step(acts);
                    if (!gk.p[seat].alive || gk.p[seat].st == S_STUN) return 0;
                }
            }
        }

        int kills = 0;
        int live_enemies = 0;
        for (int q = 0; q < g_now.n; ++q) {
            if (q != seat && g_now.p[q].alive && !g_now.p[q].unknown && !is_mate(gi, q)) ++live_enemies;
        }
        const int dd_steps = (live_enemies >= 2) ? 10 : 13;

        for (int side = -1; side <= 1; side += 2) {
            Game g = g_now;
            const i64 s0 = g.p[seat].score;
            bool enemy_killed = false;
            for (int s = 0; s < dd_steps; ++s) {
                Action acts[MAXP];
                if (s == 0) {
                    acts[seat] = throw_act;
                } else if (g.p[seat].alive) {
                    i64 mx = throw_act.mx, my = throw_act.my;
                    i64 dx_d = 0, dy_d = 0;
                    if (compute_knife_dodge(gi, g, seat, dx_d, dy_d)) { mx = dx_d; my = dy_d; }
                    safe_move_dir(gi, g.p[seat].x, g.p[seat].y, g.t, mx, my);
                    acts[seat].mx = mx; acts[seat].my = my;
                }
                for (int k = 0; k < g.n; ++k) {
                    if (k == seat || !g.p[k].alive || g.p[k].unknown || is_mate(gi, k)) continue;
                    if (s < reaction_step) {
                        acts[k] = sim_enemy_act(gi, g, k, s, reaction_step);
                    } else {
                        i64 ux = 0, uy = 0;
                        scale_to(throw_act.ax, throw_act.ay, UNIT, ux, uy);
                        i64 mx = (-uy) * side, my = ux * side;
                        safe_move_dir(gi, g.p[k].x, g.p[k].y, g.t, mx, my);
                        acts[k].mx = mx; acts[k].my = my;
                        if (g.p[k].st == S_FREE && g.p[k].safe == 0 &&
                            ilen(g.p[seat].x - g.p[k].x, g.p[seat].y - g.p[k].y) <= cf.kick_reach - 50 &&
                            !wall_between(g.M(), g.p[k].x, g.p[k].y, g.p[seat].x, g.p[seat].y)) {
                            acts[k].act = A_KICK;
                            acts[k].ax = g.p[seat].x - g.p[k].x;
                            acts[k].ay = g.p[seat].y - g.p[k].y;
                        }
                    }
                }
                g.over = false;
                g.step(acts);
                if (!g.p[seat].alive || g.p[seat].st == S_STUN) return 0;
                if (g.p[seat].score > s0) {
                    bool real_k = false;
                    for (int q = 0; q < g.n; ++q) {
                        if (q != seat && g_now.p[q].alive && g_now.p[q].vis && !g.p[q].alive) real_k = true;
                    }
                    if (real_k) enemy_killed = true;
                }
            }
            if (enemy_killed) ++kills;
        }
        return 1 + kills;
    }

    // Dual-dodge evaluator for offensive SK_REWIND sweeps (1500mm/step instant knife recall!)
    int eval_rewind_dual_dodge(const GameInfo& gi, const Game& g_now) const {
        const Config& cf = gi.cfg;
        const int seat = gi.seat;
        const int reaction_step = int(iclamp(cf.delay + 1, 1, 5));
        int kills = 0;

        for (int side = -1; side <= 1; side += 2) {
            Game g = g_now;
            const i64 s0 = g.p[seat].score;
            bool enemy_killed = false;
            for (int s = 0; s < 11; ++s) {
                Action acts[MAXP];
                if (s == 0) acts[seat].skill = SK_REWIND;
                for (int k = 0; k < g.n; ++k) {
                    if (k == seat || !g.p[k].alive || g.p[k].unknown || is_mate(gi, k)) continue;
                    if (s < reaction_step) {
                        acts[k] = sim_enemy_act(gi, g, k, s, reaction_step);
                    } else {
                        i64 dx = g.p[seat].x - g.p[k].x, dy = g.p[seat].y - g.p[k].y;
                        i64 ux = 0, uy = 0;
                        scale_to(dx, dy, UNIT, ux, uy);
                        i64 mx = (-uy) * side, my = ux * side;
                        safe_move_dir(gi, g.p[k].x, g.p[k].y, g.t, mx, my);
                        acts[k].mx = mx; acts[k].my = my;
                    }
                }
                g.over = false;
                g.step(acts);
                if (!g.p[seat].alive) return 0;
                if (g.p[seat].score > s0) {
                    for (int q = 0; q < g.n; ++q) {
                        if (q != seat && g_now.p[q].alive && g_now.p[q].vis && !g.p[q].alive) enemy_killed = true;
                    }
                }
            }
            if (enemy_killed) ++kills;
        }
        return 1 + kills; // 3 = guaranteed sweep kill!
    }

    bool kick_hits_retreating_enemy(const GameInfo& gi, const Game& g_now, const Action& kick_act) const {
        const int seat = gi.seat;
        Game g = g_now;
        for (int s = 0; s < 3; ++s) {
            Action acts[MAXP];
            if (s == 0) acts[seat] = kick_act;
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown || is_mate(gi, k)) continue;
                i64 mx = g.p[k].x - g.p[seat].x, my = g.p[k].y - g.p[seat].y;
                safe_move_dir(gi, g.p[k].x, g.p[k].y, g.t, mx, my);
                acts[k].mx = mx; acts[k].my = my;
            }
            g.over = false;
            g.step(acts);
            if (!g.p[seat].alive || g.p[seat].st == S_STUN) return false;
            for (int k = 0; k < g.n; ++k) {
                if (k != seat && g.p[k].st == S_STUN && g.p[k].kicked_by == seat) return true;
            }
        }
        return false;
    }

    bool dash_kick_hits_retreating(const GameInfo& gi, const Game& g_now, const Action& dash_act) const {
        const Config& cf = gi.cfg;
        const int seat = gi.seat;
        const int reaction_step = int(iclamp(cf.delay + 1, 1, 5));
        Game g = g_now;
        const i64 s0 = g.p[seat].score;
        bool wall_or_kill = false;
        for (int s = 0; s < 10; ++s) {
            Action acts[MAXP];
            if (s == 0) {
                acts[seat] = dash_act;
            } else if (g.p[seat].alive && g.p[seat].st == S_DASH && g.dash_moving(g.p[seat]) && g.p[seat].safe == 0) {
                for (int q = 0; q < g.n; ++q) {
                    if (q == seat || !g.p[q].alive || g.p[q].unknown || is_mate(gi, q) || g.invuln(q)) continue;
                    const i64 slide = g.boosted(g.p[seat]) ? 375 : 750;
                    const i64 mfx = g.p[seat].x + rdiv(g.p[seat].ax * slide, UNIT);
                    const i64 mfy = g.p[seat].y + rdiv(g.p[seat].ay * slide, UNIT);
                    const i64 qfx = g.p[q].x + g.p[q].vx * 2, qfy = g.p[q].y + g.p[q].vy * 2;
                    if (ilen(qfx - mfx, qfy - mfy) <= cf.kick_reach - 40 && !wall_between(g.M(), mfx, mfy, qfx, qfy)) {
                        acts[seat].act = A_KICK;
                        acts[seat].ax = qfx - mfx;
                        acts[seat].ay = qfy - mfy;
                        break;
                    }
                }
            }
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown || is_mate(gi, k)) continue;
                if (s < reaction_step) {
                    acts[k] = sim_enemy_act(gi, g, k, s, reaction_step);
                } else {
                    i64 mx = g.p[k].x - g.p[seat].x, my = g.p[k].y - g.p[seat].y;
                    safe_move_dir(gi, g.p[k].x, g.p[k].y, g.t, mx, my);
                    acts[k].mx = mx; acts[k].my = my;
                }
            }
            g.over = false;
            g.step(acts);
            if (!g.p[seat].alive || g.p[seat].st == S_STUN) return false;
            if (g.p[seat].score > s0) wall_or_kill = true;
            for (int k = 0; k < g.n; ++k) {
                if (k != seat && g.p[k].alive && g.p[k].st == S_STUN && g.p[k].kicked_by == seat &&
                    g.p[k].vx == 0 && g.p[k].vy == 0 && g.p[k].timer >= 10) {
                    wall_or_kill = true;
                }
            }
        }
        return wall_or_kill;
    }

    Action decide(const Obs& o) {
        const auto step_t0 = std::chrono::steady_clock::now();
        const i64 soft_budget_us = (o.t == 0) ? 50000 : 4800;
        const i64 hard_budget_us = (o.t == 0) ? 80000 : 5500;
        auto elapsed_us = [&]() -> i64 {
            return std::chrono::duration_cast<std::chrono::microseconds>(
                       std::chrono::steady_clock::now() - step_t0)
                .count();
        };

        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Player& me = o.me();
        Action best_act;
        if (!me.alive) return best_act;

        if (nav.needs_rebuild(gi, o)) {
            nav.build(gi, &o);
        }
        nav.compute_from(me.x, me.y);
        update_tracks(gi, o);

        Game g_past, g_now;
        build_sim_states(gi, o, g_past, g_now);

        const bool has_erw_threat = has_enemy_rewind_threat(gi, g_now, o.seat);

        int enemies_alive = 0;
        int primary_tgt = -1;
        i64 best_tgt_score = -1000000000LL;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !trk[k].alive || is_mate(gi, k)) continue;
            ++enemies_alive;
            const EnemyTrack& T = trk[k];
            const i64 d_euclid = ilen(T.x - me.x, T.y - me.y);
            const i64 d_nav = nav.dist_mm_to(T.x, T.y);
            const i64 d_eff = (d_nav < INF_DIST) ? (d_euclid + d_nav) / 2 : d_euclid + 4000;
            i64 sc = -d_eff;
            if (T.vis_now) sc += 2500;
            else sc -= (o.t - T.last_seen_t) * 80;
            if (T.st == S_STUN) sc += (T.kicked_by == o.seat) ? 9500 : 5500;
            else if (T.st != S_FREE && T.st != S_REWIND) sc += 2400;
            if (T.hand == 0) sc += 1500;
            if (sc > best_tgt_score) {
                best_tgt_score = sc;
                primary_tgt = k;
            }
        }

        // Safe spacing OUTSIDE enemy kick zone unless we have AMP invuln or target is stunned!
        i64 desired_dist = (enemies_alive <= 1) ? 3050 : 3800;
        if (me.amp > 0) {
            desired_dist = (me.safe >= 6) ? 1250 : 2150;
        } else if (primary_tgt >= 0) {
            const EnemyTrack& T = trk[primary_tgt];
            if (T.st == S_REWIND) {
                desired_dist = 4200;
            } else if (T.st == S_STUN && T.kicked_by == o.seat) {
                desired_dist = 1850;
            } else if (T.amp > 0) {
                desired_dist = 3950;
            } else if (me.hand == 0 && me.rcd > 8) {
                desired_dist = 4500;
            } else if (enemies_alive <= 1) {
                const i64 stall = o.t - last_kill_any_t;
                desired_dist = imax(2450LL, 3050LL - stall * 2);
                if (o.t > 1250) desired_dist = 2050LL;
            }
        }

        bool sneaking_in_grass = false;
        if (cell_of_point(cf, gi.M(), me.x, me.y, o.t) == C_GRASS && me.expose == 0 && !g_now.any_knife_flying(o.seat)) {
            bool far_enough = true;
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !trk[k].alive || is_mate(gi, k)) continue;
                if (ilen(trk[k].x - me.x, trk[k].y - me.y) <= cf.see_r + 200) far_enough = false;
            }
            sneaking_in_grass = far_enough;
        }

        i64 imm_dx = 0, imm_dy = 0;
        const bool immediate_knife_threat = compute_knife_dodge(gi, g_now, o.seat, imm_dx, imm_dy);
        const int default_recall = pick_recall_knife(gi, g_now, sneaking_in_grass);

        Cand cands[64];
        int nc = 0;
        auto add_cand = [&](const Action& a, int dk = 0) {
            if (nc >= 62) return;
            cands[nc++] = Cand{a, dk};
        };

        const bool can_rewind = (me.wcd == 0 && !me.rw_on && o.t > 0 &&
                                 (me.st == S_FREE || cf.rewind_any) && me.st != S_REWIND &&
                                 (me.rwx != 0 || me.rwy != 0) &&
                                 standable(gi, me.rwx, me.rwy, o.t + cf.rewind_dur));

        // Self-Rewind is ALWAYS evaluated in ANY state (S_FREE, S_THROW, S_THROWN, S_DASH, S_KICK, S_KICKED, S_STUN)!
        if (can_rewind) {
            Action ar;
            ar.skill = SK_REWIND;
            add_cand(ar);
        }

        if (me.st == S_KICK || me.st == S_KICKED || me.st == S_STUN || me.st == S_REWIND) {
            Action a0;
            add_cand(a0);
        } else if (me.st == S_DASH) {
            Action a0;
            add_cand(a0);
            if (g_now.dash_moving(me) && me.safe == 0) {
                for (int k = 0; k < o.n; ++k) {
                    if (k == o.seat || !g_now.p[k].alive || g_now.p[k].unknown || is_mate(gi, k)) continue;
                    const i64 dx = g_now.p[k].x - me.x, dy = g_now.p[k].y - me.y;
                    if (ilen(dx, dy) <= cf.kick_reach + 650) {
                        Action ak;
                        ak.act = A_KICK;
                        ak.ax = dx; ak.ay = dy;
                        add_cand(ak);
                    }
                }
            }
        } else {
            // S_FREE, S_THROW, or S_THROWN:
            // 1. Movement directions (stop + 16 directions + dodge + nav + homing knife pull + amp!)
            {
                Action a_stop;
                if (me.st == S_FREE && default_recall >= 0) { a_stop.skill = SK_RECALL; a_stop.arg = default_recall; }
                add_cand(a_stop);

                for (int d = 0; d < NDIR; ++d) {
                    Action am;
                    am.mx = dir_x[d]; am.my = dir_y[d];
                    if (me.st == S_FREE && default_recall >= 0) { am.skill = SK_RECALL; am.arg = default_recall; }
                    add_cand(am);
                }
                if (immediate_knife_threat && (imm_dx != 0 || imm_dy != 0)) {
                    Action adg;
                    scale_to(imm_dx, imm_dy, UNIT, adg.mx, adg.my);
                    if (me.st == S_FREE && default_recall >= 0) { adg.skill = SK_RECALL; adg.arg = default_recall; }
                    add_cand(adg);
                }
                if (primary_tgt >= 0) {
                    i64 ndx, ndy;
                    if (nav.dir_to(me.x, me.y, trk[primary_tgt].x, trk[primary_tgt].y, ndx, ndy)) {
                        Action an;
                        scale_to(ndx, ndy, UNIT, an.mx, an.my);
                        if (me.st == S_FREE && default_recall >= 0) { an.skill = SK_RECALL; an.arg = default_recall; }
                        add_cand(an);
                    }
                    // Active "Pull Returning/Grounded Knife Line Through Enemy" candidate!
                    if (trk[primary_tgt].vis_now) {
                        const Player& E = g_now.p[primary_tgt];
                        for (int i = 0; i < cf.knives; ++i) {
                            const Knife& D = g_now.kn[o.seat][i];
                            const bool pullable = (D.st == KN_BACK || (D.prime > 0 && D.prime <= 6) ||
                                                   (D.st == KN_GROUND && me.st == S_FREE && me.rcd == 0));
                            if (!pullable) continue;
                            const i64 dkx = (E.x + E.vx * 2) - D.x, dky = (E.y + E.vy * 2) - D.y;
                            const i64 dkl = ilen(dkx, dky);
                            const i64 dml = ilen(me.x - D.x, me.y - D.y);
                            if (dkl > 200 && dml > dkl - 600 && !wall_between(gi.M(), D.x, D.y, E.x, E.y)) {
                                const i64 gx = D.x + rdiv(dkx * (dml + 700), dkl);
                                const i64 gy = D.y + rdiv(dky * (dml + 700), dkl);
                                Action ap;
                                if (scale_to(gx - me.x, gy - me.y, UNIT, ap.mx, ap.my)) {
                                    safe_move_dir(gi, me.x, me.y, o.t, ap.mx, ap.my);
                                    if (me.st == S_FREE) {
                                        if (D.st == KN_GROUND && D.prime == 0 && me.rcd == 0) {
                                            ap.skill = SK_RECALL; ap.arg = i;
                                        } else if (default_recall >= 0) {
                                            ap.skill = SK_RECALL; ap.arg = default_recall;
                                        }
                                    }
                                    add_cand(ap);
                                }
                            }
                        }
                    }
                }
                if (o.amp_on || (o.amp_next >= 0 && o.amp_next - o.t <= 50)) {
                    i64 ndx, ndy;
                    if (nav.dir_to(me.x, me.y, g_now.amp_x(), g_now.amp_y(), ndx, ndy)) {
                        Action aa;
                        scale_to(ndx, ndy, UNIT, aa.mx, aa.my);
                        if (me.st == S_FREE && default_recall >= 0) { aa.skill = SK_RECALL; aa.arg = default_recall; }
                        add_cand(aa);
                    }
                }
            }

            if (me.st == S_FREE) {
                // 2. Kicks (strictly inside real reach — never whiff from 2.1m!)
                if (me.safe == 0) {
                    for (int k = 0; k < o.n; ++k) {
                        if (k == o.seat || !g_now.p[k].alive || g_now.p[k].unknown || is_mate(gi, k)) continue;
                        const Player& E = g_now.p[k];
                        const i64 cur_d = ilen(E.x - me.x, E.y - me.y);
                        const i64 qx = E.x + E.vx * 2, qy = E.y + E.vy * 2;
                        const i64 d = ilen(qx - me.x, qy - me.y);
                        if (cur_d <= cf.kick_reach - 80 && d <= cf.kick_reach + 80) {
                            Action ak;
                            ak.act = A_KICK;
                            ak.ax = qx - me.x;
                            ak.ay = qy - me.y;
                            if (default_recall >= 0) { ak.skill = SK_RECALL; ak.arg = default_recall; }
                            add_cand(ak);

                            if (me.rcd == 0) {
                                for (int i = 0; i < cf.knives; ++i) {
                                    const Knife& D = o.my_knives()[i];
                                    if ((D.st == KN_GROUND || D.st == KN_OUT) && D.prime == 0 && i != default_recall) {
                                        Action ak2 = ak;
                                        ak2.skill = SK_RECALL;
                                        ak2.arg = i;
                                        add_cand(ak2);
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }

                // 3. Precision Reachable-Disc Throws!
                if (me.safe == 0 && me.tcd == 0 && me.hand > 0) {
                    for (int k = 0; k < o.n; ++k) {
                        if (k == o.seat || !g_now.p[k].alive || g_now.p[k].unknown || is_mate(gi, k)) continue;
                        const Player& E = g_now.p[k];
                        const i64 dist = ilen(E.x - me.x, E.y - me.y);
                        if (dist > cf.range + 400) continue;

                        const i64 fly_steps = 4 + imax(1LL, (dist - 500 + cf.knife_v - 1) / cf.knife_v);

                        // Simulate E's natural state-accurate trajectory for 1..9 steps
                        i64 traj_x[10], traj_y[10];
                        traj_x[0] = E.x; traj_y[0] = E.y;
                        {
                            i64 cx = E.x, cy = E.y;
                            i64 cvx = (E.st == S_STUN) ? E.vx : trk[k].smooth_vx;
                            i64 cvy = (E.st == S_STUN) ? E.vy : trk[k].smooth_vy;
                            if (trk[k].jitter > 45 && E.st == S_FREE) { cvx = cvx / 3; cvy = cvy / 3; }
                            for (int st = 1; st <= 9; ++st) {
                                i64 svx = cvx, svy = cvy;
                                if (E.st == S_DASH) {
                                    const i64 rem_t = E.timer - (st - 1);
                                    if (rem_t > cf.dash_post && rem_t <= cf.dash_t + cf.dash_post) {
                                        svx = rdiv(E.ax * cf.dash_v, UNIT);
                                        svy = rdiv(E.ay * cf.dash_v, UNIT);
                                    } else {
                                        svx = svy = 0;
                                    }
                                } else if (E.st == S_KICK || E.st == S_KICKED || (E.st == S_STUN && E.vx == 0 && E.vy == 0 && st <= E.timer)) {
                                    svx = svy = 0;
                                } else if (E.st == S_THROW && st <= E.timer) {
                                    svx /= 2; svy /= 2;
                                }
                                move_body(gi.M(), cf.body_r, cx, cy, svx, svy);
                                if (!standable(gi, cx, cy, o.t)) { cx -= svx; cy -= svy; svx = svy = 0; }
                                if (E.st == S_STUN) {
                                    cvx = rdiv(svx * cf.kick_keep, 1000);
                                    cvy = rdiv(svy * cf.kick_keep, 1000);
                                }
                                traj_x[st] = cx; traj_y[st] = cy;
                            }
                        }

                        // Pick best 5-step strafe vector while throwing (maximizing wall/pit/knife clearance & keeping spacing!)
                        const i64 edx = E.x - me.x, edy = E.y - me.y;
                        i64 smx = 0, smy = 0;
                        if (immediate_knife_threat && (imm_dx != 0 || imm_dy != 0)) {
                            scale_to(imm_dx, imm_dy, UNIT, smx, smy);
                            safe_move_dir(gi, me.x, me.y, o.t, smx, smy);
                        } else {
                            i64 fux = 0, fuy = 0;
                            scale_to(edx, edy, UNIT, fux, fuy);
                            i64 best_s_val = -1000000LL;
                            for (i64 sgn : {1LL, -1LL}) {
                                // Backpedal strongly when dist < 2750 so walk-rushers cannot reach 1700mm kick range during our 5-step windup!
                                const i64 back_w = (dist < 2350) ? -95 : (dist < 2850 ? -65 : 0);
                                const i64 lat_w = (dist < 2350) ? 31 : 76;
                                i64 cx_dir = (-fuy) * sgn * lat_w + fux * back_w;
                                i64 cy_dir = fux * sgn * lat_w + fuy * back_w;
                                if (!scale_to(cx_dir, cy_dir, UNIT, cx_dir, cy_dir)) continue;
                                i64 tx = me.x, ty = me.y;
                                bool ok = true;
                                for (int st = 0; st < 4; ++st) {
                                    i64 mvx = rdiv(cx_dir * cf.run_v * cf.throw_move, UNIT * 100);
                                    i64 mvy = rdiv(cy_dir * cf.run_v * cf.throw_move, UNIT * 100);
                                    move_body(gi.M(), cf.body_r, tx, ty, mvx, mvy);
                                    if (!standable(gi, tx, ty, o.t) || !nav.is_safe_point(tx, ty)) { ok = false; break; }
                                }
                                i64 sval = ok ? ilen(tx - me.x, ty - me.y) * 10 : -50000;
                                if (((o.t / 29) & 1) == (sgn > 0 ? 1 : 0)) sval += 50;
                                if (sval > best_s_val) {
                                    best_s_val = sval;
                                    smx = cx_dir; smy = cy_dir;
                                }
                            }
                            safe_move_dir(gi, me.x, me.y, o.t, smx, smy);
                        }

                        const i64 drift_v = g_now.boosted(me) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
                        const i64 drift_acc = g_now.boosted(me) ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;
                        auto try_aim = [&](i64 tx, i64 ty, i64 mx_use, i64 my_use) {
                            // Exact 5-step S_THROW movement simulation (step_vel + move_body) for pixel-perfect release origin!
                            i64 rx = me.x, ry = me.y, rvx = me.vx, rvy = me.vy;
                            i64 tux = 0, tuy = 0;
                            if (mx_use != 0 || my_use != 0) scale_to(mx_use, my_use, rdiv(drift_v * cf.throw_move, 100), tux, tuy);
                            for (int st = 0; st < cf.throw_pre; ++st) {
                                i64 dvx = tux - rvx, dvy = tuy - rvy;
                                cap_len(dvx, dvy, drift_acc);
                                rvx += dvx; rvy += dvy;
                                move_body(gi.M(), cf.body_r, rx, ry, rvx, rvy);
                            }
                            if (!wall_between(gi.M(), rx, ry, tx, ty)) {
                                Action at;
                                at.mx = mx_use; at.my = my_use;
                                at.act = A_THROW;
                                at.ax = tx - rx;
                                at.ay = ty - ry;
                                if (default_recall >= 0) { at.skill = SK_RECALL; at.arg = default_recall; }
                                add_cand(at);
                            }
                        };

                        const int lead_idx = int(iclamp(fly_steps, 1LL, 8LL));
                        const i64 p3x = traj_x[3], p3y = traj_y[3]; // Center of E's reachable disc at reaction_step = 3!
                        const i64 plx = traj_x[lead_idx], ply = traj_y[lead_idx];

                        // Aim 1: Reaction-step center (3 steps ahead)
                        try_aim(p3x, p3y, smx, smy);
                        // Aim 2: Current / braking position (crucial vs jitterers & stoppers!)
                        if (ilen(p3x - E.x, p3y - E.y) > 140) {
                            try_aim(E.x, E.y, smx, smy);
                        }
                        // Aim 2b: Anti-rush barrel shot (diagonal backpedal + aim slightly ahead toward us!)
                        if (k == primary_tgt && dist < 2850 && !immediate_knife_threat) {
                            i64 rux = 0, ruy = 0;
                            scale_to(me.x - E.x, me.y - E.y, 420, rux, ruy);
                            try_aim(E.x + rux, E.y + ruy, smx, smy);
                        }
                        if (k == primary_tgt && E.vis) {
                            // Aim 3: Full intercept lead (crucial vs stunned sliders & runners)
                            if (ilen(plx - p3x, ply - p3y) > 180) {
                                try_aim(plx, ply, smx, smy);
                            }
                            // Aim 4..7: Bracket lateral escape paths around P_3 (+/-420mm and +/-720mm) to nail wall/pincer checkmates!
                            i64 pux = 0, puy = 0;
                            if (scale_to(-edy, edx, 1000, pux, puy)) {
                                try_aim(p3x + pux * 420 / 1000, p3y + puy * 420 / 1000, smx, smy);
                                try_aim(p3x - pux * 420 / 1000, p3y - puy * 420 / 1000, smx, smy);
                                if (dist > 2500) {
                                    try_aim(p3x + pux * 720 / 1000, p3y + puy * 720 / 1000, smx, smy);
                                    try_aim(p3x - pux * 720 / 1000, p3y - puy * 720 / 1000, smx, smy);
                                }
                            }
                        }
                    }
                }

                // 4. Emergency Survival Dashes ONLY (8 directions; -150,000 penalty unless all walks die!)
                if (me.cd == 0) {
                    for (int d = 0; d < NDIR; d += 2) {
                        Action ad;
                        ad.mx = dir_x[d]; ad.my = dir_y[d];
                        ad.act = A_DASH;
                        ad.ax = dir_x[d]; ad.ay = dir_y[d];
                        if (default_recall >= 0 && !sneaking_in_grass) { ad.skill = SK_RECALL; ad.arg = default_recall; }
                        add_cand(ad, 0);
                    }
                }
            }
        }

        struct ScoredCand {
            int idx;
            i64 score;
            i64 surv;
        };
        ScoredCand scored[64];
        int eval_cnt = 0;
        i64 best_surv = -1000000000LL;
        const int min_eval = (nc >= 2 && cands[0].a.skill == SK_REWIND) ? 2 : 1;

        for (int i = 0; i < nc; ++i) {
            if (eval_cnt >= min_eval) {
                const i64 el = elapsed_us();
                if (el >= hard_budget_us) break;
                if (el >= soft_budget_us) {
                    if (best_surv >= 0) break;
                    if (cands[i].a.act != A_DASH) continue;
                }
            }

            i64 surv = 0;
            bool landed_kick = false;
            i64 sc = evaluate_cand(gi, o, g_now, cands[i], primary_tgt, desired_dist, immediate_knife_threat, surv, landed_kick);

            if (has_erw_threat && surv >= 0) {
                if (eval_cnt >= min_eval && elapsed_us() >= hard_budget_us) {
                    if (best_surv >= 0 || cands[i].a.act != A_DASH) break;
                } else {
                    const int rds = enemy_rewind_death_step(gi, g_now, o.seat, cands[i].a);
                    if (rds >= 0) {
                        sc -= (rds <= 1) ? 95000LL : 48000LL;
                    }
                }
            }

            if (surv >= 0 && cands[i].a.skill == SK_REWIND) {
                if (eval_cnt >= min_eval && elapsed_us() >= soft_budget_us) break;
                const int rdd = eval_rewind_dual_dodge(gi, g_now);
                if (rdd == 3) sc += 110000LL;     // Un-dodgeable 1500mm/step sweep kill!
                else if (rdd == 2) sc += 18000LL;
            } else if (surv >= 0 && cands[i].a.act == A_THROW) {
                if (eval_cnt >= min_eval && elapsed_us() >= soft_budget_us) break;
                const int dd = eval_throw_dual_dodge(gi, g_now, cands[i].a);
                if (dd == 0) sc -= 55000LL;
                else if (dd == 3) sc += 95000LL;  // True inescapable checkmate!
                else if (dd == 2) sc += 16000LL;  // 50/50 mixup pressure!
                else if (me.hand >= 2) sc += 1400LL; // Plant trap knife behind enemy while keeping reserve!
                else sc -= 2800LL;
            } else if (surv >= 0 && cands[i].a.act == A_KICK) {
                if (eval_cnt >= min_eval && elapsed_us() >= soft_budget_us) break;
                if (kick_hits_retreating_enemy(gi, g_now, cands[i].a)) {
                    sc += 16000LL;
                } else {
                    bool locked_target = false;
                    if (landed_kick) {
                        for (int q = 0; q < o.n; ++q) {
                            if (q == o.seat || !g_now.p[q].alive || g_now.p[q].unknown || is_mate(gi, q)) continue;
                            const Player& E = g_now.p[q];
                            if (ilen(E.x - me.x, E.y - me.y) <= cf.kick_reach - 100 && E.st != S_FREE) {
                                locked_target = true;
                            }
                        }
                    }
                    if (!locked_target) sc -= 75000LL; // Never whiff a stationary kick!
                }
            }
            if (surv > best_surv) best_surv = surv;
            scored[eval_cnt++] = ScoredCand{i, sc, surv};
        }

        if (eval_cnt > 0) {
            std::sort(scored, scored + eval_cnt, [](const ScoredCand& a, const ScoredCand& b) {
                return a.score > b.score;
            });
            best_act = cands[scored[0].idx].a;
        }
        record_history(o, best_act);
        return best_act;
    }

    void record_history(const Obs& o, const Action& a) {
        const int slot = int(o.t % HIST_RING);
        my_hist_p[slot] = o.me();
        for (int i = 0; i < MAXK; ++i) my_hist_kn[slot][i] = o.my_knives()[i];
        my_hist_act[slot] = a;
        my_hist_valid[slot] = true;
    }
};

} // namespace

NINJA_MAIN(Bot)
