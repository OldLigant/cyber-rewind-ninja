// player.cpp —— 回溯忍者：基于引擎前推的一步搜索 + 回溯收割
#include "ninja.hpp"
#include <cmath>
#include <climits>
#include <queue>
#include <vector>
using namespace ninja;

namespace {
const int ND = 16;
#ifndef THROW_SAFE_D
#define THROW_SAFE_D 4000
#endif
struct Res {
    bool dead = false;
    int deadStep = 99;
    bool stun = false, pitKick = false;
    i64 gain = 0, ev = 0;
    i64 clear = 99999, pdef = 0;
    int kicked = 0, killed = 0;
};
struct Plan {
    Action first;
    i64 mx = 0, my = 0;
    int stopAfter = 99;
};
// type: 0 默认（保持速度） 1 凶狠（能回溯就回溯、能踢就踢） 2 左横移 4 右横移 5 远离我 3 停下 6 固定方向
struct Scn {
    int type = 0;
    int tgt = -1;
    i64 dx = 0, dy = 0;
    int react = 3;
};
}  // namespace

struct Bot {
    int me = 0, n = 2;
    i64 dcos[ND], dsin[ND];
    i64 lsx[MAXP], lsy[MAXP], lst[MAXP];
    i64 bvx[MAXP], bvy[MAXP];
    bool ghost[MAXP] = {};
    i64 seenWcd[MAXP], seenWcdT[MAXP];
    int pendIdx[MAXP];
    i64 pendRho[MAXP];
    i64 kickCmdT = -1000;
    int kickMask = 0;
    i64 lastThrowT = -1000;
    int lastDir = -1;
    u64 rs = 88172645463325252ULL;
    std::vector<int> pitD, field;
    int nx = 0, ny = 0;
    i64 fieldT = -1000;
    long simSteps = 0;
    int tgt = -1;
    i64 Rstar = 4200;
    bool armed = true;
    i64 ampW = 0;
    int denyK = -1;
    bool holder = false, contest = false;
    bool keepLast = true;
    i64 clCap = 100000;
    int guessCnt = 0;

    u64 rnd() {
        rs ^= rs << 7;
        rs ^= rs >> 9;
        return rs;
    }

    void init(const GameInfo& gi) {
        for (int i = 0; i < ND; ++i) {
            const double ang = 2.0 * 3.14159265358979323846 * i / ND;
            dcos[i] = (i64)std::llround(std::cos(ang) * 1000);
            dsin[i] = (i64)std::llround(std::sin(ang) * 1000);
        }
        me = gi.seat;
        n = gi.n;
        for (int k = 0; k < MAXP; ++k) {
            lsx[k] = gi.spx[k];
            lsy[k] = gi.spy[k];
            lst[k] = 0;
            bvx[k] = bvy[k] = 0;
            seenWcd[k] = gi.cfg.rewind_start;
            seenWcdT[k] = 0;
        }
        rs ^= (u64)(gi.spx[me] * 31 + gi.spy[me] * 17 + me * 977);
        buildPit(gi);
    }

    void buildPit(const GameInfo& gi) {
        const Map& M = gi.M();
        nx = M.nx;
        ny = M.ny;
        pitD.assign((size_t)nx * ny, 2500);
        for (int y = 0; y < ny; ++y)
            for (int x = 0; x < nx; ++x) {
                i64 best = 2500;
                for (int dy = -5; dy <= 5; ++dy)
                    for (int dx = -5; dx <= 5; ++dx) {
                        if (M.at(x + dx, y + dy) != C_PIT) continue;
                        const i64 gx = imax(0, iabs(dx) * CELL - CELL / 2), gy = imax(0, iabs(dy) * CELL - CELL / 2);
                        const i64 d = ilen(gx, gy);
                        if (d < best) best = d;
                    }
                pitD[(size_t)y * nx + x] = (int)best;
            }
    }
    int pitAt(i64 x, i64 y) const {
        const int cx = cell_index(x), cy = cell_index(y);
        if (cx < 0 || cy < 0 || cx >= nx || cy >= ny) return 0;
        return pitD[(size_t)cy * nx + cx];
    }
    int fieldAt(i64 x, i64 y) const {
        const int cx = cell_index(x), cy = cell_index(y);
        if (cx < 0 || cy < 0 || cx >= nx || cy >= ny || field.empty()) return -1;
        return field[(size_t)cy * nx + cx];
    }
    void buildField(const GameInfo& gi, i64 tx, i64 ty) {
        const Map& M = gi.M();
        field.assign((size_t)nx * ny, -1);
        auto pass = [&](int x, int y) {
            if (!M.inside(x, y)) return false;
            const int c = M.at(x, y);
            if (c != C_FLOOR && c != C_GRASS) return false;
            const bool L = M.at(x - 1, y) == C_WALL, R = M.at(x + 1, y) == C_WALL, U = M.at(x, y - 1) == C_WALL, D = M.at(x, y + 1) == C_WALL;
            if ((L && R) || (U && D)) return false;
            return true;
        };
        int sx = (int)iclamp(cell_index(tx), 0, nx - 1), sy = (int)iclamp(cell_index(ty), 0, ny - 1);
        if (!pass(sx, sy)) {
            int bd = 1 << 30, bx = -1, by = -1;
            for (int dy = -3; dy <= 3; ++dy)
                for (int dx = -3; dx <= 3; ++dx)
                    if (pass(sx + dx, sy + dy) && dx * dx + dy * dy < bd) bd = dx * dx + dy * dy, bx = sx + dx, by = sy + dy;
            if (bx < 0) return;
            sx = bx;
            sy = by;
        }
        typedef std::pair<int, int> PI;
        std::priority_queue<PI, std::vector<PI>, std::greater<PI>> pq;
        field[(size_t)sy * nx + sx] = 0;
        pq.push(PI(0, sy * nx + sx));
        while (!pq.empty()) {
            const PI top = pq.top();
            pq.pop();
            const int id = top.second, dv = top.first;
            if (dv != field[(size_t)id]) continue;
            const int x = id % nx, y = id / nx;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (!dx && !dy) continue;
                    const int a = x + dx, b = y + dy;
                    if (!pass(a, b)) continue;
                    if (dx && dy && (!pass(x + dx, y) || !pass(x, y + dy))) continue;
                    int cost = (dx && dy) ? 707 : 500;
                    const int nid = b * nx + a;
                    if (pitD[(size_t)nid] < 300) cost *= 3;
                    else if (M.at(a - 1, b) == C_WALL || M.at(a + 1, b) == C_WALL || M.at(a, b - 1) == C_WALL || M.at(a, b + 1) == C_WALL) cost *= 2;
                    const int nd = dv + cost;
                    if (field[(size_t)nid] < 0 || nd < field[(size_t)nid]) {
                        field[(size_t)nid] = nd;
                        pq.push(PI(nd, nid));
                    }
                }
        }
    }

    static i64 segDist(i64 px, i64 py, i64 ax, i64 ay, i64 bx, i64 by, bool& inside) {
        const i64 dx = bx - ax, dy = by - ay;
        const i64 L2 = dx * dx + dy * dy;
        inside = false;
        if (L2 == 0) return ilen(px - ax, py - ay);
        const i64 t = (px - ax) * dx + (py - ay) * dy;
        if (t <= 0) return ilen(px - ax, py - ay);
        if (t >= L2) return ilen(px - bx, py - by);
        inside = true;
        const i64 cr = (px - ax) * dy - (py - ay) * dx;
        return iabs(cr) / imax(1, isqrt(L2));
    }
    int knivesOut(const Game& g, int k) const {
        int c = 0;
        for (int i = 0; i < g.K(); ++i)
            if (g.kn[k][i].st == KN_OUT || g.kn[k][i].st == KN_GROUND) ++c;
        return c;
    }

    Action enemyAct(const Game& g, int k, int s, const Scn& sc) const {
        Action a;
        const Player& P = g.p[k];
        const Player& M = g.p[me];
        i64 mx = bvx[k], my = bvy[k];
        if (sc.type >= 2 && (sc.tgt < 0 || sc.tgt == k) && s >= sc.react) {
            const i64 rx = P.x - M.x, ry = P.y - M.y;
            switch (sc.type) {
                case 2: mx = -ry; my = rx; break;
                case 4: mx = ry; my = -rx; break;
                case 5: mx = rx; my = ry; break;
                case 3: mx = my = 0; break;
                default: mx = sc.dx; my = sc.dy; break;
            }
        }
        if (ghost[k]) {
            if ((sc.type == 1 || sc.type == 7) && s == sc.react && P.wcd == 0 && !P.rw_on && P.st != S_REWIND && knivesOut(g, k) > 0) a.skill = SK_REWIND;
            return a;
        }
        // 7：照常走，到第 react 步按回溯（检查"我这一步之后会不会被他的回位带刀扫到"）
        if (sc.type == 7 && s == sc.react && P.wcd == 0 && !P.rw_on && P.st != S_REWIND && P.hn >= 1 && knivesOut(g, k) > 0) {
            a.skill = SK_REWIND;
            return a;
        }
        if (sc.type == 1) {
            const i64 rx = M.x - P.x, ry = M.y - P.y;
            const i64 d2 = rx * rx + ry * ry;
            if (P.st == S_DASH && g.dash_moving(P) && d2 < 2450LL * 2450LL && P.safe == 0) {
                a.act = A_KICK;
                a.ax = rx;
                a.ay = ry;
                return a;
            }
            if (s == sc.react) {
                if (P.wcd == 0 && !P.rw_on && P.st != S_REWIND && P.hn >= 1 && knivesOut(g, k) > 0) {
                    a.skill = SK_REWIND;
                    return a;
                }
                if (P.st == S_FREE && P.safe == 0 && d2 < 2700LL * 2700LL) {
                    a.act = A_KICK;
                    a.ax = rx + M.vx * 2;
                    a.ay = ry + M.vy * 2;
                }
            }
            if (s < sc.react && P.st == S_FREE && d2 < 4500LL * 4500LL) mx = rx, my = ry;
            // 冲刺接踢：离得不远、冲刺好了，就按"现在冲过来"算
            if (sc.react > 0 && s == 0 && P.st == S_FREE && P.cd == 0 && d2 < 5200LL * 5200LL && d2 > 2000LL * 2000LL) {
                a.act = A_DASH;
                a.ax = rx + M.vx * 4;
                a.ay = ry + M.vy * 4;
                return a;
            }
        }
        if (mx || my) {
            i64 ux, uy;
            if (scale_to(mx, my, 1000, ux, uy)) {
                if (cell_of_point(g.cf, *g.map, P.x + ux * 4 / 10, P.y + uy * 4 / 10, g.t) == C_PIT) ux = uy = 0;
                a.mx = ux;
                a.my = uy;
            }
        }
        return a;
    }

    // 点到最近的某类格子的距离（毫米，封顶 cap）
    static i64 cellDistPt(const Map& M, int type, i64 x, i64 y, int rad, i64 cap) {
        const int cx = cell_index(x), cy = cell_index(y);
        i64 best = cap * cap;
        for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx) {
                if (M.at(cx + dx, cy + dy) != type) continue;
                const i64 x0 = (i64)(cx + dx) * CELL, y0 = (i64)(cy + dy) * CELL;
                const i64 ex = x < x0 ? x0 - x : (x > x0 + CELL ? x - x0 - CELL : 0);
                const i64 ey = y < y0 ? y0 - y : (y > y0 + CELL ? y - y0 - CELL : 0);
                const i64 d2 = ex * ex + ey * ey;
                if (d2 < best) best = d2;
            }
        return isqrt(best);
    }

    i64 posEval(const Game& g) const {
        const Player& M = g.p[me];
        i64 ev = 0;
        const i64 pd = cellDistPt(*g.map, C_PIT, M.x, M.y, 3, 1500);
        if (pd < 1400) ev -= (1400 - pd) * 3 / 10;
        const i64 wd = cellDistPt(*g.map, C_WALL, M.x, M.y, 2, 1000);
        if (wd < 800) ev -= (800 - wd) * 5 / 10;
        for (int k = 0; k < n; ++k) {
            if (k == me || !g.p[k].alive) continue;
            const Player& P = g.p[k];
            const bool known = !ghost[k];
            const i64 ex = P.x, ey = P.y;
            const i64 d = ilen(ex - M.x, ey - M.y);
            if (known) {
                const bool busy = P.st == S_STUN || P.st == S_KICKED || P.st == S_REWIND;
                i64 cl = (P.cd == 0 && M.wcd > 0) ? 4400 : 3700;
                if (P.amp > 0) cl = 6500;  // 过载中的人跑得比我快、还会来踢：离远点
                if (M.amp > 0) cl = M.amp > g.cf.amp_dur - g.cf.amp_safe ? 0 : 2400;
                if (k == denyK) cl = 0;
                cl = imin(cl, clCap);
                if (holder) cl = imin(cl, 2000);
                if (contest) cl = imin(cl, 1300);
                if (!busy && d < cl) ev -= (cl - d) * 5 / 10;
                // 被他踢一脚会滑进坑的位置
                if (!busy && d < 5000 && d > 0 && M.wcd > 0) {
                    const i64 sx = M.x + (M.x - ex) * 2800 / d, sy = M.y + (M.y - ey) * 2800 / d;
                    if (cell_of_point(g.cf, *g.map, sx, sy, g.t) == C_PIT) ev -= d < 3500 ? 500 : 250;
                }
                // 我的刀和他对齐：回溯 / 回位收割的准备
                for (int i = 0; i < g.K(); ++i) {
                    const Knife& D = g.kn[me][i];
                    if (D.st != KN_GROUND && D.st != KN_BACK && D.st != KN_OUT) continue;
                    bool in;
                    const i64 al = segDist(P.x, P.y, D.x, D.y, M.x, M.y, in);
                    if (!in || al >= 1500) continue;
                    const i64 w = (D.st == KN_BACK || D.prime > 0) ? 45 : (M.wcd <= 30 ? 30 : 10);
                    ev += (1500 - al) * w / 100;
                }
            }
            // 他的刀和他之间的连线：危险区
            for (int i = 0; i < g.K(); ++i) {
                const Knife& D = g.kn[k][i];
                if (D.st != KN_GROUND && D.st != KN_BACK && D.st != KN_OUT) continue;
                bool in;
                if ((!known || P.wcd <= 5) && !contest) {  // 主人随时能回溯的刀就是地雷：离它近了来不及反应
                    const i64 dk = ilen(D.x - M.x, D.y - M.y);
                    if (dk < 3000) ev -= (3000 - dk) * (known ? 6 : 12) / 100;
                }
                const i64 ds = segDist(M.x, M.y, D.x, D.y, ex, ey, in);
                if (ds >= 1300) continue;
                const i64 w = (D.st == KN_BACK || D.prime > 0) ? 45 : ((known && P.wcd > 25) ? 12 : 35);
                ev -= (1300 - ds) * w / 100;
            }
            if (k == tgt) {
                const int fd = fieldAt(M.x, M.y);
                i64 dn = d;
                if (fd >= 0) dn = imax(d, (i64)fd);
                else dn = d + 4000;
                ev -= iabs(dn - Rstar) * 12 / 100;
                if (known && d < 9000) {
                    const bool los = !wall_between(*g.map, M.x, M.y, ex, ey);
                    if (armed && los) ev += 120;
                    if (!armed && !los) ev += 150;
                }
            } else if (n > 2) {
                if (d < 5000) ev -= (5000 - d) * 5 / 100;
            }
        }
        if (ampW > 0) {
            const i64 da = ilen(g.amp_x() - M.x, g.amp_y() - M.y);
            ev -= imin(da, 12000) * ampW / 100;
            ev += M.hold * 15 + (M.amp > 0 ? 600 : 0);
        }
        return ev;
    }

    // 我现在按 pl 行动，对手在第 react 步按回溯：会不会被扫到（留 0.9 米余量）
    bool sweepSafe(const Game& g, const Plan& pl, int react, int H) {
        Scn sc;
        sc.type = 7;
        sc.react = react;
        Game gg = g;
        Res rr;
        run(gg, pl, sc, H, rr, false, true);
        return !rr.dead && rr.clear >= 900;
    }

    // 前面是坑就停下（推演里和真正输出的动作都用它，保证一致）
    void guard(const Game& g, const Player& P, i64& mx, i64& my) const {
        if (!mx && !my) return;
        i64 ux, uy;
        if (!scale_to(mx, my, 1000, ux, uy)) return;
        const i64 a1 = P.amp > 0 ? 42 : 28, a2 = P.amp > 0 ? 70 : 50;
        if (cell_of_point(g.cf, *g.map, P.x + ux * a1 / 100, P.y + uy * a1 / 100, g.t) == C_PIT ||
            cell_of_point(g.cf, *g.map, P.x + ux * a2 / 100, P.y + uy * a2 / 100, g.t) == C_PIT)
            mx = my = 0;
    }

    void run(Game& g, const Plan& pl, const Scn& sc, int H, Res& r, bool wantEv, bool wantClear = false) {
        Action acts[MAXP];
        const i64 score0 = g.p[me].score;
        const bool stun0 = g.p[me].st == S_STUN;
        int alive0 = 0;
        for (int k = 0; k < n; ++k)
            if (g.p[k].alive) alive0 |= 1 << k;
        i64 evs = 0;
        int nev = 0;
        i64 kx[MAXP][MAXK], ky[MAXP][MAXK];
        bool kf[MAXP][MAXK];
        wantClear = wantClear || wantEv;
        for (int s = 0; s < H; ++s) {
            if (wantClear)
                for (int k = 0; k < n; ++k)
                    for (int i = 0; i < g.K(); ++i) {
                        kf[k][i] = k != me && knife_flying(g.kn[k][i].st);
                        kx[k][i] = g.kn[k][i].x;
                        ky[k][i] = g.kn[k][i].y;
                    }
            for (int k = 0; k < n; ++k) {
                if (k == me) {
                    if (s == 0) acts[k] = pl.first;
                    else {
                        acts[k] = Action();
                        if (s < pl.stopAfter) {
                            acts[k].mx = pl.mx;
                            acts[k].my = pl.my;
                        }
                    }
                    guard(g, g.p[me], acts[k].mx, acts[k].my);
                } else if (g.p[k].alive && !g.p[k].unknown) acts[k] = enemyAct(g, k, s, sc);
                else acts[k] = Action();
            }
            g.over = false;
            g.step(acts);
            ++simSteps;
            const Player& M = g.p[me];
            if (!M.alive) {
                r.dead = true;
                r.deadStep = s;
                break;
            }
            if (M.st == S_STUN && !stun0 && !r.stun) {
                r.stun = true;
                const i64 ex = M.x + M.vx * 466 / 100, ey = M.y + M.vy * 466 / 100;
                if (cell_of_point(g.cf, *g.map, ex, ey, g.t) == C_PIT) r.pitKick = true;
            }
            for (int k = 0; k < n; ++k)
                if (k != me && g.p[k].st == S_STUN && g.p[k].kicked_by == me) r.kicked |= 1 << k;
            if (wantClear) {
                if (!g.invuln(me))
                    for (int k = 0; k < n; ++k)
                        for (int i = 0; i < g.K(); ++i)
                            if (kf[k][i]) {
                                bool in;
                                const i64 d = segDist(M.x, M.y, kx[k][i], ky[k][i], g.kn[k][i].x, g.kn[k][i].y, in);
                                if (d < r.clear) r.clear = d;
                                // 还没出手的那一刀：出手点会随他起手时的走位横移，多留这么宽
                                if (i == pendIdx[k] && pendRho[k] > 0) {
                                    const i64 need = g.cf.body_r + g.cf.knife_r + pendRho[k] + 60;
                                    if (need - d > r.pdef) r.pdef = need - d;
                                }
                            }
                if (wantEv && (s == 3 || s == H - 1)) {
                    evs += posEval(g);
                    ++nev;
                }
            }
        }
        r.gain = g.p[me].score - score0;
        for (int k = 0; k < n; ++k)
            if (k != me && ((alive0 >> k) & 1) && !g.p[k].alive) r.killed |= 1 << k;
        r.ev = nev ? evs / nev : 0;
    }

    void advance(Game& g, const Obs& o) {
        const int N = (int)g.cf.delay;
        if (N <= 0) return;
        const Player saveMe = g.p[me];
        Knife saveK[MAXK];
        for (int i = 0; i < MAXK; ++i) {
            saveK[i] = g.kn[me][i];
            if (g.kn[me][i].st != KN_GONE) {
                g.kn[me][i].st = KN_HAND;
                g.kn[me][i].prime = 0;
            }
        }
        g.p[me].unknown = 1;
        Action acts[MAXP];
        Scn sc;
        for (int s = 0; s < N; ++s) {
            for (int k = 0; k < n; ++k) {
                if (k != me && g.p[k].alive && !g.p[k].unknown) acts[k] = enemyAct(g, k, 0, sc);
                else acts[k] = Action();
            }
            g.over = false;
            g.step(acts);
            ++simSteps;
        }
        g.p[me] = saveMe;
        for (int i = 0; i < MAXK; ++i) g.kn[me][i] = saveK[i];
        g.t = o.t;
        g.amp_on = o.amp_on;
        g.amp_next = o.amp_next;
        g.over = false;
    }

    Action decide(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        me = o.seat;
        n = o.n;
        simSteps = 0;
        const Player& ME = o.me();
        Action a;
        if (!ME.alive) return a;
        for (int k = 0; k < n; ++k) {
            const Player& P = o.p[k];
            bvx[k] = bvy[k] = 0;
            if (k == me || !P.alive || !P.vis) continue;
            lsx[k] = P.x;
            lsy[k] = P.y;
            lst[k] = o.t;
            if (P.st == S_FREE || P.st == S_THROWN) {
                if (ilen(P.vx, P.vy) >= 60) bvx[k] = P.vx, bvy[k] = P.vy;
            }
        }
        for (int k = 0; k < n; ++k) {
            pendIdx[k] = -1;
            pendRho[k] = 0;
            const Player& P = o.p[k];
            if (k == me || !P.alive || !P.vis || P.st != S_THROW) continue;
            for (int i = 0; i < cf.knives; ++i)
                if (o.kn[k][i].st == KN_HAND) {
                    pendIdx[k] = i;
                    break;
                }
            i64 vh = cf.run_v * cf.throw_move / 100;
            if (P.amp > 0) vh = vh * cf.amp_speed / 100;
            pendRho[k] = vh * imax(1, P.timer);
        }
        Game g(gi, o);
        // 对手有一刀正在起手时，推演里不指望刀撞刀：他出手点稍微一偏就撞不上，按"他的刀不会被我的刀拦下"来躲。
        // 其余时候在飞的刀位置是确定的，照常算相撞（全程关掉实测一对一更差）。
        for (int k = 0; k < n; ++k)
            if (pendIdx[k] >= 0) g.cf.clash = 0;
        for (int k = 0; k < n; ++k)
            if (k != me && o.p[k].alive && o.p[k].vis && o.p[k].st == S_STUN && ((kickMask >> k) & 1) && o.t - kickCmdT <= 36) g.p[k].kicked_by = me;
        // 看不见的对手：按最后出现的位置放一个"幽灵"——打不中、不会动，但会按回溯把刀带回去
        for (int k = 0; k < n; ++k) {
            ghost[k] = false;
            const Player& Q = o.p[k];
            if (k == me || !Q.alive) continue;
            if (Q.vis) {
                seenWcd[k] = Q.wcd;
                seenWcdT[k] = o.t;
                continue;
            }
            Player& P = g.p[k];
            ghost[k] = true;
            P.unknown = 0;
            P.x = P.px = lsx[k];
            P.y = P.py = lsy[k];
            P.st = S_FREE;
            P.safe = 100000;
            P.wcd = imax(0, seenWcd[k] - (o.t - seenWcdT[k]));
            P.hn = 1;
            P.hx[0] = P.x;
            P.hy[0] = P.y;
            P.rwx = P.x;
            P.rwy = P.y;
            i64 h = 0;
            for (int i = 0; i < g.K(); ++i)
                if (g.kn[k][i].st == KN_HAND) {
                    ++h;
                    g.kn[k][i].x = P.x;
                    g.kn[k][i].y = P.y;
                }
            P.hand = h;
        }
        // 对手的回溯路线不全时（中途看不见过），把已知的落点补在最前面
        for (int k = 0; k < n; ++k) {
            Player& P = g.p[k];
            if (k == me || !P.alive || P.unknown) continue;
            if (!(P.rwx || P.rwy)) continue;
            if (P.hn >= 1 && P.hn <= cf.rewind_back && P.hn < MAXH - 1 && (P.hx[0] != P.rwx || P.hy[0] != P.rwy)) {
                for (i64 i = P.hn; i > 0; --i) P.hx[i] = P.hx[i - 1], P.hy[i] = P.hy[i - 1];
                P.hx[0] = P.rwx;
                P.hy[0] = P.rwy;
                ++P.hn;
            }
        }
#ifdef DBG
        if (o.t >= DBG && o.t <= DBG + 6) {
            const int e = 1 - me;
            std::cerr << o.t << " OBS e: vis=" << o.p[e].vis << " st=" << o.p[e].st << " tm=" << o.p[e].timer << " pos=" << o.p[e].x << "," << o.p[e].y << " a=" << o.p[e].ax << "," << o.p[e].ay << " ghost=" << ghost[e] << " kn0=" << o.kn[e][0].st << "\n";
        }
#endif
        advance(g, o);
#ifdef DBG
        if (o.t >= DBG && o.t <= DBG + 6) {
            const int e = 1 - me;
            std::cerr << o.t << " ADV e: st=" << g.p[e].st << " tm=" << g.p[e].timer << " pos=" << g.p[e].x << "," << g.p[e].y << " kn0=" << g.kn[e][0].st << " at " << g.kn[e][0].x << "," << g.kn[e][0].y << " v=" << g.kn[e][0].vx << "," << g.kn[e][0].vy << " alive=" << g.p[e].alive << " unk=" << g.p[e].unknown << "\n";
        }
#endif
        const Player& M0 = g.p[me];

        // ---- 目标
        int nKnown = 0;
        tgt = -1;
        i64 bd = LLONG_MAX;
        for (int k = 0; k < n; ++k) {
            if (k == me || !g.p[k].alive) continue;
            const bool known = !ghost[k];
            if (known) ++nKnown;
            const i64 ex = g.p[k].x, ey = g.p[k].y;
            i64 d = ilen(ex - M0.x, ey - M0.y);
            if (!known) d += 3000;
            if (d < bd) bd = d, tgt = k;
        }
        int myOut = 0, myGround = 0;
        for (int i = 0; i < g.K(); ++i) {
            if (g.kn[me][i].st == KN_OUT || g.kn[me][i].st == KN_GROUND) ++myOut;
            if (g.kn[me][i].st == KN_GROUND) ++myGround;
        }
        bool backSoon = false;
        for (int i = 0; i < g.K(); ++i)
            if (g.kn[me][i].st == KN_BACK || g.kn[me][i].prime > 0) backSoon = true;
        armed = ME.hand > 0 || backSoon;
        // 只剩两个人（一对一，或者四人局打到最后）：按一对一的打法来
        int aliveCnt = 0;
        for (int k = 0; k < n; ++k) aliveCnt += g.p[k].alive ? 1 : 0;
        const bool duel = aliveCnt == 2;
        keepLast = !duel;  // 一对一里留刀会让地上的刀变少、回位带刀变少（实测没有好处），只在人多时留
        Rstar = armed ? (!duel ? 6000 : 6300) : 7500;
        if (tgt >= 0 && !ghost[tgt]) {
            const Player& T = g.p[tgt];
            bool tOut = false;
            for (int i = 0; i < g.K(); ++i)
                if (g.kn[tgt][i].st != KN_HAND && g.kn[tgt][i].st != KN_GONE) tOut = true;
            if (armed && T.hand == 0 && !tOut) Rstar = 4200;
            if (!armed && ME.wcd <= 5 && myOut > 0) Rstar = 5500;
        }
        // 只剩两个人还迟迟分不出胜负：越拖越往前压（打满时限双方名次分都是 0）
        int aliveN = 0;
        for (int k = 0; k < n; ++k) aliveN += g.p[k].alive ? 1 : 0;
        clCap = 100000;
        // 只剩一个对手、又很久没看见他：别干等（双方都等就是打满时限 0 分），去他最后出现的地方找；到了还没人就换个地方找
        if (tgt >= 0 && ghost[tgt] && nKnown == 0 && (aliveN == 2 || o.t > cf.steps / 2)) {
            const i64 unseen = o.t - lst[tgt];
            if (unseen > 40) {
                Rstar = 1200;
                const i64 dg = ilen(lsx[tgt] - M0.x, lsy[tgt] - M0.y);
                if (unseen > 60 && dg < 1900) {
                    const i64 cx = gi.M().width() / 2, cy = gi.M().height() / 2;
                    i64 gx = 0, gy = 0;
                    int cnt = 0;
                    for (int i = 0; i < g.K(); ++i)
                        if (g.kn[tgt][i].st == KN_GROUND) gx += g.kn[tgt][i].x, gy += g.kn[tgt][i].y, ++cnt;
                    i64 px = cx, py = cy;
                    const int mode = guessCnt % 4;
                    if (mode == 0 && cnt > 0) px = gx / cnt, py = gy / cnt;
                    else if (mode == 1) px = cx, py = cy;
                    else if (mode == 2) px = 2 * cx - M0.x, py = 2 * cy - M0.y;
                    else px = gi.spx[tgt], py = gi.spy[tgt];
                    ++guessCnt;
                    lsx[tgt] = iclamp(px, 600, gi.M().width() - 600);
                    lsy[tgt] = iclamp(py, 600, gi.M().height() - 600);
                    g.p[tgt].x = g.p[tgt].px = lsx[tgt];
                    g.p[tgt].y = g.p[tgt].py = lsy[tgt];
                    fieldT = -1000;
                }
            }
        }
        if (armed && aliveN == 2 && o.t > cf.steps - 500) {  // 试过更早就前压：对同样谨慎的对手反而输得多，只留最后 25 秒
            Rstar = imin(Rstar, 3400);
            clCap = 3700;
        }
        // 过载装置：附近没人、或者对手离得远时去拿
        ampW = 0;
        holder = false;
        contest = false;
        int ampHolder = -1;
        if (o.amp_on || (o.amp_next >= 0 && o.amp_next - o.t < 90)) {
            const i64 ax = g.amp_x(), ay = g.amp_y();
            const i64 myd = ilen(ax - M0.x, ay - M0.y);
            i64 ed = LLONG_MAX, edHold = 0;
            for (int k = 0; k < n; ++k) {
                if (k == me || !g.p[k].alive) continue;
                const bool known = !ghost[k];
                const i64 ex = g.p[k].x, ey = g.p[k].y;
                const i64 dk = ilen(ex - ax, ey - ay);
                if (dk < ed) ed = dk, edHold = known ? g.p[k].hold : 0;
                if (known && o.amp_on && dk <= cf.amp_r + 300) ampHolder = k;
            }
            if (duel) {
                if (!o.amp_on) ampW = 14;  // 提前去中心占位
                else if (myd < ed + 600 || myd <= cf.amp_r) ampW = 22;
                else if (armed) ampW = 5;
                holder = o.amp_on && myd <= cf.amp_r + 400;
                // 争夺模式：装置在场（或马上出现）而我不比对手远——豁出去站上去，不怕挨踢
                // 装置在场时：只要我能赶在他读完条之前挤进圈里，就去（不管手里有没有刀）
                bool inTime = false;
                if (o.amp_on) {
                    const i64 rv = imax(1, cf.run_v);
                    const i64 myT = imax(0, myd - cf.amp_r) / rv;
                    const i64 thT = ed <= cf.amp_r ? cf.amp_hold - edHold : (ed - cf.amp_r) / rv + cf.amp_hold;
                    inTime = myT < thT + 2;
                }
                const bool tgtGhost = tgt >= 0 && ghost[tgt];
                if (inTime || ((o.amp_on || o.amp_next - o.t < 60) && (myd < ed + 800 || myd <= cf.amp_r || tgtGhost))) {
                    contest = true;
                    ampW = 60;  // 先拿到装置的一方本地胜率八九成：这一项要压过其它站位考虑
                }
            } else {
                if (myd + 1500 < ed) ampW = 28;
                else if (myd < ed) ampW = 8;
            }
        }
        // 没见过的地图上正中万一是坑或障碍物：不去
        if (!standable(gi, g.amp_x(), g.amp_y(), o.t) || circle_hits_wall(gi.M(), cf.body_r, g.amp_x(), g.amp_y())) {
            ampW = 0;
            contest = false;
            holder = false;
            ampHolder = -1;
        }
        if (ME.amp > 0) Rstar = imin(Rstar, 3200);
        denyK = -1;
        if (ampHolder >= 0 && duel) {  // 他站在装置上：挤进去不让他读条，够得着就踢
            tgt = ampHolder;
            denyK = ampHolder;
            Rstar = 900;
            ampW = 60;
            contest = true;
        } else if (ampHolder >= 0 && armed) {
            tgt = ampHolder;
            Rstar = imin(Rstar, 3800);
        }
        if (tgt >= 0 && (o.t - fieldT >= 4 || field.empty())) {
            const bool known = !g.p[tgt].unknown;
            buildField(gi, known ? g.p[tgt].x : lsx[tgt], known ? g.p[tgt].y : lsy[tgt]);
            fieldT = o.t;
        }

        // ---- 移动：17 个方向各推 H 步
        const int H = 13;
        bool sweepArmed = false, kickArmed = false;
        for (int k = 0; k < n; ++k) {
            if (k == me || !g.p[k].alive || g.p[k].unknown) continue;
            const Player& P = g.p[k];
            if (P.wcd <= 3 && !P.rw_on && P.st != S_REWIND && knivesOut(g, k) > 0) sweepArmed = true;
            if (!ghost[k] && (P.st == S_FREE || P.st == S_DASH) && ilen(P.x - M0.x, P.y - M0.y) < 4800) kickArmed = true;
        }
        const bool aggr = sweepArmed || kickArmed;
        Scn sDef, sAgg0, sAgg4;
        sAgg0.type = 1;
        sAgg0.react = 0;
        sAgg4.type = 1;
        sAgg4.react = 4;
        i64 bestSc = LLONG_MIN;
        int bestC = ND, nB0dead = 0, nDeadA = 0;
        bool bestDead = false;
        i64 scs[ND + 9];
        bool deadA[ND + 9];
        const int NC = holder ? ND + 9 : ND + 1;  // 站在装置上时多 8 个"走 3 步就停"的小步躲避
        for (int c = 0; c < NC; ++c) {
            Plan pl;
            if (c < ND) pl.mx = dcos[c], pl.my = dsin[c];
            else if (c > ND) pl.mx = dcos[(c - ND - 1) * 2], pl.my = dsin[(c - ND - 1) * 2], pl.stopAfter = 3;
            pl.first.mx = pl.mx;
            pl.first.my = pl.my;
            Game gg = g;
            Res ra;
            run(gg, pl, sDef, H, ra, true);
            i64 sc = ra.ev + ra.gain * 400;
            deadA[c] = ra.dead;
            if (ra.dead) sc -= 100000 - ra.deadStep * 1000, ++nB0dead, ++nDeadA;
            else {
                if (ra.clear < 1150) sc -= (1150 - ra.clear) * 3 / 2;
                sc -= ra.pdef * 25;
            }
            if (ra.stun) sc -= 600;
            if (ra.pitKick) sc -= 5000;
            if (aggr && !ra.dead) {
                Game g2 = g;
                Res rb;
                run(g2, pl, sAgg0, H, rb, false, true);
                // 对手此刻按回溯：刀离我不到 1 米就算躲不开（他的位置和路线我只知道个大概）
                if (rb.dead || rb.clear < 1000) sc -= 3000 - (rb.dead ? rb.deadStep * 50 : 600) + (1000 - imin(rb.clear, 1000)), ++nB0dead;
                else {
                    if (rb.clear < 1600) sc -= (1600 - rb.clear);
                    if (rb.pitKick) sc -= 4000;
                    else if (rb.stun) sc -= contest ? 200 : 1200;
                }
                Game g3 = g;
                Res rc;
                run(g3, pl, sAgg4, H, rc, false, true);
                if (rc.dead || rc.clear < 900) sc -= 1500;
                else if (rc.pitKick) sc -= 3000;
                else if (rc.stun) sc -= contest ? 150 : 800;
            }
            if (lastDir >= 0 && lastDir < ND && c < ND) {
                const int df = (c - lastDir + ND) % ND;
                if (df == 0) sc += 60;
                else if (df == 1 || df == ND - 1) sc += 30;
            } else if (c == lastDir) sc += 60;
            if (c < ND) sc += (M0.vx * dcos[c] + M0.vy * dsin[c]) * 40 / 100000;
            sc += (i64)(rnd() % 10);
            scs[c] = sc;
#ifdef DBG
            if (o.t >= DBG && o.t <= DBG + 6) std::cerr << o.t << " c" << c << " sc=" << sc << " dead=" << ra.dead << " clear=" << ra.clear << " pdef=" << ra.pdef << " ev=" << ra.ev << " pend=" << pendIdx[1 - me] << "/" << pendRho[1 - me] << "\n";
#endif
        }
        // 有刀要躲时：上一步选的方向只要还活着就坚持，不在两个逃生方向之间来回换
        if (nDeadA > 0 && lastDir >= 0 && lastDir < NC && !deadA[lastDir]) scs[lastDir] += 1500;
        for (int c = 0; c < NC; ++c)
            if (scs[c] > bestSc) bestSc = scs[c], bestC = c, bestDead = deadA[c];
        i64 bmx = 0, bmy = 0;
        if (bestC < ND) bmx = dcos[bestC], bmy = dsin[bestC];
        else if (bestC > ND) bmx = dcos[(bestC - ND - 1) * 2], bmy = dsin[(bestC - ND - 1) * 2];
        lastDir = bestC;
        a.mx = bmx;
        a.my = bmy;
        guard(g, M0, a.mx, a.my);
        const bool canRewind = ME.wcd == 0 && !ME.rw_on && ME.st != S_REWIND;

        // ---- 保命回溯：怎么走都躲不开；或者对手一按回溯我就必死
        if (canRewind && (bestDead || (sweepArmed && nB0dead == NC))) {
            Plan pl;
            pl.first.skill = SK_REWIND;
            Game gg = g;
            Res rr;
            run(gg, pl, bestDead ? sDef : sAgg0, 16, rr, false);
            bool landOk = true;
            if (!bestDead) {
                for (int k = 0; k < n; ++k)
                    if (k != me && gg.p[k].alive && !gg.p[k].unknown && ilen(gg.p[k].x - ME.rwx, gg.p[k].y - ME.rwy) < 3000) landOk = false;
                if (landOk && !sweepSafe(g, pl, 16, 22)) landOk = false;  // 落地无敌一结束就会被扫到：白交一次回溯
            }
            if (!rr.dead && landOk) {
                a.skill = SK_REWIND;
                return a;
            }
        }

        // ---- 回位收割
        if (canRewind && myOut > 0 && nKnown > 0) {
            Plan pl;
            pl.first.skill = SK_REWIND;
            pl.mx = bmx;
            pl.my = bmy;
            int hits = 0;
            bool defHit = false, dead = false, backHit = false, landOk = true;
            const int types[5] = {0, 3, 2, 4, 5};
            for (int v = 0; v < 5; ++v) {
                Scn sc;
                sc.type = types[v];
                sc.react = v == 1 ? 0 : 2;
                Game gg = g;
                if (v == 1)  // 对手其实两步前就停了：位置退回观察到的地方
                    for (int k = 0; k < n; ++k)
                        if (k != me && gg.p[k].alive && !gg.p[k].unknown && gg.p[k].st == S_FREE) {
                            gg.p[k].x -= bvx[k] * 2;
                            gg.p[k].y -= bvy[k] * 2;
                            gg.p[k].vx = gg.p[k].vy = 0;
                        }
                Res rr;
                run(gg, pl, sc, 14, rr, false);
                if (rr.gain > 0) {
                    ++hits;
                    if (v == 0) defHit = true;
                    if (v == 1) backHit = true;
                }
                if (v == 0) {
                    if (rr.dead) dead = true;
                    if (!duel || !defHit)
                        for (int k = 0; k < n; ++k)
                            if (k != me && gg.p[k].alive && !gg.p[k].unknown && ilen(gg.p[k].x - ME.rwx, gg.p[k].y - ME.rwy) < 2600) landOk = false;
                }
                if (v == 0 && !defHit) break;
                if (v == 1 && !backHit) break;
            }
            // 拖得越久越敢按：打满时限双方名次分都是 0，不如赌一把
            const int needHits = (duel && o.t > cf.steps * 3 / 4) ? 2 : ((duel && o.t > cf.steps / 2) ? 3 : 4);
            if (defHit && backHit && hits >= needHits && !dead && landOk) {
                // 四人局、或者没有十成把握时：落点不能在别人的回位带刀路线上
                if ((duel && hits == 5) || !sweepArmed || sweepSafe(g, pl, 16, 22)) {
                    a.skill = SK_REWIND;
                    return a;
                }
            }
        }

        const bool freeAct = ME.st == S_FREE && ME.safe == 0;
        bool acted = false;

        // ---- 踢
        if (freeAct && nKnown > 0) {
            for (int k = 0; k < n && !acted; ++k) {
                if (k == me || !g.p[k].alive || g.p[k].unknown || ghost[k]) continue;
                const Player& P = g.p[k];
                const i64 d = ilen(P.x - M0.x, P.y - M0.y);
                if (d > 2500) continue;
                if (P.st == S_STUN || (P.st == S_FREE && P.timer > 0) || P.st == S_REWIND || P.safe > 0) continue;
                Plan pl;
                pl.first.act = A_KICK;
                pl.first.ax = P.x + P.vx * 2 - M0.x;
                pl.first.ay = P.y + P.vy * 2 - M0.y;
                if (!pl.first.ax && !pl.first.ay) pl.first.ax = 1000;
                Game gg = g;
                Res r0;
                run(gg, pl, sDef, 14, r0, false);
                if (!((r0.kicked >> k) & 1) || r0.dead) continue;
                // 踢完自己要站 7 步：只在值得的时候踢
                bool others = false;
                for (int q = 0; q < n; ++q)
                    if (q != me && q != k && g.p[q].alive && ilen(g.p[q].x - M0.x, g.p[q].y - M0.y) < 7000) others = true;
                const bool pitKill = r0.gain > 0;
                const bool melee = k == ampHolder || holder || contest;
                const bool combo = P.wcd > 15 && ME.hand >= 1 && ME.tcd <= 7 && d < 1500;
                const bool selfDef = d < 1450 && P.st == S_FREE;
                const i64 closing = d > 0 ? (P.vx * (M0.x - P.x) + P.vy * (M0.y - P.y)) / d : 0;
                // 冲刺过来的、带着过载冲过来的：不踢他就是他踢我
                const bool dasher = P.st == S_DASH && closing >= 200;
                const bool ampRush = P.amp > 0 && closing >= 100 && d < 2300;
                if (!pitKill && !dasher && !ampRush && !(!others && (melee || combo || selfDef))) continue;
                const bool committed = P.st == S_THROW || P.st == S_THROWN || P.st == S_KICKED || P.st == S_KICK || P.st == S_DASH;
                // 他手里没刀还冲着我来（多半是来踢的）、或者在抢过载装置：按"保持速度"推演能踢中就先下脚
                // 踢空以后要站 7 步、几乎必死：只有他明显全速冲过来时才放宽成"按保持速度推演能中就踢"
                const bool relax = closing >= 190 && (holder || contest);
                if (!committed && !relax) {
                    Scn sc;
                    sc.type = 5;
                    sc.tgt = k;
                    sc.react = 0;
                    Game g2 = g;
                    Res r1;
                    run(g2, pl, sc, 3, r1, false);
                    if (!((r1.kicked >> k) & 1)) continue;
                }
                if (sweepArmed && !pitKill && !(sweepSafe(g, pl, 1, 10) && sweepSafe(g, pl, 4, 12))) continue;  // 站着不动的 7 步里会被扫到
                a.act = A_KICK;
                a.ax = pl.first.ax;
                a.ay = pl.first.ay;
                kickCmdT = o.t;
                kickMask = 1 << k;
                acted = true;
            }
        }

        // ---- 丢刀
        if (!acted && freeAct && ME.hand > 0 && ME.tcd == 0 && nKnown > 0 && simSteps < (n == 2 ? 2600 : 1800)) {
            int order[MAXP], no = 0;
            for (int k = 0; k < n; ++k)
                if (k != me && g.p[k].alive && !g.p[k].unknown && !ghost[k]) order[no++] = k;
            for (int i = 0; i < no; ++i)
                for (int j = i + 1; j < no; ++j) {
                    const i64 di = ilen(g.p[order[i]].x - M0.x, g.p[order[i]].y - M0.y), dj = ilen(g.p[order[j]].x - M0.x, g.p[order[j]].y - M0.y);
                    if (dj < di) std::swap(order[i], order[j]);
                }
            int bestHits = -1, bestDef = 0, bestK = -1;
            i64 bax = 0, bay = 0, bestD = 0;
            i64 ux = 0, uy = 0;
            scale_to(bmx, bmy, 1000, ux, uy);
            const i64 relx = M0.x + ux * cf.run_v * cf.throw_move * cf.throw_pre / 100000, rely = M0.y + uy * cf.run_v * cf.throw_move * cf.throw_pre / 100000;
            for (int oi = 0; oi < no && oi < 3; ++oi) {
                const int k = order[oi];
                const Player& P = g.p[k];
                const i64 d = ilen(P.x - relx, P.y - rely);
                if (d > cf.range + 300) continue;
                i64 evx = 0, evy = 0;
                if (P.st == S_FREE) evx = P.vx, evy = P.vy;
                else if (P.st == S_THROW || P.st == S_THROWN) evx = P.vx, evy = P.vy;
                const i64 T = cf.throw_pre + (d + cf.knife_v - 1) / cf.knife_v;
                const int naim = (evx || evy) ? 3 : 1;
                for (int ai = 0; ai < naim; ++ai) {
                    const i64 f = ai == 0 ? 100 : (ai == 1 ? 0 : 55);
                    const i64 px = P.x + evx * T * f / 100, py = P.y + evy * T * f / 100;
                    Plan pl;
                    pl.mx = bmx;
                    pl.my = bmy;
                    pl.first.mx = bmx;
                    pl.first.my = bmy;
                    pl.first.act = A_THROW;
                    pl.first.ax = px - relx;
                    pl.first.ay = py - rely;
                    if (!pl.first.ax && !pl.first.ay) continue;
                    const int HH = (int)imin(20, T + 3);
                    int hits = 0, def = 0;
                    const int types[5] = {0, 2, 4, 5, 3};
                    for (int v = 0; v < 5; ++v) {
                        Scn sc;
                        sc.type = types[v];
                        sc.tgt = k;
                        sc.react = 3;
                        Game gg = g;
                        Res rr;
                        run(gg, pl, sc, HH, rr, false);
                        if ((rr.killed >> k) & 1) {
                            ++hits;
                            if (v == 0) def = 1;
                        }
                        if (v == 0 && !def && ai != 1) break;
                    }
                    if (hits * 2 + def > bestHits * 2 + bestDef) bestHits = hits, bestDef = def, bax = pl.first.ax, bay = pl.first.ay, bestD = d, bestK = k;
                }
            }
            bool go = false;
            const i64 since = o.t - lastThrowT;
            if (bestHits >= 4) go = true;
            else if (bestHits == 3 && bestDef) go = ME.hand >= 2 || bestD < 3500;
            else if (bestHits == 2 && bestDef) go = (ME.hand >= 3 && bestD < 7000) || (ME.hand >= 2 && since > 40 && bestD < 6000);
            else if (bestHits >= 1 && bestDef) go = ME.hand >= 3 && since > 60 && bestD < 6500;
            if (!go && !duel && bestDef) {  // 人多的时候：别人多半没在盯着我，出手更大方
                if (bestHits >= 3) go = true;
                else if (bestHits == 2) go = ME.hand >= 2 || since > 30;
                else go = ME.hand >= 2 && since > 30 && bestD < 7000;
            }
            if (!go && bestDef && bestK == ampHolder && ampHolder >= 0) go = true;  // 站在过载装置上的人：有刀就丢
            bool rusher = false;
            if (bestDef && bestK >= 0 && bestD < 4600) {  // 冲着我来的人：丢刀逼他让开
                const Player& P = g.p[bestK];
                const i64 dd = ilen(P.x - M0.x, P.y - M0.y);
                const i64 closing = dd > 0 ? (P.vx * (M0.x - P.x) + P.vy * (M0.y - P.y)) / dd : 0;
                if (closing >= 150 && (ME.hand >= 2 || dd < 3200)) go = true, rusher = dd < 3200;
            }
            // 最后一把刀留着防身：只在十拿九稳、或者非丢不可的时候出手
            if (go && ME.hand == 1 && bestK >= 0 && keepLast) {
                const Player& P = g.p[bestK];
                const bool busy = P.st == S_STUN || P.st == S_KICKED || P.st == S_THROW || P.st == S_THROWN || P.st == S_DASH || P.st == S_KICK;
                const bool sure = bestHits >= 5 && (busy || bestD < 2600);
                if (!(sure || rusher || (bestK == ampHolder && ampHolder >= 0) || (myOut >= 2 && ME.wcd <= 12))) go = false;
            }
            if (go && duel && bestHits < 5 && !contest) {  // 只剩两人时，近处的对手手里有刀、随时能出手：我一起手就只能半速，他趁机丢刀我躲不开
                for (int k = 0; k < n; ++k) {
                    if (k == me || !g.p[k].alive || ghost[k]) continue;
                    const Player& P = g.p[k];
                    if (P.hand > 0 && P.st == S_FREE && P.tcd <= 3 && ilen(P.x - M0.x, P.y - M0.y) < THROW_SAFE_D) go = false;
                }
            }
            if (go) {  // 起手以后只能半速：先确认这 7 步里躲得开已经在路上的刀
                Plan pl;
                pl.mx = bmx;
                pl.my = bmy;
                pl.first.mx = bmx;
                pl.first.my = bmy;
                pl.first.act = A_THROW;
                pl.first.ax = bax;
                pl.first.ay = bay;
                Game gg = g;
                Res rr;
                run(gg, pl, sDef, 12, rr, false, true);
                if (rr.dead || rr.clear < 800 || rr.pdef > 150) go = false;
            }
            if (go && sweepArmed && bestHits < 5) {  // 出刀的 7 步只能半速：别在别人的回位带刀路线上起手
                Plan pl;
                pl.mx = bmx;
                pl.my = bmy;
                pl.first.mx = bmx;
                pl.first.my = bmy;
                pl.first.act = A_THROW;
                pl.first.ax = bax;
                pl.first.ay = bay;
                if (!sweepSafe(g, pl, 2, 10)) go = false;
            }
            if (go) {
                a.act = A_THROW;
                a.ax = bax;
                a.ay = bay;
                lastThrowT = o.t;
                acted = true;
            }
        }

        // ---- 飞刀回溯：挑和对手最对齐的那把
        if (ME.st == S_FREE && ME.rcd == 0 && myOut > 0) {
            int bi = -1;
            i64 bs = LLONG_MIN;
            for (int i = 0; i < g.K(); ++i) {
                const Knife& D = g.kn[me][i];
                if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;
                i64 s = 0;
                const i64 dk = ilen(D.x - M0.x, D.y - M0.y);
                s -= dk / 20;
                if (D.st == KN_OUT) s -= 300;
                for (int k = 0; k < n; ++k) {
                    if (k == me || !g.p[k].alive || g.p[k].unknown || ghost[k]) continue;
                    bool in;
                    const i64 al = segDist(g.p[k].x, g.p[k].y, D.x, D.y, M0.x, M0.y, in);
                    if (in && al < 1200) s += (1200 - al);
                }
                if (s > bs) bs = s, bi = i;
            }
            const bool need = ME.hand <= 1 || ME.wcd > 60 || bs > 300 || nKnown == 0;
            if (bi >= 0 && need) {
                a.skill = SK_RECALL;
                a.arg = bi;
            }
        }
        return a;
    }
};
NINJA_MAIN(Bot)
