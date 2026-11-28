#include "ninja.hpp"
#include <algorithm>
#include <array>
#include <deque>
#include <limits>
#include <vector>

using namespace ninja;

namespace {

constexpr int DIRS16 = 16;
constexpr i64 DIR16_X[16] = {
    1000, 924, 707, 383, 0, -383, -707, -924,
    -1000, -924, -707, -383, 0, 383, 707, 924
};
constexpr i64 DIR16_Y[16] = {
    0, 383, 707, 924, 1000, 924, 707, 383,
    0, -383, -707, -924, -1000, -924, -707, -383
};

inline i64 sqr(i64 x) { return x * x; }
inline i64 dist2(i64 x0, i64 y0, i64 x1, i64 y1) { return sqr(x1 - x0) + sqr(y1 - y0); }

inline i64 seg_origin_dist(i64 ax, i64 ay, i64 bx, i64 by) {
    const i64 dx = bx - ax, dy = by - ay;
    const i64 dd = dx * dx + dy * dy;
    if (dd == 0) return ilen(ax, ay);
    const i64 tnum = -(ax * dx + ay * dy);
    if (tnum <= 0) return ilen(ax, ay);
    if (tnum >= dd) return ilen(bx, by);
    const i64 cr = iabs(ax * dy - ay * dx);
    return cr / imax(1LL, isqrt(dd));
}

inline void rot_vec(i64 vx, i64 vy, i64 cos_m, i64 sin_m, i64& ox, i64& oy) {
    ox = rdiv(vx * cos_m - vy * sin_m, 1000);
    oy = rdiv(vx * sin_m + vy * cos_m, 1000);
}

// 精确模拟 A_THROW 起手 5 步半速移动后飞刀真实生成的圆心坐标 (rel_x, rel_y)，消除 ~625mm 横移视差
inline void exact_throw_release_pos(const Config& cf, const Map& M, const Player& ME, i64 mx, i64 my, i64& rel_x, i64& rel_y) {
    rel_x = ME.x;
    rel_y = ME.y;
    i64 vx = ME.vx, vy = ME.vy;
    const bool boost = ME.amp > 0;
    const i64 run_v = boost ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
    const i64 max_acc = boost ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;
    i64 tvx = 0, tvy = 0;
    if (mx != 0 || my != 0) {
        const i64 L = ilen(mx, my);
        const i64 sp = rdiv(run_v * cf.throw_move * imin(L, 1000LL), 100 * 1000);
        scale_to(mx, my, sp, tvx, tvy);
    }
    for (i64 s = 0; s < cf.throw_pre; ++s) {
        i64 dvx = tvx - vx, dvy = tvy - vy;
        cap_len(dvx, dvy, max_acc);
        vx += dvx;
        vy += dvy;
        move_body(M, cf.body_r, rel_x, rel_y, vx, vy);
    }
}

struct TacticalMap {
    const Map* src_map = nullptr;
    i64 step_mm = 250;
    int gnx = 0, gny = 0;
    std::vector<unsigned char> passable;
    std::vector<unsigned char> safe_walk;
    std::vector<unsigned char> is_grass;
    std::vector<int> pit_steps;
    std::vector<int> wall_steps;
    std::vector<int> nav_dist;

    int idx(int gx, int gy) const { return gy * gnx + gx; }
    bool in_grid(int gx, int gy) const { return gx >= 0 && gy >= 0 && gx < gnx && gy < gny; }
    int to_gx(i64 x) const { return int(iclamp(rdiv(x, step_mm), 0, gnx - 1)); }
    int to_gy(i64 y) const { return int(iclamp(rdiv(y, step_mm), 0, gny - 1)); }

    bool is_safe_pt(i64 x, i64 y) const {
        return safe_walk[idx(to_gx(x), to_gy(y))] != 0;
    }

    void rebuild_if_needed(const GameInfo& gi) {
        const Map& M = gi.M();
        if (src_map == &M) return;
        src_map = &M;
        const Config& cf = gi.cfg;
        step_mm = imax(100LL, CELL / 2);
        gnx = int(M.width() / step_mm) + 1;
        gny = int(M.height() / step_mm) + 1;
        const int total = gnx * gny;
        passable.assign(total, 0);
        safe_walk.assign(total, 0);
        is_grass.assign(total, 0);
        pit_steps.assign(total, 999);
        wall_steps.assign(total, 999);
        nav_dist.assign(total, -1);

        std::vector<int> q_pit, q_wall;
        q_pit.reserve(total);
        q_wall.reserve(total);

        const i64 margin = imin(210LL, cf.body_r * 55 / 100);
        for (int gy = 0; gy < gny; ++gy) {
            for (int gx = 0; gx < gnx; ++gx) {
                const i64 x = i64(gx) * step_mm;
                const i64 y = i64(gy) * step_mm;
                const int id = idx(gx, gy);
                const int ct = cell_of_point(cf, M, x, y, 0);
                const bool hit_w = circle_hits_wall(M, cf.body_r, x, y);
                if (ct == C_PIT || x <= 0 || y <= 0 || x >= M.width() || y >= M.height()) {
                    pit_steps[id] = 0;
                    q_pit.push_back(id);
                }
                if (hit_w || ct == C_WALL) {
                    wall_steps[id] = 0;
                    q_wall.push_back(id);
                }
                if (ct != C_PIT && !hit_w && x > cf.body_r / 2 && y > cf.body_r / 2 &&
                    x < M.width() - cf.body_r / 2 && y < M.height() - cf.body_r / 2) {
                    passable[id] = 1;
                    if (ct == C_GRASS) is_grass[id] = 1;
                    const bool near_pit =
                        cell_of_point(cf, M, x - margin, y, 0) == C_PIT ||
                        cell_of_point(cf, M, x + margin, y, 0) == C_PIT ||
                        cell_of_point(cf, M, x, y - margin, 0) == C_PIT ||
                        cell_of_point(cf, M, x, y + margin, 0) == C_PIT ||
                        cell_of_point(cf, M, x - margin, y - margin, 0) == C_PIT ||
                        cell_of_point(cf, M, x + margin, y - margin, 0) == C_PIT ||
                        cell_of_point(cf, M, x - margin, y + margin, 0) == C_PIT ||
                        cell_of_point(cf, M, x + margin, y + margin, 0) == C_PIT;
                    if (!near_pit && !circle_hits_wall(M, cf.body_r + 15, x, y)) {
                        safe_walk[id] = 1;
                    }
                }
            }
        }

        auto bfs4 = [&](std::vector<int>& dist, std::vector<int>& q) {
            size_t head = 0;
            const int dx4[4] = {1, -1, 0, 0};
            const int dy4[4] = {0, 0, 1, -1};
            while (head < q.size()) {
                const int cur = q[head++];
                const int cx = cur % gnx, cy = cur / gnx;
                const int nd = dist[cur] + 1;
                for (int d = 0; d < 4; ++d) {
                    const int nx = cx + dx4[d], ny = cy + dy4[d];
                    if (!in_grid(nx, ny)) continue;
                    const int nid = idx(nx, ny);
                    if (dist[nid] > nd) {
                        dist[nid] = nd;
                        q.push_back(nid);
                    }
                }
            }
        };
        bfs4(pit_steps, q_pit);
        bfs4(wall_steps, q_wall);
    }

    int pit_dist_mm(i64 x, i64 y) const {
        return pit_steps[idx(to_gx(x), to_gy(y))] * int(step_mm);
    }
    int wall_dist_mm(i64 x, i64 y) const {
        return wall_steps[idx(to_gx(x), to_gy(y))] * int(step_mm);
    }

    void compute_nav_from(i64 tx, i64 ty) {
        const int total = gnx * gny;
        nav_dist.assign(total, -1);
        int sgx = to_gx(tx), sgy = to_gy(ty);
        if (!safe_walk[idx(sgx, sgy)]) {
            int best_d = 1000000000, bgx = sgx, bgy = sgy;
            for (int r = 1; r <= 12; ++r) {
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        const int nx = sgx + dx, ny = sgy + dy;
                        if (in_grid(nx, ny) && safe_walk[idx(nx, ny)]) {
                            const int d2 = dx * dx + dy * dy;
                            if (d2 < best_d) { best_d = d2; bgx = nx; bgy = ny; }
                        }
                    }
                }
                if (best_d < 1000000000) break;
            }
            sgx = bgx; sgy = bgy;
        }

        std::vector<int> q;
        q.reserve(total);
        const int sid = idx(sgx, sgy);
        nav_dist[sid] = 0;
        q.push_back(sid);
        size_t head = 0;
        const int dx8[8] = {1, -1, 0, 0, 1, 1, -1, -1};
        const int dy8[8] = {0, 0, 1, -1, 1, -1, 1, -1};
        while (head < q.size()) {
            const int cur = q[head++];
            const int cx = cur % gnx, cy = cur / gnx;
            const int nd = nav_dist[cur] + 1;
            for (int d = 0; d < 8; ++d) {
                const int nx = cx + dx8[d], ny = cy + dy8[d];
                if (!in_grid(nx, ny)) continue;
                const int nid = idx(nx, ny);
                if (nav_dist[nid] >= 0 || !safe_walk[nid]) continue;
                if (dx8[d] && dy8[d]) {
                    if (!safe_walk[idx(cx + dx8[d], cy)] || !safe_walk[idx(cx, cy + dy8[d])]) continue;
                }
                nav_dist[nid] = nd;
                q.push_back(nid);
            }
        }
    }

    bool best_step_dir(i64 x, i64 y, i64& out_mx, i64& out_my) const {
        const int gx = to_gx(x), gy = to_gy(y);
        int best_v = nav_dist[idx(gx, gy)];
        if (best_v < 0) best_v = 1000000;
        if (best_v == 0) return false;
        int bgx = gx, bgy = gy;
        for (int dy = -2; dy <= 2; ++dy) {
            for (int dx = -2; dx <= 2; ++dx) {
                if (!dx && !dy) continue;
                const int nx = gx + dx, ny = gy + dy;
                if (!in_grid(nx, ny)) continue;
                const int v = nav_dist[idx(nx, ny)];
                if (v >= 0 && v < best_v && safe_walk[idx(nx, ny)]) {
                    best_v = v;
                    bgx = nx;
                    bgy = ny;
                }
            }
        }
        if (bgx == gx && bgy == gy) return false;
        return scale_to(i64(bgx) * step_mm - x, i64(bgy) * step_mm - y, UNIT, out_mx, out_my);
    }
};

struct SelfSnap {
    i64 t = -1;
    Player p;
    Knife kn[MAXK];
    Action act;
    i64 whp[MAXOBJ] = {};
    i64 amp_on = 0, amp_next = -1;
};

struct OppTracker {
    bool initialized = false;
    bool ever_seen = false;
    i64 last_seen_tt = -100;
    i64 est_x = 0, est_y = 0;
    i64 est_vx = 0, est_vy = 0;
    i64 avg_vx = 0, avg_vy = 0;
    i64 est_cd = 0, est_tcd = 0, est_rcd = 0, est_wcd = 100;
    i64 est_amp = 0, est_expose = 0;
    i64 est_kicked_by = -1;
    i64 prev_st = S_FREE;
    Knife prev_kn[MAXK];
    std::deque<std::pair<i64, i64>> pos_hist;
};

struct WorldTracker {
    static constexpr int HIST_CAP = 16;
    SelfSnap self_hist[HIST_CAP];
    OppTracker opp[MAXP];
    i64 my_last_kick_fire_t = -100;
    i64 my_last_kick_x = 0, my_last_kick_y = 0;
    int orbit_sign = 1;
    i64 last_orbit_flip_t = 0;

    const SelfSnap* get_self(i64 t) const {
        for (int i = 0; i < HIST_CAP; ++i)
            if (self_hist[i].t == t) return &self_hist[i];
        return nullptr;
    }

    void record_self_before_act(const Obs& o) {
        SelfSnap& s = self_hist[o.t % HIST_CAP];
        s.t = o.t;
        s.p = o.me();
        for (int i = 0; i < MAXK; ++i) s.kn[i] = o.my_knives()[i];
        for (int i = 0; i < o.nobj && i < MAXOBJ; ++i) s.whp[i] = o.whp[i];
        s.amp_on = o.amp_on;
        s.amp_next = o.amp_next;
        const SelfSnap* prev = get_self(o.t - 1);
        if (prev && prev->p.st == S_KICK && prev->p.timer == 1) {
            my_last_kick_fire_t = o.t - 1;
            my_last_kick_x = o.me().x;
            my_last_kick_y = o.me().y;
        }
    }

    void record_self_act(i64 t, const Action& a) {
        SelfSnap& s = self_hist[t % HIST_CAP];
        if (s.t == t) s.act = a;
    }

    void update_opponents(const GameInfo& gi, const Obs& o, const TacticalMap& tmap) {
        const Config& cf = gi.cfg;
        const i64 tt = imax(0LL, o.t - cf.delay);
        const int KN = int(iclamp(cf.knives, 1, MAXK));

        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat) continue;
            OppTracker& tr = opp[k];
            const Player& OP = o.p[k];
            if (!tr.initialized) {
                tr.initialized = true;
                tr.est_x = gi.spx[k];
                tr.est_y = gi.spy[k];
                tr.est_wcd = imax(0LL, cf.rewind_start);
                tr.last_seen_tt = 0;
                tr.ever_seen = true;
                tr.pos_hist.push_back({tr.est_x, tr.est_y});
                for (int i = 0; i < KN; ++i) tr.prev_kn[i] = o.kn[k][i];
            }
            if (!OP.alive) {
                tr.pos_hist.clear();
                continue;
            }

            if (OP.vis) {
                if (tr.last_seen_tt == tt - 1) {
                    tr.est_vx = OP.x - tr.est_x;
                    tr.est_vy = OP.y - tr.est_y;
                    tr.avg_vx = rdiv(tr.avg_vx * 600 + tr.est_vx * 400, 1000);
                    tr.avg_vy = rdiv(tr.avg_vy * 600 + tr.est_vy * 400, 1000);
                } else {
                    tr.est_vx = OP.vx;
                    tr.est_vy = OP.vy;
                    tr.avg_vx = OP.vx;
                    tr.avg_vy = OP.vy;
                }
                tr.est_x = OP.x;
                tr.est_y = OP.y;
                tr.est_cd = OP.cd;
                tr.est_tcd = OP.tcd;
                tr.est_rcd = OP.rcd;
                tr.est_wcd = OP.wcd;
                tr.est_amp = OP.amp;
                tr.est_expose = OP.expose;
                tr.last_seen_tt = tt;
                tr.ever_seen = true;

                if (OP.st == S_STUN) {
                    if (tr.prev_st != S_STUN) {
                        if (iabs(tt - 1 - my_last_kick_fire_t) <= 1 &&
                            dist2(my_last_kick_x, my_last_kick_y, OP.x, OP.y) <= sqr(cf.kick_reach + 850)) {
                            tr.est_kicked_by = o.seat;
                        } else {
                            tr.est_kicked_by = -1;
                        }
                    }
                } else {
                    tr.est_kicked_by = -1;
                }
                tr.prev_st = OP.st;

                if (OP.st != S_REWIND) {
                    tr.pos_hist.push_back({OP.x, OP.y});
                    while (int(tr.pos_hist.size()) > int(cf.rewind_back) + 1) tr.pos_hist.pop_front();
                    if ((OP.rwx != 0 || OP.rwy != 0) && !tr.pos_hist.empty()) {
                        tr.pos_hist.front() = {OP.rwx, OP.rwy};
                    }
                }
            } else {
                if (tr.est_cd > 0) --tr.est_cd;
                if (tr.est_tcd > 0) --tr.est_tcd;
                if (tr.est_rcd > 0) --tr.est_rcd;
                if (tr.est_wcd > 0 && tr.est_wcd < REWIND_SPENT) --tr.est_wcd;
                if (tr.est_amp > 0) --tr.est_amp;
                if (tr.est_expose > 0) --tr.est_expose;
                tr.est_kicked_by = -1;

                int newly_back = 0;
                for (int i = 0; i < KN; ++i) {
                    const Knife& D = o.kn[k][i];
                    const Knife& PD = tr.prev_kn[i];
                    if (D.st == KN_OUT && D.age == 0 && PD.st == KN_HAND) {
                        tr.est_x = D.x;
                        tr.est_y = D.y;
                        tr.est_vx = tr.avg_vx = 0;
                        tr.est_vy = tr.avg_vy = 0;
                        tr.est_tcd = tr.est_amp > 0 ? (cf.throw_cd * cf.amp_cd + 99) / 100 - 4 : cf.throw_cd - 4;
                        tr.last_seen_tt = tt;
                    } else if (D.st == KN_BACK && (D.vx != 0 || D.vy != 0)) {
                        const i64 step_len = ilen(D.vx, D.vy);
                        if (step_len > 0 && step_len < cf.recall_v - 10) {
                            tr.est_x = D.x;
                            tr.est_y = D.y;
                            tr.last_seen_tt = tt;
                        } else if (step_len > 0) {
                            i64 ux, uy;
                            if (scale_to(D.vx, D.vy, 1600, ux, uy)) {
                                const i64 gx = iclamp(D.x + ux, cf.body_r, gi.M().width() - cf.body_r);
                                const i64 gy = iclamp(D.y + uy, cf.body_r, gi.M().height() - cf.body_r);
                                if (tmap.passable[tmap.idx(tmap.to_gx(gx), tmap.to_gy(gy))]) {
                                    tr.est_x = gx;
                                    tr.est_y = gy;
                                }
                            }
                        }
                    } else if (D.st == KN_HAND && PD.st == KN_BACK) {
                        tr.est_x = iclamp(PD.x + PD.vx, cf.body_r, gi.M().width() - cf.body_r);
                        tr.est_y = iclamp(PD.y + PD.vy, cf.body_r, gi.M().height() - cf.body_r);
                        tr.last_seen_tt = tt;
                    }
                    if (D.prime > 0 && PD.prime == 0) {
                        tr.est_rcd = tr.est_amp > 0 ? (cf.recall_cd * cf.amp_cd + 99) / 100 : cf.recall_cd;
                    }
                    if (D.st == KN_BACK && PD.st != KN_BACK && PD.prime == 0) {
                        ++newly_back;
                    }
                }
                if (newly_back > 0) {
                    tr.est_wcd = (tr.est_amp > 0 ? (cf.rewind_cd * cf.amp_cd + 99) / 100 : cf.rewind_cd) + cf.rewind_dur;
                }

                if (tt > tr.last_seen_tt && tt - tr.last_seen_tt <= 40) {
                    i64 nx = tr.est_x + rdiv(tr.est_vx * 700, 1000);
                    i64 ny = tr.est_y + rdiv(tr.est_vy * 700, 1000);
                    nx = iclamp(nx, cf.body_r, gi.M().width() - cf.body_r);
                    ny = iclamp(ny, cf.body_r, gi.M().height() - cf.body_r);
                    if (tmap.is_safe_pt(nx, ny)) {
                        tr.est_x = nx;
                        tr.est_y = ny;
                    }
                    tr.est_vx = rdiv(tr.est_vx * 850, 1000);
                    tr.est_vy = rdiv(tr.est_vy * 850, 1000);
                }
                tr.pos_hist.push_back({tr.est_x, tr.est_y});
                while (int(tr.pos_hist.size()) > int(cf.rewind_back) + 1) tr.pos_hist.pop_front();
            }

            for (int i = 0; i < KN; ++i) tr.prev_kn[i] = o.kn[k][i];
        }
    }
};

inline void predict_stun_pos(const Config& cf, const Map& M, const Player& P, int steps, i64& ox, i64& oy) {
    ox = P.x;
    oy = P.y;
    i64 vx = P.vx, vy = P.vy;
    const int rem = int(imin(i64(steps), P.timer));
    for (int i = 0; i < rem; ++i) {
        if (vx == 0 && vy == 0) break;
        const i64 vx0 = vx, vy0 = vy;
        move_body(M, cf.body_r, ox, oy, vx, vy);
        if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
            break;
        }
        vx = rdiv(vx * cf.kick_keep, 1000);
        vy = rdiv(vy * cf.kick_keep, 1000);
    }
}

inline bool in_rewind_sweep_zone(const Map& M, const Knife& D, const Player& E, i64 mx, i64 my, i64 radius) {
    if (wall_between(M, D.x, D.y, mx, my)) return false;
    if (seg_near_origin(D.x - mx, D.y - my, E.x - mx, E.y - my, radius)) return true;
    const i64 rx = (E.rwx != 0 || E.rwy != 0) ? E.rwx : (E.hn > 0 ? E.hx[0] : E.x);
    const i64 ry = (E.rwx != 0 || E.rwy != 0) ? E.rwy : (E.hn > 0 ? E.hy[0] : E.y);
    if (seg_near_origin(D.x - mx, D.y - my, rx - mx, ry - my, radius)) return true;
    const i64 midx = (E.x + rx) / 2, midy = (E.y + ry) / 2;
    if (seg_near_origin(D.x - mx, D.y - my, midx - mx, midy - my, radius)) return true;
    if (E.hn >= 4) {
        const i64 qx = E.hx[E.hn / 2], qy = E.hy[E.hn / 2];
        if (seg_near_origin(D.x - mx, D.y - my, qx - mx, qy - my, radius)) return true;
    }
    return false;
}

struct Bot {
    TacticalMap tmap;
    WorldTracker wt;

    void init(const GameInfo& gi) {
        tmap.rebuild_if_needed(gi);
        wt.orbit_sign = (gi.seat & 1) ? -1 : 1;
    }

    bool compute_knife_dodge(const Game& g, int who, int ignore_recent_owner, int sim_step, i64& out_mx, i64& out_my) const {
        const Player& P = g.p[who];
        const Config& cf = g.cf;
        const Map& M = *g.live;
        i64 dx_sum = 0, dy_sum = 0;
        bool urgent = false;
        const i64 hit_r = cf.body_r + cf.knife_r;

        for (int owner = 0; owner < g.n; ++owner) {
            if (owner == who) continue;
            const Player& O = g.p[owner];
            if (O.alive && !O.unknown && O.st == S_THROW && !(owner == ignore_recent_owner && sim_step < cf.delay + 1)) {
                const i64 kvx = rdiv(O.ax * cf.knife_v, UNIT), kvy = rdiv(O.ay * cf.knife_v, UNIT);
                const i64 rx = P.x - O.x, ry = P.y - O.y;
                const i64 v2 = kvx * kvx + kvy * kvy;
                const i64 proj = rx * kvx + ry * kvy;
                if (v2 > 0 && proj > 0 && proj < 10 * v2 && !wall_between(M, O.x, O.y, P.x, P.y)) {
                    const i64 vlen = imax(1LL, isqrt(v2));
                    const i64 perp = rx * (-kvy) + ry * kvx;
                    const i64 pdist = iabs(perp) / vlen;
                    if (pdist <= hit_r + 420) {
                        urgent = true;
                        i64 sx = -kvy, sy = kvx;
                        if (perp < 0) { sx = -sx; sy = -sy; }
                        if (pdist < 160 && (P.vx * sx + P.vy * sy) < -20000) {
                            sx = -sx; sy = -sy;
                        }
                        i64 s1x, s1y;
                        scale_to(sx, sy, 550, s1x, s1y);
                        if (!tmap.is_safe_pt(P.x + s1x, P.y + s1y) && tmap.is_safe_pt(P.x - s1x, P.y - s1y)) {
                            sx = -sx; sy = -sy;
                        }
                        i64 ux, uy;
                        scale_to(sx, sy, UNIT * 6, ux, uy);
                        dx_sum += ux; dy_sum += uy;
                    }
                }
            }

            for (int i = 0; i < g.K(); ++i) {
                const Knife& D = g.kn[owner][i];
                const bool imminent_prime = ((D.st == KN_GROUND || D.st == KN_OUT) && D.prime > 0 && D.prime <= 4);
                if (!knife_flying(D.st) && !imminent_prime) continue;
                if (owner == ignore_recent_owner && sim_step < cf.delay + 1 && D.st == KN_OUT && D.age <= 1) continue;

                i64 kvx = 0, kvy = 0;
                if (D.st == KN_OUT && D.prime == 0) {
                    kvx = rdiv(D.vx * cf.knife_v, UNIT);
                    kvy = rdiv(D.vy * cf.knife_v, UNIT);
                } else {
                    if (!O.alive || O.unknown) continue;
                    const i64 rv = (O.st == S_REWIND && cf.rewind_kv > cf.recall_v) ? cf.rewind_kv : cf.recall_v;
                    if (!scale_to(O.x - D.x, O.y - D.y, rv, kvx, kvy)) continue;
                }

                const i64 rx = P.x - D.x, ry = P.y - D.y;
                const i64 v2 = kvx * kvx + kvy * kvy;
                if (v2 == 0) continue;
                const i64 proj = rx * kvx + ry * kvy;
                if (proj <= -v2 / 2 || proj > 9 * v2) continue;
                if (wall_between(M, D.x, D.y, P.x, P.y)) continue;

                const i64 vlen = imax(1LL, isqrt(v2));
                const i64 perp = rx * (-kvy) + ry * kvx;
                const i64 pdist = iabs(perp) / vlen;
                if (pdist <= hit_r + 420) {
                    urgent = true;
                    i64 sx = -kvy, sy = kvx;
                    if (perp < 0) { sx = -sx; sy = -sy; }
                    if (pdist < 160 && (P.vx * sx + P.vy * sy) < -20000) {
                        sx = -sx; sy = -sy;
                    }
                    i64 s1x, s1y;
                    scale_to(sx, sy, 550, s1x, s1y);
                    if (!tmap.is_safe_pt(P.x + s1x, P.y + s1y) && tmap.is_safe_pt(P.x - s1x, P.y - s1y)) {
                        sx = -sx; sy = -sy;
                    }
                    i64 ux, uy;
                    scale_to(sx, sy, UNIT * (10 * v2 - imax(0LL, proj)) / v2, ux, uy);
                    dx_sum += ux;
                    dy_sum += uy;
                }
            }
        }
        if (urgent && (dx_sum != 0 || dy_sum != 0)) {
            return scale_to(dx_sum, dy_sum, UNIT, out_mx, out_my);
        }
        return false;
    }

    Action sim_enemy_policy(const Game& g, int k, int my_seat, int sim_step, bool aggressive_check, bool para_mode = false) const {
        Action a;
        const Player& P = g.p[k];
        if (!P.alive || P.unknown) return a;
        const Config& cf = g.cf;
        const Map& M = *g.live;
        const i64 rx = (P.rwx != 0 || P.rwy != 0) ? P.rwx : (P.hn > 0 ? P.hx[0] : P.x);
        const i64 ry = (P.rwx != 0 || P.rwy != 0) ? P.rwy : (P.hn > 0 ? P.hy[0] : P.y);
        const bool can_rw = (P.wcd == 0 && !P.rw_on && (P.st == S_FREE || cf.rewind_any) &&
                             cell_of_point(cf, M, rx, ry, g.t) != C_PIT);

        if (P.st == S_STUN) {
            if (can_rw && (tmap.pit_dist_mm(P.x + P.vx, P.y + P.vy) <= 600 || P.timer <= 9)) {
                a.skill = SK_REWIND;
            }
            return a;
        }
        if (P.st == S_REWIND) return a;

        // 四人混战真实仇恨建模：每个对手优先攻击距离自己最近的目标（对我保留 550mm 仇恨偏置），消除三人跨图同步集火幻觉！
        int tgt = my_seat;
        if (cf.mode == M_FFA && !para_mode) {
            i64 best_d = 1000000000LL;
            for (int m = 0; m < g.n; ++m) {
                if (m == k || !g.p[m].alive || g.p[m].unknown || g.mates(k, m)) continue;
                i64 dm = ilen(g.p[m].x - P.x, g.p[m].y - P.y);
                if (m == my_seat) dm -= 550;
                if (dm < best_d) {
                    best_d = dm;
                    tgt = m;
                }
            }
        }

        // 完整模拟对手回位带刀扫掠三角（含取消 S_THROW/S_KICKED 发动双刀夹击与卡 safe<=3 陷阱！）
        if (aggressive_check && sim_step <= 7 && can_rw && g.p[tgt].alive &&
            g.p[tgt].st != S_REWIND && g.p[tgt].safe <= 3) {
            const Player& TP = g.p[tgt];
            for (int i = 0; i < g.K(); ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st == KN_GROUND || D.st == KN_OUT) {
                    if (in_rewind_sweep_zone(M, D, P, TP.x, TP.y, cf.body_r + cf.knife_r + 150)) {
                        a.skill = SK_REWIND;
                        return a;
                    }
                }
            }
        }

        i64 dmx = 0, dmy = 0;
        if (compute_knife_dodge(g, k, my_seat, sim_step, dmx, dmy)) {
            a.mx = dmx;
            a.my = dmy;
        } else {
            // 关键：模拟强敌主动横向拉扯牵引正在返程的飞刀（Blade Bending）切过目标身体！
            bool bent_knife = false;
            if (aggressive_check && g.p[tgt].alive) {
                const Player& TP = g.p[tgt];
                for (int i = 0; i < g.K(); ++i) {
                    const Knife& D = g.kn[k][i];
                    if (D.st == KN_BACK || (D.prime > 0 && D.prime <= 2)) {
                        const i64 vx = TP.x - D.x, vy = TP.y - D.y;
                        const i64 d_km = ilen(vx, vy);
                        if (d_km > 100 && seg_near_origin(D.x - TP.x, D.y - TP.y, P.x - TP.x, P.y - TP.y, 1650)) {
                            i64 ux, uy;
                            if (scale_to(vx, vy, d_km + 1600, ux, uy) &&
                                scale_to(D.x + ux - P.x, D.y + uy - P.y, UNIT, a.mx, a.my)) {
                                bent_knife = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (!bent_knife && para_mode && g.p[my_seat].alive &&
                ilen(g.p[my_seat].x - P.x, g.p[my_seat].y - P.y) <= 2400) {
                scale_to(g.p[my_seat].x - P.x, g.p[my_seat].y - P.y, UNIT, a.mx, a.my);
            } else if (!bent_knife) {
                a.mx = P.vx * 4;
                a.my = P.vy * 4;
                if (a.mx == 0 && a.my == 0 && g.p[tgt].alive) {
                    const i64 dx = g.p[tgt].x - P.x, dy = g.p[tgt].y - P.y;
                    const i64 d = ilen(dx, dy);
                    if (d > 4800) { a.mx = dx; a.my = dy; }
                    else if (d < 2500) { a.mx = -dx; a.my = -dy; }
                    else { a.mx = -dy; a.my = dx; }
                }
                scale_to(a.mx, a.my, UNIT, a.mx, a.my);
            }
        }

        const i64 nx = P.x + rdiv(a.mx * 350, UNIT), ny = P.y + rdiv(a.my * 350, UNIT);
        if (!tmap.is_safe_pt(nx, ny)) {
            a.mx = g.M().width() / 2 - P.x;
            a.my = g.M().height() / 2 - P.y;
            scale_to(a.mx, a.my, UNIT, a.mx, a.my);
        }

        if (aggressive_check && g.p[tgt].alive) {
            const Player& TP = g.p[tgt];
            const i64 tp_nx = TP.x + TP.vx, tp_ny = TP.y + TP.vy;
            const i64 dx = tp_nx - P.x, dy = tp_ny - P.y;
            const i64 d2 = dx * dx + dy * dy;

            if (sim_step <= 4 && (P.st == S_FREE || g.dash_moving(P)) && P.safe == 0 &&
                d2 <= sqr(cf.kick_reach + 60) && !wall_between(M, P.x, P.y, tp_nx, tp_ny)) {
                a.act = A_KICK;
                a.ax = dx;
                a.ay = dy;
                return a;
            }
            if (sim_step == 0 && P.st == S_FREE && P.rcd == 0) {
                for (int i = 0; i < g.K(); ++i) {
                    const Knife& D = g.kn[k][i];
                    if (D.st == KN_GROUND && D.prime == 0 &&
                        seg_near_origin(D.x - TP.x, D.y - TP.y, P.x - TP.x, P.y - TP.y, cf.body_r + cf.knife_r + 250)) {
                        a.skill = SK_RECALL;
                        a.arg = i;
                        break;
                    }
                }
            }
            if (sim_step == 0 && P.st == S_FREE && P.safe == 0 && P.hand > 0 && P.tcd == 0 &&
                d2 <= sqr(5000) && !wall_between(M, P.x, P.y, TP.x, TP.y)) {
                a.act = A_THROW;
                i64 prx, pry;
                exact_throw_release_pos(cf, M, P, a.mx, a.my, prx, pry);
                const i64 fly_s = imax(1LL, isqrt(d2) / imax(1LL, cf.knife_v));
                a.ax = (TP.x + TP.vx * (3 + fly_s / 2)) - prx;
                a.ay = (TP.y + TP.vy * (3 + fly_s / 2)) - pry;
            }
        }
        return a;
    }

    Game build_game_at_present(const GameInfo& gi, const Obs& o, bool blind_attack) const {
        const Config& cf = gi.cfg;
        const i64 tt = imax(0LL, o.t - cf.delay);
        const i64 dt = o.t - tt;
        const int KN = int(iclamp(cf.knives, 1, MAXK));

        Game g(gi, o);
        g.t = tt;
        g.LM();

        const SelfSnap* ss = wt.get_self(tt);
        if (ss) {
            g.p[o.seat] = ss->p;
            g.p[o.seat].team = gi.team[o.seat];
            g.p[o.seat].px = ss->p.x;
            g.p[o.seat].py = ss->p.y;
            g.p[o.seat].unknown = 0;
            for (int i = 0; i < KN; ++i) g.kn[o.seat][i] = ss->kn[i];
            for (int i = 0; i < o.nobj && i < MAXOBJ; ++i) g.whp[i] = ss->whp[i];
            g.amp_on = ss->amp_on;
            g.amp_next = ss->amp_next;
            g.wver++;
            g.LM();
        }

        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat) continue;
            if (!o.p[k].alive) {
                for (int i = 0; i < KN; ++i)
                    if (g.kn[k][i].st == KN_OUT) g.kn[k][i].orphan = 1;
                continue;
            }
            const OppTracker& tr = wt.opp[k];
            Player& P = g.p[k];
            if (o.p[k].vis) {
                P.unknown = 0;
                P.kicked_by = tr.est_kicked_by;
                if (!tr.pos_hist.empty() && P.st != S_REWIND) {
                    P.hn = imin(i64(tr.pos_hist.size()), i64(MAXH));
                    for (i64 i = 0; i < P.hn; ++i) {
                        P.hx[i] = tr.pos_hist[size_t(i)].first;
                        P.hy[i] = tr.pos_hist[size_t(i)].second;
                    }
                    P.rwx = P.hx[0];
                    P.rwy = P.hy[0];
                }
            } else if (tr.ever_seen && tt - tr.last_seen_tt <= 50) {
                P.unknown = 0;
                P.x = P.px = tr.est_x;
                P.y = P.py = tr.est_y;
                P.vx = tr.est_vx;
                P.vy = tr.est_vy;
                P.st = S_FREE;
                P.cd = tr.est_cd;
                P.tcd = tr.est_tcd;
                P.rcd = tr.est_rcd;
                P.wcd = tr.est_wcd;
                P.amp = tr.est_amp;
                P.expose = tr.est_expose;
                i64 h = 0;
                for (int i = 0; i < KN; ++i) {
                    if (g.kn[k][i].st == KN_HAND) {
                        g.kn[k][i].x = P.x;
                        g.kn[k][i].y = P.y;
                        ++h;
                    }
                }
                P.hand = h;
                if (!tr.pos_hist.empty()) {
                    P.hn = imin(i64(tr.pos_hist.size()), i64(MAXH));
                    for (i64 i = 0; i < P.hn; ++i) {
                        P.hx[i] = tr.pos_hist[size_t(i)].first;
                        P.hy[i] = tr.pos_hist[size_t(i)].second;
                    }
                    P.rwx = P.hx[0];
                    P.rwy = P.hy[0];
                }
            }
        }

        for (i64 s = 0; s < dt; ++s) {
            g.over = false;
            g.LM();
            Action acts[MAXP];
            const SelfSnap* hs = wt.get_self(tt + s);
            if (hs) acts[o.seat] = hs->act;
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !g.p[k].alive || g.p[k].unknown) continue;
                acts[k] = sim_enemy_policy(g, k, o.seat, blind_attack ? int(s) : 99, blind_attack, blind_attack);
            }
            g.step(acts);
        }

        g.t = o.t;
        const i64 keep_kicked_by = g.p[o.seat].kicked_by;
        g.p[o.seat] = o.me();
        g.p[o.seat].team = gi.team[o.seat];
        g.p[o.seat].px = o.me().x;
        g.p[o.seat].py = o.me().y;
        g.p[o.seat].unknown = 0;
        g.p[o.seat].kicked_by = (o.me().st == S_STUN) ? keep_kicked_by : -1;
        for (int i = 0; i < MAXK; ++i) g.kn[o.seat][i] = o.my_knives()[i];
        for (int i = 0; i < MAXOBJ; ++i) g.whp[i] = i < o.nobj ? o.whp[i] : (1LL << 40);
        g.amp_on = o.amp_on;
        g.amp_next = o.amp_next;
        g.wver++;
        g.over = false;
        g.LM();
        return g;
    }

    int select_primary_target(const Game& g, const Obs& o, int seat) const {
        int best_k = -1;
        i64 best_val = std::numeric_limits<i64>::min();
        const Player& ME = g.p[seat];
        for (int k = 0; k < g.n; ++k) {
            if (k == seat || !g.p[k].alive || g.p[k].unknown || g.mates(seat, k)) continue;
            const Player& E = g.p[k];
            const i64 d = ilen(E.x - ME.x, E.y - ME.y);
            i64 v = -d;
            if (E.st == S_STUN && E.kicked_by == seat) v += 20000;
            else if (E.st == S_STUN) v += 10000;
            else if (E.st == S_KICKED || E.st == S_THROW || E.st == S_REWIND) v += 3000;
            if (E.wcd > 15) v += 1600;
            if (E.hand == 0) v += 1500;
            if (E.hold > 0) v += 9500;
            if (!o.p[k].vis) v -= 4000;
            if (v > best_val) {
                best_val = v;
                best_k = k;
            }
        }
        return best_k;
    }

    Action rollout_self_followup(const Game& g, int seat, int step_idx, i64 pref_mx, i64 pref_my, int target_k, bool allow_followup_rewind) const {
        Action a;
        const Player& ME = g.p[seat];
        if (!ME.alive) return a;
        const Config& cf = g.cf;
        const Map& M = *g.live;

        i64 dmx = 0, dmy = 0;
        if (step_idx >= 3 && !g.invuln(seat) && compute_knife_dodge(g, seat, -1, 99, dmx, dmy)) {
            a.mx = dmx;
            a.my = dmy;
        } else {
            a.mx = pref_mx;
            a.my = pref_my;
        }

        const i64 nx = ME.x + rdiv(a.mx * 300, UNIT), ny = ME.y + rdiv(a.my * 300, UNIT);
        if (!tmap.is_safe_pt(nx, ny)) {
            i64 bmx, bmy;
            if (tmap.best_step_dir(ME.x, ME.y, bmx, bmy)) {
                a.mx = bmx;
                a.my = bmy;
            } else {
                a.mx = g.M().width() / 2 - ME.x;
                a.my = g.M().height() / 2 - ME.y;
                scale_to(a.mx, a.my, UNIT, a.mx, a.my);
            }
        }

        if (allow_followup_rewind && ME.st == S_DASH && g.dash_moving(ME) && ME.safe == 0) {
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown || g.mates(seat, k)) continue;
                if (g.invuln(k) || g.p[k].st == S_STUN) continue;
                const i64 dx = g.p[k].x - ME.x, dy = g.p[k].y - ME.y;
                if (dx * dx + dy * dy <= sqr(cf.kick_reach - 90) && !wall_between(M, ME.x, ME.y, g.p[k].x, g.p[k].y)) {
                    a.act = A_KICK;
                    a.ax = dx;
                    a.ay = dy;
                    return a;
                }
            }
        }

        if (target_k >= 0 && g.p[target_k].alive && g.p[target_k].st == S_STUN && g.p[target_k].kicked_by == seat) {
            const Player& V = g.p[target_k];
            if (allow_followup_rewind && ME.wcd == 0 && !ME.rw_on &&
                cell_of_point(cf, M, ME.rwx, ME.rwy, g.t) != C_PIT) {
                for (int i = 0; i < g.K(); ++i) {
                    const Knife& D = g.kn[seat][i];
                    if (D.st == KN_GROUND || D.st == KN_OUT) {
                        if (in_rewind_sweep_zone(M, D, ME, V.x, V.y, cf.body_r + cf.knife_r + 280)) {
                            a.skill = SK_REWIND;
                            return a;
                        }
                    }
                }
            }
            if (ME.st == S_FREE && ME.rcd == 0 && V.timer >= 11) {
                for (int i = 0; i < g.K(); ++i) {
                    const Knife& D = g.kn[seat][i];
                    if ((D.st == KN_GROUND || D.st == KN_OUT) && D.prime == 0 && !wall_between(M, D.x, D.y, V.x, V.y)) {
                        a.skill = SK_RECALL;
                        a.arg = i;
                        break;
                    }
                }
            }
            if (dmx == 0 && dmy == 0) {
                scale_to(V.x - ME.x, V.y - ME.y, UNIT, a.mx, a.my);
            }
            if (ME.st == S_FREE && ME.safe == 0 && ME.hand > 0 && ME.tcd == 0) {
                i64 relx, rely, sx, sy;
                exact_throw_release_pos(cf, M, ME, a.mx, a.my, relx, rely);
                const int fly_steps = int(imax(1LL, (ilen(V.x - relx, V.y - rely) - 500) / imax(1LL, cf.knife_v)));
                predict_stun_pos(cf, M, V, 5 + fly_steps, sx, sy);
                if (!wall_between(M, relx, rely, sx, sy)) {
                    a.act = A_THROW;
                    a.ax = sx - relx;
                    a.ay = sy - rely;
                }
            }
        }
        return a;
    }

    int check_paranoia(const Game& g_para, int seat, const Action& cand, int target_k, bool allow_rw, int steps, i64 nav_mx, i64 nav_my) const {
        Game g = g_para;
        const i64 pmx = (cand.skill == SK_REWIND) ? nav_mx : cand.mx;
        const i64 pmy = (cand.skill == SK_REWIND) ? nav_my : cand.my;
        for (int s = 0; s < steps; ++s) {
            g.over = false;
            g.LM();
            Action acts[MAXP];
            acts[seat] = (s == 0) ? cand : rollout_self_followup(g, seat, s, pmx, pmy, target_k, allow_rw);
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
                acts[k] = sim_enemy_policy(g, k, seat, s + 2, true, true);
            }
            g.step(acts);
            if (!g.p[seat].alive) return 0;
            if (g.p[seat].st == S_STUN) {
                if (g.p[seat].wcd > 10 || tmap.pit_dist_mm(g.p[seat].x, g.p[seat].y) <= 750) return 0;
                return 1;
            }
        }
        return 2;
    }

    i64 evaluate_candidate(const Game& base_g, const Game& para_g, bool free_survives_para, bool close_danger, const Obs& o,
                           const Action& cand, int target_k, int H, bool allow_DashKick_or_RW, i64 nav_mx, i64 nav_my) const {
        Game g = base_g;
        const int seat = o.seat;
        const Config& cf = g.cf;
        const i64 base_my_score = g.p[seat].score;
        const i64 base_my_kills = g.p[seat].kills;
        const i64 init_dazes = g.p[seat].dazes;
        const i64 init_kick_hits = g.p[seat].kick_hits;
        const i64 init_clashes = g.p[seat].n_clash;

        int alive_before = 0;
        for (int k = 0; k < g.n; ++k) if (k != seat && g.p[k].alive) ++alive_before;

        const i64 pref_mx = (cand.skill == SK_REWIND) ? nav_mx : cand.mx;
        const i64 pref_my = (cand.skill == SK_REWIND) ? nav_my : cand.my;
        i64 min_knife_clearance = 100000;
        int min_traj_pit_d = 100000;
        bool used_followup_rewind = false;

        for (int s = 0; s < H; ++s) {
            g.over = false;
            g.LM();
            i64 prev_kx[MAXP][MAXK], prev_ky[MAXP][MAXK];
            bool was_flying[MAXP][MAXK] = {};
            for (int k = 0; k < g.n; ++k) {
                if (k == seat) continue;
                for (int i = 0; i < g.K(); ++i) {
                    const Knife& D = g.kn[k][i];
                    if (knife_flying(D.st) || D.prime == 1) {
                        was_flying[k][i] = true;
                        prev_kx[k][i] = D.x;
                        prev_ky[k][i] = D.y;
                    }
                }
            }

            Action acts[MAXP];
            if (s == 0) {
                acts[seat] = cand;
            } else {
                acts[seat] = rollout_self_followup(g, seat, s, pref_mx, pref_my, target_k, allow_DashKick_or_RW);
                if (acts[seat].skill == SK_REWIND) used_followup_rewind = true;
            }
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
                acts[k] = sim_enemy_policy(g, k, seat, s, true, false);
            }
            g.step(acts);

            if (!g.p[seat].alive) {
                const i64 gained_pts = g.p[seat].score - base_my_score;
                return -20000000LL + s * 200000LL + gained_pts * 50000LL;
            }

            const Player& ME = g.p[seat];
            if (ME.st != S_REWIND && !(ME.st == S_DASH && g.dash_moving(ME))) {
                const int pd = tmap.pit_dist_mm(ME.x, ME.y);
                if (pd < min_traj_pit_d) min_traj_pit_d = pd;
            }
            if (!g.invuln(seat)) {
                for (int k = 0; k < g.n; ++k) {
                    if (k == seat) continue;
                    for (int i = 0; i < g.K(); ++i) {
                        const Knife& D = g.kn[k][i];
                        if (was_flying[k][i] || knife_flying(D.st)) {
                            const i64 ax = (was_flying[k][i] ? prev_kx[k][i] : D.x) - ME.px;
                            const i64 ay = (was_flying[k][i] ? prev_ky[k][i] : D.y) - ME.py;
                            const i64 sd = seg_origin_dist(ax, ay, D.x - ME.x, D.y - ME.y);
                            if (sd < min_knife_clearance) min_knife_clearance = sd;
                        }
                    }
                }
            }
        }

        const Player& ME = g.p[seat];
        g.LM();
        const Map& M = *g.live;
        i64 val = 0;

        // 0. 盲区妄想护盾检查（覆盖硬直动作 + 2.35m 内防贴脸突袭踢）
        if (free_survives_para && cand.skill != SK_REWIND && (cand.act != A_NONE || close_danger)) {
            const int pr = check_paranoia(para_g, seat, cand, target_k, allow_DashKick_or_RW, cand.act != A_NONE ? 8 : 6, nav_mx, nav_my);
            if (pr == 0) val -= 700000LL;
            else if (pr == 1) val -= 240000LL;
        }

        // 1. 真实击杀得分（含连招加成）
        const i64 gained_score = ME.score - base_my_score;
        const i64 gained_kills = ME.kills - base_my_kills;
        val += gained_score * 390000LL;
        val += gained_kills * 95000LL;

        int alive_after = 0;
        for (int k = 0; k < g.n; ++k) if (k != seat && g.p[k].alive) ++alive_after;
        if (alive_before > 0 && alive_after == 0) {
            val += 680000LL;
        } else if (cf.mode == M_FFA && alive_after < alive_before) {
            val += (alive_before - alive_after) * 105000LL;
        }

        // 2. 踢击命中与踢墙眩晕奖励；空挥踢击重罚
        const bool kicked_someone = (ME.kick_hits > init_kick_hits);
        const bool dazed_someone = (ME.dazes > init_dazes);
        if (kicked_someone) {
            val += 205000LL;
            if (dazed_someone) val += 155000LL;
        } else if (cand.act == A_KICK) {
            val -= 380000LL;
        }
        for (int k = 0; k < g.n; ++k) {
            if (k != seat && g.p[k].alive && g.p[k].st == S_STUN && g.p[k].kicked_by == seat) {
                val += g.p[k].timer * 11000LL;
                if (tmap.pit_dist_mm(g.p[k].x, g.p[k].y) <= 600) val += 90000LL;
            }
        }

        // 3. 严格冲刺纪律
        if (cand.act == A_DASH) {
            if (!allow_DashKick_or_RW) {
                val -= 280000LL;
            } else if (!kicked_someone && gained_kills == 0) {
                val -= 260000LL;
            }
        }

        // 4. 我方安全度与惯性平滑
        const Player& BASE_ME = base_g.p[seat];
        if (BASE_ME.vx != 0 || BASE_ME.vy != 0) {
            const i64 dot = cand.mx * BASE_ME.vx + cand.my * BASE_ME.vy;
            if (dot > 0) val += 7500LL;
            else if (dot < -50000) val -= 6500LL;
        }

        if (ME.st == S_STUN) {
            val -= 400000LL;
            if (tmap.pit_dist_mm(ME.x, ME.y) <= 750) val -= 680000LL;
        }
        const int my_pit_d = tmap.pit_dist_mm(ME.x, ME.y);
        if (my_pit_d == 0) val -= 4000000LL;
        else if (my_pit_d <= 250) val -= 195000LL;
        else if (my_pit_d <= 500) val -= 52000LL;
        else if (my_pit_d <= 750) val -= 13000LL;

        if (cf.mode == M_FFA && min_traj_pit_d == 0) {
            val -= 180000LL;
        }

        if (min_knife_clearance < 1450) {
            val -= (1450 - min_knife_clearance) * 130LL;
        }

        // 完整回溯扫掠三角禁区防御（远离敌刀、敌当前位置与敌 rwx/rwy 构成的回溯扫掠扇区！）
        for (int k = 0; k < g.n; ++k) {
            if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
            const Player& E = g.p[k];
            for (int i = 0; i < g.K(); ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st == KN_GROUND || D.st == KN_OUT) {
                    if (in_rewind_sweep_zone(M, D, E, ME.x, ME.y, cf.body_r + cf.knife_r + 270)) {
                        if (E.wcd <= 12) val -= 185000LL;
                        else if (E.rcd <= 8 || D.prime > 0) val -= 70000LL;
                        else val -= 20000LL;
                    }
                }
            }
            if ((ME.st == S_KICKED || ME.st == S_THROW || ME.st == S_THROWN) && !g.invuln(seat)) {
                const i64 d = ilen(E.x - ME.x, E.y - ME.y);
                if (d < 2150 && !wall_between(M, ME.x, ME.y, E.x, E.y)) {
                    val -= (2150 - d) * 75LL;
                }
            }
        }

        // 5. 飞刀资源与我方回溯三角夹击价值
        val += ME.hand * 13000LL;
        if (ME.n_clash > init_clashes) val += 25000LL;

        for (int i = 0; i < g.K(); ++i) {
            const Knife& D = g.kn[seat][i];
            if (D.st == KN_BACK) val += 13500LL;
            else if (D.prime > 0) val += 10500LL;
            if ((D.st == KN_GROUND || D.st == KN_OUT || D.st == KN_BACK) && target_k >= 0 && g.p[target_k].alive && !g.p[target_k].unknown) {
                const Player& T = g.p[target_k];
                if (!wall_between(M, D.x, D.y, T.x, T.y)) {
                    if (in_rewind_sweep_zone(M, D, ME, T.x, T.y, cf.body_r + cf.knife_r + 500)) {
                        val += (D.st == KN_BACK ? 50000LL : (ME.wcd <= 8 ? 36000LL : (D.prime > 0 ? 34000LL : 22000LL)));
                    } else if (D.st == KN_OUT) {
                        const i64 dk = ilen(D.x - T.x, D.y - T.y);
                        if (dk < 3200) val += (3200 - dk) * 7LL;
                    }
                }
            }
        }

        if ((cand.skill == SK_REWIND || used_followup_rewind) && gained_kills == 0) {
            val -= 500000LL;
        }
        if (cand.act == A_THROW && BASE_ME.hand == 1 && gained_kills == 0 && BASE_ME.wcd > 15) {
            bool incoming_ammo = false;
            for (int i = 0; i < g.K(); ++i)
                if (base_g.kn[seat][i].st == KN_BACK || base_g.kn[seat][i].prime > 0) incoming_ammo = true;
            if (!incoming_ammo && !(target_k >= 0 && base_g.p[target_k].st == S_STUN)) {
                val -= 40000LL;
            }
        }

        // 6. 过载装置（AMP）模式自适应策略：1v1 全力争夺并打断对手占点；多人混战外围渔翁得利！
        const bool is_duel_now = (cf.mode == M_DUEL || alive_before <= 1);
        if (ME.amp > BASE_ME.amp) {
            val += is_duel_now ? 420000LL : 320000LL;
        } else if (g.amp_on) {
            val += ME.hold * (is_duel_now ? 14500LL : 10500LL);
            if (ilen(ME.x - g.amp_x(), ME.y - g.amp_y()) <= cf.amp_r && (is_duel_now || alive_after <= 1)) {
                val += 34000LL;
            }
        }
        if (is_duel_now) {
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown || g.mates(seat, k)) continue;
                const Player& E = g.p[k];
                if (E.amp > base_g.p[k].amp) {
                    val -= 420000LL;
                } else if (g.amp_on && E.hold > 0) {
                    val -= E.hold * 14000LL;
                }
            }
        }

        // 7. 寻路、切向环绕与战术控距
        const int nav_d = tmap.nav_dist[tmap.idx(tmap.to_gx(ME.x), tmap.to_gy(ME.y))];
        if (nav_d >= 0) {
            val -= nav_d * 1350LL;
        }

        if (target_k >= 0 && g.p[target_k].alive && !g.p[target_k].unknown) {
            const Player& T = g.p[target_k];
            const i64 d = ilen(T.x - ME.x, T.y - ME.y);
            const bool contesting_amp = g.amp_on && is_duel_now &&
                (ME.hold > 0 || T.hold >= 3 || ilen(T.x - g.amp_x(), T.y - g.amp_y()) <= 1500);
            i64 ideal_d = contesting_amp ? 2550 : 3900;
            if (g.overload_safe(ME) || (T.st == S_STUN && T.kicked_by == seat)) ideal_d = 1250;
            else if (ME.amp > 0 && ME.hand >= 1) ideal_d = 2500;
            else if (ME.hand == 0 && ME.wcd > 10 && !contesting_amp) ideal_d = 5400;
            else if (T.hand == 0 && ME.hand >= 2 && is_duel_now) ideal_d = 2650;
            else if (cf.mode == M_FFA && alive_after >= 2) ideal_d = 4750;
            val -= iabs(d - ideal_d) * 6LL;

            if (d >= 2400 && d <= 5500 && ME.st == S_FREE) {
                const i64 tx = -(T.y - ME.y) * wt.orbit_sign;
                const i64 ty = (T.x - ME.x) * wt.orbit_sign;
                const i64 tl = imax(1LL, ilen(tx, ty));
                const i64 tang_v = (ME.vx * tx + ME.vy * ty) / tl;
                val += tang_v * 18LL;
            }
        }

        if (cf.mode == M_FFA && alive_after >= 2) {
            for (int a = 0; a < g.n; ++a) {
                if (a == seat || !g.p[a].alive || g.p[a].unknown) continue;
                for (int b = a + 1; b < g.n; ++b) {
                    if (b == seat || !g.p[b].alive || g.p[b].unknown) continue;
                    const i64 ux = g.p[a].x - ME.x, uy = g.p[a].y - ME.y;
                    const i64 vx = g.p[b].x - ME.x, vy = g.p[b].y - ME.y;
                    const i64 lu = imax(1LL, ilen(ux, uy)), lv = imax(1LL, ilen(vx, vy));
                    if (lu < 6800 && lv < 6800 && (ux * vx + uy * vy) * 100 < -30 * lu * lv) {
                        val -= 65000LL;
                    }
                }
            }
            if (ME.expose == 0 && tmap.is_grass[tmap.idx(tmap.to_gx(ME.x), tmap.to_gy(ME.y))]) {
                val += 10000LL;
            }
        }

        if (o.t > 1300 && target_k >= 0 && g.p[target_k].alive) {
            val -= ilen(g.p[target_k].x - ME.x, g.p[target_k].y - ME.y) * 13LL;
        }

        return val;
    }

    Action decide(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        tmap.rebuild_if_needed(gi);
        wt.record_self_before_act(o);
        wt.update_opponents(gi, o, tmap);

        Action best_act;
        if (!o.me().alive) {
            wt.record_self_act(o.t, best_act);
            return best_act;
        }

        const Game g_now = build_game_at_present(gi, o, false);
        const Game g_para = build_game_at_present(gi, o, true);
        const Player& ME = g_now.p[o.seat];
        const Map& M = *g_now.live;
        const int target_k = select_primary_target(g_now, o, o.seat);

        if (target_k >= 0 && !g_now.p[target_k].unknown && o.t - wt.last_orbit_flip_t >= 22) {
            const Player& T = g_now.p[target_k];
            i64 ox, oy;
            if (scale_to(-(T.y - ME.y) * wt.orbit_sign, (T.x - ME.x) * wt.orbit_sign, 750, ox, oy)) {
                if (!tmap.is_safe_pt(ME.x + ox, ME.y + oy) && tmap.is_safe_pt(ME.x - ox, ME.y - oy)) {
                    wt.orbit_sign = -wt.orbit_sign;
                    wt.last_orbit_flip_t = o.t;
                }
            }
        }

        // 宏观导航目标：1v1 提前 55 步卡住中心 AMP 位置；FFA 仅在中心无人混战时顺手拿 AMP！
        int alive_enemies = 0;
        for (int k = 0; k < o.n; ++k) if (k != o.seat && g_now.p[k].alive) ++alive_enemies;
        i64 goal_x = M.width() / 2, goal_y = M.height() / 2;
        const i64 amp_lead = (cf.mode == M_DUEL || alive_enemies <= 1) ? 55 : 30;
        const bool want_amp = g_now.amp_on || (g_now.amp_next >= 0 && g_now.amp_next - o.t <= amp_lead);
        int enemies_near_amp = 0;
        for (int k = 0; k < o.n; ++k) {
            if (k != o.seat && g_now.p[k].alive && !g_now.p[k].unknown &&
                ilen(g_now.p[k].x - g_now.amp_x(), g_now.p[k].y - g_now.amp_y()) < 3000) {
                ++enemies_near_amp;
            }
        }
        if (want_amp && (cf.mode == M_DUEL || alive_enemies <= 1 || enemies_near_amp == 0 || ME.hold >= 6)) {
            goal_x = g_now.amp_x();
            goal_y = g_now.amp_y();
        } else if (target_k >= 0 && !g_now.p[target_k].unknown) {
            const Player& T = g_now.p[target_k];
            if (T.st == S_REWIND && (T.rwx != 0 || T.rwy != 0)) {
                goal_x = T.rwx;
                goal_y = T.rwy;
            } else {
                goal_x = T.x;
                goal_y = T.y;
            }
        }
        tmap.compute_nav_from(goal_x, goal_y);

        i64 nav_mx = 0, nav_my = 0;
        if (!tmap.best_step_dir(ME.x, ME.y, nav_mx, nav_my)) {
            scale_to(goal_x - ME.x, goal_y - ME.y, UNIT, nav_mx, nav_my);
        }

        // 选择最佳飞刀回溯
        int best_ammo_recall = -1;
        int best_backstab_recall = -1;
        i64 best_recall_score = -1000000;
        if (ME.st == S_FREE && ME.rcd == 0) {
            for (int i = 0; i < g_now.K(); ++i) {
                const Knife& D = g_now.kn[o.seat][i];
                if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;
                const bool clear_to_me = !wall_between(M, D.x, D.y, ME.x, ME.y);
                i64 sc = clear_to_me ? 6000 : -8000;
                sc -= ilen(D.x - ME.x, D.y - ME.y) / 10;
                for (int k = 0; k < o.n; ++k) {
                    if (k == o.seat || !g_now.p[k].alive || g_now.p[k].unknown) continue;
                    const Player& E = g_now.p[k];
                    if (!wall_between(M, D.x, D.y, E.x, E.y) &&
                        seg_near_origin(D.x - E.x, D.y - E.y, ME.x - E.x, ME.y - E.y, cf.body_r + cf.knife_r + 550)) {
                        best_backstab_recall = i;
                        sc += 50000;
                    }
                }
                if (D.st == KN_GROUND && sc > best_recall_score) {
                    best_recall_score = sc;
                    if (clear_to_me || ME.hand == 0) best_ammo_recall = i;
                }
            }
        }

        struct Cand { Action a; int horizon; bool allow_combo; };
        std::vector<Cand> cands;
        cands.reserve(50);

        const int default_recall = (best_backstab_recall >= 0) ? best_backstab_recall :
                                   ((ME.hand <= 1 || !tmap.is_grass[tmap.idx(tmap.to_gx(ME.x), tmap.to_gy(ME.y))]) ? best_ammo_recall : -1);

        auto add_cand = [&](Action a, int h, bool combo = false) {
            if (default_recall >= 0 && a.skill == SK_NONE && ME.st == S_FREE && ME.rcd == 0) {
                a.skill = SK_RECALL;
                a.arg = default_recall;
            }
            cands.push_back({a, h, combo});
        };

        bool close_danger = false;
        for (int k = 0; k < o.n; ++k) {
            if (k != o.seat && g_now.p[k].alive && !g_now.p[k].unknown &&
                ilen(g_now.p[k].x - ME.x, g_now.p[k].y - ME.y) <= 2350) {
                close_danger = true;
                break;
            }
        }

        bool free_survives_para = false;
        for (int d = 0; d < DIRS16; d += 2) {
            Action ma;
            ma.mx = DIR16_X[d]; ma.my = DIR16_Y[d];
            if (check_paranoia(g_para, o.seat, ma, target_k, false, 7, nav_mx, nav_my) == 2) {
                free_survives_para = true;
                break;
            }
        }

        // A. 16 方向纯移动 + 急停 + 寻路方向 + 回溯刀牵引方向
        bool recall_in_flight = (best_backstab_recall >= 0 && default_recall == best_backstab_recall);
        for (int i = 0; i < g_now.K(); ++i) {
            const Knife& D = g_now.kn[o.seat][i];
            if (D.st == KN_BACK || (D.prime > 0 && D.prime <= 7)) recall_in_flight = true;
        }
        const int walk_H = (cf.mode == M_FFA && recall_in_flight) ? 14 : 11;
        {
            for (int d = 0; d < DIRS16; ++d) {
                Action ma;
                ma.mx = DIR16_X[d];
                ma.my = DIR16_Y[d];
                add_cand(ma, walk_H);
            }
            if (nav_mx != 0 || nav_my != 0) {
                Action na;
                na.mx = nav_mx;
                na.my = nav_my;
                add_cand(na, walk_H);
            }
            if (target_k >= 0 && !g_now.p[target_k].unknown) {
                const Player& T = g_now.p[target_k];
                for (int i = 0; i < g_now.K(); ++i) {
                    const Knife& D = g_now.kn[o.seat][i];
                    if (D.st == KN_BACK || (D.prime > 0 && D.prime <= 5)) {
                        const i64 vx = T.x + T.vx * 2 - D.x, vy = T.y + T.vy * 2 - D.y;
                        i64 ux, uy;
                        if (scale_to(vx, vy, ilen(vx, vy) + 1800, ux, uy)) {
                            Action ba;
                            if (scale_to(D.x + ux - ME.x, D.y + uy - ME.y, UNIT, ba.mx, ba.my)) {
                                add_cand(ba, cf.mode == M_FFA ? 14 : 12);
                            }
                        }
                    }
                }
            }
            Action stop_a;
            add_cand(stop_a, walk_H);
        }

        // B. 稳健踢击 + 反冲刺预判拦截踢（加 raw_d <= 1840 防 2.4m 幻觉空踢硬直自杀！）
        if ((ME.st == S_FREE || g_now.dash_moving(ME)) && ME.safe == 0) {
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !g_now.p[k].alive || g_now.p[k].unknown || !o.p[k].vis || g_now.mates(o.seat, k)) continue;
                const Player& E = g_now.p[k];
                if (g_now.invuln(k) || E.st == S_STUN || (E.st == S_FREE && E.timer > 0)) continue;
                const i64 ex = E.x + E.vx, ey = E.y + E.vy;
                const i64 d_now = ilen(E.x - ME.x, E.y - ME.y);
                const i64 d_next = ilen(ex - (ME.x + ME.vx / 2), ey - (ME.y + ME.vy / 2));
                const i64 raw_d = ilen(o.p[k].x - ME.x, o.p[k].y - ME.y);
                const i64 max_reach = g_now.dash_moving(ME) ? (cf.kick_reach + 320) : (cf.kick_reach - 60);
                const bool raw_ok = g_now.dash_moving(ME) || o.p[k].st != S_FREE || raw_d <= cf.kick_reach + 140;
                if (raw_ok && imin(d_now, d_next) <= max_reach && !wall_between(M, ME.x, ME.y, ex, ey)) {
                    Action ka;
                    scale_to(ex - ME.x, ey - ME.y, UNIT, ka.mx, ka.my);
                    ka.act = A_KICK;
                    ka.ax = ex - ME.x;
                    ka.ay = ey - ME.y;
                    if (ME.st == S_FREE && ME.rcd == 0) {
                        for (int i = 0; i < g_now.K(); ++i) {
                            const Knife& D = g_now.kn[o.seat][i];
                            if ((D.st == KN_GROUND || D.st == KN_OUT) && D.prime == 0) {
                                Action k_rec = ka;
                                k_rec.skill = SK_RECALL;
                                k_rec.arg = i;
                                cands.push_back({k_rec, 15, true});
                                break;
                            }
                        }
                    }
                    add_cand(ka, 15, true);
                }
            }
        }

        // C. 零视差精确飞刀投掷（全部减去第 4 步末真实出手圆心坐标 exact_throw_release_pos！）
        if (ME.st == S_FREE && ME.safe == 0 && ME.hand > 0 && ME.tcd == 0) {
            int thrown_targets = 0;
            for (int pass = 0; pass < 2 && thrown_targets < 2; ++pass) {
                for (int k = 0; k < o.n && thrown_targets < 2; ++k) {
                    if (k == o.seat || !g_now.p[k].alive || g_now.p[k].unknown || g_now.mates(o.seat, k)) continue;
                    if ((pass == 0) != (k == target_k)) continue;
                    const Player& E = g_now.p[k];
                    if (!o.p[k].vis && (ME.hand < 3 || ilen(E.x - ME.x, E.y - ME.y) > 5200)) continue;

                    if (E.st == S_REWIND && (E.rwx != 0 || E.rwy != 0)) {
                        i64 nrx, nry;
                        exact_throw_release_pos(cf, M, ME, nav_mx, nav_my, nrx, nry);
                        const i64 d_land = ilen(E.rwx - nrx, E.rwy - nry);
                        const i64 fly_t = imax(1LL, (d_land - 400) / imax(1LL, cf.knife_v));
                        const i64 hit_in = 4 + fly_t;
                        const i64 vuln_in = E.timer + cf.rewind_safe - 1;
                        if (d_land <= cf.range && hit_in >= vuln_in && hit_in <= vuln_in + 3 &&
                            !wall_between(M, nrx, nry, E.rwx, E.rwy)) {
                            Action la;
                            la.mx = nav_mx; la.my = nav_my;
                            la.act = A_THROW;
                            la.ax = E.rwx - nrx;
                            la.ay = E.rwy - nry;
                            add_cand(la, 15);
                        }
                        continue;
                    }

                    const i64 d = ilen(E.x - ME.x, E.y - ME.y);
                    if (d > cf.range - 250) continue;
                    ++thrown_targets;

                    const i64 to_x = E.x - ME.x, to_y = E.y - ME.y;
                    i64 sx = 0, sy = 0;
                    if (d < 3200 && E.st != S_STUN) {
                        rot_vec(to_x, to_y, -259, 966 * wt.orbit_sign, sx, sy);
                    } else {
                        rot_vec(to_x, to_y, 0, 1000 * wt.orbit_sign, sx, sy);
                    }
                    scale_to(sx, sy, UNIT, sx, sy);
                    if (!tmap.is_safe_pt(ME.x + sx / 2, ME.y + sy / 2) && tmap.is_safe_pt(ME.x - sx / 2, ME.y - sy / 2)) {
                        sx = -sx; sy = -sy;
                    }

                    i64 rel_x, rel_y;
                    exact_throw_release_pos(cf, M, ME, sx, sy, rel_x, rel_y);

                    if (E.st == S_STUN) {
                        scale_to(E.x - ME.x, E.y - ME.y, UNIT, sx, sy);
                        exact_throw_release_pos(cf, M, ME, sx, sy, rel_x, rel_y);
                        i64 stx, sty;
                        const int fly_steps = int(imax(1LL, (ilen(E.x - rel_x, E.y - rel_y) - 500) / imax(1LL, cf.knife_v)));
                        predict_stun_pos(cf, M, E, 5 + fly_steps, stx, sty);
                        if (!wall_between(M, rel_x, rel_y, stx, sty)) {
                            Action ta;
                            ta.mx = sx; ta.my = sy;
                            ta.act = A_THROW;
                            ta.ax = stx - rel_x;
                            ta.ay = sty - rel_y;
                            add_cand(ta, 15);
                        }
                        continue;
                    }

                    const i64 d_rel = ilen(E.x - rel_x, E.y - rel_y);
                    const i64 fly_steps = imax(1LL, (d_rel - 450) / imax(1LL, cf.knife_v));
                    const OppTracker& tr = wt.opp[k];
                    const i64 lead1 = 4 + (fly_steps * 2) / 3;
                    const i64 lead2 = 5 + fly_steps;
                    const i64 lead3 = 3 + fly_steps / 3;
                    const std::pair<i64, i64> aims[5] = {
                        {E.x + tr.avg_vx * lead1, E.y + tr.avg_vy * lead1},
                        {E.x + E.vx * lead2, E.y + E.vy * lead2},
                        {E.x + E.vx * lead3, E.y + E.vy * lead3},
                        {E.x + E.vx * 2, E.y + E.vy * 2},
                        {E.x, E.y}
                    };
                    for (int ai = 0; ai < 5; ++ai) {
                        const i64 ax = aims[ai].first - rel_x, ay = aims[ai].second - rel_y;
                        if (ax == 0 && ay == 0) continue;
                        i64 hx, hy;
                        if (seg_wall(M, rel_x, rel_y, aims[ai].first, aims[ai].second, hx, hy)) {
                            int objs[4];
                            const int nw = objects_at(M, hx, hy, objs, 4);
                            const bool breakable_1hp = (nw == 1 && objs[0] >= 0 && g_now.whp[objs[0]] == 1 && ME.hand >= 2 && d_rel < 5500);
                            if (!breakable_1hp) continue;
                        }
                        Action ta;
                        ta.mx = sx;
                        ta.my = sy;
                        ta.act = A_THROW;
                        ta.ax = ax;
                        ta.ay = ay;
                        add_cand(ta, 14);
                    }
                }
            }

            // 零视差拼刀格挡（CLASH）
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat) continue;
                for (int i = 0; i < g_now.K(); ++i) {
                    const Knife& D = g_now.kn[k][i];
                    if (D.st == KN_OUT) {
                        const i64 d = ilen(D.x - ME.x, D.y - ME.y);
                        if (d >= 3500 && d <= 6800 &&
                            seg_near_origin(D.x - ME.x, D.y - ME.y, D.x + D.vx * 8 - ME.x, D.y + D.vy * 8 - ME.y, 850)) {
                            i64 prx, pry;
                            exact_throw_release_pos(cf, M, ME, nav_mx, nav_my, prx, pry);
                            const i64 kx4 = D.x + rdiv(D.vx * cf.knife_v * 4, UNIT);
                            const i64 ky4 = D.y + rdiv(D.vy * cf.knife_v * 4, UNIT);
                            Action pa;
                            pa.mx = nav_mx;
                            pa.my = nav_my;
                            pa.act = A_THROW;
                            pa.ax = kx4 - prx;
                            pa.ay = ky4 - pry;
                            add_cand(pa, 12);
                            break;
                        }
                    }
                }
            }
        }

        // D. 模式自适应严格冲刺（1v1 精准抓硬直/空刀惩罚 Dash-Kick；FFA 多人混战绝不盲突人群；落点须远离深渊 >=500mm！）
        if (ME.st == S_FREE && ME.cd == 0) {
            if (target_k >= 0 && o.p[target_k].vis) {
                const Player& T = g_now.p[target_k];
                const i64 d = ilen(T.x - ME.x, T.y - ME.y);
                const bool safe_duel = (cf.mode == M_DUEL || alive_enemies <= 1);
                const bool disarmed_punish = safe_duel && (T.wcd > 15 && (T.hand == 0 || T.tcd >= 8) && T.rcd > 4 && d <= 3400);
                const bool locked_window = g_now.overload_safe(ME) || disarmed_punish ||
                                           (safe_duel && (T.st == S_KICKED || (T.st == S_THROWN && T.hand == 0 && d <= 3600)));
                if (locked_window && d >= 1800 && d <= 4400 && T.st != S_STUN) {
                    Action da;
                    scale_to(T.x + T.vx * 2 - ME.x, T.y + T.vy * 2 - ME.y, UNIT, da.ax, da.ay);
                    const i64 lx = ME.x + da.ax * 3, ly = ME.y + da.ay * 3;
                    if (tmap.is_safe_pt(lx, ly) && tmap.pit_dist_mm(lx, ly) >= 500 && !wall_between(M, ME.x, ME.y, lx, ly)) {
                        da.mx = da.ax;
                        da.my = da.ay;
                        da.act = A_DASH;
                        add_cand(da, 15, true);
                    }
                }
            }
            for (int d = 0; d < DIRS16; d += 4) {
                Action da;
                da.ax = DIR16_X[d];
                da.ay = DIR16_Y[d];
                const i64 lx = ME.x + da.ax * 3, ly = ME.y + da.ay * 3;
                if (lx > cf.body_r && ly > cf.body_r && lx < M.width() - cf.body_r && ly < M.height() - cf.body_r &&
                    tmap.is_safe_pt(lx, ly) && tmap.pit_dist_mm(lx, ly) >= 500 && !wall_between(M, ME.x, ME.y, lx, ly)) {
                    da.mx = da.ax;
                    da.my = da.ay;
                    da.act = A_DASH;
                    add_cand(da, 11, false);
                }
            }
        }

        // E. 自身回溯
        if (ME.wcd == 0 && !ME.rw_on && (ME.st == S_FREE || (cf.rewind_back > 0 && cf.rewind_any)) && ME.st != S_REWIND) {
            if (cell_of_point(cf, M, ME.rwx, ME.rwy, o.t) != C_PIT) {
                Action ra;
                ra.skill = SK_REWIND;
                cands.push_back({ra, 15, false});
            }
        }

        i64 best_score = std::numeric_limits<i64>::min();
        best_act = cands[0].a;
        for (const Cand& c : cands) {
            const i64 sc = evaluate_candidate(g_now, g_para, free_survives_para, close_danger, o, c.a, target_k, c.horizon, c.allow_combo, nav_mx, nav_my);
            if (sc > best_score) {
                best_score = sc;
                best_act = c.a;
            }
        }

        wt.record_self_act(o.t, best_act);
        return best_act;
    }
};

}  // namespace

NINJA_MAIN(Bot)
