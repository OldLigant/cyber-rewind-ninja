// player.cpp —— 模拟驱动的忍者：补推延迟 → 候选动作前向推演（安全）→ 丢刀/踢/回溯的命中概率评估（进攻）
#include "ninja.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
using namespace ninja;

namespace {
i64 DX[16], DY[16];
}

struct Plan {
    i64 mx = 0, my = 0;
    i64 act = 0, ax = 0, ay = 0;
    i64 skill = 0, arg = 0;
    int kind = 0;  // 0 move, 1 dash, 2 rewind, 3 throw, 4 kick
    int sw = 1000;  // 第 sw 步起改走 (mx2, my2)
    i64 mx2 = 0, my2 = 0;
};

struct Bot {
    int me = 0, n = 0;
    Config cf;
    i64 seenx[MAXP] = {}, seeny[MAXP] = {}, seent[MAXP] = {};
    bool everSeen[MAXP] = {};
    long long budget = 0;
    std::vector<int> pitDist;  // 每格到最近坑（含场外）的距离（毫米，近似）
    std::vector<int> pathD;    // 到当前目标的格子距离（×10）
    int NX = 0, NY = 0;
    i64 W = 0, H = 0;
    int target = -1;
    bool dbg = false;
    double kickW = 0.0;
    double thrBase = 0.3, thrEmpty = 0.2;
    double backW = 1.0;
    int contSteps = 2;
    bool twoSeg = true;
    double kickThr = 0.6, kickMargin = 100;
    double ampW = 1.2, ampMargin = 2500;
    bool simAim = true;
    double rwThr = 0.85;
    i64 curT = 0;
    int nAlive = 0;

    void init(const GameInfo& gi) {
        me = gi.seat;
        n = gi.n;
        cf = gi.cfg;
        for (int i = 0; i < 16; ++i) {
            const double a = i * 2.0 * 3.14159265358979 / 16.0;
            DX[i] = (i64)std::llround(1000.0 * std::cos(a));
            DY[i] = (i64)std::llround(1000.0 * std::sin(a));
        }
        const Map& M = gi.M();
        NX = M.nx;
        NY = M.ny;
        W = M.width();
        H = M.height();
        pitDist.assign(size_t(NX) * NY, 100000);
        const int R = 7;  // 3.5 米以内找坑
        for (int y = 0; y < NY; ++y)
            for (int x = 0; x < NX; ++x) {
                int best = 100000;
                for (int dy = -R; dy <= R; ++dy)
                    for (int dx = -R; dx <= R; ++dx) {
                        const int a = x + dx, b = y + dy;
                        const bool pit = !M.inside(a, b) || M.at(a, b) == C_PIT;
                        if (!pit) continue;
                        // 格心到那个坑格的最近点距离
                        const i64 cx = cell_center(x), cy = cell_center(y);
                        const i64 lx = i64(a) * CELL, hx = lx + CELL, ly = i64(b) * CELL, hy = ly + CELL;
                        const i64 qx = iclamp(cx, lx, hx), qy = iclamp(cy, ly, hy);
                        const int d = int(ilen(cx - qx, cy - qy));
                        best = std::min(best, d);
                    }
                pitDist[size_t(y) * NX + x] = best;
            }
        for (int k = 0; k < MAXP; ++k) seent[k] = -100000;
    }

    static double danger(double sd) {
        if (sd < 800) return 1500 + (800 - sd) * 2.5;
        if (sd < 1350) return (1350 - sd) * 2.0;
        return 0;
    }
    static double segDist(i64 ax, i64 ay, i64 bx, i64 by, i64 px, i64 py) {
        const double vx = double(bx - ax), vy = double(by - ay);
        const double L2 = vx * vx + vy * vy;
        double t = 0;
        if (L2 > 1) t = ((px - ax) * vx + (py - ay) * vy) / L2;
        t = std::max(0.0, std::min(1.0, t));
        return std::hypot(ax + vx * t - px, ay + vy * t - py);
    }

    int pitDistAt(i64 x, i64 y) const {
        const int cx = cell_index(x), cy = cell_index(y);
        if (cx < 0 || cy < 0 || cx >= NX || cy >= NY) return 0;
        return pitDist[size_t(cy) * NX + cx];
    }

    Action contAct(const Player& P) const {
        Action a;
        a.mx = P.vx * 1000 / imax(1, cf.run_v);
        a.my = P.vy * 1000 / imax(1, cf.run_v);
        return a;
    }

    // 从观察建模拟，并把别人（晚 DELAY 步）补推到"现在"
    Game synced(const Obs& o) {
        Game g(info(), o);
        // 对手中途看不见过，路线记录只剩最近一段；观察里若给了 3 秒前的落点，就补在路线开头，模拟他回溯时落点才对
        for (int k = 0; k < n; ++k) {
            if (k == me || !o.p[k].alive || !o.p[k].vis) continue;
            Player& P = g.p[k];
            if ((P.rwx != 0 || P.rwy != 0) && P.hn >= 1 && P.hn <= cf.rewind_back && P.hn < MAXH - 1 &&
                (P.hx[0] != P.rwx || P.hy[0] != P.rwy)) {
                for (i64 i = P.hn; i > 0; --i) P.hx[i] = P.hx[i - 1], P.hy[i] = P.hy[i - 1];
                P.hx[0] = P.rwx;
                P.hy[0] = P.rwy;
                ++P.hn;
            }
        }
        const Player myP = g.p[me];
        Knife myK[MAXK];
        for (int i = 0; i < MAXK; ++i) myK[i] = g.kn[me][i];
        g.p[me].unknown = 1;
        for (int i = 0; i < MAXK; ++i)
            if (g.kn[me][i].st != KN_GONE) {
                g.kn[me][i].st = KN_HAND;
                g.kn[me][i].prime = 0;
            }
        for (int s = 0; s < cf.delay; ++s) {
            Action acts[MAXP];
            for (int k = 0; k < n; ++k)
                if (k != me) acts[k] = contAct(g.p[k]);
            g.over = false;
            g.step(acts);
            ++budget;
        }
        g.p[me] = myP;
        for (int i = 0; i < MAXK; ++i) g.kn[me][i] = myK[i];
        // 自己的手里刀数
        g.t = o.t;
        for (int i = 0; i < o.nobj; ++i) g.whp[i] = o.whp[i];
        ++g.wver;
        g.amp_on = o.amp_on;
        g.amp_next = o.amp_next;
        g.over = false;
        return g;
    }

    Action planAct(const Plan& pl, int s) const {
        Action a;
        a.mx = pl.mx;
        a.my = pl.my;
        if (s == 0) {
            a.act = pl.act;
            a.ax = pl.ax;
            a.ay = pl.ay;
            a.skill = pl.skill;
            a.arg = pl.arg;
        }
        if (s >= pl.sw) {
            a.mx = pl.mx2;
            a.my = pl.my2;
        }
        return a;
    }

    struct Roll {
        int death = -1;
        i64 x = 0, y = 0;
        double close = 0;
        Game* end = nullptr;
    };

    struct Scen { int e = -1; int type = 0; i64 ax = 0, ay = 0; double w = 0; };
    struct SweepSeg { i64 x0, y0, x1, y1; double w; };
    std::vector<SweepSeg> sweeps;

    // 模拟"对手 e 现在按自身回溯"：记下他每把刀飞回时每一步扫过的线段
    void computeSweeps(const Game& g) {
        sweeps.clear();
        for (int e = 0; e < n; ++e) {
            if (e == me || !g.p[e].alive || g.p[e].unknown) continue;
            const Player& E = g.p[e];
            if (E.st == S_REWIND || E.rw_on || E.hn < 1 || E.wcd > 6) continue;
            int out = 0;
            for (int i = 0; i < cf.knives; ++i)
                if (g.kn[e][i].st == KN_GROUND || g.kn[e][i].st == KN_OUT) ++out;
            if (!out) continue;
            Game h = g;
            h.p[me].unknown = 1;
            h.p[e].wcd = 0;
            for (int i = 0; i < MAXK; ++i) h.kn[me][i].st = KN_GONE;
            const double w = E.wcd == 0 ? 0.75 : 0.45;
            for (int s = 0; s < 16; ++s) {
                Action acts[MAXP];
                for (int k = 0; k < n; ++k)
                    if (k != me) acts[k] = contAct(h.p[k]);
                if (s == 0) acts[e].skill = SK_REWIND;
                i64 px[MAXK], py[MAXK], pst[MAXK];
                for (int i = 0; i < cf.knives; ++i) px[i] = h.kn[e][i].x, py[i] = h.kn[e][i].y, pst[i] = h.kn[e][i].st;
                h.over = false;
                h.step(acts);
                ++budget;
                if (s == 0 && h.p[e].st != S_REWIND) break;
                bool any = false;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = h.kn[e][i];
                    if (D.st == KN_BACK) any = true;
                    if ((D.st == KN_BACK || pst[i] == KN_BACK || D.st == KN_OUT) && (px[i] != D.x || py[i] != D.y))
                        sweeps.push_back({px[i], py[i], D.x, D.y, w});
                }
                if (!any && s > 0) break;
                if (!h.p[e].alive) break;
            }
        }
    }

    // 安全推演：自己按 plan，别人按原速度继续；sc 是假想的威胁（某个对手这一步回溯 / 朝我丢刀）
    Roll roll(const Game& g0, const Plan& pl, int Hs, Game& g, const Scen* sc = nullptr) {
        g = g0;
        Roll r;
        for (int s = 0; s < Hs; ++s) {
            Action acts[MAXP];
            for (int k = 0; k < n; ++k)
                if (k != me) acts[k] = s < contSteps ? contAct(g.p[k]) : Action();
            if (sc && s == 0 && sc->e >= 0) {
                if (sc->type == 1) acts[sc->e].skill = SK_REWIND;
                else if (sc->type == 2) {
                    acts[sc->e].act = A_THROW;
                    acts[sc->e].ax = sc->ax;
                    acts[sc->e].ay = sc->ay;
                }
            }
            acts[me] = planAct(pl, s);
            g.over = false;
            g.step(acts);
            ++budget;
            if (!g.p[me].alive) {
                r.death = s;
                break;
            }
            // 擦身而过的刀；以及"刀 → 主人"连线上的潜在危险（回溯刀会追着主人拐弯，主人一回溯地上的刀全飞回去）
            const Player& P = g.p[me];
            if (P.st != S_REWIND && P.safe == 0) {
                const double tw = s < 6 ? 1.0 : 0.6;
                for (int k = 0; k < n; ++k) {
                    if (k == me) continue;
                    const Player& O = g.p[k];
                    const bool ownerOk = O.alive && !O.unknown;
                    for (int i = 0; i < cf.knives; ++i) {
                        const Knife& D = g.kn[k][i];
                        if (knife_flying(D.st)) {
                            const i64 d = ilen(D.x - P.x, D.y - P.y);
                            if (d < 1300) r.close += double(1300 - d) * 1.5 * tw;
                        }
                        if (!ownerOk) continue;
                        double w = 0;
                        if (D.st == KN_BACK) w = 1.0;
                        else if (D.prime > 0) w = 0.9;
                        else if ((D.st == KN_GROUND || D.st == KN_OUT) && O.wcd <= s + 3 && O.st != S_REWIND) w = 0.6;
                        else if (D.st == KN_GROUND && O.rcd <= s) w = 0.12;
                        if (w <= 0) continue;
                        const double sd = segDist(D.x, D.y, O.x, O.y, P.x, P.y);
                        r.close += danger(sd) * w * tw;
                        if (w >= 0.6 && O.rwx != 0 && O.rwy != 0 && D.st != KN_BACK) {
                            const double sd2 = segDist(D.x, D.y, O.rwx, O.rwy, P.x, P.y);
                            r.close += danger(sd2) * 0.3 * tw;
                        }
                    }
                }
                // 能出脚的对手离得太近：踢击下一步就判定，看见时已经晚了
                if (P.st != S_STUN)
                    for (int k = 0; k < n; ++k) {
                        if (k == me) continue;
                        const Player& O = g.p[k];
                        if (!O.alive || O.unknown || O.safe > 1) continue;
                        if (O.st != S_FREE && O.st != S_THROWN && O.st != S_DASH) continue;
                        const i64 d = ilen(O.x - P.x, O.y - P.y);
                        if (d < 2500) r.close += double(2500 - d) * kickW * tw;
                    }
                // 对手现在回溯时，他的刀会扫过的轨迹（预先模拟好的）
                for (const SweepSeg& q : sweeps) {
                    const double sd = segDist(q.x0, q.y0, q.x1, q.y1, P.x, P.y);
                    if (sd < 1250) r.close += (sd < 850 ? 1400 + (850 - sd) * 3.0 : (1250 - sd) * 2.0) * q.w * tw;
                }
            }
        }
        r.x = g.p[me].x;
        r.y = g.p[me].y;
        return r;
    }

    double posValue(const Game& g, i64 x, i64 y, const Obs& o) {
        double v = 0;
        const Player& Me = o.me();
        double nearest = 1e18;
        int nearK = -1, closeCnt = 0;
        for (int k = 0; k < n; ++k) {
            if (k == me || !g.p[k].alive || !o.p[k].alive) continue;
            i64 ex, ey;
            bool known;
            if (!g.p[k].unknown) {
                ex = g.p[k].x;
                ey = g.p[k].y;
                known = true;
            } else if (everSeen[k]) {
                ex = seenx[k];
                ey = seeny[k];
                known = false;
            } else
                continue;
            const double d = std::hypot(double(ex - x), double(ey - y));
            if (d < nearest) nearest = d, nearK = k;
            const Player& EK = g.p[k];
            const bool kicker = known && EK.st != S_STUN && EK.st != S_KICKED && EK.safe <= 2;
            const double closeR = kicker ? 3000 : 2700;
            const bool threat = EK.st != S_STUN;
            if (d < closeR && threat) v -= (closeR - d) * (known ? (kicker ? 4.0 : 3.0) : 1.5);
            if (d < 5000) ++closeCnt;
            // 背后是墙或坑：被他踢一脚就撞墙眩晕（15 步）或滑进坑
            if (kicker && d < 4200 && d > 1) {
                const double f = std::min(1.0, (4200 - d) / 2200.0) * backW;
                const double ux = (x - ex) / d, uy = (y - ey) / d;
                const Map& M = info().M();
                bool wall = false;
                for (int st = 1; st <= 4 && !wall; ++st) {
                    const i64 px = x + i64(ux * 500 * st), py = y + i64(uy * 500 * st);
                    if (circle_hits_wall(M, cf.body_r, px, py)) wall = true;
                }
                if (wall) v -= 1800 * f;
                const i64 fx = x + i64(ux * 2800), fy = y + i64(uy * 2800);
                if (!standable(info(), fx, fy, o.t)) v -= 3000 * f;
                else {
                    const i64 gx2 = x + i64(ux * 2200), gy2 = y + i64(uy * 2200);
                    if (!standable(info(), gx2, gy2, o.t)) v -= 1500 * f;
                }
            }
        }
        // 交战距离
        if (nearK >= 0) {
            double De = Me.hand >= 1 ? 4800 : 6500;
            De -= 1500 * std::max(0.0, std::min(1.0, (o.t - (cf.steps - 700)) / 400.0));
            if (n > 2) De += 800;
            double d = nearest;
            if (nearK == target && !pathD.empty()) {
                const int cx = cell_index(x), cy = cell_index(y);
                if (cx >= 0 && cy >= 0 && cx < NX && cy < NY) {
                    const int pd = pathD[size_t(cy) * NX + cx];
                    if (pd >= 0) d = std::max(d, pd * double(CELL) / 10.0);
                }
            }
            v -= std::fabs(d - De) * 0.35;
            if (closeCnt >= 2) v -= 600.0 * (closeCnt - 1);
        }
        // 坑边危险
        const int pd = pitDistAt(x, y);
        if (pd < 1600) v -= (1600 - pd) * (nearest < 3800 ? 1.6 : 0.5);
        // 贴墙少一点
        if (circle_hits_wall(info().M(), 650, x, y)) v -= 120;
        // 场地中心
        const double dc = std::hypot(double(x - W / 2), double(y - H / 2));
        v -= dc * 0.04;
        // 过载装置
        bool ampSoon = o.amp_on || (o.amp_next >= 0 && o.amp_next - o.t < 70);
        if (ampSoon && Me.amp == 0) {
            const double myd = std::hypot(double(Me.x - W / 2), double(Me.y - H / 2));
            double bestE = 1e18;
            for (int k = 0; k < n; ++k) {
                if (k == me || !g.p[k].alive || g.p[k].unknown) continue;
                const double ed = std::hypot(double(g.p[k].x - W / 2), double(g.p[k].y - H / 2));
                bestE = std::min(bestE, ed);
            }
            // 不比对手远太多就去抢（站上去也能让他读不了进度）
            if (myd < bestE + ampMargin) {
                v -= dc * ampW;
                if (dc < 750) v += 1500 * ampW;
            } else {
                v -= dc * 0.15;
            }
        }
        return v;
    }

    // 丢刀命中率：对手看到起手（第 3 步起）后在若干种躲法里选，统计有几种躲不掉
    double evalThrow(const Game& g0, int k, i64 ax, i64 ay, double needP) {
        int slot = -1;
        for (int i = 0; i < cf.knives; ++i)
            if (g0.kn[me][i].st == KN_HAND) {
                slot = i;
                break;
            }
        if (slot < 0) return 0;
        i64 ux, uy;
        if (!scale_to(ax, ay, 1000, ux, uy)) return 0;
        const i64 px = -uy, py = ux;
        struct Opt { i64 mx, my, dash; };
        Opt opts[12];
        int no = 0;
        opts[no++] = {px, py, 0};
        opts[no++] = {-px, -py, 0};
        opts[no++] = {px, py, 1};
        opts[no++] = {-px, -py, 1};
        opts[no++] = {(px + ux) * 707 / 1000, (py + uy) * 707 / 1000, 0};
        opts[no++] = {(-px + ux) * 707 / 1000, (-py + uy) * 707 / 1000, 0};
        opts[no++] = {(px - ux) * 707 / 1000, (py - uy) * 707 / 1000, 0};
        opts[no++] = {(-px - ux) * 707 / 1000, (-py - uy) * 707 / 1000, 0};
        opts[no++] = {0, 0, 0};
        opts[no++] = {ux, uy, 0};
        opts[no++] = {-ux, -uy, 0};
        const int react = int(cf.delay) + 1;
        int hits = 0, tried = 0;
        Game g;
        for (int oi = 0; oi < no; ++oi) {
            if (budget > 2600) return tried ? double(hits) / no : 0;
            g = g0;
            bool hit = false;
            const int Hs = int(cf.throw_pre) + int(cf.range / imax(1, cf.knife_v)) + 2;
            for (int s = 0; s < Hs; ++s) {
                Action acts[MAXP];
                for (int q = 0; q < n; ++q)
                    if (q != me) acts[q] = contAct(g.p[q]);
                if (s == 0) {
                    acts[me].act = A_THROW;
                    acts[me].ax = ux;
                    acts[me].ay = uy;
                }
                if (s >= react) {
                    acts[k] = Action();
                    acts[k].mx = opts[oi].mx;
                    acts[k].my = opts[oi].my;
                    if (opts[oi].dash && s == react) {
                        acts[k].act = A_DASH;
                        acts[k].ax = opts[oi].mx;
                        acts[k].ay = opts[oi].my;
                    }
                }
                g.over = false;
                g.step(acts);
                ++budget;
                if (!g.p[k].alive) {
                    hit = g.p[k].killer == me;
                    break;
                }
                if (!g.p[me].alive) break;
                if (s > cf.throw_pre && g.kn[me][slot].st != KN_OUT) break;
            }
            ++tried;
            if (hit) ++hits;
            if (hits + (no - tried) < needP * no) return double(hits) / no;
        }
        return double(hits) / no;
    }

    // 踢：对手来不及反应（判定在下一步），按他几种可能的走法算踢中率和后续击杀率
    void evalKick(const Game& g0, int k, i64 ax, i64 ay, double& pk, double& pkill) {
        pk = pkill = 0;
        const Player& E = g0.p[k];
        struct Opt { i64 mx, my; int cont; };
        i64 ux = E.x - g0.p[me].x, uy = E.y - g0.p[me].y;
        if (!scale_to(ux, uy, 1000, ux, uy)) ux = 1000, uy = 0;
        Opt opts[6] = {{0, 0, 1}, {0, 0, 0}, {ux, uy, 0}, {-ux, -uy, 0}, {-uy, ux, 0}, {uy, -ux, 0}};
        const double OW[6] = {0.4, 0.15, 0.1, 0.15, 0.1, 0.1};
        double nk = 0, nd = 0;
        Game g;
        for (int oi = 0; oi < 6; ++oi) {
            g = g0;
            bool kicked = false, died = false;
            for (int s = 0; s < 15; ++s) {
                Action acts[MAXP];
                for (int q = 0; q < n; ++q)
                    if (q != me) acts[q] = contAct(g.p[q]);
                if (!opts[oi].cont) {
                    acts[k] = Action();
                    acts[k].mx = opts[oi].mx;
                    acts[k].my = opts[oi].my;
                }
                if (s == 0) {
                    acts[me].act = A_KICK;
                    acts[me].ax = ax;
                    acts[me].ay = ay;
                }
                g.over = false;
                g.step(acts);
                ++budget;
                if (s == 1) {
                    kicked = g.p[k].alive && g.p[k].st == S_STUN;
                    if (!kicked) break;
                }
                if (!g.p[k].alive) {
                    died = g.p[k].killer == me;
                    break;
                }
            }
            if (kicked) nk += OW[oi];
            if (died) nd += OW[oi];
        }
        pk = nk;
        pkill = nd;
        if (E.wcd == 0) pkill *= 0.4;  // 他能回溯脱身
        (void)E;
    }

    double evalRewindAttack(const Game& g0, int k) {
        struct Opt { i64 mx, my; };
        Opt opts[9];
        for (int i = 0; i < 8; ++i) opts[i] = {DX[i * 2], DY[i * 2]};
        opts[8] = {0, 0};
        int hits = 0;
        Game g;
        const int react = int(cf.delay) + 1;
        for (int oi = 0; oi < 9; ++oi) {
            g = g0;
            bool hit = false;
            for (int s = 0; s < 16; ++s) {
                Action acts[MAXP];
                for (int q = 0; q < n; ++q)
                    if (q != me) acts[q] = contAct(g.p[q]);
                if (s == 0) acts[me].skill = SK_REWIND;
                if (s >= react) {
                    acts[k] = Action();
                    acts[k].mx = opts[oi].mx;
                    acts[k].my = opts[oi].my;
                }
                g.over = false;
                g.step(acts);
                ++budget;
                if (!g.p[k].alive) {
                    hit = g.p[k].killer == me;
                    break;
                }
                bool any = false;
                for (int i = 0; i < cf.knives; ++i)
                    if (knife_flying(g.kn[me][i].st)) any = true;
                if (s > 1 && !any) break;
            }
            if (hit) ++hits;
            if (oi == 3 && hits == 0) return 0;
        }
        return hits / 9.0;
    }

    Action decide(const Obs& o) {
        Action out;
        const Player& Me = o.me();
        if (!Me.alive) return out;
        budget = 0;
        curT = o.t;
        // 记录看见的对手
        nAlive = 0;
        for (int k = 0; k < n; ++k) {
            if (k == me) continue;
            if (o.p[k].alive) ++nAlive;
            if (o.p[k].alive && o.p[k].vis) {
                seenx[k] = o.p[k].x;
                seeny[k] = o.p[k].y;
                seent[k] = o.t;
                everSeen[k] = true;
            }
        }
        Game g = synced(o);
        computeSweeps(g);

        // 目标：最近的活着的对手（看得见的优先）
        target = -1;
        {
            double best = 1e18;
            for (int k = 0; k < n; ++k) {
                if (k == me || !g.p[k].alive || !o.p[k].alive) continue;
                i64 ex, ey;
                if (!g.p[k].unknown) ex = g.p[k].x, ey = g.p[k].y;
                else if (everSeen[k]) ex = seenx[k], ey = seeny[k];
                else continue;
                double d = std::hypot(double(ex - Me.x), double(ey - Me.y)) + (g.p[k].unknown ? 3000 : 0);
                if (d < best) best = d, target = k;
            }
        }
        pathD.clear();
        if (target >= 0) {
            i64 ex = g.p[target].unknown ? seenx[target] : g.p[target].x;
            i64 ey = g.p[target].unknown ? seeny[target] : g.p[target].y;
            pathD = grid_dist(info(), cell_index(ex), cell_index(ey), o.t);
        }

        // 候选
        std::vector<Plan> plans;
        for (int i = 0; i < 16; ++i) {
            Plan p;
            p.mx = DX[i];
            p.my = DY[i];
            p.kind = 0;
            plans.push_back(p);
        }
        {
            Plan p;
            plans.push_back(p);
        }
        // 两段式：先走 3 步，再拐 90 度
        if (twoSeg)
            for (int i = 0; i < 16; i += 2)
                for (int sgn = -1; sgn <= 1; sgn += 2) {
                    Plan p;
                    p.mx = DX[i];
                    p.my = DY[i];
                    p.sw = 3;
                    p.mx2 = -sgn * DY[i];
                    p.my2 = sgn * DX[i];
                    plans.push_back(p);
                }
        const bool freeNow = Me.st == S_FREE;
        if (freeNow && Me.cd == 0)
            for (int i = 0; i < 16; i += 2) {
                Plan p;
                p.mx = DX[i];
                p.my = DY[i];
                p.act = A_DASH;
                p.ax = DX[i];
                p.ay = DY[i];
                p.kind = 1;
                plans.push_back(p);
            }
        const bool canRewind = Me.wcd == 0 && !Me.rw_on && Me.st != S_REWIND && Me.hn >= 1;
        if (canRewind) {
            Plan p;
            p.skill = SK_REWIND;
            p.kind = 2;
            plans.push_back(p);
        }

        const int HS = 12;
        double bestScore = -1e18;
        Plan bestPlan;
        Game tmp;
        int knivesOut = 0;
        for (int i = 0; i < cf.knives; ++i)
            if (o.my_knives()[i].st == KN_GROUND || knife_flying(o.my_knives()[i].st)) ++knivesOut;

        // 假想威胁：能回溯、有刀在外面的对手现在回溯；离得近、能出刀的对手现在朝我丢
        std::vector<Scen> scens;
        for (int k = 0; k < n; ++k) {
            if (k == me || !g.p[k].alive || g.p[k].unknown) continue;
            const Player& E = g.p[k];
            int out = 0;
            for (int i = 0; i < cf.knives; ++i)
                if (g.kn[k][i].st == KN_GROUND || g.kn[k][i].st == KN_OUT) ++out;
            if (out > 0 && E.wcd <= 1 && E.st != S_REWIND && !E.rw_on && E.hn >= 1) {
                Scen s;
                s.e = k;
                s.type = 1;
                s.w = 0.6;
                scens.push_back(s);
            }
            const i64 d = ilen(E.x - Me.x, E.y - Me.y);
            if (d < 5500 && E.hand > 0 && E.tcd <= 2 && E.safe <= 2 && (E.st == S_FREE) &&
                !wall_between(info().M(), E.x, E.y, Me.x, Me.y)) {
                Scen s;
                s.e = k;
                s.type = 2;
                s.ax = Me.x - E.x;
                s.ay = Me.y - E.y;
                s.w = d < 3000 ? 0.35 : 0.2;
                scens.push_back(s);
                Scen s2 = s;
                s2.ax = Me.x + Me.vx * 7 - E.x;
                s2.ay = Me.y + Me.vy * 7 - E.y;
                if (s2.ax != s.ax || s2.ay != s.ay) scens.push_back(s2);
            }
        }
        if (scens.size() > 6) scens.resize(6);

        auto scorePlan = [&](const Plan& pl, double bonus) {
            Roll r = roll(g, pl, HS, tmp);
            double sc;
            if (r.death >= 0) sc = -1e7 + r.death * 1e5;
            else sc = posValue(tmp, r.x, r.y, o) - r.close;
            if (r.death < 0) {
                Game t2;
                for (const Scen& s : scens) {
                    Roll q = roll(g, pl, HS, t2, &s);
                    if (q.death >= 0) sc -= s.w * (30000 - q.death * 1800);
                    else sc -= s.w * q.close * 0.5;
                }
            }
            if (pl.kind == 2) {
                sc -= 1800;  // 回溯很宝贵（被踢时靠它脱身）
                if (Me.hand == 0 && knivesOut >= 2) sc += 400;
            }
            if (pl.kind == 1) sc -= 2500;
            sc += bonus;
            if (sc > bestScore) bestScore = sc, bestPlan = pl;
            return sc;
        };
        // 先评估非回溯的走法；只要有一种走法在基础推演里活下来，回溯（宝贵的脱身手段）就要额外付代价
        for (const Plan& pl : plans)
            if (pl.kind != 2) scorePlan(pl, 0);
        const bool someSafe = bestScore > -5e6;
        for (const Plan& pl : plans)
            if (pl.kind == 2) scorePlan(pl, someSafe ? -9000 : 0);

        // 进攻：丢刀
        const bool canThrow = freeNow && Me.hand > 0 && Me.tcd == 0 && Me.safe == 0;
        if (canThrow) {
            struct Cand { int k; double d; };
            std::vector<Cand> cs;
            for (int k = 0; k < n; ++k) {
                if (k == me || !g.p[k].alive || g.p[k].unknown) continue;
                const Player& E = g.p[k];
                if (E.st == S_REWIND) continue;
                const double d = std::hypot(double(E.x - Me.x), double(E.y - Me.y));
                if (d > cf.range + 300) continue;
                if (wall_between(info().M(), Me.x, Me.y, E.x, E.y)) continue;
                cs.push_back({k, d});
            }
            std::sort(cs.begin(), cs.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
            if (cs.size() > 2) cs.resize(2);
            for (const Cand& c : cs) {
                const Player& E = g.p[c.k];
                // 瞄准点：假设他按原速度走，算交会点
                i64 aimx[4], aimy[4];
                int na = 0;
                {
                    i64 bx = E.x, by = E.y;
                    for (int s = int(cf.throw_pre); s < 24; ++s) {
                        const i64 ex = E.x + E.vx * (s + 1), ey = E.y + E.vy * (s + 1);
                        const i64 dd = ilen(ex - Me.x, ey - Me.y);
                        if (cf.knife_v * (s - cf.throw_pre + 1) >= dd) {
                            bx = ex;
                            by = ey;
                            break;
                        }
                    }
                    aimx[na] = bx - Me.x, aimy[na] = by - Me.y, ++na;
                    aimx[na] = E.x - Me.x, aimy[na] = E.y - Me.y, ++na;
                    aimx[na] = (bx + E.x) / 2 - Me.x, aimy[na] = (by + E.y) / 2 - Me.y, ++na;
                    // 用引擎推他接下来的轨迹（被踢滑行会减速、冲刺会停），找刀和他的交会点
                    if (simAim) {
                        Game h = g;
                        i64 sx = E.x, sy = E.y;
                        for (int s = 0; s < 22; ++s) {
                            Action acts[MAXP];
                            for (int q = 0; q < n; ++q)
                                if (q != me) acts[q] = s < contSteps + 2 ? contAct(h.p[q]) : Action();
                            h.over = false;
                            h.step(acts);
                            ++budget;
                            if (!h.p[c.k].alive) break;
                            sx = h.p[c.k].x, sy = h.p[c.k].y;
                            if (s >= cf.throw_pre && cf.knife_v * (s - cf.throw_pre + 1) >= ilen(sx - Me.x, sy - Me.y)) break;
                        }
                        if (sx != bx || sy != by) aimx[na] = sx - Me.x, aimy[na] = sy - Me.y, ++na;
                    }
                }
                double bestP = 0;
                int bi = -1;
                const double late = std::max(0.0, std::min(1.0, (o.t - (cf.steps - 700)) / 400.0));
                const double thrMin = (E.hand == 0 ? thrEmpty : thrBase) * (1.0 - 0.45 * late);
                for (int a = 0; a < na; ++a) {
                    if (aimx[a] == 0 && aimy[a] == 0) continue;
                    const double p = evalThrow(g, c.k, aimx[a], aimy[a], std::max(thrMin - 0.05, bestP + 0.01));
                    if (p > bestP) bestP = p, bi = a;
                }
                if (bi >= 0 && bestP >= thrMin) {
                    Plan p;
                    p.act = A_THROW;
                    p.ax = aimx[bi];
                    p.ay = aimy[bi];
                    p.kind = 3;
                    double val = bestP * 3000 + (E.hand == 0 ? 500 : 0);
                    if (E.wcd == 0) val *= 0.6;
                    if (E.st == S_STUN) val *= 1.5;
                    scorePlan(p, val);
                }
            }
        }

        // 进攻：踢
        if (freeNow && Me.safe == 0) {
            for (int k = 0; k < n; ++k) {
                if (k == me || !g.p[k].alive || g.p[k].unknown) continue;
                const Player& E = g.p[k];
                if (E.st == S_STUN || E.st == S_REWIND || E.safe > 0) continue;
                const i64 ex = E.x + E.vx * 2, ey = E.y + E.vy * 2;
                const i64 d = ilen(ex - Me.x, ey - Me.y);
                if (d > cf.kick_reach + 300) continue;
                if (wall_between(info().M(), Me.x, Me.y, E.x, E.y)) continue;
                double pk, pkill;
                evalKick(g, k, ex - Me.x, ey - Me.y, pk, pkill);
                if (pk >= kickThr && d <= cf.kick_reach - kickMargin) {
                    Plan p;
                    p.act = A_KICK;
                    p.ax = ex - Me.x;
                    p.ay = ey - Me.y;
                    p.kind = 4;
                    scorePlan(p, pk * 1800 + pkill * 4000);
                }
            }
        }

        // 进攻：自身回溯带刀
        if (canRewind && knivesOut >= 1 && budget < 2200) {
            for (int k = 0; k < n; ++k) {
                if (k == me || !g.p[k].alive || g.p[k].unknown) continue;
                const Player& E = g.p[k];
                if (E.st == S_REWIND || E.safe > 0) continue;
                // 粗筛：有刀离他 4 米以内
                bool nearK = false;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.my_knives()[i];
                    if (D.st == KN_GROUND || knife_flying(D.st))
                        if (ilen(D.x - E.x, D.y - E.y) < 4500) nearK = true;
                }
                if (!nearK) continue;
                const double p = evalRewindAttack(g, k);
                if (p >= rwThr) {
                    Plan pl;
                    pl.skill = SK_REWIND;
                    pl.kind = 2;
                    scorePlan(pl, 1800 + p * 6000 + (someSafe ? 9000 : 0));
                }
            }
        }

        if (dbg) {
            std::cerr << "t" << o.t << " me(" << Me.x << "," << Me.y << ") sweeps=" << sweeps.size() << " best kind" << bestPlan.kind << " mv(" << bestPlan.mx << ","
                      << bestPlan.my << ") sc=" << bestScore << " budget=" << budget;
            for (int k = 0; k < n; ++k)
                if (k != me) std::cerr << " | e" << k << " vis" << o.p[k].vis << " (" << g.p[k].x << "," << g.p[k].y << ") wcd" << g.p[k].wcd << " hn" << g.p[k].hn;
            std::cerr << "\n";
        }
        out.mx = bestPlan.mx;
        out.my = bestPlan.my;
        out.act = bestPlan.act;
        out.ax = bestPlan.ax;
        out.ay = bestPlan.ay;
        out.skill = bestPlan.skill;
        out.arg = bestPlan.arg;

        // 飞刀回溯：技能空着、冷却好了，叫回一把落地的刀（优先回程路线经过对手的）
        if (out.skill == SK_NONE && Me.st == S_FREE && Me.rcd == 0) {
            int bestI = -1;
            double bestV = -1e18;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = o.my_knives()[i];
                if (D.st != KN_GROUND || D.prime > 0) continue;
                double v = -double(ilen(D.x - Me.x, D.y - Me.y)) * 0.1;
                for (int k = 0; k < n; ++k) {
                    if (k == me || !g.p[k].alive || g.p[k].unknown) continue;
                    // 对手到刀-我连线的距离
                    const double ax = double(D.x), ay = double(D.y), bx = double(Me.x), by = double(Me.y);
                    const double ex = double(g.p[k].x), ey = double(g.p[k].y);
                    const double vx = bx - ax, vy = by - ay;
                    const double L2 = vx * vx + vy * vy + 1;
                    double tt = ((ex - ax) * vx + (ey - ay) * vy) / L2;
                    tt = std::max(0.0, std::min(1.0, tt));
                    const double dd = std::hypot(ax + vx * tt - ex, ay + vy * tt - ey);
                    if (dd < 1500) v += (1500 - dd);
                }
                if (v > bestV) bestV = v, bestI = i;
            }
            if (bestI >= 0) {
                out.skill = SK_RECALL;
                out.arg = bestI;
            }
        }
        return out;
    }
};
NINJA_MAIN(Bot)
