#include "ninja.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace ninja;

namespace {

constexpr i64 INF_SCORE = 1000000000000LL;
constexpr int DIR16_X[16] = {
    1000, 924, 707, 383, 0, -383, -707, -924,
    -1000, -924, -707, -383, 0, 383, 707, 924
};
constexpr int DIR16_Y[16] = {
    0, 383, 707, 924, 1000, 924, 707, 383,
    0, -383, -707, -924, -1000, -924, -707, -383
};

inline i64 dist2(i64 x0, i64 y0, i64 x1, i64 y1) {
    const i64 dx = x1 - x0, dy = y1 - y0;
    return dx * dx + dy * dy;
}

inline i64 dist_pt_seg_sq(i64 px, i64 py, i64 ax, i64 ay, i64 bx, i64 by) {
    const i64 vx = bx - ax, vy = by - ay;
    const i64 wx = px - ax, wy = py - ay;
    const i64 vv = vx * vx + vy * vy;
    if (vv == 0) return wx * wx + wy * wy;
    const i64 dot = wx * vx + wy * vy;
    if (dot <= 0) return wx * wx + wy * wy;
    if (dot >= vv) {
        const i64 ex = px - bx, ey = py - by;
        return ex * ex + ey * ey;
    }
    const double t = double(dot) / double(vv);
    const double qx = double(ax) + t * double(vx) - double(px);
    const double qy = double(ay) + t * double(vy) - double(py);
    return i64(qx * qx + qy * qy);
}

inline bool point_valid_body(const GameInfo& gi, const Map& M, i64 x, i64 y, i64 t) {
    const int c = cell_of_point(gi.cfg, M, x, y, t);
    if (c != C_FLOOR && c != C_GRASS) return false;
    return !circle_hits_wall(M, gi.cfg.body_r, x, y);
}

inline bool near_pit_lip(const Config& cf, const Map& M, i64 x, i64 y, i64 t, i64 margin) {
    return cell_of_point(cf, M, x + margin, y, t) == C_PIT ||
           cell_of_point(cf, M, x - margin, y, t) == C_PIT ||
           cell_of_point(cf, M, x, y + margin, t) == C_PIT ||
           cell_of_point(cf, M, x, y - margin, t) == C_PIT;
}

// ------------------------------------------------------------------ Map Navigation

struct NavGrid {
    int nx = 0, ny = 0;
    i64 whp_sig = -1;
    std::vector<uint8_t> walk;
    std::vector<i64> anchor_x;
    std::vector<i64> anchor_y;
    std::vector<int> pit_dist;
    std::vector<int> wall_dist;
    std::vector<int> amp_dist;
    std::vector<int> amp_next;
    std::vector<uint8_t> edge_mask;

    static constexpr int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
    static constexpr int DY[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    static constexpr int COST[8] = {10, 10, 10, 10, 14, 14, 14, 14};

    int idx(int x, int y) const { return y * nx + x; }
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < nx && y < ny; }

    void rebuild(const GameInfo& gi, const Obs& o, const Map& M) {
        i64 sig = 0;
        for (int i = 0; i < o.nobj; ++i) sig = sig * 131 + (o.whp[i] > 0 ? 1 : 0);
        // Track collapsed & imminent-collapse waves (12-step warning lookahead) so NavGrid NEVER goes stale!
        const i64 t_chk = o.t + 12;
        i64 col_cnt = 0;
        for (int r = 0; r < M.nwave; ++r) {
            if (t_chk >= wave_fall_step(gi.cfg, r)) ++col_cnt;
        }
        sig = sig * 1009 + col_cnt;
        if (nx == M.nx && ny == M.ny && sig == whp_sig) return;
        nx = M.nx;
        ny = M.ny;
        whp_sig = sig;
        const int N = nx * ny;
        walk.assign(N, 0);
        anchor_x.assign(N, 0);
        anchor_y.assign(N, 0);
        pit_dist.assign(N, 99);
        wall_dist.assign(N, 99);
        edge_mask.assign(N, 0);

        const i64 R = gi.cfg.body_r;
        static const i64 OFFS[9][2] = {
            {0, 0}, {160, 0}, {-160, 0}, {0, 160}, {0, -160},
            {160, 160}, {160, -160}, {-160, 160}, {-160, -160}
        };
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const int id = idx(x, y);
                const i64 cx = cell_center(x), cy = cell_center(y);
                const int ct = cell_of_point(gi.cfg, M, cx, cy, t_chk);
                if (ct != C_FLOOR && ct != C_GRASS) continue;
                for (int k = 0; k < 9; ++k) {
                    const i64 ax = cx + OFFS[k][0], ay = cy + OFFS[k][1];
                    if (cell_of_point(gi.cfg, M, ax, ay, t_chk) != C_PIT &&
                        !circle_hits_wall(M, R, ax, ay)) {
                        walk[id] = 1;
                        anchor_x[id] = ax;
                        anchor_y[id] = ay;
                        break;
                    }
                }
            }
        }

        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const int id = idx(x, y);
                if (!walk[id]) continue;
                for (int d = 0; d < 8; ++d) {
                    const int tx = x + DX[d], ty = y + DY[d];
                    if (!inside(tx, ty)) continue;
                    const int nid = idx(tx, ty);
                    if (!walk[nid]) continue;
                    if (d >= 4) {
                        if (!walk[idx(x + DX[d], y)] || !walk[idx(x, y + DY[d])]) continue;
                    }
                    const i64 mx = (anchor_x[id] + anchor_x[nid]) / 2;
                    const i64 my = (anchor_y[id] + anchor_y[nid]) / 2;
                    if (cell_of_point(gi.cfg, M, mx, my, t_chk) != C_PIT &&
                        !circle_hits_wall(M, R - 20, mx, my)) {
                        edge_mask[id] |= uint8_t(1u << d);
                    }
                }
            }
        }

        std::vector<int> q;
        q.reserve(N);
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const int id = idx(x, y);
                const int ct = cell_of_point(gi.cfg, M, cell_center(x), cell_center(y), t_chk);
                if (ct == C_PIT || x == 0 || y == 0 || x == nx - 1 || y == ny - 1) {
                    pit_dist[id] = (ct == C_PIT) ? 0 : 1;
                    q.push_back(id);
                }
            }
        }
        for (size_t qi = 0; qi < q.size(); ++qi) {
            const int cur = q[qi];
            const int x = cur % nx, y = cur / nx;
            for (int d = 0; d < 4; ++d) {
                const int tx = x + DX[d], ty = y + DY[d];
                if (!inside(tx, ty)) continue;
                const int nid = idx(tx, ty);
                if (pit_dist[nid] > pit_dist[cur] + 1) {
                    pit_dist[nid] = pit_dist[cur] + 1;
                    q.push_back(nid);
                }
            }
        }
        q.clear();
        for (int y = 0; y < ny; ++y) {
            for (int x = 0; x < nx; ++x) {
                const int id = idx(x, y);
                if (M.at(x, y) == C_WALL) {
                    wall_dist[id] = 0;
                    q.push_back(id);
                }
            }
        }
        for (size_t qi = 0; qi < q.size(); ++qi) {
            const int cur = q[qi];
            const int x = cur % nx, y = cur / nx;
            for (int d = 0; d < 4; ++d) {
                const int tx = x + DX[d], ty = y + DY[d];
                if (!inside(tx, ty)) continue;
                const int nid = idx(tx, ty);
                if (wall_dist[nid] > wall_dist[cur] + 1) {
                    wall_dist[nid] = wall_dist[cur] + 1;
                    q.push_back(nid);
                }
            }
        }

        compute_bfs_from(M.width() / 2, M.height() / 2, amp_dist, amp_next);
    }

    int nearest_walkable_cell(i64 x, i64 y) const {
        const int cx = int(iclamp(cell_index(x), 0, nx - 1));
        const int cy = int(iclamp(cell_index(y), 0, ny - 1));
        if (walk[idx(cx, cy)]) return idx(cx, cy);
        int best = -1;
        i64 bd = INF_SCORE;
        for (int r = 1; r <= 4 && best < 0; ++r) {
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    const int tx = cx + dx, ty = cy + dy;
                    if (!inside(tx, ty)) continue;
                    const int id = idx(tx, ty);
                    if (!walk[id]) continue;
                    const i64 d = dist2(x, y, anchor_x[id], anchor_y[id]);
                    if (d < bd) { bd = d; best = id; }
                }
            }
        }
        return best;
    }

    void compute_bfs_from(i64 gx, i64 gy, std::vector<int>& dist, std::vector<int>& nxt) const {
        const int N = nx * ny;
        dist.assign(N, -1);
        nxt.assign(N, -1);
        const int goal = nearest_walkable_cell(gx, gy);
        if (goal < 0) return;

        std::vector<std::pair<int, int>> heap;
        heap.reserve(N);
        auto push = [&](int d, int id) {
            heap.push_back({d, id});
            size_t i = heap.size() - 1;
            while (i > 0) {
                const size_t p = (i - 1) >> 1;
                if (heap[p].first <= heap[i].first) break;
                std::swap(heap[p], heap[i]);
                i = p;
            }
        };
        auto pop = [&]() {
            auto top = heap[0];
            heap[0] = heap.back();
            heap.pop_back();
            size_t i = 0;
            for (;;) {
                size_t l = (i << 1) + 1, r = l + 1, s = i;
                if (l < heap.size() && heap[l].first < heap[s].first) s = l;
                if (r < heap.size() && heap[r].first < heap[s].first) s = r;
                if (s == i) break;
                std::swap(heap[s], heap[i]);
                i = s;
            }
            return top;
        };

        dist[goal] = 0;
        nxt[goal] = goal;
        push(0, goal);
        while (!heap.empty()) {
            const auto [dv, cur] = pop();
            if (dv != dist[cur]) continue;
            const int x = cur % nx, y = cur / nx;
            const uint8_t mask = edge_mask[cur];
            for (int d = 0; d < 8; ++d) {
                if (!(mask & (1u << d))) continue;
                const int nid = idx(x + DX[d], y + DY[d]);
                const int nd = dv + COST[d];
                if (dist[nid] < 0 || nd < dist[nid]) {
                    dist[nid] = nd;
                    nxt[nid] = cur;
                    push(nd, nid);
                }
            }
        }
    }

    bool waypoint_from(const std::vector<int>& nxt, i64 sx, i64 sy, i64 gx, i64 gy, i64& wx, i64& wy) const {
        const int cur = nearest_walkable_cell(sx, sy);
        if (cur < 0 || nxt[cur] < 0) return false;
        int p = cur;
        for (int step = 0; step < 3; ++step) {
            if (nxt[p] == p) {
                wx = gx;
                wy = gy;
                return true;
            }
            p = nxt[p];
        }
        wx = anchor_x[p];
        wy = anchor_y[p];
        return true;
    }
};

// ------------------------------------------------------------------ Persistent Enemy Memory

struct EnemyTrack {
    bool valid = false;
    i64 seen_t = -1000;
    i64 x = 0, y = 0;
    i64 vx = 0, vy = 0;
    i64 last_hand = 3;
    i64 est_wcd = 100;
    i64 est_rcd = 0;
    i64 est_tcd = 0;
    i64 est_cd = 0;
    i64 est_amp = 0;
    Player last_p;
    bool has_last_p = false;
    bool kicked_by_me = false;
    i64 kicked_by_me_t = -1000;
    i64 hn = 0;
    i64 hx[MAXH] = {}, hy[MAXH] = {};
    Knife prev_kn[MAXK];
};

struct SelfSnap {
    i64 t = -1;
    Player me;
    Knife kn[MAXK];
    Action act;
    i64 whp[MAXOBJ] = {};
    int nobj = 0;
};

// ------------------------------------------------------------------ Bot

struct Bot {
    NavGrid nav;
    EnemyTrack trk[MAXP];
    SelfSnap hist[8];
    int seat = 0;
    int n = 0;
    i64 my_kick_fire_t = -1000;
    i64 my_kick_x = 0, my_kick_y = 0, my_kick_ax = 0, my_kick_ay = 0;

    std::vector<int> tgt_dist, tgt_nxt;
    int cached_tgt_cell = -1;
    i64 cached_whp_sig = -1;

    int sim_steps_used = 0;
    static constexpr int MAX_SIM_STEPS = 460;

    void init(const GameInfo& gi) {
        seat = gi.seat;
        n = gi.n;
        for (int k = 0; k < n; ++k) {
            trk[k] = EnemyTrack();
            trk[k].valid = true;
            trk[k].seen_t = 0;
            trk[k].x = gi.spx[k];
            trk[k].y = gi.spy[k];
            trk[k].last_hand = gi.cfg.knives;
            trk[k].est_wcd = gi.cfg.rewind_start;
            trk[k].hx[0] = gi.spx[k];
            trk[k].hy[0] = gi.spy[k];
            trk[k].hn = 1;
        }
        for (int i = 0; i < 8; ++i) hist[i].t = -1;
        my_kick_fire_t = -1000;
    }

    inline bool step_sim(Game& g, const Action* acts) {
        if (sim_steps_used >= MAX_SIM_STEPS) return false;
        ++sim_steps_used;
        g.over = false;
        g.step(acts);
        return true;
    }

    static void set_prop_move(const Config& cf, const Map& M, i64 t, const Player& E, Action& a) {
        const i64 L = ilen(E.vx, E.vy);
        if (L < 55) return;
        const i64 base_v = (E.amp > 0) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
        const i64 max_v = (E.st == S_THROW || E.st == S_THROWN) ? rdiv(base_v * cf.throw_move, 100) : base_v;
        const i64 cmd_len = imin(1000, L * 1000 / imax(1, max_v));
        if (cmd_len < 150) return;
        const i64 nx = E.x + E.vx * 2, ny = E.y + E.vy * 2;
        if (cell_of_point(cf, M, nx, ny, t) == C_PIT) return;
        i64 ux, uy;
        if (scale_to(E.vx, E.vy, cmd_len, ux, uy)) {
            a.mx = ux;
            a.my = uy;
        }
    }

    void update_tracks(const GameInfo& gi, const Obs& o) {
        const Config& cf = gi.cfg;
        const i64 t_obs = imax(0, o.t - cf.delay);
        const Map& M = gi.M();

        if (o.t > 0) {
            const SelfSnap& prev = hist[(o.t - 1) & 7];
            if (prev.t == o.t - 1 && prev.me.st == S_KICK && prev.me.timer == 1 && o.me().st == S_KICKED) {
                my_kick_fire_t = o.t - 1;
                my_kick_x = o.me().x;
                my_kick_y = o.me().y;
                my_kick_ax = prev.me.ax;
                my_kick_ay = prev.me.ay;
            }
        }

        for (int k = 0; k < o.n; ++k) {
            if (k == seat) continue;
            EnemyTrack& T = trk[k];
            const Player& P = o.p[k];
            if (!P.alive) {
                T.valid = false;
                T.has_last_p = false;
                T.kicked_by_me = false;
                continue;
            }
            if (P.vis) {
                T.valid = true;
                T.seen_t = t_obs;
                T.x = P.x;
                T.y = P.y;
                T.vx = P.vx;
                T.vy = P.vy;
                T.last_hand = P.hand;
                T.est_wcd = P.wcd;
                T.est_rcd = P.rcd;
                T.est_tcd = P.tcd;
                T.est_cd = P.cd;
                T.est_amp = P.amp;
                T.last_p = P;
                T.has_last_p = true;
                if (P.st != S_REWIND) {
                    if (T.hn > cf.rewind_back) {
                        for (i64 i = 1; i < T.hn; ++i) { T.hx[i - 1] = T.hx[i]; T.hy[i - 1] = T.hy[i]; }
                        --T.hn;
                    }
                    if (T.hn < MAXH) {
                        T.hx[T.hn] = P.x;
                        T.hy[T.hn] = P.y;
                        ++T.hn;
                    }
                }
                if (P.st == S_STUN) {
                    if (!T.kicked_by_me && my_kick_fire_t >= t_obs - 3 && my_kick_fire_t <= t_obs + 2) {
                        const i64 d = ilen(P.x - my_kick_x, P.y - my_kick_y);
                        if (d <= cf.kick_reach + 1500) {
                            T.kicked_by_me = true;
                            T.kicked_by_me_t = my_kick_fire_t;
                        }
                    }
                } else {
                    if (t_obs > my_kick_fire_t + 2) T.kicked_by_me = false;
                }
            } else {
                if (T.est_wcd > 0 && T.est_wcd < REWIND_SPENT) --T.est_wcd;
                if (T.est_rcd > 0) --T.est_rcd;
                if (T.est_tcd > 0) --T.est_tcd;
                if (T.est_cd > 0) --T.est_cd;
                if (T.est_amp > 0) --T.est_amp;

                i64 hand_cnt = 0;
                int back_knives[MAXK];
                int nb = 0;
                int sudden_back_unprimed = 0;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.kn[k][i];
                    const Knife& Prev = T.prev_kn[i];
                    if (D.st == KN_HAND) ++hand_cnt;
                    if (Prev.st == KN_HAND && D.st == KN_OUT) {
                        T.valid = true;
                        T.seen_t = t_obs;
                        T.x = D.x;
                        T.y = D.y;
                        T.vx = 0;
                        T.vy = 0;
                        T.est_tcd = imax(0, cf.throw_cd - cf.throw_pre);
                    }
                    if ((Prev.st == KN_GROUND || Prev.st == KN_OUT) && Prev.prime == 0 && D.st == KN_BACK) {
                        ++sudden_back_unprimed;
                    }
                    if (Prev.st == KN_BACK && D.st == KN_HAND) {
                        T.valid = true;
                        T.seen_t = t_obs;
                        T.x = Prev.x;
                        T.y = Prev.y;
                        T.vx = 0;
                        T.vy = 0;
                    }
                    if (D.st == KN_BACK && (D.vx || D.vy)) back_knives[nb++] = i;
                }
                if (sudden_back_unprimed > 0) {
                    T.est_wcd = cf.rewind_cd + cf.rewind_dur;
                }
                T.last_hand = hand_cnt;

                if (nb >= 2) {
                    const Knife& A = o.kn[k][back_knives[0]];
                    const Knife& B = o.kn[k][back_knives[1]];
                    const double det = double(A.vx) * double(B.vy) - double(A.vy) * double(B.vx);
                    if (std::abs(det) > 100.0) {
                        const double dx = double(B.x - A.x), dy = double(B.y - A.y);
                        const double u = (dx * double(B.vy) - dy * double(B.vx)) / det;
                        const double v = (dx * double(A.vy) - dy * double(A.vx)) / det;
                        if (u > 0.0 && u < 30.0 && v > 0.0 && v < 30.0) {
                            const i64 ix = i64(A.x + u * A.vx);
                            const i64 iy = i64(A.y + u * A.vy);
                            if (ix >= 0 && iy >= 0 && ix <= M.width() && iy <= M.height()) {
                                T.valid = true;
                                T.seen_t = t_obs;
                                T.x = ix;
                                T.y = iy;
                                T.vx = 0;
                                T.vy = 0;
                            }
                        }
                    }
                } else if (nb == 1 && T.valid) {
                    const Knife& A = o.kn[k][back_knives[0]];
                    const i64 rv = ilen(A.vx, A.vy);
                    if (rv > 10) {
                        const i64 d = imax(rv, ilen(T.x - A.x, T.y - A.y));
                        const i64 px = iclamp(A.x + rdiv(A.vx * d, rv), 500, M.width() - 500);
                        const i64 py = iclamp(A.y + rdiv(A.vy * d, rv), 500, M.height() - 500);
                        T.x = (T.x + px) / 2;
                        T.y = (T.y + py) / 2;
                    }
                }
            }
            for (int i = 0; i < cf.knives; ++i) T.prev_kn[i] = o.kn[k][i];
        }
    }

    Game build_now_game(const GameInfo& gi, const Obs& o) {
        const Config& cf = gi.cfg;
        const i64 dt = imin(o.t, cf.delay);
        const i64 t_obs = imax(0, o.t - cf.delay);
        Game g(gi, o);
        g.hist = nullptr;
        g.record = false;

        for (int k = 0; k < o.n; ++k) {
            if (k == seat || !g.p[k].alive) continue;
            if (g.p[k].unknown && trk[k].has_last_p) {
                const i64 age = t_obs - trk[k].seen_t;
                const Player& LP = trk[k].last_p;
                const bool committed = (LP.st == S_THROW || LP.st == S_KICK || LP.st == S_DASH || LP.st == S_REWIND || LP.st == S_STUN);
                if (committed && age >= 1 && age <= 5 && LP.timer > age) {
                    Player R = LP;
                    R.unknown = 0;
                    R.team = gi.team[k];
                    R.timer = imax(1, LP.timer - age);
                    if (R.st == S_DASH || R.st == S_STUN) {
                        R.x = iclamp(R.x + R.vx * age, cf.body_r, gi.M().width() - cf.body_r);
                        R.y = iclamp(R.y + R.vy * age, cf.body_r, gi.M().height() - cf.body_r);
                    }
                    R.px = R.x;
                    R.py = R.y;
                    g.p[k] = R;
                }
            }
        }

        i64 saved_safe[MAXP] = {};
        for (int k = 0; k < o.n; ++k) {
            if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
            saved_safe[k] = g.p[k].safe;
            // Sync full tracked rewind history into g.p[k] for exact S_REWIND trajectory & sweep prediction!
            if (trk[k].hn > 0) {
                const i64 n_copy = imin(trk[k].hn, i64(MAXH));
                g.p[k].hn = n_copy;
                for (i64 i = 0; i < n_copy; ++i) {
                    g.p[k].hx[i] = trk[k].hx[i];
                    g.p[k].hy[i] = trk[k].hy[i];
                }
            }
            if (g.p[k].rwx != 0 || g.p[k].rwy != 0) {
                if (g.p[k].hn == 0) {
                    g.p[k].hx[0] = g.p[k].rwx;
                    g.p[k].hy[0] = g.p[k].rwy;
                    g.p[k].hn = 1;
                } else {
                    g.p[k].hx[0] = g.p[k].rwx;
                    g.p[k].hy[0] = g.p[k].rwy;
                }
            }
            if (g.p[k].st != S_REWIND &&
                (g.p[k].hn == 0 || g.p[k].hx[g.p[k].hn - 1] != g.p[k].x || g.p[k].hy[g.p[k].hn - 1] != g.p[k].y)) {
                if (g.p[k].hn < MAXH) {
                    g.p[k].hx[g.p[k].hn] = g.p[k].x;
                    g.p[k].hy[g.p[k].hn] = g.p[k].y;
                    ++g.p[k].hn;
                } else {
                    g.p[k].hx[MAXH - 1] = g.p[k].x;
                    g.p[k].hy[MAXH - 1] = g.p[k].y;
                }
            }
            if (trk[k].kicked_by_me && g.p[k].st == S_STUN) {
                g.p[k].kicked_by = seat;
            }
        }

        if (dt > 0) {
            const i64 t0 = o.t - dt;
            const SelfSnap& s0 = hist[t0 & 7];
            if (s0.t == t0) {
                g.t = t0;
                g.p[seat] = s0.me;
                g.p[seat].team = gi.team[seat];
                g.p[seat].unknown = 0;
                for (int i = 0; i < cf.knives; ++i) g.kn[seat][i] = s0.kn[i];
                for (int i = 0; i < s0.nobj; ++i) g.whp[i] = s0.whp[i];
                g.live = nullptr;
                g.wver++;

                for (int k = 0; k < o.n; ++k) {
                    if (k != seat && g.p[k].alive && !g.p[k].unknown) {
                        g.p[k].safe = imax(g.p[k].safe, dt + 4);
                    }
                }

                for (i64 step_i = 0; step_i < dt; ++step_i) {
                    Action acts[MAXP];
                    const SelfSnap& si = hist[(t0 + step_i) & 7];
                    if (si.t == t0 + step_i) acts[seat] = si.act;
                    for (int k = 0; k < o.n; ++k) {
                        if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
                        if (g.p[k].st == S_FREE || g.p[k].st == S_THROW || g.p[k].st == S_THROWN) {
                            set_prop_move(cf, gi.M(), g.t, g.p[k], acts[k]);
                        }
                    }
                    g.over = false;
                    g.step(acts);
                }

                for (int k = 0; k < o.n; ++k) {
                    if (k != seat && g.p[k].alive && !g.p[k].unknown && g.p[k].st != S_REWIND) {
                        g.p[k].safe = imax(0, saved_safe[k] - dt);
                    }
                }
            }
        }

        g.t = o.t;
        g.p[seat] = o.me();
        g.p[seat].team = gi.team[seat];
        g.p[seat].px = g.p[seat].x;
        g.p[seat].py = g.p[seat].y;
        g.p[seat].unknown = 0;
        for (int i = 0; i < MAXK; ++i) g.kn[seat][i] = o.kn[seat][i];
        for (int i = 0; i < o.nobj; ++i) g.whp[i] = o.whp[i];
        g.amp_on = o.amp_on;
        g.amp_next = o.amp_next;
        g.live = nullptr;
        g.wver++;
        g.over = false;
        g.LM();
        return g;
    }

    void fill_enemy_rollout_acts(const Game& g, Action* acts, bool aggressive_kick = false) const {
        const Map& M = *g.live;
        const Player& me = g.p[seat];
        for (int k = 0; k < g.n; ++k) {
            if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
            const Player& E = g.p[k];
            if (E.st == S_FREE) {
                bool set_mv = false;
                if (aggressive_kick && me.alive && E.safe == 0) {
                    const i64 dx = me.x - E.x, dy = me.y - E.y;
                    const i64 d = ilen(dx, dy);
                    if (d <= g.cf.kick_reach + 200 && !wall_between(M, E.x, E.y, me.x, me.y)) {
                        acts[k].act = A_KICK;
                        acts[k].ax = dx;
                        acts[k].ay = dy;
                    } else if (d < 2800) {
                        i64 ux, uy;
                        if (scale_to(dx, dy, 1000, ux, uy)) {
                            const i64 nx = E.x + ux / 2, ny = E.y + uy / 2;
                            if (cell_of_point(g.cf, M, nx, ny, g.t) != C_PIT) {
                                acts[k].mx = ux;
                                acts[k].my = uy;
                                set_mv = true;
                            }
                        }
                    }
                }
                if (!set_mv) set_prop_move(g.cf, M, g.t, E, acts[k]);
            } else if (E.st == S_THROW || E.st == S_THROWN) {
                set_prop_move(g.cf, M, g.t, E, acts[k]);
            }
        }
    }

    bool has_urgent_threat(const Game& g) const {
        const Player& me = g.p[seat];
        if (!me.alive) return false;
        for (int k = 0; k < g.n; ++k) {
            if (k == seat) continue;
            if (g.p[k].alive && !g.p[k].unknown) {
                const i64 d = ilen(g.p[k].x - me.x, g.p[k].y - me.y);
                if (d < 4000) return true;
                if (g.p[k].st == S_THROW && d < g.cf.range + 1800) return true;
                if (g.p[k].st == S_KICK && d < g.cf.kick_reach + 1400) return true;
                if (g.p[k].st == S_DASH && d < 5000) return true;
            }
            for (int i = 0; i < g.K(); ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st == KN_OUT || D.st == KN_BACK || D.prime > 0) {
                    if (ilen(D.x - me.x, D.y - me.y) < g.cf.range + 1800) return true;
                }
            }
        }
        return false;
    }

    bool has_active_returning_knife(const Game& g) const {
        for (int i = 0; i < g.K(); ++i) {
            const Knife& D = g.kn[seat][i];
            if (D.st == KN_BACK || (D.prime > 0 && D.prime <= 5)) return true;
        }
        return false;
    }

    struct RolloutRes {
        bool alive = true;
        bool fell_pit = false;
        int death_step = 999;
        int got_stunned = 0;
        int stun_step = 999;
        i64 min_knife_clear = 100000;
        i64 min_my_back_to_enemy = 100000;
        i64 kills_gained = 0;
        i64 score_gained = 0;
        i64 end_x = 0, end_y = 0;
    };

    RolloutRes eval_rollout(const Game& base, const Action& first_act, i64 cont_mx, i64 cont_my, int horizon, bool aggro_kick = false, bool adaptive_far = false) {
        Game g = base;
        RolloutRes res;
        const i64 init_score = g.p[seat].score;
        const i64 init_kills = g.p[seat].kills;
        const i64 hit_r = g.cf.body_r + g.cf.knife_r;
        const Map& M = *g.live;

        for (int s = 0; s < horizon; ++s) {
            Action acts[MAXP];
            fill_enemy_rollout_acts(g, acts, aggro_kick);
            if (s == 0) {
                acts[seat] = first_act;
            } else {
                i64 mx = cont_mx, my = cont_my;
                // Only pivot far-future steps (s >= 4) away from distant pits so immediate pit risks (s < 4) are NEVER hidden
                if (adaptive_far && s >= 4 && (mx || my) && g.p[seat].st == S_FREE) {
                    const i64 nx = g.p[seat].x + rdiv(mx * 350, 1000);
                    const i64 ny = g.p[seat].y + rdiv(my * 350, 1000);
                    if (cell_of_point(g.cf, M, nx, ny, g.t) == C_PIT) {
                        const i64 cx = M.width() / 2, cy = M.height() / 2;
                        const i64 p1x = -my, p1y = mx;
                        const i64 p2x = my, p2y = -mx;
                        if (dist2(g.p[seat].x + p1x / 2, g.p[seat].y + p1y / 2, cx, cy) <=
                            dist2(g.p[seat].x + p2x / 2, g.p[seat].y + p2y / 2, cx, cy)) {
                            mx = p1x; my = p1y;
                        } else {
                            mx = p2x; my = p2y;
                        }
                    }
                }
                acts[seat].mx = mx;
                acts[seat].my = my;
            }
            i64 prev_kx[MAXP][MAXK], prev_ky[MAXP][MAXK], prev_kst[MAXP][MAXK];
            for (int k = 0; k < g.n; ++k) {
                for (int i = 0; i < g.K(); ++i) {
                    prev_kx[k][i] = g.kn[k][i].x;
                    prev_ky[k][i] = g.kn[k][i].y;
                    prev_kst[k][i] = g.kn[k][i].st;
                }
            }
            if (!step_sim(g, acts)) break;

            const Player& me = g.p[seat];
            if (!me.alive) {
                res.alive = false;
                res.death_step = s + 1;
                res.fell_pit = (me.cause == K_FALL);
                break;
            }
            if (me.st == S_STUN && base.p[seat].st != S_STUN && !res.got_stunned) {
                res.got_stunned = 1;
                res.stun_step = s + 1;
            }
            for (int k = 0; k < g.n; ++k) {
                if (k == seat) continue;
                for (int i = 0; i < g.K(); ++i) {
                    const Knife& D = g.kn[k][i];
                    if (D.st == KN_OUT || D.st == KN_BACK || prev_kst[k][i] == KN_OUT || prev_kst[k][i] == KN_BACK) {
                        const i64 d2s = dist_pt_seg_sq(0, 0,
                            prev_kx[k][i] - me.px, prev_ky[k][i] - me.py,
                            D.x - me.x, D.y - me.y);
                        const i64 cl = isqrt(d2s) - hit_r;
                        if (cl < res.min_knife_clear) res.min_knife_clear = cl;
                    }
                }
                if (g.p[k].alive && !g.p[k].unknown && !g.invuln(k)) {
                    for (int i = 0; i < g.K(); ++i) {
                        const Knife& Mkn = g.kn[seat][i];
                        if (Mkn.st == KN_BACK || prev_kst[seat][i] == KN_BACK) {
                            const i64 d2s = dist_pt_seg_sq(0, 0,
                                prev_kx[seat][i] - g.p[k].px, prev_ky[seat][i] - g.p[k].py,
                                Mkn.x - g.p[k].x, Mkn.y - g.p[k].y);
                            const i64 bd = isqrt(d2s);
                            if (bd < res.min_my_back_to_enemy) res.min_my_back_to_enemy = bd;
                        }
                    }
                }
            }
        }
        res.kills_gained = g.p[seat].kills - init_kills;
        res.score_gained = g.p[seat].score - init_score;
        res.end_x = g.p[seat].x;
        res.end_y = g.p[seat].y;
        return res;
    }

    i64 knife_danger_at(const Game& g, i64 px, i64 py) const {
        const Map& M = *g.live;
        const Config& cf = g.cf;
        const i64 R = cf.body_r + cf.knife_r;
        const Player& me = g.p[seat];
        const bool long_overload_invuln = g.overload_safe(me) && (me.amp > cf.amp_dur - cf.amp_safe + 6);
        if (long_overload_invuln) return 0;
        const bool short_safe = (me.safe > 0);
        i64 danger = 0;

        for (int k = 0; k < g.n; ++k) {
            if (k == seat || !g.p[k].alive) continue;
            const Player& E = g.p[k];
            const bool e_known = !E.unknown;
            const bool e_tracked = e_known || (trk[k].valid && (g.t - trk[k].seen_t <= 55));

            const i64 ex_pos = e_known ? E.x : trk[k].x;
            const i64 ey_pos = e_known ? E.y : trk[k].y;
            const i64 e_wcd = e_known ? E.wcd : trk[k].est_wcd;
            const i64 e_rcd = e_known ? E.rcd : trk[k].est_rcd;

            const bool e_can_sweep_now = e_tracked && (e_wcd <= 5) && (!e_known || E.st != S_REWIND);
            const bool e_can_sweep_soon = e_tracked && (e_wcd <= 18) && (!e_known || E.st != S_REWIND);

            i64 rwx = e_known ? E.rwx : 0;
            i64 rwy = e_known ? E.rwy : 0;
            if (rwx == 0 && rwy == 0 && trk[k].hn > 0) {
                rwx = trk[k].hx[0];
                rwy = trk[k].hy[0];
            }

            for (int i = 0; i < g.K(); ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st == KN_HAND || D.st == KN_GONE) continue;

                if (D.st == KN_OUT) {
                    const i64 dist_fly = imin(D.left, cf.knife_v * 8);
                    i64 ex = D.x + rdiv(D.vx * dist_fly, UNIT);
                    i64 ey = D.y + rdiv(D.vy * dist_fly, UNIT);
                    i64 hx, hy;
                    if (seg_wall(M, D.x, D.y, ex, ey, hx, hy)) { ex = hx; ey = hy; }
                    const i64 d2 = dist_pt_seg_sq(px, py, D.x, D.y, ex, ey);
                    const i64 safe_r = R + 500;
                    if (d2 < safe_r * safe_r) {
                        const i64 d = isqrt(d2);
                        const i64 mult = short_safe ? 15 : (d < R + 150 ? 65 : 18);
                        danger += (safe_r - d) * mult;
                    }
                } else if (D.st == KN_BACK && e_tracked) {
                    i64 ex = ex_pos, ey = ey_pos;
                    const i64 rv = (e_known && E.st == S_REWIND) ? cf.rewind_kv : cf.recall_v;
                    i64 hx, hy;
                    if (seg_wall(M, D.x, D.y, ex, ey, hx, hy)) { ex = hx; ey = hy; }
                    const i64 d2 = dist_pt_seg_sq(px, py, D.x, D.y, ex, ey);
                    const i64 safe_r = R + (rv > 1000 ? 750 : 550);
                    if (d2 < safe_r * safe_r) {
                        const i64 d = isqrt(d2);
                        danger += (safe_r - d) * (rv > 1000 ? 95 : 52);
                    }
                    if (e_known && E.st == S_REWIND && (rwx || rwy)) {
                        const i64 d2r = dist_pt_seg_sq(px, py, D.x, D.y, rwx, rwy);
                        if (d2r < safe_r * safe_r) {
                            danger += (safe_r - isqrt(d2r)) * 85;
                        }
                    }
                }

                if (e_can_sweep_soon && (D.st == KN_GROUND || D.st == KN_OUT || D.st == KN_BACK)) {
                    i64 kxs[2] = {D.x, D.x}, kys[2] = {D.y, D.y};
                    int nk = 1;
                    if (D.st == KN_OUT && D.left > 0) {
                        const i64 step2 = imin(D.left, cf.knife_v * 2);
                        kxs[1] = D.x + rdiv(D.vx * step2, UNIT);
                        kys[1] = D.y + rdiv(D.vy * step2, UNIT);
                        i64 hx, hy;
                        if (seg_wall(M, D.x, D.y, kxs[1], kys[1], hx, hy)) { kxs[1] = hx; kys[1] = hy; }
                        nk = 2;
                    }
                    i64 txs[3] = {ex_pos, 0, 0}, tys[3] = {ey_pos, 0, 0};
                    int nt = 1;
                    if (rwx || rwy) {
                        txs[1] = rwx; tys[1] = rwy;
                        txs[2] = (ex_pos + rwx) / 2; tys[2] = (ey_pos + rwy) / 2;
                        nt = 3;
                    }
                    i64 worst_sweep = 0;
                    for (int ki = 0; ki < nk; ++ki) {
                        const i64 kx = kxs[ki], ky = kys[ki];
                        const i64 dk_me = ilen(px - kx, py - ky);
                        if (dk_me > 7600) continue;
                        if (wall_between(M, kx, ky, px, py)) continue;
                        const i64 warn_r = R + (dk_me < 5600 ? 800 : 520);
                        for (int ti = 0; ti < nt; ++ti) {
                            const i64 d2s = dist_pt_seg_sq(px, py, kx, ky, txs[ti], tys[ti]);
                            i64 pen = 0;
                            if (d2s < warn_r * warn_r) {
                                const i64 dl = isqrt(d2s);
                                if (e_can_sweep_now) {
                                    if (dk_me <= 5800 && dl <= R + 360) {
                                        pen = 235000 + (R + 360 - dl) * 145;
                                    } else {
                                        pen = (warn_r - dl) * (dk_me <= 5800 ? 130 : 70);
                                    }
                                } else {
                                    pen = (warn_r - dl) * 38;
                                }
                            }
                            // Zero-step proximity mine guard: standing within 1650mm of an enemy knife when wcd<=5!
                            if (e_can_sweep_now && dk_me <= 1950 && !short_safe) {
                                const i64 dxk = px - kx, dyk = py - ky;
                                const i64 dxt = txs[ti] - kx, dyt = tys[ti] - ky;
                                const i64 lt = imax(1, ilen(dxt, dyt));
                                if ((dxk * dxt + dyk * dyt) > -250 * dk_me * lt / 1000) {
                                    const i64 prox_pen = (dk_me <= 1450)
                                        ? (240000 + (1450 - dk_me) * 140)
                                        : (1950 - dk_me) * 180;
                                    if (prox_pen > pen) pen = prox_pen;
                                }
                            }
                            if (pen > worst_sweep) worst_sweep = pen;
                        }
                    }
                    danger += worst_sweep;
                }

                if (e_tracked && (D.st == KN_GROUND || D.st == KN_OUT) && (D.prime > 0 || e_rcd <= 6)) {
                    if (!wall_between(M, D.x, D.y, px, py)) {
                        const i64 d2r = dist_pt_seg_sq(px, py, D.x, D.y, ex_pos, ey_pos);
                        const i64 warn_r = R + 480;
                        if (d2r < warn_r * warn_r) {
                            const i64 dl = isqrt(d2r);
                            const i64 mult = (D.prime > 0 && D.prime <= 5) ? 62 : (D.prime > 0 ? 30 : 16);
                            danger += (warn_r - dl) * mult;
                        }
                    }
                }
            }

            if (e_known && E.st == S_THROW) {
                const i64 dist_fly = imin(cf.range, cf.knife_v * 8);
                i64 ex = E.x + rdiv(E.ax * dist_fly, UNIT);
                i64 ey = E.y + rdiv(E.ay * dist_fly, UNIT);
                i64 hx, hy;
                if (seg_wall(M, E.x, E.y, ex, ey, hx, hy)) { ex = hx; ey = hy; }
                const i64 d2 = dist_pt_seg_sq(px, py, E.x, E.y, ex, ey);
                const i64 safe_r = R + 550;
                if (d2 < safe_r * safe_r) {
                    const i64 d = isqrt(d2);
                    danger += (safe_r - d) * (d < R + 180 ? 70 : 20);
                }
            }
        }
        return danger;
    }

    i64 kick_danger_at(const Game& g, i64 px, i64 py) const {
        const Map& M = *g.live;
        const Config& cf = g.cf;
        const Player& me = g.p[seat];
        if (g.overload_safe(me) && me.amp > cf.amp_dur - cf.amp_safe + 4) return 0;
        i64 danger = 0;

        for (int k = 0; k < g.n; ++k) {
            if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
            const Player& E = g.p[k];
            if (E.st == S_STUN || E.st == S_REWIND || E.safe > 2) continue;
            const i64 dx = px - E.x, dy = py - E.y;
            const i64 d = ilen(dx, dy);
            const i64 extra_spd = g.boosted(E) ? 650 : 0;
            const i64 threat_r = (E.cd <= 2 ? 3500 : 2800) + extra_spd;
            if (d > threat_r || d == 0) continue;
            if (wall_between(M, E.x, E.y, px, py)) continue;

            i64 sx = px, sy = py, vx, vy;
            scale_to(dx, dy, cf.kick_v, vx, vy);
            bool dazed = false;
            for (int s = 0; s < cf.kick_stun; ++s) {
                const i64 vx0 = vx, vy0 = vy;
                move_body(M, cf.body_r, sx, sy, vx, vy);
                if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
                    dazed = true;
                    break;
                }
                vx = rdiv(vx * cf.kick_keep, 1000);
                vy = rdiv(vy * cf.kick_keep, 1000);
            }
            const bool pit = (cell_of_point(cf, M, sx, sy, g.t) == C_PIT);
            const bool immediate = (d <= cf.kick_reach + 750 + extra_spd);
            const i64 mult = immediate ? 4 : 2;
            const bool no_rewind = (me.wcd > 6);
            if (pit) danger += (no_rewind ? 52000 : 18000) * mult;
            if (dazed) danger += (no_rewind ? 38000 : 12000) * mult;
            if (immediate && !pit && !dazed) {
                danger += (E.hand > 0 ? 10500 : 3200);
                if (g.amp_on && me.hold > 0) danger += 28000;
            }
        }
        return danger;
    }

    int count_alive_enemies(const Game& g) const {
        int c = 0;
        for (int k = 0; k < g.n; ++k) {
            if (k != seat && g.p[k].alive) ++c;
        }
        return c;
    }

    bool enemy_can_instant_sweep_kill(const Game& now_g, const Action& my_act, i64 cont_mx, i64 cont_my, int horizon = 4) {
        const Player& me = now_g.p[seat];
        if (now_g.overload_safe(me) && me.amp > now_g.cf.amp_dur - now_g.cf.amp_safe + 5) return false;
        if (me.safe > horizon) return false;
        for (int k = 0; k < now_g.n; ++k) {
            if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
            const Player& E = now_g.p[k];
            if (E.wcd > 2 || E.st == S_REWIND) continue;
            bool has_near_knife = false;
            for (int i = 0; i < now_g.K(); ++i) {
                const Knife& D = now_g.kn[k][i];
                if ((D.st == KN_GROUND || D.st == KN_OUT || D.st == KN_BACK) &&
                    ilen(D.x - me.x, D.y - me.y) < 7600) {
                    has_near_knife = true;
                    break;
                }
            }
            if (!has_near_knife) continue;

            Game g = now_g;
            for (int s = 0; s < horizon; ++s) {
                Action acts[MAXP];
                if (s == 0) {
                    acts[seat] = my_act;
                    acts[k].skill = SK_REWIND;
                } else {
                    acts[seat].mx = cont_mx;
                    acts[seat].my = cont_my;
                }
                if (!step_sim(g, acts)) return false;
                if (!g.p[seat].alive) return true;
            }
        }
        return false;
    }

    bool try_offensive_rewind(const Game& now_g, Action& best_act) {
        const Player& me = now_g.p[seat];
        if (me.wcd > 0 || me.st == S_REWIND) return false;
        int out_knives = 0;
        for (int i = 0; i < now_g.K(); ++i) {
            const i64 st = now_g.kn[seat][i].st;
            if (st == KN_GROUND || st == KN_OUT || st == KN_BACK) ++out_knives;
        }
        if (out_knives == 0) return false;

        Action rw;
        rw.skill = SK_REWIND;
        Game g1 = now_g;
        const i64 init_score = g1.p[seat].score;
        const i64 init_kills = g1.p[seat].kills;
        int kill_step[MAXP];
        for (int k = 0; k < MAXP; ++k) kill_step[k] = 999;

        for (int s = 0; s < now_g.cf.rewind_dur + 2; ++s) {
            Action acts[MAXP];
            fill_enemy_rollout_acts(g1, acts, false);
            if (s == 0) acts[seat] = rw;
            if (!step_sim(g1, acts)) return false;
            if (!g1.p[seat].alive) return false;
            for (int k = 0; k < now_g.n; ++k) {
                if (k != seat && now_g.p[k].alive && !g1.p[k].alive && kill_step[k] == 999) {
                    kill_step[k] = s + 1;
                }
            }
        }
        if (g1.p[seat].kills <= init_kills) return false;

        Game g2 = now_g;
        i64 min_miss_g2 = INF_SCORE;
        const i64 hit_r = now_g.cf.body_r + now_g.cf.knife_r;
        for (int s = 0; s < now_g.cf.rewind_dur + 1; ++s) {
            Action acts[MAXP];
            if (s == 0) {
                acts[seat] = rw;
                fill_enemy_rollout_acts(g2, acts, false);
            } else if (s <= int(now_g.cf.delay)) {
                // Exact DELAY=2: enemy sees our SK_REWIND at t+3, so s=0,1,2 are 100% unreactable!
                fill_enemy_rollout_acts(g2, acts, false);
            } else {
                for (int k = 0; k < g2.n; ++k) {
                    if (k == seat || !g2.p[k].alive || g2.p[k].unknown || g2.p[k].st != S_FREE) continue;
                    const Player& E = g2.p[k];
                    i64 best_kd = INF_SCORE;
                    i64 kdx = 0, kdy = 0, kvx = 0, kvy = 0;
                    for (int i = 0; i < g2.K(); ++i) {
                        const Knife& D = g2.kn[seat][i];
                        if (D.st != KN_BACK) continue;
                        const i64 d = ilen(E.x - D.x, E.y - D.y);
                        if (d < best_kd) {
                            best_kd = d;
                            kdx = E.x - D.x; kdy = E.y - D.y;
                            kvx = g2.p[seat].x - D.x; kvy = g2.p[seat].y - D.y;
                        }
                    }
                    if (best_kd < INF_SCORE) {
                        const i64 cross = kvx * kdy - kvy * kdx;
                        i64 px = -kvy, py = kvx;
                        if (cross < 0) { px = -px; py = -py; }
                        i64 ux, uy;
                        if (scale_to(px, py, 1000, ux, uy)) {
                            acts[k].mx = ux;
                            acts[k].my = uy;
                        }
                    }
                }
            }
            i64 prev_kx[MAXK], prev_ky[MAXK], prev_kst[MAXK];
            for (int i = 0; i < g2.K(); ++i) {
                prev_kx[i] = g2.kn[seat][i].x;
                prev_ky[i] = g2.kn[seat][i].y;
                prev_kst[i] = g2.kn[seat][i].st;
            }
            if (!step_sim(g2, acts)) break;
            if (!g2.p[seat].alive) return false;
            for (int k = 0; k < g2.n; ++k) {
                if (k == seat || !g2.p[k].alive || g2.p[k].unknown) continue;
                for (int i = 0; i < g2.K(); ++i) {
                    const Knife& D = g2.kn[seat][i];
                    if (D.st == KN_BACK || prev_kst[i] == KN_BACK || (s == 0 && (prev_kst[i] == KN_GROUND || prev_kst[i] == KN_OUT))) {
                        // Exact relative swept segment distance (fixes +400mm endpoint error on 1500 mm/step sweeps!)
                        const i64 d2s = dist_pt_seg_sq(0, 0,
                            prev_kx[i] - g2.p[k].px, prev_ky[i] - g2.p[k].py,
                            D.x - g2.p[k].x, D.y - g2.p[k].y);
                        const i64 d = isqrt(d2s);
                        if (d < min_miss_g2) min_miss_g2 = d;
                    }
                }
            }
        }

        const int robust_kills = int(g2.p[seat].kills - init_kills);
        const i64 robust_score = g2.p[seat].score - init_score;

        if (robust_kills >= 1 && robust_score >= 3) {
            best_act = rw;
            return true;
        }
        int fastest_kill = 999;
        bool kills_locked = false;
        for (int k = 0; k < now_g.n; ++k) {
            if (kill_step[k] < fastest_kill) fastest_kill = kill_step[k];
            if (kill_step[k] <= 7 && now_g.p[k].st != S_FREE) kills_locked = true;
        }
        if (kills_locked) {
            best_act = rw;
            return true;
        }
        // In 1v1 right before AMP spawns (<= 35 steps), conserve SK_REWIND unless guaranteed kill!
        const bool amp_imminent_1v1 = (now_g.n == 2 && !now_g.boosted(me) &&
                                       (now_g.amp_on || (now_g.amp_next >= 0 && now_g.amp_next - now_g.t <= 35)));
        if (amp_imminent_1v1) return false;

        // Post-rewind landing safety check for speculative sweeps: don't land straight into a sweep/pit trap!
        if (me.hn > 0 && (knife_danger_at(now_g, me.hx[0], me.hy[0]) > 105000 ||
                          kick_danger_at(now_g, me.hx[0], me.hy[0]) > 70000)) {
            return false;
        }

        if (fastest_kill <= 3 && min_miss_g2 <= hit_r + 160) {
            best_act = rw;
            return true;
        }
        if (fastest_kill <= 4 && min_miss_g2 <= hit_r + 200 && (now_g.n > 2 || me.hand == 0)) {
            best_act = rw;
            return true;
        }
        // FFA multi-knife sweep with exact swept distance!
        if (now_g.n > 2 && (me.hand <= 1 || out_knives >= 2) && fastest_kill <= 5 && min_miss_g2 <= hit_r + 260) {
            best_act = rw;
            return true;
        }
        return false;
    }

    struct KickPlan {
        bool valid = false;
        i64 score = 0;
        Action act;
    };

    // Unreactable Kick Evaluation (KICK_PRE=2 == DELAY=2 -> enemy CANNOT react before kick lands!)
    KickPlan eval_kick_opportunities(const Game& now_g, i64 move_mx, i64 move_my) {
        KickPlan best;
        const Player& me = now_g.p[seat];
        const Config& cf = now_g.cf;
        const Map& M = *now_g.live;

        const bool can_normal_kick = (me.st == S_FREE && me.safe == 0);
        const bool can_dash_kick = (cf.dash_kick && me.st == S_DASH && now_g.dash_moving(me) && me.safe == 0);
        if (!can_normal_kick && !can_dash_kick) return best;

        for (int k = 0; k < now_g.n; ++k) {
            if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
            const Player& E = now_g.p[k];
            if (E.st == S_STUN || E.st == S_REWIND || now_g.invuln(k)) continue;
            if (E.st == S_FREE && E.timer > 0) continue;

            const i64 d0 = ilen(E.x - me.x, E.y - me.y);
            const i64 d_obs = trk[k].valid ? ilen(trk[k].x - me.x, trk[k].y - me.y) : d0;
            const i64 rel_dot = (E.x - me.x) * E.vx + (E.y - me.y) * E.vy;
            const bool enemy_moving_away = rel_dot > 100 * imax(1, d0);
            const bool enemy_approaching = rel_dot < -100 * imax(1, d0);
            const i64 max_normal_d = enemy_moving_away ? (cf.kick_reach - 60) : (cf.kick_reach + 35);
            if (!can_dash_kick && d0 > max_normal_d) continue;
            // Anti-whiff DELAY=2 guard: don't kick ghosts extrapolated 500mm closer than their actual t-2 position!
            const i64 max_obs_d = enemy_approaching ? (cf.kick_reach + 85) : (cf.kick_reach + 20);
            if (!can_dash_kick && E.st == S_FREE && d_obs > max_obs_d) continue;
            if (can_dash_kick && d0 > cf.kick_reach + 1050) continue;
            if (wall_between(M, me.x, me.y, E.x, E.y)) continue;

            const i64 ex2 = E.x + E.vx, ey2 = E.y + E.vy;
            const i64 ax = ex2 - me.x, ay = ey2 - me.y;
            if (ax == 0 && ay == 0) continue;

            // Verify kick connects if E stands still (prevents whiffing into S_KICKED death!)
            if (!can_dash_kick && d0 > cf.kick_reach - 260) {
                Game g_check = now_g;
                Action ck;
                ck.act = A_KICK; ck.ax = ax; ck.ay = ay;
                bool hits_still = false;
                for (int s = 0; s < int(cf.kick_pre) + 1; ++s) {
                    Action acts[MAXP];
                    if (s == 0) acts[seat] = ck;
                    if (!step_sim(g_check, acts)) break;
                    if (g_check.p[k].st == S_STUN && g_check.p[k].kicked_by == seat) { hits_still = true; break; }
                }
                if (!hits_still) continue;
            }

            int best_recall_slot = -1;
            if (me.st == S_FREE && me.rcd == 0) {
                i64 best_r_sc = 0;
                for (int i = 0; i < now_g.K(); ++i) {
                    const Knife& D = now_g.kn[seat][i];
                    if ((D.st == KN_GROUND || D.st == KN_OUT) && D.prime == 0) {
                        const i64 kdx = D.x - E.x, kdy = D.y - E.y;
                        const i64 dot = kdx * ax + kdy * ay;
                        const i64 kd = ilen(kdx, kdy);
                        if (dot > 0 && kd < 7500 && !wall_between(M, D.x, D.y, E.x, E.y)) {
                            const i64 sc = dot / imax(1, kd);
                            if (sc > best_r_sc) { best_r_sc = sc; best_recall_slot = i; }
                        }
                    }
                }
            }

            bool has_knife_for_rewind = false;
            if (me.wcd <= 3) {
                for (int i = 0; i < now_g.K(); ++i) {
                    const Knife& D = now_g.kn[seat][i];
                    if (D.st == KN_GROUND || D.st == KN_OUT) {
                        const i64 dot = (D.x - E.x) * ax + (D.y - E.y) * ay;
                        if (dot > 0 && ilen(D.x - E.x, D.y - E.y) < 7800) has_knife_for_rewind = true;
                    }
                }
            }

            const int n_variants = (best_recall_slot >= 0 ? 2 : 1);
            for (int variant = 0; variant < n_variants; ++variant) {
                Action cand;
                cand.mx = move_mx;
                cand.my = move_my;
                cand.act = A_KICK;
                cand.ax = ax;
                cand.ay = ay;
                if (variant == 1) {
                    cand.skill = SK_RECALL;
                    cand.arg = best_recall_slot;
                }

                Game g = now_g;
                bool hit = false;
                bool wall_daze = false;
                bool pit_kill = false;
                bool knife_kill = false;
                bool survived = true;
                const i64 init_dazes = g.p[seat].dazes;
                const i64 init_kills = g.p[seat].kills;
                const i64 init_score = g.p[seat].score;
                bool tried_rewind_combo = false;

                for (int s = 0; s < 15; ++s) {
                    Action acts[MAXP];
                    fill_enemy_rollout_acts(g, acts, false);
                    if (s == 0) {
                        acts[seat] = cand;
                    } else if (hit && has_knife_for_rewind && !tried_rewind_combo && s == 3 && g.p[seat].wcd == 0 && variant == 0) {
                        acts[seat].skill = SK_REWIND;
                        tried_rewind_combo = true;
                    } else if (g.p[seat].st == S_FREE) {
                        if (g.p[k].alive && g.p[k].st == S_STUN && g.p[seat].hand > 0 && g.p[seat].tcd == 0 &&
                            !wall_between(*g.live, g.p[seat].x, g.p[seat].y, g.p[k].x, g.p[k].y)) {
                            acts[seat].act = A_THROW;
                            acts[seat].ax = g.p[k].x - g.p[seat].x;
                            acts[seat].ay = g.p[k].y - g.p[seat].y;
                        }
                    }
                    if (!step_sim(g, acts)) { survived = false; break; }
                    if (!g.p[seat].alive) { survived = false; break; }
                    if (s <= 2 && g.p[k].alive && g.p[k].st == S_STUN && g.p[k].kicked_by == seat) hit = true;
                    if (g.p[seat].dazes > init_dazes) wall_daze = true;
                    if (g.p[seat].kills > init_kills) {
                        if (!g.p[k].alive && g.p[k].cause == K_FALL) pit_kill = true;
                        else knife_kill = true;
                    }
                }
                if (!survived || !hit) continue;

                const i64 pts = g.p[seat].score - init_score;
                const bool amp_battle = (now_g.amp_on == 1) || (now_g.amp_next >= 0 && now_g.amp_next - now_g.t <= 22);
                const bool one_enemy_left = (count_alive_enemies(now_g) == 1);
                bool amp_kick = false;
                if (amp_battle && !now_g.boosted(me) && (one_enemy_left || E.hold >= 4 || me.hold >= 4)) {
                    const i64 cx = M.width() / 2, cy = M.height() / 2;
                    const i64 d_e_amp0 = ilen(E.x - cx, E.y - cy);
                    const i64 d_e_amp1 = g.p[k].alive ? ilen(g.p[k].x - cx, g.p[k].y - cy) : 99999;
                    if (d_e_amp0 <= cf.amp_r + 1400 && d_e_amp1 > d_e_amp0 + 700) amp_kick = true;
                }
                const bool peel_kick = (now_g.boosted(E) && !now_g.invuln(k) && (me.hand == 0 || d0 <= cf.kick_reach - 100));

                // At the very edge of observed kick_reach vs S_FREE, only filter out weak kicks (NEVER drop 4-5pt kick combos!)
                if (!can_dash_kick && E.st == S_FREE && d_obs > cf.kick_reach - 260) {
                    const bool high_val = pit_kill || wall_daze || amp_kick || peel_kick || variant == 1 ||
                                          (knife_kill && pts >= 4);
                    if (!high_val) continue;
                }

                i64 val = 0;
                if (knife_kill) val += 120000 + pts * 18000;  // 4-5 pt kick combo!!
                if (pit_kill) val += (E.wcd > 10 ? 128000 : 74000);
                if (wall_daze && !knife_kill) {
                    const bool can_followup = (me.hand > 0 && me.tcd <= 10) || me.wcd <= 8 || has_active_returning_knife(now_g) || variant == 1;
                    if (can_followup) val += (E.wcd > 14 ? 105000 : 58000);
                    else val += 24000;
                }
                if (E.st == S_THROW) val += 46000;
                if (E.hold >= 3) val += 48000 + E.hold * 4000;
                if (me.hold >= 4 && now_g.amp_on) val += 46000 + me.hold * 2000;
                if (now_g.overload_safe(me)) val += 34000;
                if (amp_kick) {
                    const i64 cx = M.width() / 2, cy = M.height() / 2;
                    val += 58000;
                    if (ilen(me.x - cx, me.y - cy) <= cf.amp_r + 700) val += 18000;
                }
                if (peel_kick) val += 44000;

                if (val > 24000 && val > best.score) {
                    best.valid = true;
                    best.score = val;
                    best.act = cand;
                }
            }
        }
        return best;
    }

    struct ThrowPlan {
        bool valid = false;
        i64 score = 0;
        i64 ax = 0, ay = 0;
        int target = -1;
    };

    // MINIMAX REACHABLE-INTERVAL AIMING + PINCER + FFA KILL-STEAL!
    ThrowPlan eval_throw_opportunities(const Game& now_g, i64 move_mx, i64 move_my, bool urgent_defense) {
        ThrowPlan best;
        const Player& me = now_g.p[seat];
        const Config& cf = now_g.cf;
        const Map& M = *now_g.live;
        if (me.st != S_FREE || me.safe > 0 || me.hand <= 0 || me.tcd > 0) return best;

        i64 rx = me.x, ry = me.y, rvx = me.vx, rvy = me.vy;
        const i64 run_v = now_g.boosted(me) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
        const i64 acc = now_g.boosted(me) ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;
        i64 tvx = 0, tvy = 0;
        if (move_mx || move_my) {
            const i64 sp = rdiv(run_v * cf.throw_move * imin(ilen(move_mx, move_my), 1000), 100000);
            scale_to(move_mx, move_my, sp, tvx, tvy);
        }
        for (int s = 0; s < cf.throw_pre; ++s) {
            i64 dvx = tvx - rvx, dvy = tvy - rvy;
            cap_len(dvx, dvy, acc);
            rvx += dvx; rvy += dvy;
            move_body(M, cf.body_r, rx, ry, rvx, rvy);
        }
        if (circle_hits_wall(M, cf.body_r, rx, ry)) return best;

        Game pred = now_g;
        i64 ex[MAXP][18], ey[MAXP][18];
        i64 est[MAXP][18], einvul[MAXP][18], ekicked[MAXP][18];
        bool ealive[MAXP][18] = {};
        for (int s = 0; s < 17; ++s) {
            Action acts[MAXP];
            fill_enemy_rollout_acts(pred, acts, false);
            if (!step_sim(pred, acts)) {
                for (int k = 0; k < now_g.n; ++k) ealive[k][s] = false;
                continue;
            }
            for (int k = 0; k < now_g.n; ++k) {
                ealive[k][s] = pred.p[k].alive && !pred.p[k].unknown;
                ex[k][s] = pred.p[k].x;
                ey[k][s] = pred.p[k].y;
                est[k][s] = pred.p[k].st;
                einvul[k][s] = pred.invuln(k) ? 1 : 0;
                ekicked[k][s] = pred.p[k].kicked_by;
            }
        }

        bool knife_coming_soon = false;
        for (int i = 0; i < now_g.K(); ++i) {
            const Knife& D = now_g.kn[seat][i];
            if (D.st == KN_BACK && ilen(D.x - me.x, D.y - me.y) < 5200) knife_coming_soon = true;
            if (D.prime > 0 && D.prime <= 6 && ilen(D.x - me.x, D.y - me.y) < 4200) knife_coming_soon = true;
        }
        const bool strict_last_knife = (me.hand == 1 && !knife_coming_soon && me.rcd > 10 && me.wcd > 10 && !now_g.boosted(me));
        const i64 hit_r = cf.body_r + cf.knife_r;

        for (int k = 0; k < now_g.n; ++k) {
            if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
            const Player& E = now_g.p[k];
            const i64 cur_d = ilen(E.x - me.x, E.y - me.y);
            if (cur_d > cf.range + 2200) continue;

            int hit_s = -1;
            i64 base_tx = 0, base_ty = 0;
            i64 hit_dist = 0;
            for (int s = int(cf.throw_pre); s < 17; ++s) {
                if (!ealive[k][s]) break;
                const i64 fly_steps = s - cf.throw_pre + 1;
                const i64 max_fly = imin(cf.range, fly_steps * cf.knife_v);
                const i64 prev_fly = imin(cf.range, (fly_steps - 1) * cf.knife_v);
                i64 tx = ex[k][s], ty = ey[k][s];
                if (E.st == S_FREE && est[k][s] == S_FREE && fly_steps >= 4) {
                    const i64 lead_pct = (fly_steps <= 6) ? 72 : 52;
                    tx = E.x + rdiv((tx - E.x) * lead_pct, 100);
                    ty = E.y + rdiv((ty - E.y) * lead_pct, 100);
                }
                const i64 d = ilen(tx - rx, ty - ry);
                if (d <= max_fly + hit_r - 120 && d >= prev_fly - hit_r) {
                    if (einvul[k][s]) continue;
                    if (wall_between(M, rx, ry, tx, ty)) continue;
                    hit_s = s;
                    base_tx = tx;
                    base_ty = ty;
                    hit_dist = d;
                    break;
                }
            }
            if (hit_s < 0) continue;

            i64 aim_x = base_tx - rx, aim_y = base_ty - ry;
            const int fly_t = hit_s - int(cf.throw_pre) + 1;
            const i64 st_at_hit = est[k][hit_s];
            const i64 st_now = E.st;

            // PHYSICS-EXACT REACHABLE-INTERVAL CHECKMATE SCORING (using exact cf.acc & k_react = hit_s - 3)!
            i64 escape_margin = 9999;
            i64 ux, uy;
            if (scale_to(aim_x, aim_y, 1000, ux, uy)) {
                const i64 px = -uy, py = ux;
                if (st_at_hit != S_FREE && st_at_hit != S_THROW && st_at_hit != S_THROWN) {
                    escape_margin = -hit_r;
                } else {
                    const i64 e_rv = now_g.boosted(E) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
                    const i64 e_acc = now_g.boosted(E) ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;
                    const i64 e_sp = (st_at_hit == S_THROW || st_at_hit == S_THROWN) ? rdiv(e_rv * cf.throw_move, 100) : e_rv;
                    // Enemy sees our THROW at t+3 -> has k_react = max(1, hit_s - 2) steps including hit_s!
                    const i64 k_react = iclamp(i64(hit_s) - 2, 1, 8);
                    const i64 v_perp = (E.vx * px + E.vy * py) / 1000;

                    auto max_reach_dir = [&](i64 sign, bool check_walls) -> i64 {
                        i64 pos = 0;
                        i64 vp = v_perp;
                        const i64 target_vp = sign * e_sp;
                        for (i64 step = 0; step < k_react; ++step) {
                            const i64 dv = iclamp(target_vp - vp, -e_acc, e_acc);
                            vp += dv;
                            const i64 next_pos = pos + vp;
                            if (check_walls) {
                                const i64 wx = base_tx + rdiv(px * next_pos, 1000);
                                const i64 wy = base_ty + rdiv(py * next_pos, 1000);
                                if (!point_valid_body(info(), M, wx, wy, now_g.t)) break;
                            }
                            pos = next_pos;
                        }
                        return pos;
                    };

                    const i64 p_pos = max_reach_dir(+1, true);
                    const i64 p_neg = max_reach_dir(-1, true);
                    const i64 free_pos = max_reach_dir(+1, false);
                    const i64 free_neg = max_reach_dir(-1, false);
                    escape_margin = (p_pos - p_neg) / 2 - hit_r;

                    // ONLY nudge aim sideways when ONE side is wall/pit-clamped (squeeze against wall, NEVER un-lead open space!)
                    const bool pos_clamped = (free_pos - p_pos > 160);
                    const bool neg_clamped = (p_neg - free_neg > 160);
                    if (st_now == S_FREE && fly_t <= 6 && (pos_clamped != neg_clamped)) {
                        const i64 side = pos_clamped ? -1 : 1;
                        const i64 shift = side * imin(i64(190), imax(free_pos - p_pos, p_neg - free_neg) / 2);
                        const i64 ntx = base_tx + rdiv(px * shift, 1000);
                        const i64 nty = base_ty + rdiv(py * shift, 1000);
                        if (!wall_between(M, rx, ry, ntx, nty)) {
                            aim_x = ntx - rx;
                            aim_y = nty - ry;
                        }
                    }
                }
            }

            const bool multi_enemy = (now_g.n > 2 && count_alive_enemies(now_g) >= 2);
            i64 sc = 11000;
            sc += imax(0, (12 - fly_t) * 2600);
            if (multi_enemy) {
                // Multi-enemy FFA: recalibrated for k_react=hit_s-2 -> restores v7's lethal 40/100 straight kills!
                if (escape_margin <= 180) sc += 42000;
                else if (escape_margin <= 420) sc += 22000;
                else if (escape_margin <= 650) sc += 11000;
            } else {
                if (escape_margin <= 80) sc += 34000;
                else if (escape_margin <= 280) sc += 18000;
                else if (escape_margin <= 500) sc += 9000;
            }
            if (hit_dist < 2700) sc += 20000;
            else if (hit_dist < 4500) sc += 9000;

            if (st_at_hit == S_STUN) {
                sc += (ekicked[k][hit_s] == seat) ? 120000 : 70000;
            } else if (st_now == S_STUN) {
                sc += 55000;
            } else if (st_at_hit == S_KICK || st_at_hit == S_KICKED) {
                sc += 58000;
            } else if (st_now == S_DASH || st_at_hit == S_DASH) {
                sc += 60000;
            } else if (st_at_hit == S_THROW || st_at_hit == S_THROWN) {
                sc += 40000;
            } else if (st_now == S_REWIND && hit_s >= cf.throw_pre) {
                sc += 34000;
            }
            if (E.hold >= 4) sc += 32000;
            if (E.hand == 0) sc += 16000;
            if (now_g.boosted(me)) sc += 14000;
            if (now_g.overload_safe(me)) sc += 26000;
            if (me.wcd <= 12 && me.hand >= 2 && hit_dist <= 6800) sc += 11000;

            // FFA Third-party & Distracted-Enemy Kill-Steal Bonuses!
            if (now_g.n > 2) {
                const i64 fx = Game::icos_face(E.face), fy = Game::isin_face(E.face);
                const i64 d_me = imax(1, ilen(me.x - E.x, me.y - E.y));
                if ((fx * (me.x - E.x) + fy * (me.y - E.y)) < -200 * d_me) {
                    sc += 14000;
                }
                for (int o_k = 0; o_k < now_g.n; ++o_k) {
                    if (o_k == seat || o_k == k) continue;
                    for (int i = 0; i < now_g.K(); ++i) {
                        const Knife& OD = now_g.kn[o_k][i];
                        if ((OD.st == KN_OUT || OD.st == KN_BACK) &&
                            ilen(OD.x - ex[k][hit_s], OD.y - ey[k][hit_s]) < 2800) {
                            sc += 24000;
                            break;
                        }
                    }
                }
                for (int k2 = 0; k2 < now_g.n; ++k2) {
                    if (k2 == seat || k2 == k || !ealive[k2][hit_s]) continue;
                    const i64 d2l = dist_pt_seg_sq(ex[k2][hit_s], ey[k2][hit_s], rx, ry, rx + aim_x, ry + aim_y);
                    if (d2l < 1100LL * 1100LL) sc += 20000;
                }
            }

            // Pincer bonus & opposite-side squeeze with our own active returning knife!
            if (scale_to(aim_x, aim_y, 1000, ux, uy)) {
                const i64 px = -uy, py = ux;
                for (int i = 0; i < now_g.K(); ++i) {
                    const Knife& D = now_g.kn[seat][i];
                    if (D.st == KN_BACK || (D.prime > 0 && D.prime <= 7)) {
                        const i64 kd = ilen(D.x - ex[k][hit_s], D.y - ey[k][hit_s]);
                        if (kd < 6000) {
                            sc += 20000;
                            if (st_now == S_FREE && st_at_hit == S_FREE && fly_t >= 2 && fly_t <= 6) {
                                const i64 side_dot = (D.x - ex[k][hit_s]) * px + (D.y - ey[k][hit_s]) * py;
                                const i64 side = (side_dot >= 0) ? -1 : 1;
                                const i64 bx = aim_x + rdiv(px * side * 200, 1000);
                                const i64 by = aim_y + rdiv(py * side * 200, 1000);
                                if (!wall_between(M, rx, ry, rx + bx, ry + by)) {
                                    aim_x = bx;
                                    aim_y = by;
                                }
                            }
                            break;
                        }
                    }
                }
            }

            i64 threshold = multi_enemy ? 8500 : 9500;
            const bool sure_kill = (st_at_hit == S_STUN || st_now == S_STUN || st_at_hit == S_KICK ||
                                    st_at_hit == S_KICKED || st_now == S_DASH ||
                                    (escape_margin <= 0 && fly_t <= 2) || E.hold >= 8 ||
                                    (multi_enemy && (E.hold >= 4 || escape_margin <= 280)));
            if (strict_last_knife && !sure_kill) threshold = multi_enemy ? 23500 : 29500;
            else if (me.hand == 1 && !sure_kill) threshold = multi_enemy ? 15500 : 19500;
            else if (me.hand == 2) threshold = multi_enemy ? 11000 : 13500;
            if (now_g.boosted(me)) threshold -= 6500;
            if (now_g.t > 700 && now_g.n == 2) threshold -= 4000;
            if (now_g.t > 950) threshold -= 3500;  // Break late-game stalemates (timeup = 0 rank pts!)
            if (urgent_defense && !sure_kill) threshold += 8000;

            if (sc >= threshold && sc > best.score) {
                best.valid = true;
                best.score = sc;
                best.ax = aim_x;
                best.ay = aim_y;
                best.target = k;
            }
        }

        // Opportunistic wall-break of 1-HP wall blocking close enemy
        if (!best.valid && me.hand >= 2 && !urgent_defense && me.rcd <= 20 && knife_danger_at(now_g, me.x, me.y) < 25000) {
            for (int k = 0; k < now_g.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                const Player& E = now_g.p[k];
                const i64 d = ilen(E.x - rx, E.y - ry);
                if (d > 5800 || d < 1200) continue;
                i64 hx, hy;
                if (seg_wall(M, rx, ry, E.x, E.y, hx, hy)) {
                    int objs[4];
                    const int nw = objects_at(M, hx, hy, objs, 4);
                    bool one_hp = false;
                    for (int w = 0; w < nw; ++w) {
                        if (objs[w] >= 0 && objs[w] < now_g.nobj() && now_g.whp[objs[w]] == 1) one_hp = true;
                    }
                    if (one_hp) {
                        best.valid = true;
                        best.score = 13000;
                        best.ax = E.x - rx;
                        best.ay = E.y - ry;
                        best.target = k;
                        break;
                    }
                }
            }
        }

        return best;
    }

    void choose_recall(const Game& now_g, Action& act) const {
        const Player& me = now_g.p[seat];
        const Config& cf = now_g.cf;
        const Map& M = *now_g.live;
        if (act.skill != SK_NONE || me.st != S_FREE || me.rcd > 0) return;

        int best_i = -1;
        i64 best_sc = -1;

        for (int i = 0; i < now_g.K(); ++i) {
            const Knife& D = now_g.kn[seat][i];
            if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;

            i64 kx = D.x, ky = D.y;
            if (D.st == KN_OUT) {
                const i64 rem = imin(D.left, cf.knife_v * cf.recall_delay);
                i64 nx = kx + rdiv(D.vx * rem, UNIT);
                i64 ny = ky + rdiv(D.vy * rem, UNIT);
                i64 hx, hy;
                if (seg_wall(M, kx, ky, nx, ny, hx, hy)) { kx = hx; ky = hy; }
                else { kx = nx; ky = ny; }
            }

            i64 off_sc = 0;
            const bool wall_to_me = wall_between(M, kx, ky, me.x, me.y);
            const i64 mx_f = iclamp(me.x + rdiv(act.mx * 7, 10), cf.body_r, M.width() - cf.body_r);
            const i64 my_f = iclamp(me.y + rdiv(act.my * 7, 10), cf.body_r, M.height() - cf.body_r);
            bool passed_enemy = false;

            for (int k = 0; k < now_g.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                const Player& E = now_g.p[k];
                const i64 dk_e0 = ilen(E.x - kx, E.y - ky);
                const i64 t_lead = imin(9, cf.recall_delay / 2 + dk_e0 / imax(1, cf.recall_v * 2));
                const i64 ex = E.x + E.vx * t_lead, ey = E.y + E.vy * t_lead;
                if (wall_between(M, kx, ky, ex, ey)) continue;
                const i64 d_line0 = isqrt(dist_pt_seg_sq(ex, ey, kx, ky, me.x, me.y));
                const i64 d_line1 = isqrt(dist_pt_seg_sq(ex, ey, kx, ky, mx_f, my_f));
                const i64 d_line = imin(d_line0, d_line1);
                const i64 dk_e = ilen(ex - kx, ey - ky);
                const i64 dk_m = ilen(me.x - kx, me.y - ky);
                if (D.st == KN_OUT && ((D.x - E.x) * D.vx + (D.y - E.y) * D.vy) > 0 && dk_e < 6500) {
                    passed_enemy = true;
                }
                if (dk_e < dk_m + 800 && dk_e > 300 && dk_e < 16500 && d_line < 3200) {
                    i64 bonus = (3200 - d_line) * 24;
                    if (E.st == S_STUN) bonus += 72000;
                    else if (E.st != S_FREE) bonus += 30000;
                    if (E.hold >= 4) bonus += 24000;
                    if (D.st == KN_OUT && dk_e < 6200) bonus += 20000;
                    if (dk_e < 6500) bonus += 9000;
                    // Proactive Recall+Throw Pincer setup when we still hold a knife in hand!
                    if (me.hand >= 1 && me.tcd <= 10 && dk_e < 7500 && d_line < 2400) bonus += 12000;
                    off_sc += bonus;
                }
            }

            if (D.st == KN_OUT && !passed_enemy && D.age < 2 && D.left > cf.knife_v * (cf.recall_delay - 2) && off_sc < 34000) {
                continue;
            }

            i64 sc = off_sc;
            if (me.hand == 0) {
                sc += wall_to_me ? 22000 : 68000;
                sc -= ilen(kx - me.x, ky - me.y) / 9;
            } else if (me.hand == 1) {
                sc += wall_to_me ? 6000 : 34000;
                sc -= ilen(kx - me.x, ky - me.y) / 11;
            } else {
                if (off_sc < 8500) continue;
            }

            const i64 min_thresh = (me.hand >= 2) ? 8500 : 3000;
            if (sc > best_sc && sc >= min_thresh) {
                best_sc = sc;
                best_i = i;
            }
        }

        if (best_i >= 0) {
            act.skill = SK_RECALL;
            act.arg = best_i;
        }
    }

    void pick_goal(const GameInfo& gi, const Obs& o, const Game& now_g,
                   i64& goal_x, i64& goal_y, int& primary_enemy, bool& going_amp) {
        const Player& me = now_g.p[seat];
        const Map& M = *now_g.live;
        const i64 cx = M.width() / 2, cy = M.height() / 2;

        primary_enemy = -1;
        going_amp = false;
        int alive_enemies = 0;
        i64 best_prio = -INF_SCORE;

        for (int k = 0; k < o.n; ++k) {
            if (k == seat || !now_g.p[k].alive) continue;
            ++alive_enemies;
            if (!now_g.p[k].unknown) {
                const Player& E = now_g.p[k];
                const i64 d = ilen(E.x - me.x, E.y - me.y);
                i64 pr = -d;
                if (E.st == S_STUN) pr += 10500;
                if (E.hand == 0) pr += 5200;
                if (E.hold >= 3) pr += 9000;
                if (E.st != S_FREE && E.st != S_REWIND) pr += 2800;
                if (!wall_between(M, me.x, me.y, E.x, E.y)) pr += 1800;
                if (pr > best_prio) {
                    best_prio = pr;
                    primary_enemy = k;
                }
            }
        }

        const bool amp_soon = (o.amp_on == 1) || (o.amp_next >= 0 && o.amp_next - o.t <= 85);
        if (amp_soon && !now_g.boosted(me)) {
            const i64 d_amp = ilen(cx - me.x, cy - me.y);
            bool enemy_holding = false;
            int nearby_enemies = 0;
            for (int k = 0; k < o.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                const i64 de = ilen(cx - now_g.p[k].x, cy - now_g.p[k].y);
                if (now_g.p[k].hold > 0) enemy_holding = true;
                if (de < 3800) ++nearby_enemies;
            }
            // In 1v1 (or final 2 of FFA), ALWAYS fight for AMP! In 3-4 player FFA, only dive AMP when clean (<=1 nearby enemy or already holding)
            const bool want_amp =
                (alive_enemies <= 1) ||
                ((o.amp_on || d_amp < 9500) && (nearby_enemies <= 1 || me.hold > 0 || (enemy_holding && nearby_enemies <= 2 && d_amp < 5200)));
            if (want_amp) {
                bool free_kill_near = (primary_enemy >= 0 && now_g.p[primary_enemy].st == S_STUN &&
                                       ilen(now_g.p[primary_enemy].x - me.x, now_g.p[primary_enemy].y - me.y) < 3800);
                if (!free_kill_near) {
                    going_amp = true;
                    goal_x = cx;
                    goal_y = cy;
                    return;
                }
            }
        }

        if (primary_enemy < 0) {
            i64 best_age = INF_SCORE;
            int hunt_k = -1;
            for (int k = 0; k < o.n; ++k) {
                if (k == seat || !o.p[k].alive || !trk[k].valid) continue;
                const i64 age = o.t - trk[k].seen_t;
                if (age < best_age) { best_age = age; hunt_k = k; }
            }
            if (hunt_k >= 0 && ilen(trk[hunt_k].x - me.x, trk[hunt_k].y - me.y) > 2200) {
                goal_x = trk[hunt_k].x;
                goal_y = trk[hunt_k].y;
            } else {
                goal_x = cx;
                goal_y = cy;
            }
            return;
        }

        const Player& E = now_g.p[primary_enemy];
        const bool e_rewinding = (E.st == S_REWIND && (E.rwx != 0 || E.rwy != 0));
        const i64 tx_e = e_rewinding ? E.rwx : E.x;
        const i64 ty_e = e_rewinding ? E.rwy : E.y;
        const i64 dx = tx_e - me.x, dy = ty_e - me.y;
        const i64 d = ilen(dx, dy);

        i64 pref_dist = (o.n > 2 && alive_enemies >= 2) ? 3400 : 3200;
        if (now_g.overload_safe(me)) pref_dist = 800;
        else if (now_g.boosted(me)) pref_dist = 2200;
        else if (now_g.overload_safe(E)) pref_dist = 5400;
        else if (now_g.boosted(E)) pref_dist = 4200;
        else if (E.st == S_STUN) pref_dist = 1800;
        else if (me.hand == 0 && me.wcd > 20) pref_dist = 4600;
        else if (E.hand == 0 && me.hand > 0) pref_dist = 2100;
        if (o.t > 950 && !now_g.boosted(E)) pref_dist = imax(1800, pref_dist - 400);

        // Safe Kick-Setup Window: ONLY close in when E is genuinely unarmed/stunned (NEVER charge armed enemies!)
        if (me.safe == 0 && !now_g.invuln(primary_enemy) && d < 4000 && !now_g.boosted(E) && !e_rewinding) {
            const int ecx = int(iclamp(cell_index(E.x), 0, nav.nx - 1));
            const int ecy = int(iclamp(cell_index(E.y), 0, nav.ny - 1));
            const bool enemy_near_hazard = (nav.pit_dist[nav.idx(ecx, ecy)] <= 3 || nav.wall_dist[nav.idx(ecx, ecy)] <= 2);
            const bool my_back_safe = (kick_danger_at(now_g, me.x, me.y) < 10000);
            if (enemy_near_hazard && my_back_safe && E.hand == 0 && E.rcd > 5) {
                pref_dist = imin(pref_dist, 1450);
            }
        }

        if (wall_between(M, me.x, me.y, tx_e, ty_e)) {
            goal_x = tx_e;
            goal_y = ty_e;
        } else if (d > pref_dist + 550) {
            goal_x = tx_e;
            goal_y = ty_e;
        } else if (d < pref_dist - 600) {
            const i64 px = -dy, py = dx;
            const i64 s1x = me.x + rdiv((-dx + px * 2) * 1400, imax(1, d * 2236 / 1000));
            const i64 s1y = me.y + rdiv((-dy + py * 2) * 1400, imax(1, d * 2236 / 1000));
            const i64 s2x = me.x + rdiv((-dx - px * 2) * 1400, imax(1, d * 2236 / 1000));
            const i64 s2y = me.y + rdiv((-dy - py * 2) * 1400, imax(1, d * 2236 / 1000));
            const bool ok1 = point_valid_body(gi, M, s1x, s1y, o.t);
            const bool ok2 = point_valid_body(gi, M, s2x, s2y, o.t);
            if (ok1 && !ok2) { goal_x = s1x; goal_y = s1y; }
            else if (ok2 && !ok1) { goal_x = s2x; goal_y = s2y; }
            else if (dist2(s1x, s1y, cx, cy) <= dist2(s2x, s2y, cx, cy)) { goal_x = s1x; goal_y = s1y; }
            else { goal_x = s2x; goal_y = s2y; }
        } else {
            const i64 px = -dy, py = dx;
            const i64 l1x = me.x + rdiv(px * 1400, imax(1, d)), l1y = me.y + rdiv(py * 1400, imax(1, d));
            const i64 l2x = me.x - rdiv(px * 1400, imax(1, d)), l2y = me.y - rdiv(py * 1400, imax(1, d));
            const bool ok1 = point_valid_body(gi, M, l1x, l1y, o.t);
            const bool ok2 = point_valid_body(gi, M, l2x, l2y, o.t);
            if (ok1 && !ok2) { goal_x = l1x; goal_y = l1y; }
            else if (ok2 && !ok1) { goal_x = l2x; goal_y = l2y; }
            else if (dist2(l1x, l1y, cx, cy) <= dist2(l2x, l2y, cx, cy)) { goal_x = l1x; goal_y = l1y; }
            else { goal_x = l2x; goal_y = l2y; }
        }
    }

    i64 eval_move_heuristic(const GameInfo& gi, const Game& now_g, i64 ux, i64 uy,
                            i64 wp_x, i64 wp_y, bool going_amp, int primary_enemy) const {
        const Player& me = now_g.p[seat];
        const Config& cf = gi.cfg;
        const Map& M = *now_g.live;
        const i64 cx = M.width() / 2, cy = M.height() / 2;
        const i64 run_v = now_g.boosted(me) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
        const i64 acc = now_g.boosted(me) ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;

        const bool in_throw = (me.st == S_THROW || me.st == S_THROWN);
        const i64 slow_steps = in_throw ? (me.st == S_THROW ? me.timer + cf.throw_post : me.timer) : 0;

        i64 x = me.x, y = me.y, vx = me.vx, vy = me.vy;
        i64 sc = 0;
        i64 x1 = me.x, y1 = me.y;
        for (int s = 0; s < 4; ++s) {
            const i64 pct = (s < slow_steps) ? cf.throw_move : 100;
            i64 tvx = 0, tvy = 0;
            if (ux || uy) scale_to(ux, uy, rdiv(run_v * pct, 100), tvx, tvy);
            i64 dvx = tvx - vx, dvy = tvy - vy;
            cap_len(dvx, dvy, acc);
            vx += dvx; vy += dvy;
            move_body(M, cf.body_r, x, y, vx, vy);
            if (cell_of_point(cf, M, x, y, now_g.t + s) == C_PIT) {
                return -100000000LL + s * 1000000LL;
            }
            if (s == 0) { x1 = x; y1 = y; }
            if (s == 0 || s == 2) {
                sc -= knife_danger_at(now_g, x, y) * (s == 0 ? 3 : 2);
            }
        }

        // PIT-LIP BODY-PUSH GUARD! Never walk within 200mm of a pit edge near enemies (milder when alone so bridges stay fluid)
        bool enemy_body_near = false;
        for (int k = 0; k < now_g.n; ++k) {
            if (k != seat && now_g.p[k].alive && !now_g.p[k].unknown &&
                ilen(now_g.p[k].x - x1, now_g.p[k].y - y1) < 2200) {
                enemy_body_near = true;
                break;
            }
        }
        if (near_pit_lip(cf, M, x1, y1, now_g.t, 200)) {
            sc -= enemy_body_near ? 95000 : 16000;
        }
        if (near_pit_lip(cf, M, x, y, now_g.t, 200)) {
            sc -= enemy_body_near ? 48000 : 8000;
        }

        i64 max_e_hold = 0;
        if (going_amp && now_g.amp_on) {
            for (int k = 0; k < now_g.n; ++k) {
                if (k != seat && now_g.p[k].alive && !now_g.p[k].unknown && now_g.p[k].hold > max_e_hold) {
                    max_e_hold = now_g.p[k].hold;
                }
            }
        }
        const bool one_enemy_left = (count_alive_enemies(now_g) <= 1);
        const bool urgent_amp_contest = (one_enemy_left && going_amp && now_g.amp_on && max_e_hold >= 5 &&
                                         ilen(cx - me.x, cy - me.y) > cf.amp_r);
        const i64 kd1 = kick_danger_at(now_g, x1, y1);
        const i64 kd4 = kick_danger_at(now_g, x, y);
        // When enemy is about to finish AMP capture, don't let wall-daze fear freeze us outside the circle!
        sc -= urgent_amp_contest ? (kd1 / 2) : kd1;
        sc -= urgent_amp_contest ? (kd4 / 4) : (kd4 / 2);

        const int gx = int(iclamp(cell_index(x), 0, nav.nx - 1));
        const int gy = int(iclamp(cell_index(y), 0, nav.ny - 1));
        const int pd = nav.pit_dist[nav.idx(gx, gy)];
        if (pd <= 1) sc -= 24000;
        else if (pd == 2) sc -= 8000;
        else if (pd == 3) sc -= 2400;

        const i64 edge_margin = imin(imin(x, M.width() - x), imin(y, M.height() - y));
        if (edge_margin < 3000) {
            bool being_herded = false;
            const i64 my_cd = dist2(x, y, cx, cy);
            for (int k = 0; k < now_g.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                if (ilen(now_g.p[k].x - x, now_g.p[k].y - y) < 5800 &&
                    dist2(now_g.p[k].x, now_g.p[k].y, cx, cy) < my_cd) {
                    being_herded = true;
                    break;
                }
            }
            sc -= (3000 - edge_margin) * (being_herded ? 26 : 8);
        }

        const i64 d0 = ilen(wp_x - me.x, wp_y - me.y);
        const i64 d1 = ilen(wp_x - x, wp_y - y);
        sc += (d0 - d1) * (going_amp ? (urgent_amp_contest ? 42 : 26) : 11);

        if (going_amp && now_g.amp_on) {
            const i64 da = ilen(cx - x, cy - y);
            const i64 hold_bonus = 70000 + me.hold * 6000 + (max_e_hold >= 5 ? 65000 + max_e_hold * 6500 : 0);
            if (da <= cf.amp_r - 90) sc += hold_bonus;
            else if (da <= cf.amp_r) sc += hold_bonus * 3 / 4;
            const i64 da1 = ilen(cx - x1, cy - y1);
            if (me.hold > 0 && da1 > cf.amp_r) sc -= 55000 + me.hold * 5000;
        } else if (going_amp && now_g.amp_next >= 0 && now_g.amp_next - now_g.t <= 25) {
            // Claim center BEFORE AMP spawns at t=200 so we hold first!
            const i64 da = ilen(cx - x, cy - y);
            if (da <= cf.amp_r - 90) sc += 36000;
            else if (da <= cf.amp_r + 300) sc += 18000;
        }

        // 1. MASTER P_steer RECALL CURVE-STEERING!
        for (int i = 0; i < now_g.K(); ++i) {
            const Knife& D = now_g.kn[seat][i];
            if (D.st != KN_BACK && !(D.prime > 0 && D.prime <= 5)) continue;
            for (int k = 0; k < now_g.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown || now_g.invuln(k)) continue;
                const Player& E = now_g.p[k];
                const i64 dk_e0 = ilen(E.x - D.x, E.y - D.y);
                const i64 t_hit = iclamp(dk_e0 / imax(1, cf.recall_v), 1, 7);
                const i64 ex = E.x + E.vx * imin(t_hit, 4), ey = E.y + E.vy * imin(t_hit, 4);
                if (wall_between(M, D.x, D.y, ex, ey)) continue;
                const i64 dk_e = ilen(ex - D.x, ey - D.y);
                const i64 dk_m0 = ilen(me.x - D.x, me.y - D.y);
                const i64 dk_m = ilen(x - D.x, y - D.y);
                if (dk_e > 200 && dk_m0 > dk_e - 300) {
                    const i64 rad = imax(dk_m0, dk_e + 1600);
                    const i64 psx = D.x + rdiv((ex - D.x) * rad, dk_e);
                    const i64 psy = D.y + rdiv((ey - D.y) * rad, dk_e);
                    const i64 ps_d0 = ilen(psx - me.x, psy - me.y);
                    const i64 ps_d1 = ilen(psx - x, psy - y);
                    const i64 d_line = isqrt(dist_pt_seg_sq(ex, ey, D.x, D.y, x, y));
                    if (d_line < 3400) {
                        const i64 mult = (D.st == KN_BACK) ? 50 : 28;
                        sc += (ps_d0 - ps_d1) * mult;
                        sc += (3400 - d_line) * (D.st == KN_BACK ? 26 : 13);
                    }
                    if (D.st == KN_BACK && dk_m < cf.catch_r + 450 && dk_e > 400) {
                        sc -= 32000;
                    }
                }
            }
        }

        // 2. Active Rewind-Sweep Setup Positioning (align E onto knife -> me AND knife -> actual rewind curve!)
        if (me.wcd <= 12) {
            i64 txs[3] = {x, 0, 0}, tys[3] = {y, 0, 0};
            int nt = 1;
            if (me.hn > 1) {
                txs[1] = me.hx[me.hn / 2]; tys[1] = me.hy[me.hn / 2];
                txs[2] = me.hx[0]; tys[2] = me.hy[0];
                nt = 3;
            }
            for (int i = 0; i < now_g.K(); ++i) {
                const Knife& D = now_g.kn[seat][i];
                if (D.st != KN_GROUND && D.st != KN_OUT && D.st != KN_BACK) continue;
                i64 kx = D.x, ky = D.y;
                if (D.st == KN_OUT) {
                    const i64 step2 = imin(D.left, cf.knife_v * 2);
                    kx += rdiv(D.vx * step2, UNIT);
                    ky += rdiv(D.vy * step2, UNIT);
                }
                for (int k = 0; k < now_g.n; ++k) {
                    if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                    const Player& E = now_g.p[k];
                    const i64 dk_e = ilen(E.x - kx, E.y - ky);
                    if (dk_e > 7400 || dk_e < 300) continue;
                    if (wall_between(M, kx, ky, E.x, E.y)) continue;
                    i64 best_al = 0;
                    for (int ti = 0; ti < nt; ++ti) {
                        const i64 d_line = isqrt(dist_pt_seg_sq(E.x, E.y, kx, ky, txs[ti], tys[ti]));
                        const i64 dk_m = ilen(txs[ti] - kx, tys[ti] - ky);
                        if (dk_m > dk_e + 120 && d_line < 2400) {
                            const i64 close_w = (dk_e <= 5400) ? (me.wcd <= 2 ? 26 : 16) : (me.wcd <= 2 ? 16 : 10);
                            const i64 w = (ti == 0 ? close_w : 11);
                            const i64 al = (2400 - d_line) * w;
                            if (al > best_al) best_al = al;
                        }
                    }
                    sc += best_al;
                }
            }
        }

        // 3. FFA Anti-Sandwich penalty
        if (now_g.n > 2) {
            i64 exs[MAXP], eys[MAXP];
            int ne = 0;
            for (int k = 0; k < now_g.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                if (ilen(now_g.p[k].x - x, now_g.p[k].y - y) < 8800) {
                    exs[ne] = now_g.p[k].x - x;
                    eys[ne] = now_g.p[k].y - y;
                    ++ne;
                }
            }
            for (int a = 0; a < ne; ++a) {
                const i64 la = imax(1, ilen(exs[a], eys[a]));
                for (int b = a + 1; b < ne; ++b) {
                    const i64 lb = imax(1, ilen(exs[b], eys[b]));
                    const i64 cos1000 = (exs[a] * exs[b] + eys[a] * eys[b]) * 1000 / (la * lb);
                    if (cos1000 < -200) {
                        sc -= (-200 - cos1000) * 18;
                    }
                }
            }
        }

        if ((ux || uy) && !in_throw && ilen(x - me.x, y - me.y) < run_v * 2) {
            sc -= 3500;
        }
        if (ux == 0 && uy == 0 && !(going_amp && now_g.amp_on && ilen(cx - me.x, cy - me.y) <= cf.amp_r)) {
            sc -= 16000;  // Anti-freeze: NEVER sit motionless with 0 momentum unless holding active AMP!
        }
        (void)primary_enemy;
        return sc;
    }

    Action sanitize(Action a, const Config& cf) const {
        a.mx = iclamp(a.mx, -1000000, 1000000);
        a.my = iclamp(a.my, -1000000, 1000000);
        a.ax = iclamp(a.ax, -1000000, 1000000);
        a.ay = iclamp(a.ay, -1000000, 1000000);
        a.act = iclamp(a.act, 0, 3);
        a.skill = iclamp(a.skill, 0, 2);
        a.arg = iclamp(a.arg, 0, imax(0, cf.knives - 1));
        a.msg = 0;
        return a;
    }

    Action decide(const Obs& o) {
        sim_steps_used = 0;
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Player& me = o.me();
        Action final_act;

        if (!me.alive) return final_act;

        update_tracks(gi, o);
        Game now_g = build_now_game(gi, o);
        const Map& M = *now_g.live;
        nav.rebuild(gi, o, M);

        if (me.st == S_REWIND) {
            save_snap(o, final_act);
            return final_act;
        }

        // 1. In S_STUN: check pit-fall / knife-kill / lethal wall-daze -> burn SK_REWIND!
        if (me.st == S_STUN) {
            if (me.wcd == 0) {
                Action nop;
                RolloutRes stay = eval_rollout(now_g, nop, 0, 0, int(me.timer) + 2, false);
                bool lethal_daze = (me.vx == 0 && me.vy == 0 && me.timer >= 7);
                if (lethal_daze) {
                    bool enemy_threat = false;
                    for (int k = 0; k < now_g.n; ++k) {
                        if (k != seat && now_g.p[k].alive && !now_g.p[k].unknown &&
                            ilen(now_g.p[k].x - me.x, now_g.p[k].y - me.y) < 6200 &&
                            !wall_between(M, me.x, me.y, now_g.p[k].x, now_g.p[k].y)) {
                            enemy_threat = true;
                        }
                    }
                    lethal_daze = enemy_threat;
                }
                if (!stay.alive || stay.fell_pit || lethal_daze) {
                    Action rw;
                    rw.skill = SK_REWIND;
                    RolloutRes rres = eval_rollout(now_g, rw, 0, 0, int(cf.rewind_dur) + 2, false);
                    if (rres.alive) {
                        final_act = sanitize(rw, cf);
                        save_snap(o, final_act);
                        return final_act;
                    }
                }
            }
            save_snap(o, final_act);
            return final_act;
        }

        // 2. DASH-KICK mid-dash!
        if (cf.dash_kick && me.st == S_DASH && now_g.dash_moving(me) && me.safe == 0) {
            KickPlan dk = eval_kick_opportunities(now_g, 0, 0);
            if (dk.valid && dk.score >= 28000) {
                final_act = sanitize(dk.act, cf);
                save_snap(o, final_act);
                return final_act;
            }
        }

        // 3. Instant lethal offensive REWIND-SWEEP!
        if (try_offensive_rewind(now_g, final_act)) {
            final_act = sanitize(final_act, cf);
            save_snap(o, final_act);
            return final_act;
        }

        // 4. Strategic goal & BFS waypoint
        i64 goal_x = M.width() / 2, goal_y = M.height() / 2;
        int primary_enemy = -1;
        bool going_amp = false;
        pick_goal(gi, o, now_g, goal_x, goal_y, primary_enemy, going_amp);

        i64 wp_x = goal_x, wp_y = goal_y;
        if (going_amp && wall_between(M, me.x, me.y, goal_x, goal_y)) {
            nav.waypoint_from(nav.amp_next, me.x, me.y, goal_x, goal_y, wp_x, wp_y);
        } else if (wall_between(M, me.x, me.y, goal_x, goal_y) ||
                   cell_of_point(cf, M, (me.x + goal_x) / 2, (me.y + goal_y) / 2, o.t) == C_PIT) {
            const int tcell = nav.nearest_walkable_cell(goal_x, goal_y);
            if (tcell >= 0) {
                if (tcell != cached_tgt_cell || nav.whp_sig != cached_whp_sig) {
                    nav.compute_bfs_from(goal_x, goal_y, tgt_dist, tgt_nxt);
                    cached_tgt_cell = tcell;
                    cached_whp_sig = nav.whp_sig;
                }
                nav.waypoint_from(tgt_nxt, me.x, me.y, goal_x, goal_y, wp_x, wp_y);
            }
        }

        // 5. Rank 17 movement candidates
        struct MoveCand {
            i64 mx, my;
            i64 heur;
        };
        std::array<MoveCand, 17> mcands;
        for (int i = 0; i < 16; ++i) {
            mcands[i] = {DIR16_X[i], DIR16_Y[i],
                         eval_move_heuristic(gi, now_g, DIR16_X[i], DIR16_Y[i], wp_x, wp_y, going_amp, primary_enemy)};
        }
        mcands[16] = {0, 0, eval_move_heuristic(gi, now_g, 0, 0, wp_x, wp_y, going_amp, primary_enemy)};
        std::sort(mcands.begin(), mcands.end(), [](const MoveCand& a, const MoveCand& b) { return a.heur > b.heur; });

        const bool urgent = has_urgent_threat(now_g);
        const bool steering_recall = has_active_returning_knife(now_g);
        i64 best_mx = mcands[0].mx, best_my = mcands[0].my;
        bool found_safe_walk = false;

        // 6. Exact rollout verification (extended 11-step horizon when curve-steering a KN_BACK knife!)
        i64 max_e_hold_now = 0;
        if (now_g.amp_on) {
            for (int k = 0; k < now_g.n; ++k) {
                if (k != seat && now_g.p[k].alive && !now_g.p[k].unknown && now_g.p[k].hold > max_e_hold_now) {
                    max_e_hold_now = now_g.p[k].hold;
                }
            }
        }
        const bool urgent_amp_push = (count_alive_enemies(now_g) <= 1 && going_amp && now_g.amp_on && max_e_hold_now >= 4 &&
                                      ilen(M.width() / 2 - me.x, M.height() / 2 - me.y) > cf.amp_r);

        if (urgent || steering_recall) {
            i64 best_roll_sc = -INF_SCORE;
            const int check_n = urgent ? 9 : 7;
            const int roll_h = steering_recall ? 11 : 8;
            for (int i = 0; i < check_n; ++i) {
                Action mv;
                mv.mx = mcands[i].mx;
                mv.my = mcands[i].my;
                RolloutRes rr = eval_rollout(now_g, mv, mv.mx, mv.my, roll_h, urgent, true);
                i64 sc = mcands[i].heur;
                if (!rr.alive) {
                    sc = -50000000LL + rr.death_step * 5000000LL;
                } else {
                    found_safe_walk = true;
                    sc += imin(rr.min_knife_clear, 900) * 18;
                    if (rr.got_stunned) {
                        // Distinguish imminent real kick (stun_step<=3) from far-future straight-line rollout kick (stun_step>=4)!
                        if (rr.stun_step <= 3) {
                            sc -= urgent_amp_push ? 42000 : (me.wcd > 6 ? 240000 : 85000);
                        } else {
                            sc -= urgent_amp_push ? 10000 : 28000;
                        }
                    }
                    sc += rr.score_gained * 150000;
                    if (steering_recall && rr.min_my_back_to_enemy < 3200) {
                        sc += (3200 - rr.min_my_back_to_enemy) * 48;
                    }
                    if (i < 6 && enemy_can_instant_sweep_kill(now_g, mv, mv.mx, mv.my, 4)) {
                        sc -= 480000;
                    }
                }
                if (sc > best_roll_sc) {
                    best_roll_sc = sc;
                    best_mx = mv.mx;
                    best_my = mv.my;
                }
            }

            if (!found_safe_walk) {
                if (me.st == S_FREE && me.cd == 0) {
                    i64 best_dash_sc = -INF_SCORE;
                    Action best_dash;
                    bool dash_saves = false;
                    for (int i = 0; i < 16; ++i) {
                        Action da;
                        da.act = A_DASH;
                        da.ax = DIR16_X[i];
                        da.ay = DIR16_Y[i];
                        RolloutRes rr = eval_rollout(now_g, da, da.ax, da.ay, 9, false);
                        if (rr.alive) {
                            const i64 sc = imin(rr.min_knife_clear, 1000) * 20 - knife_danger_at(now_g, rr.end_x, rr.end_y);
                            if (sc > best_dash_sc) {
                                best_dash_sc = sc;
                                best_dash = da;
                                dash_saves = true;
                            }
                        }
                    }
                    if (dash_saves) {
                        final_act = sanitize(best_dash, cf);
                        save_snap(o, final_act);
                        return final_act;
                    }
                }
                if (me.wcd == 0) {
                    Action rw;
                    rw.skill = SK_REWIND;
                    RolloutRes rr = eval_rollout(now_g, rw, 0, 0, int(cf.rewind_dur) + 2, false);
                    if (rr.alive) {
                        final_act = sanitize(rw, cf);
                        save_snap(o, final_act);
                        return final_act;
                    }
                }
            }
        } else {
            found_safe_walk = true;
        }

        final_act.mx = best_mx;
        final_act.my = best_my;

        // 7. If not in S_FREE, NEVER die with wcd == 0!
        if (me.st != S_FREE) {
            if (urgent && me.wcd == 0) {
                const int look_h = int(imin(8, me.timer + 4));
                RolloutRes rr = eval_rollout(now_g, final_act, best_mx, best_my, look_h, false);
                const bool immobile = (me.st == S_KICK || me.st == S_KICKED || me.st == S_DASH);
                if (!rr.alive && (rr.death_step <= 3 || (immobile && rr.death_step <= me.timer + 1))) {
                    Action rw;
                    rw.skill = SK_REWIND;
                    RolloutRes rrw = eval_rollout(now_g, rw, 0, 0, int(cf.rewind_dur) + 2, false);
                    if (rrw.alive) final_act = rw;
                }
            }
            final_act = sanitize(final_act, cf);
            save_snap(o, final_act);
            return final_act;
        }

        // 8. Offense: Kick vs Throw
        KickPlan kp = eval_kick_opportunities(now_g, best_mx, best_my);
        ThrowPlan tp = eval_throw_opportunities(now_g, best_mx, best_my, urgent);

        bool acted = false;
        if (kp.valid && (!tp.valid || kp.score >= tp.score)) {
            final_act = kp.act;
            acted = true;
        } else if (tp.valid) {
            Action cand = final_act;
            cand.act = A_THROW;
            cand.ax = tp.ax;
            cand.ay = tp.ay;
            bool safe_to_throw = true;
            if (urgent) {
                RolloutRes rr = eval_rollout(now_g, cand, best_mx, best_my, 7, true);
                if (!rr.alive || rr.got_stunned) safe_to_throw = false;
                if (safe_to_throw && enemy_can_instant_sweep_kill(now_g, cand, best_mx, best_my, 5)) {
                    safe_to_throw = false;
                }
            } else {
                // Even when not "urgent", NEVER enter half-speed S_THROW if an enemy has a 5-step sweep laser on us!
                if (enemy_can_instant_sweep_kill(now_g, cand, best_mx, best_my, 5)) {
                    safe_to_throw = false;
                }
            }
            if (safe_to_throw) {
                final_act = cand;
                acted = true;
            }
        }

        // 9a. SURGICAL RECALL WHIP-DASH! NEVER abandon AMP or dash into an armed enemy's snipe!
        const bool in_amp_contest = going_amp && (o.amp_on == 1 || (o.amp_next >= 0 && o.amp_next - o.t <= 22));
        if (!acted && !in_amp_contest && steering_recall && me.cd == 0 && me.safe == 0) {
            int armed_cnt = 0;
            int armed_who = -1;
            for (int k = 0; k < now_g.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                const Player& O = now_g.p[k];
                if (O.st == S_STUN && O.timer >= 8) continue;
                if (O.hand > 0 && O.tcd <= 7 && ilen(O.x - me.x, O.y - me.y) < cf.range + 1500) {
                    ++armed_cnt;
                    armed_who = k;
                }
            }
            if (armed_cnt <= 1) {
                for (int i = 0; i < now_g.K() && !acted; ++i) {
                    const Knife& D = now_g.kn[seat][i];
                    if (D.st != KN_BACK) continue;
                    const i64 d_me = ilen(me.x - D.x, me.y - D.y);
                    if (d_me < 1900) continue;
                    for (int k = 0; k < now_g.n && !acted; ++k) {
                        if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown || now_g.invuln(k)) continue;
                        if (armed_cnt == 1 && k != armed_who) continue;
                        const Player& E = now_g.p[k];
                        // If target is armed and FREE, require worst-case dodge proof in 1v1 (or when facing us in FFA!)
                        const i64 efx = Game::icos_face(E.face), efy = Game::isin_face(E.face);
                        const i64 d_e_me = imax(1, ilen(me.x - E.x, me.y - E.y));
                        const bool e_distracted = (count_alive_enemies(now_g) >= 2) &&
                                                  ((efx * (me.x - E.x) + efy * (me.y - E.y)) < -100 * d_e_me);
                        const bool need_dodge_proof = (armed_cnt == 1 && E.st == S_FREE && !e_distracted);
                        const i64 dk_e = ilen(E.x - D.x, E.y - D.y);
                        if (dk_e > d_me + 400 || dk_e > 7000 || dk_e < 400) continue;
                        const i64 d_line = isqrt(dist_pt_seg_sq(E.x, E.y, D.x, D.y, me.x, me.y));
                        if (d_line > 2600 || d_line < 220) continue;
                        i64 ux, uy;
                        if (!scale_to(me.x - D.x, me.y - D.y, 1000, ux, uy)) continue;
                        const i64 px = -uy, py = ux;
                        const i64 side = ((E.x - D.x) * px + (E.y - D.y) * py >= 0) ? 1 : -1;
                        const i64 dxs[2] = {px * side, px * side + ux * 600 / 1000};
                        const i64 dys[2] = {py * side, py * side + uy * 600 / 1000};
                        for (int di = 0; di < 2; ++di) {
                            Action da = final_act;
                            da.act = A_DASH;
                            da.ax = dxs[di];
                            da.ay = dys[di];
                            RolloutRes rr = eval_rollout(now_g, da, best_mx, best_my, 9, false);
                            if (rr.alive && !rr.fell_pit && !rr.got_stunned && rr.kills_gained >= 1 &&
                                !near_pit_lip(cf, M, rr.end_x, rr.end_y, now_g.t, 200) &&
                                knife_danger_at(now_g, rr.end_x, rr.end_y) < 30000 &&
                                kick_danger_at(now_g, rr.end_x, rr.end_y) < 12000 &&
                                !enemy_can_instant_sweep_kill(now_g, da, best_mx, best_my, 4)) {
                                if (need_dodge_proof) {
                                    // Verify kill STILL lands even if armed E dodges perpendicular at s >= 3!
                                    Game gd = now_g;
                                    const i64 init_k = gd.p[seat].kills;
                                    bool still_kills = false;
                                    for (int s = 0; s < 8; ++s) {
                                        Action acts[MAXP];
                                        if (s == 0) {
                                            acts[seat] = da;
                                            fill_enemy_rollout_acts(gd, acts, false);
                                        } else if (s <= int(cf.delay)) {
                                            acts[seat].mx = best_mx; acts[seat].my = best_my;
                                            fill_enemy_rollout_acts(gd, acts, false);
                                        } else {
                                            acts[seat].mx = best_mx; acts[seat].my = best_my;
                                            if (gd.p[k].alive && gd.p[k].st == S_FREE && gd.kn[seat][i].st == KN_BACK) {
                                                const i64 kvx = gd.p[seat].x - gd.kn[seat][i].x;
                                                const i64 kvy = gd.p[seat].y - gd.kn[seat][i].y;
                                                const i64 kdx = gd.p[k].x - gd.kn[seat][i].x;
                                                const i64 kdy = gd.p[k].y - gd.kn[seat][i].y;
                                                i64 dpx = -kvy, dpy = kvx;
                                                if (kvx * kdy - kvy * kdx < 0) { dpx = -dpx; dpy = -dpy; }
                                                i64 dux, duy;
                                                if (scale_to(dpx, dpy, 1000, dux, duy)) { acts[k].mx = dux; acts[k].my = duy; }
                                            }
                                        }
                                        if (!step_sim(gd, acts) || !gd.p[seat].alive) break;
                                        if (gd.p[seat].kills > init_k) { still_kills = true; break; }
                                    }
                                    if (!still_kills) continue;
                                }
                                final_act = da;
                                acted = true;
                                break;
                            }
                        }
                    }
                }
            }
        }

        // 9b. Safe Proactive Dash & Dash-Kick Initiation ONLY when NO armed enemy can snipe our dash!
        if (!acted && me.cd == 0 && me.safe == 0 && primary_enemy >= 0) {
            const Player& E = now_g.p[primary_enemy];
            const i64 dx = E.x - me.x, dy = E.y - me.y;
            const i64 d = ilen(dx, dy);

            bool any_enemy_armed_nearby = false;
            for (int k = 0; k < now_g.n; ++k) {
                if (k == seat || !now_g.p[k].alive || now_g.p[k].unknown) continue;
                const Player& O = now_g.p[k];
                if (O.st == S_STUN && O.timer >= 8) continue;
                if (O.hand > 0 && O.tcd <= 7 && ilen(O.x - me.x, O.y - me.y) < cf.range + 1500) {
                    any_enemy_armed_nearby = true;
                    break;
                }
            }

            const i64 cx = M.width() / 2, cy = M.height() / 2;
            const i64 d_amp = ilen(cx - me.x, cy - me.y);
            const bool amp_rush_dash = (urgent_amp_push && !any_enemy_armed_nearby && max_e_hold_now >= 6 &&
                                        d_amp > cf.amp_r + 300 && d_amp < 4800 &&
                                        !wall_between(M, me.x, me.y, cx, cy));

            const bool safe_off_dash =
                (now_g.overload_safe(me) && me.amp > cf.amp_dur - cf.amp_safe + 9 && d > 2000 && d < 5200) ||
                (!urgent && !any_enemy_armed_nearby && E.st == S_STUN && E.timer >= 9 && d > 2000 && d < 4600) ||
                (!urgent && !any_enemy_armed_nearby && E.hand == 0 && me.hand > 0 && d > 2600 && d < 4800) ||
                amp_rush_dash;

            if (safe_off_dash && (amp_rush_dash || !wall_between(M, me.x, me.y, E.x, E.y))) {
                Action da = final_act;
                da.act = A_DASH;
                da.ax = amp_rush_dash ? (cx - me.x) : dx;
                da.ay = amp_rush_dash ? (cy - me.y) : dy;
                RolloutRes rr = eval_rollout(now_g, da, best_mx, best_my, 9, false);
                if (rr.alive && !rr.fell_pit && !rr.got_stunned &&
                    !near_pit_lip(cf, M, rr.end_x, rr.end_y, now_g.t, 200) &&
                    knife_danger_at(now_g, rr.end_x, rr.end_y) < 28000 &&
                    (amp_rush_dash || kick_danger_at(now_g, rr.end_x, rr.end_y) < 12000) &&
                    !enemy_can_instant_sweep_kill(now_g, da, best_mx, best_my, 4)) {
                    final_act = da;
                    acted = true;
                }
            }
        }

        // 10. Choose SK_RECALL
        choose_recall(now_g, final_act);

        final_act = sanitize(final_act, cf);
        save_snap(o, final_act);
        return final_act;
    }

    void save_snap(const Obs& o, const Action& a) {
        SelfSnap& s = hist[o.t & 7];
        s.t = o.t;
        s.me = o.me();
        for (int i = 0; i < MAXK; ++i) s.kn[i] = o.kn[seat][i];
        s.act = a;
        s.nobj = o.nobj;
        for (int i = 0; i < o.nobj; ++i) s.whp[i] = o.whp[i];
    }
};

}  // namespace

NINJA_MAIN(Bot)
