// strong_fable_v08f.cpp —— Claude Fable 5.2 按定稿的 v0.8 规则写的强档陪练（只靠选手文档和 ninja.hpp）。
// 做法：
//   1. 观察里别人是 DELAY 步以前的。把自己 DELAY 步前的状态和这几步实际给出的动作放回模拟器里重放一遍，
//      得到"现在"的局面（对手按原来的速度继续走；已经起手的刀会按时出手）。
//   2. 看不见的对手：记住最后出现的位置（他的回溯刀往哪飞也是线索），在模拟里放一个"打不着的影子"，
//      这样他飞回途中的刀在模拟里照常飞，躲得开。
//   3. 每一步把十几个候选走法各往前模拟十几步：会不会中刀、被踢、掉坑。先保命，再按意图走位。
//      普通走位躲不掉就试冲刺、抢先踢（对手冲刺过来踢我时），再不行用回溯（回位全程无敌）。
//   4. 防"回位带刀"：对手的自身回溯快好了、又有刀丢在外面时，先模拟一遍"他现在按下"，记下每把刀飞回的路线，
//      候选走法按"他 2 步前 / 现在 / 2、4、7 步后按下"逐一对时间，来不及反应就会被扫到的走法不选。
//   5. 进攻按得分打：踢得中才踢（冲刺接踢也先模拟）；踢中后补刀、踢中后回溯带刀；回位带刀扫得到人就按；
//      丢刀瞄提前量，按"对手这段时间能横移多远"决定丢不丢。
#include "ninja.hpp"
using namespace ninja;
#ifndef FDEBUG_T0
#define FDEBUG_T0 0
#define FDEBUG_T1 -1
#endif
#ifndef KICKSTRICT
#define KICKSTRICT 1
#endif
#ifndef NORW_CAREFUL
#define NORW_CAREFUL 1
#endif
#ifndef KICKER
#define KICKER 1
#endif
#ifndef ALIGN
#define ALIGN 1
#endif
#ifndef DASHKICK
#define DASHKICK 1
#endif

struct Fable {
    static const int HB = 16;
    static const int HM = 22;
    Player me_hist[HB];
    Knife kn_hist[HB][MAXK];
    Action act_hist[HB];
    i64 hist_t[HB];
    i64 seen_x[MAXP], seen_y[MAXP], seen_t[MAXP];   // 每个对手最后一次被看见的位置（推到当时的"现在"）和时间
    i64 est_wcd[MAXP];                              // 估计的自身回溯冷却
    bool ghost_rw[MAXP];                            // 看不见的对手正在回位（他的刀飞得特别快）
    bool inited = false;
    i64 strafe = 1, last_flip = 0, last_throw = -1000;
    int me = 0;
    int budget = 0;       // 这一步还能模拟多少步（防超时）
    i64 kick_t = -1000;   // 最近一次起脚的时间和对象（判断"他是不是被我踢中的"）
    int kick_who = -1;
    bool my_rewind_ok = false;
    int patrol = 0;
    Player last_P[MAXP];        // 每个对手最后一次看得见时的样子（已推到当时的"现在"，路线补齐过）
    i64 last_P_t[MAXP];
    i64 ghost_age[MAXP];        // 看不见的对手正在回位：他的刀已经飞了几步（= 他回位了几步）
    bool allin_now = false;
    int flee_start = 3;
    bool stuck = false;
    i64 stuck_x = 0, stuck_y = 0;
    // 自己记的每个对手的位置历史（按观察那一刻的步号存；看不见的那几步空着，用的时候插值）。
    // ninja.hpp 的路线记录只要有一步看不见就从头记，对手回位时模拟里的路线会差很远。
    static const int PH = 256;
    i64 ph_x[MAXP][PH], ph_y[MAXP][PH], ph_t[MAXP][PH];
    i64 ph_from[MAXP];          // 他的路线从哪一步算起（开局，或者他上次回位落地）
    bool ph_rw[MAXP];
    i64 kicker[MAXP];           // 这一局里看见他起过几次脚
    i64 kick_seen_t[MAXP];
    // 看不见的对手有两把刀在往回飞：两把刀的飞行方向一交就是他的位置（观察那一刻的）
    bool tri_ok[MAXP];
    i64 tri_x[MAXP], tri_y[MAXP], tri_vx[MAXP], tri_vy[MAXP];
    i64 pobs_x[MAXP], pobs_y[MAXP], pobs_t[MAXP];   // 上一次确切知道他在哪（观察那一刻的位置和时间）

    struct Roll {
        i64 dead = -1;       // 第几步出局；-1 = 没事
        bool stun = false;   // 中途被踢
        bool estun = false;  // 踢中了别人
        i64 clear = 1 << 30; // 和别人的飞刀最近的距离
        int kills = 0;       // 这段时间里出局的对手数
        i64 x = 0, y = 0;
        bool cut = false;    // 预算用完，没模拟
        i64 pts = 0;         // 这段时间里自己多得了几分（引擎按手法计分）
        int np = 0;          // 每步的位置（px[0] = 起点）
        i64 px[HM + 1], py[HM + 1];
    };

    // 对手"回位带刀"时每把刀的路线（按下后第 0、1、2…步的位置）
    struct Curve { int n; i64 x[13], y[13]; bool guess; };   // guess = 主人看不见，路线是按估计的位置算的
    Curve curves[MAXP * MAXK];
    int ncurve = 0;

    static Action cont(const Game& G, int k) {
        Action a;
        const Player& P = G.p[k];
        if (P.alive && !P.unknown && (P.st == S_FREE || P.st == S_THROW || P.st == S_THROWN) && ilen(P.vx, P.vy) >= 40)
            scale_to(P.vx, P.vy, 1000, a.mx, a.my);
        return a;
    }
    // 模拟里的对手：照原来的方向走；正朝我冲刺过来的，够得着就踢
    Action foe_act(const Game& G, int k) const {
        Action a = cont(G, k);
        const Player& P = G.p[k];
        const Player& Me = G.p[me];
        if (!P.alive || P.unknown || P.safe > 0 || !Me.alive) return a;
        if (KICKER && !allin_now && (kicker[k] > 0 || (NORW_CAREFUL && !my_rewind_ok)) && P.st == S_FREE && Me.st == S_FREE) {
            // 这一局里踢过人的对手：我正朝他走、再两步就进他的踢击范围时，他会起脚
            if (G.invuln(me) || Me.timer > 0) return a;
            const i64 dx = Me.x - P.x, dy = Me.y - P.y, d = ilen(dx, dy);
            if (d > 0 && d <= G.cf.kick_reach + 400) {
                const i64 closing = -(Me.vx * dx + Me.vy * dy) / d;
                if (closing >= 120 && d - closing * G.cf.kick_pre <= G.cf.kick_reach - 80) {
                    a.act = A_KICK;
                    a.ax = dx;
                    a.ay = dy;
                }
            }
            return a;
        }
        if (P.st == S_DASH && G.dash_moving(P)) {
            if (G.invuln(me) || Me.st == S_STUN || (Me.st == S_FREE && Me.timer > 0)) return a;
            const i64 dx = Me.x - P.x, dy = Me.y - P.y;
            const i64 slide = P.timer <= G.cf.dash_t + G.cf.dash_post - 1 ? 700 : 0;
            if (ilen(dx, dy) <= G.cf.kick_reach - 150 + slide && dx * P.ax + dy * P.ay > 0) {
                a.act = A_KICK;
                a.ax = dx;
                a.ay = dy;
            }
        }
        return a;
    }

    // 从局面 G 起：第一步给 first，之后 keep 步以内继续朝同一方向走，一共模拟 H 步。
    // hk >= 0：假设 hk 号对手在第 hstep 步放了技能 hskill
    // my2 != nullptr：自己在第 my2step 步再给一个动作（先踢再回溯 / 先踢再补刀）；它是丢刀时瞄 track 号对手当时的位置
    // dk >= 0：自己冲刺途中离 dk 号不到 dk_r 就起脚；flee >= 0：这个对手从第 3 步起背着我跑
    // ck >= 0：dk 号对手从第 ck 步起，我一进他的踢击范围他就起脚（他看见我冲刺后反踢）
    Roll roll(Game G, const Action& first, int keep, int H, int hk = -1, i64 hskill = 0, int hstep = 0,
              const Action* my2 = nullptr, int my2step = -1, int track = -1, int dk = -1, i64 dk_r = 0, int flee = -1, int ck = -1) {
        Roll r;
        const i64 score0 = G.p[me].score;
        if (H > HM) H = HM;
        if (budget < H) { r.cut = true; r.dead = 0; return r; }
        budget -= H;
        Action acts[MAXP];
        const int n = G.n;
        int alive0 = 0;
        bool stun0[MAXP] = {};
        for (int k = 0; k < n; ++k) {
            if (k != me && G.p[k].alive && !is_mate(info(), k)) ++alive0;
            stun0[k] = G.p[k].st == S_STUN;
        }
        const i64 R = G.cf.body_r + G.cf.knife_r;
        r.px[0] = G.p[me].x, r.py[0] = G.p[me].y, r.np = 1;
        for (int s = 0; s < H; ++s) {
            const Player& Me = G.p[me];
            for (int k = 0; k < n; ++k) acts[k] = (k == me) ? Action() : foe_act(G, k);
            if (flee >= 0 && s >= flee_start && G.p[flee].alive) {
                acts[flee].mx = G.p[flee].x - Me.x;
                acts[flee].my = G.p[flee].y - Me.y;
                scale_to(acts[flee].mx, acts[flee].my, 1000, acts[flee].mx, acts[flee].my);
            }
            if (ck >= 0 && dk >= 0 && s >= ck) {
                const Player& T = G.p[dk];
                if (T.alive && T.st == S_FREE && T.safe == 0 && !G.invuln(me) && Me.st != S_STUN && !(Me.st == S_FREE && Me.timer > 0) &&
                    ilen(Me.x - T.x, Me.y - T.y) <= G.cf.kick_reach + 300) {
                    acts[dk].act = A_KICK;
                    acts[dk].ax = Me.x - T.x;
                    acts[dk].ay = Me.y - T.y;
                }
            }
            if (s == 0) acts[me] = first;
            else if (s < keep) { acts[me].mx = first.mx; acts[me].my = first.my; }
            if (s == hstep && hk >= 0) acts[hk].skill = hskill;
            if (my2 && s == my2step) {
                acts[me].act = my2->act; acts[me].skill = my2->skill; acts[me].arg = my2->arg;
                acts[me].ax = my2->ax; acts[me].ay = my2->ay;
                if (my2->act == A_THROW && track >= 0) {
                    acts[me].ax = G.p[track].x + G.p[track].vx * 2 - Me.x;
                    acts[me].ay = G.p[track].y + G.p[track].vy * 2 - Me.y;
                }
            }
            if (dk >= 0 && s >= 1 && Me.st == S_DASH && G.dash_moving(Me) && Me.timer <= G.cf.dash_t + G.cf.dash_post - 1 && G.p[dk].alive) {
                const Player& T = G.p[dk];
                if (ilen(T.x - Me.x, T.y - Me.y) <= dk_r) {
                    acts[me].act = A_KICK;
                    acts[me].ax = T.x + T.vx * 2 - Me.x;
                    acts[me].ay = T.y + T.vy * 2 - Me.y;
                }
            }
            G.over = false;
            G.step(acts);
            const Player& M = G.p[me];
            if (!M.alive) { r.dead = s; break; }
            r.px[r.np] = M.x, r.py[r.np] = M.y, ++r.np;
            if (M.st == S_STUN) r.stun = true;
            for (int k = 0; k < n; ++k) {
                if (k == me || is_mate(info(), k)) continue;
                if (G.p[k].alive && G.p[k].st == S_STUN && !stun0[k]) r.estun = true;
                if (G.invuln(me)) continue;
                for (int i = 0; i < G.cf.knives; ++i) {
                    const Knife& D = G.kn[k][i];
                    if (!knife_flying(D.st)) continue;
                    const i64 d = ilen(D.x - M.x, D.y - M.y) - R;
                    if (d < r.clear) r.clear = d;
                }
            }
        }
        int alive1 = 0;
        for (int k = 0; k < n; ++k)
            if (k != me && G.p[k].alive && !is_mate(info(), k)) ++alive1;
        r.kills = alive0 - alive1;
        r.x = G.p[me].x;
        r.y = G.p[me].y;
        r.pts = G.p[me].score - score0;
        return r;
    }

    // 把看不见的对手放回模拟：一个不动、打不着的影子（他飞回途中的刀这样才会动）
    void put_ghosts(Game& G, const Obs& o) {
        for (int k = 0; k < o.n; ++k) {
            if (k == me || !o.p[k].alive || o.p[k].vis) continue;
            Player& P = G.p[k];
            P.unknown = 0;
            P.x = P.px = seen_x[k];
            P.y = P.py = seen_y[k];
            P.vx = P.vy = 0;
            P.st = S_FREE;
            P.timer = 0;
            P.safe = 100000;
            P.wcd = est_wcd[k];
            P.hn = 1;
            P.hx[0] = P.x, P.hy[0] = P.y;
            const bool recent = o.t - last_P_t[k] < 80 && last_P[k].hn >= 2;
            if (recent) {   // 刚才还看得见：他走过的路线还记着，回位会沿着它倒放
                const Player& L = last_P[k];
                P.hn = L.hn;
                for (i64 i = 0; i < L.hn; ++i) P.hx[i] = L.hx[i], P.hy[i] = L.hy[i];
            }
            P.rwx = P.hx[0], P.rwy = P.hy[0];
            P.rw_on = 0;
            if (ghost_rw[k]) {   // 他正在回位（刀按 REWIND_KV 飞）：刀飞了几步，他就倒放了几步
                const i64 dur = G.cf.rewind_dur;
                const i64 T = iclamp(dur - ghost_age[k], 1, dur);
                P.st = S_REWIND;
                P.timer = T;
                P.rw_on = 1;
                P.safe = 0;
                if (tri_ok[k] && dur + 1 < MAXH) {   // 位置是交出来的：之后按刚才的速度直线倒放
                    P.hn = dur + 1;
                    for (i64 j = 0; j <= dur; ++j) P.hx[j] = tri_x[k] + tri_vx[k] * (T - j), P.hy[j] = tri_y[k] + tri_vy[k] * (T - j);
                    P.x = P.px = tri_x[k], P.y = P.py = tri_y[k];
                    P.rwx = P.hx[0], P.rwy = P.hy[0];
                } else if (recent) {
                    const i64 num = (P.hn - 1) * T, j = num / dur, r = num % dur;
                    P.x = P.hx[j], P.y = P.hy[j];
                    if (r && j + 1 < P.hn) P.x += (P.hx[j + 1] - P.hx[j]) * r / dur, P.y += (P.hy[j + 1] - P.hy[j]) * r / dur;
                    P.px = P.x, P.py = P.y;
                }
            }
            i64 h = 0;
            for (int i = 0; i < G.cf.knives; ++i)
                if (G.kn[k][i].st == KN_HAND) ++h, G.kn[k][i].x = P.x, G.kn[k][i].y = P.y;
            P.hand = h;
        }
    }

    // 按位置历史重建 k 号对手的回位路线。tau = 这份观察是哪一步的。
    void rebuild_path(Player& P, int k, i64 tau) const {
        const Config& cf = info().cfg;
        const i64 back = cf.rewind_back;
        if (back <= 0 || back + 2 >= MAXH) return;
        // 正在回位：路线停在他按下的那一步
        const i64 tend = P.st == S_REWIND ? tau - (cf.rewind_dur - P.timer) : tau;
        const i64 t0 = imax(imax(ph_from[k], tend - back), 0);
        const i64 n = tend - t0 + 1;
        if (n < 1 || n > back + 1) return;
        static i64 X[MAXH], Y[MAXH];
        static bool K[MAXH];
        bool any = false;
        for (i64 j = 0; j < n; ++j) {
            const i64 tt = t0 + j;
            K[j] = ph_t[k][tt % PH] == tt;
            if (K[j]) X[j] = ph_x[k][tt % PH], Y[j] = ph_y[k][tt % PH], any = true;
        }
        if (P.rwx || P.rwy) X[0] = P.rwx, Y[0] = P.rwy, K[0] = true, any = true;   // 落点就是路线的第一个点
        if (!any) return;
        i64 first = 0;
        while (!K[first]) ++first;
        for (i64 j = 0; j < first; ++j) X[j] = X[first], Y[j] = Y[first];
        i64 last = first;
        for (i64 j = first + 1; j < n; ++j) {
            if (!K[j]) continue;
            for (i64 q = last + 1; q < j; ++q) X[q] = X[last] + (X[j] - X[last]) * (q - last) / (j - last), Y[q] = Y[last] + (Y[j] - Y[last]) * (q - last) / (j - last);
            last = j;
        }
        for (i64 j = last + 1; j < n; ++j) X[j] = X[last], Y[j] = Y[last];
        P.hn = n;
        for (i64 j = 0; j < n; ++j) P.hx[j] = X[j], P.hy[j] = Y[j];
    }

    // 把观察推到"现在"
    Game now_game(const Obs& o) {
        const GameInfo& gi = info();
        const i64 d = gi.cfg.delay;
        Game G(gi, o);
        put_ghosts(G, o);
        // 别人的自身回溯路线：按自己记的位置历史重建（缺口插值；观察里给了落点就把第一个点对成落点）
        for (int k = 0; k < o.n; ++k)
            if (k != me && G.p[k].alive && o.p[k].vis) rebuild_path(G.p[k], k, imax(0, o.t - d));
        const i64 t0 = o.t - d;
        if (d <= 0 || d >= HB || t0 < 0) return G;
        for (i64 s = t0; s < o.t; ++s)
            if (hist_t[s % HB] != s) return G;
        G.t = t0;
        G.p[me] = me_hist[t0 % HB];
        G.p[me].team = gi.team[me];
        G.p[me].px = G.p[me].x;
        G.p[me].py = G.p[me].y;
        G.p[me].unknown = 0;
        for (int i = 0; i < MAXK; ++i) G.kn[me][i] = kn_hist[t0 % HB][i];
        Action acts[MAXP];
        for (i64 s = t0; s < o.t; ++s) {
            for (int k = 0; k < o.n; ++k) acts[k] = (k == me) ? act_hist[s % HB] : cont(G, k);
            G.over = false;
            G.step(acts);
        }
        G.p[me] = o.me();   // 自己用真实的
        G.p[me].team = gi.team[me];
        G.p[me].px = G.p[me].x;
        G.p[me].py = G.p[me].y;
        G.p[me].unknown = 0;
        for (int i = 0; i < MAXK; ++i) G.kn[me][i] = o.my_knives()[i];
        G.t = o.t;
        G.over = false;
        return G;
    }

    // 对手现在按自身回溯的话，他的刀各自怎么飞回去
    void build_curves(const Game& G0, const Obs& o) {
        ncurve = 0;
        const Config& cf = info().cfg;
        if (cf.rewind_back <= 0 || cf.rewind_knives <= 0) return;
        const Player& M = G0.p[me];
        bool on[MAXP] = {}, any = false;
        for (int k = 0; k < o.n; ++k) {
            if (k == me || is_mate(info(), k) || !G0.p[k].alive) continue;
            const Player& P = G0.p[k];
            if (P.st == S_REWIND || P.rw_on || est_wcd[k] > 14) continue;
            if (P.st != S_FREE && !cf.rewind_any) continue;
            bool out = false;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = G0.kn[k][i];
                if ((D.st == KN_GROUND || D.st == KN_OUT) && ilen(D.x - M.x, D.y - M.y) < 13000) out = true;
            }
            if (out) on[k] = true, any = true;
        }
        if (!any) return;
        Game S = G0;
        S.p[me].unknown = 1;
        int cid[MAXP][MAXK];
        for (int k = 0; k < MAXP; ++k)
            for (int i = 0; i < MAXK; ++i) cid[k][i] = -1;
        Action acts[MAXP];
        for (int k = 0; k < o.n; ++k)
            if (on[k]) {
                Player& P = S.p[k];
                P.wcd = 0;
                if (P.hn < 1) P.hx[0] = P.x, P.hy[0] = P.y, P.hn = 1;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = S.kn[k][i];
                    if ((D.st == KN_GROUND || D.st == KN_OUT) && ncurve < MAXP * MAXK) {
                        cid[k][i] = ncurve;
                        curves[ncurve].n = 0;
                        curves[ncurve].guess = !o.p[k].vis;
                        curves[ncurve].x[0] = D.x, curves[ncurve].y[0] = D.y;
                        ++ncurve;
                    }
                }
            }
        for (int s = 0; s < 11; ++s) {
            for (int k = 0; k < o.n; ++k) {
                acts[k] = Action();
                if (on[k] && s == 0) acts[k].skill = SK_REWIND;
            }
            S.over = false;
            S.step(acts);
            bool live = false;
            for (int k = 0; k < o.n; ++k)
                for (int i = 0; i < cf.knives; ++i) {
                    const int c = cid[k][i];
                    if (c < 0) continue;
                    const Knife& D = S.kn[k][i];
                    Curve& C = curves[c];
                    if (C.n < 12) ++C.n, C.x[C.n] = D.x, C.y[C.n] = D.y;
                    if (D.st != KN_BACK) cid[k][i] = -1;
                    else live = true;
                }
            if (!live) break;
        }
    }
    // 这个走法会不会被"回位带刀"扫到、而且来不及反应。返回罚分。
    i64 sweep_pen(const Roll& r) const {
        if (ncurve == 0 || r.np < 2) return 0;
        static const int DS[5] = {-2, 0, 2, 4, 7};
        static const i64 W[5] = {2500000, 2500000, 1500000, 1000000, 500000};
        const i64 R = info().cfg.body_r + info().cfg.knife_r + 130;
        i64 pen = 0;
        for (int di = 0; di < 5; ++di) {
            const int d = DS[di];
            i64 worst = 0;
            for (int c = 0; c < ncurve && worst < W[di]; ++c) {
                const Curve& C = curves[c];
                for (int j = 1; j < r.np; ++j) {
                    const int idx = j - d;
                    if (idx < 1) continue;
                    if (idx > C.n) break;
                    if (!seg_near_origin(C.x[idx - 1] - r.px[j - 1], C.y[idx - 1] - r.py[j - 1], C.x[idx] - r.px[j], C.y[idx] - r.py[j], R)) continue;
                    // 看到他按下要 3 步；自己的回溯好着就能无敌躲掉，否则要更早看到才走得开
                    i64 w = C.guess ? W[di] / 5 : W[di];   // 主人看不见：路线只是猜的，别为了它把自己钉在原地
                    if (my_rewind_ok && idx >= 4) w = 400;
                    else if (idx >= 9) w = 400;
                    if (w > worst) worst = w;
                    break;
                }
            }
            pen += worst;
        }
        return pen;
    }

    static i64 seg_dist(i64 ax, i64 ay, i64 bx, i64 by, i64 px, i64 py) {
        const i64 dx = bx - ax, dy = by - ay;
        const i64 dd = dx * dx + dy * dy;
        if (dd == 0) return ilen(px - ax, py - ay);
        i64 tn = iclamp((px - ax) * dx + (py - ay) * dy, 0, dd);
        return ilen(px - (ax + rdiv(dx * tn, dd)), py - (ay + rdiv(dy * tn, dd)));
    }

    // k 号对手 T 步以后在哪（照现在的状态滑行 / 冲刺下去）
    void predict(const Game& G0, int k, int T, i64& x, i64& y) {
        Game S = G0;
        S.p[me].unknown = 1;
        Action acts[MAXP];
        if (budget >= T) {
            budget -= T;
            for (int s = 0; s < T; ++s) {
                for (int q = 0; q < S.n; ++q) acts[q] = Action();
                S.over = false;
                S.step(acts);
            }
        }
        x = S.p[k].x, y = S.p[k].y;
    }

    // ---- 寻路：ninja.hpp 的 path_next 不管身体半径，会顶在只有一格宽的缝上。这里用半格间距的点阵，点上要放得下整个身体。
    std::vector<char> nav_ok;
    std::vector<int> nav_d;
    const Map* nav_map = nullptr;
    int nav_goal = -1, NX = 0, NY = 0;
    static const i64 NS = CELL / 2;
    bool spot_ok(i64 x, i64 y) const {
        const GameInfo& gi = info();
        const i64 m = 180;
        return standable(gi, x, y, 0) && standable(gi, x - m, y - m, 0) && standable(gi, x + m, y - m, 0) && standable(gi, x - m, y + m, 0) &&
               standable(gi, x + m, y + m, 0) && !circle_hits_wall(gi.M(), gi.cfg.body_r - 5, x, y);
    }
    bool walk_clear(i64 x0, i64 y0, i64 x1, i64 y1) const {
        const i64 L = ilen(x1 - x0, y1 - y0);
        const i64 n = L / 125 + 1;
        for (i64 i = 1; i <= n; ++i)
            if (!spot_ok(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n)) return false;
        return true;
    }
    // need_d = 找起点：要有到终点的路，而且从 (x, y) 直着走得到（不然会顶在墙角上不动）
    int nav_near(i64 x, i64 y, int rad, bool need_d) const {
        const int ci = int(rdiv(x, NS)), cj = int(rdiv(y, NS));
        int best = -1;
        i64 bd = -1;
        for (int pass = 0; pass < 2 && best < 0; ++pass)
            for (int j = cj - rad; j <= cj + rad; ++j)
                for (int i = ci - rad; i <= ci + rad; ++i) {
                    if (i < 0 || j < 0 || i >= NX || j >= NY || !nav_ok[size_t(j) * NX + i]) continue;
                    if (need_d && nav_d[size_t(j) * NX + i] < 0) continue;
                    i64 d = ilen(i * NS - x, j * NS - y);
                    if (need_d) d += i64(nav_d[size_t(j) * NX + i]) * NS;
                    if (bd >= 0 && d >= bd) continue;
                    if (need_d && pass == 0 && !walk_clear(x, y, i * NS, j * NS)) continue;
                    bd = d, best = j * NX + i;
                }
        return best;
    }
    // 从 (x, y) 去 (gx, gy)：返回这一步该朝哪个点走
    bool nav_next(i64 x, i64 y, i64 gx, i64 gy, i64& px, i64& py) {
        const Map& Mp = info().M();
        if (nav_map != &Mp) {
            nav_map = &Mp;
            NX = Mp.nx * 2 + 1, NY = Mp.ny * 2 + 1;
            nav_ok.assign(size_t(NX) * NY, 0);
            for (int j = 0; j < NY; ++j)
                for (int i = 0; i < NX; ++i) nav_ok[size_t(j) * NX + i] = spot_ok(i * NS, j * NS) ? 1 : 0;
            nav_goal = -1;
        }
        const int goal = nav_near(gx, gy, 8, false);
        if (goal < 0) return false;
        if (goal != nav_goal) {
            nav_goal = goal;
            nav_d.assign(size_t(NX) * NY, -1);
            std::vector<int> q;
            q.reserve(size_t(NX) * NY);
            q.push_back(goal);
            nav_d[size_t(goal)] = 0;
            for (size_t h = 0; h < q.size(); ++h) {
                const int c = q[h], ci = c % NX, cj = c / NX;
                static const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
                for (int k = 0; k < 4; ++k) {
                    const int i = ci + di[k], j = cj + dj[k];
                    if (i < 0 || j < 0 || i >= NX || j >= NY) continue;
                    const size_t id = size_t(j) * NX + i;
                    if (!nav_ok[id] || nav_d[id] >= 0) continue;
                    nav_d[id] = nav_d[size_t(c)] + 1;
                    q.push_back(int(id));
                }
            }
        }
        int cur = nav_near(x, y, 3, true);
        if (cur < 0) return false;
        px = (cur % NX) * NS, py = (cur / NX) * NS;
        for (int hop = 0; hop < 16 && nav_d[size_t(cur)] > 0; ++hop) {
            const int ci = cur % NX, cj = cur / NX;
            int nb = -1;
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const int i = ci + di, j = cj + dj;
                    if ((!di && !dj) || i < 0 || j < 0 || i >= NX || j >= NY) continue;
                    const size_t id = size_t(j) * NX + i;
                    if (!nav_ok[id] || nav_d[id] < 0) continue;
                    if (di && dj && (!nav_ok[size_t(cj) * NX + i] || !nav_ok[size_t(j) * NX + ci])) continue;
                    if (nb < 0 || nav_d[id] < nav_d[size_t(nb)]) nb = int(id);
                }
            if (nb < 0 || nav_d[size_t(nb)] >= nav_d[size_t(cur)]) break;
            cur = nb;
            const i64 nx = (cur % NX) * NS, ny = (cur / NX) * NS;
            if (!walk_clear(x, y, nx, ny)) break;
            px = nx, py = ny;
        }
        if (nav_d[size_t(cur)] == 0 && walk_clear(x, y, gx, gy)) px = gx, py = gy;
        return true;
    }

    void remember(const Obs& o, const Action& a) {
        me_hist[o.t % HB] = o.me();
        for (int i = 0; i < MAXK; ++i) kn_hist[o.t % HB][i] = o.my_knives()[i];
        act_hist[o.t % HB] = a;
        hist_t[o.t % HB] = o.t;
    }

    Action decide(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        me = o.seat;
        const Player& M = o.me();
        Action out;
        if (!inited) {
            inited = true;
            for (int k = 0; k < MAXP; ++k) seen_x[k] = gi.spx[k], seen_y[k] = gi.spy[k], seen_t[k] = -1000, est_wcd[k] = cf.rewind_start, ghost_rw[k] = false, last_P_t[k] = -100000, ghost_age[k] = 0, tri_ok[k] = false, pobs_t[k] = -100000, pobs_x[k] = pobs_y[k] = 0, kicker[k] = 0, kick_seen_t[k] = -1000;
            for (auto& v : hist_t) v = -1;
            for (int k = 0; k < MAXP; ++k) {
                ph_from[k] = 0, ph_rw[k] = false;
                for (int i = 0; i < PH; ++i) ph_t[k][i] = -1;
            }
        }
        if (!M.alive) return out;
        budget = o.n > 2 ? 2600 : 3600;   // 四人局每模拟一步更贵

        // ---- 看不见的对手：他的刀透露了位置
        for (int k = 0; k < o.n; ++k) {
            ghost_rw[k] = false;
            ghost_age[k] = 0;
            tri_ok[k] = false;
            if (k != me && o.p[k].alive && o.p[k].vis) pobs_x[k] = o.p[k].x, pobs_y[k] = o.p[k].y, pobs_t[k] = o.t - cf.delay;
            if (k != me && o.p[k].alive && o.p[k].vis) {
                const i64 tau = imax(0, o.t - cf.delay);
                if (o.p[k].st == S_REWIND) {
                    ph_rw[k] = true;
                } else {
                    if (ph_rw[k]) ph_rw[k] = false, ph_from[k] = tau;   // 刚落地：路线从落点重新记
                    ph_x[k][tau % PH] = o.p[k].x, ph_y[k][tau % PH] = o.p[k].y, ph_t[k][tau % PH] = tau;
                }
            }
            if (k != me && o.p[k].alive && o.p[k].vis && o.p[k].st == S_KICK && o.t - kick_seen_t[k] > 4) ++kicker[k], kick_seen_t[k] = o.t;
            if (k == me || is_mate(gi, k) || !o.p[k].alive || o.p[k].vis) continue;
            {
                i64 fast_age = 1000;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& A = o.kn[k][i];
                    if (A.st != KN_BACK || !(A.vx || A.vy)) continue;
                    if (ilen(A.vx, A.vy) > cf.recall_v + 100 && A.age < fast_age) fast_age = A.age;
                    for (int j = i + 1; j < cf.knives && !tri_ok[k]; ++j) {
                        const Knife& B = o.kn[k][j];
                        if (B.st != KN_BACK || !(B.vx || B.vy)) continue;
                        const i64 cr = A.vx * B.vy - A.vy * B.vx;
                        if (iabs(cr) * 8 < ilen(A.vx, A.vy) * ilen(B.vx, B.vy)) continue;   // 两条线差不多平行：交不出来
                        const i64 num = (B.x - A.x) * B.vy - (B.y - A.y) * B.vx;
                        if ((num > 0) != (cr > 0)) continue;
                        const i64 px = A.x + rdiv(A.vx * num, cr), py = A.y + rdiv(A.vy * num, cr);
                        if (px < -500 || py < -500 || px > gi.M().width() + 500 || py > gi.M().height() + 500) continue;
                        tri_ok[k] = true, tri_x[k] = px, tri_y[k] = py;
                    }
                }
                if (tri_ok[k]) {
                    const i64 tau = o.t - cf.delay, dt = tau - pobs_t[k];
                    tri_vx[k] = tri_vy[k] = 0;
                    if (dt >= 1 && dt <= 2) tri_vx[k] = (tri_x[k] - pobs_x[k]) / dt, tri_vy[k] = (tri_y[k] - pobs_y[k]) / dt;
                    pobs_x[k] = tri_x[k], pobs_y[k] = tri_y[k], pobs_t[k] = tau;
                    if (fast_age < 1000) ghost_rw[k] = true, ghost_age[k] = fast_age;
                    seen_x[k] = tri_x[k], seen_y[k] = tri_y[k], seen_t[k] = o.t;
                    seen_x[k] = iclamp(seen_x[k], 300, gi.M().width() - 300);
                    seen_y[k] = iclamp(seen_y[k], 300, gi.M().height() - 300);
                    continue;
                }
            }
            for (int pass = 0; pass < 2; ++pass)
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.kn[k][i];
                    if (D.st == KN_OUT && D.age <= 1 && o.t - seen_t[k] > 3 && pass == 0)   // 刚出手的刀：他就在刀尾
                        seen_x[k] = D.x - rdiv(D.vx * cf.knife_v * D.age, UNIT), seen_y[k] = D.y - rdiv(D.vy * cf.knife_v * D.age, UNIT), seen_t[k] = o.t;
                    if (D.st == KN_BACK && (D.vx || D.vy)) {   // 飞回的刀朝着他：把估计的位置挪到这条射线上
                        const i64 vl = ilen(D.vx, D.vy);
                        if (vl > cf.recall_v + 100) {
                            ghost_rw[k] = true;
                            if (D.age > ghost_age[k]) ghost_age[k] = D.age;
                        }
                        if (ghost_rw[k] && o.t - last_P_t[k] < 80 && last_P[k].hn >= 2) continue;   // 路线记着：落点是已知的，见下
                        const i64 tn = ((seen_x[k] - D.x) * D.vx + (seen_y[k] - D.y) * D.vy) / imax(1, vl);
                        const i64 tt = imax(tn, 1500);
                        seen_x[k] = D.x + D.vx * tt / imax(1, vl);
                        seen_y[k] = D.y + D.vy * tt / imax(1, vl);
                    }
                }
            if (ghost_rw[k] && o.t - last_P_t[k] < 80 && last_P[k].hn >= 2) seen_x[k] = last_P[k].hx[0], seen_y[k] = last_P[k].hy[0], seen_t[k] = o.t;
            seen_x[k] = iclamp(seen_x[k], 300, gi.M().width() - 300);
            seen_y[k] = iclamp(seen_y[k], 300, gi.M().height() - 300);
        }

        Game G = now_game(o);
        if (kick_who >= 0 && o.t - kick_t <= 40 && G.p[kick_who].alive && o.p[kick_who].vis && G.p[kick_who].st == S_STUN)
            G.p[kick_who].kicked_by = me;   // 观察里没有"被谁踢的"，自己记着
        else if (o.t - kick_t > 40) kick_who = -1;
        const i64 cx = gi.M().width() / 2, cy = gi.M().height() / 2;
        const bool back = cf.rewind_back > 0;
        // 落点就在脚下也照样能用：回位的 10 步和落地后的 6 步都是无敌的
        const bool can_rewind = back && M.wcd == 0 && !M.rw_on && M.st != S_REWIND && (M.st == S_FREE || cf.rewind_any) &&
                                standable(gi, M.rwx, M.rwy, o.t + cf.rewind_dur + 2);
        my_rewind_ok = can_rewind;
        bool vis[MAXP] = {};
        for (int k = 0; k < o.n; ++k) vis[k] = o.p[k].vis != 0;

        // ---- 记忆
        for (int k = 0; k < o.n; ++k) {
            if (k == me || is_mate(gi, k) || !o.p[k].alive) continue;
            if (vis[k]) {
                seen_x[k] = G.p[k].x, seen_y[k] = G.p[k].y, seen_t[k] = o.t;
                est_wcd[k] = G.p[k].wcd;
                last_P[k] = G.p[k], last_P_t[k] = o.t;
            } else if (est_wcd[k] > 0) {
                --est_wcd[k];
            }
        }
        if (M.st == S_REWIND) { remember(o, out); return out; }

        // ---- 对手：最近的看得见的；一个都看不见就找"最后出现的位置"最近的
        int e = -1, ghost = -1;
        i64 dist = -1, gdist = -1;
        for (int k = 0; k < o.n; ++k) {
            if (k == me || is_mate(gi, k) || !o.p[k].alive || !G.p[k].alive) continue;
            if (vis[k]) {
                const i64 d = ilen(G.p[k].x - M.x, G.p[k].y - M.y);
                if (dist < 0 || d < dist) dist = d, e = k;
            } else {
                const i64 d = ilen(seen_x[k] - M.x, seen_y[k] - M.y);
                if (gdist < 0 || d < gdist) gdist = d, ghost = k;
            }
        }
        if (o.t % 30 == 0) {
            stuck = e < 0 && ilen(M.x - stuck_x, M.y - stuck_y) < 200;
            stuck_x = M.x, stuck_y = M.y;
        } else {
            stuck = false;
        }
        if (ghost >= 0 && (gdist < 1300 || stuck) && e != ghost) {   // 到了没人（或者卡住走不过去）：换下一个地方找（各人的出生点、正中，轮流）
            for (int tries = 0; tries <= o.n; ++tries) {
                patrol = (patrol + 1) % (o.n + 1);
                const i64 wx0 = patrol < o.n ? gi.spx[patrol] : cx, wy0 = patrol < o.n ? gi.spy[patrol] : cy;
                if (ilen(wx0 - M.x, wy0 - M.y) > 3500) { seen_x[ghost] = wx0, seen_y[ghost] = wy0; break; }
            }
            seen_t[ghost] = -1000;
            gdist = ilen(seen_x[ghost] - M.x, seen_y[ghost] - M.y);
        }

        // ---- 有没有眼前的威胁（决定模拟得多细）
        bool threat = M.st == S_STUN;
        for (int k = 0; k < o.n && !threat; ++k) {
            if (k == me || is_mate(gi, k) || !G.p[k].alive) continue;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = G.kn[k][i];
                if ((knife_flying(D.st) || D.prime > 0) && ilen(D.x - M.x, D.y - M.y) < cf.range + 1500) threat = true;
            }
            if (vis[k]) {
                const i64 d = ilen(G.p[k].x - M.x, G.p[k].y - M.y);
                if (G.p[k].st == S_THROW || G.p[k].st == S_KICK || G.p[k].st == S_REWIND || d < 2500) threat = true;
                if (G.p[k].st == S_DASH && d < 5500) threat = true;
            }
        }
        build_curves(G, o);
        if (ncurve > 0) threat = true;

        int foes_alive = 0;
        for (int k = 0; k < o.n; ++k)
            if (k != me && !is_mate(gi, k) && o.p[k].alive) ++foes_alive;
        const bool allin = o.t >= cf.steps - (foes_alive <= 1 ? 500 : 240);
        allin_now = allin;
        // ---- 意图：想往哪走
        i64 gx = cx, gy = cy;       // 目标点
        i64 wx = 0, wy = 0;         // 想走的方向（× 1000）
        bool hold = false;          // 想站着不动（占过载装置）
        const bool amp_soon = M.amp == 0 && cf.amp_start > 0 && (o.amp_on || (o.amp_next >= 0 && o.amp_next - o.t < 50));
        bool go_amp = false;
        if (amp_soon) {
            const i64 dme = ilen(cx - M.x, cy - M.y);
            go_amp = e < 0 || dme < ilen(cx - G.p[e].x, cy - G.p[e].y) + 1500 || M.hand == 0;
        }
        if (o.t - last_flip > 40) strafe = -strafe, last_flip = o.t;
        if (go_amp) {
            gx = cx, gy = cy;
            if (ilen(cx - M.x, cy - M.y) < cf.amp_r - 250 && o.amp_on) hold = true;
        } else if (e >= 0) {
            const Player& E = G.p[e];
            const i64 dx = E.x - M.x, dy = E.y - M.y;
            // 手里有刀：保持 3.6 米左右绕着走；没刀：退到 6 米外等刀回来
            // 按得分打：他一时出不了手（没刀，或者出刀冷却比我贴上去的时间还长）时，贴到踢得着的距离
            bool mine_out = false;
            for (int i = 0; i < cf.knives; ++i)
                if (o.my_knives()[i].st == KN_GROUND || o.my_knives()[i].st == KN_OUT) mine_out = true;
            const bool e_quiet = E.hand == 0 || (dist - 1300) / imax(1, cf.run_v) + cf.kick_pre + 2 < E.tcd;
            // 快到时限了还没分出胜负（打满时限谁都没有名次分）：只剩一个对手时最后 25 秒、否则最后 12 秒，贴上去拼踢
            const bool hunt = (e_quiet || allin) && !G.invuln(e) && (M.hand > 0 || (can_rewind && mine_out) || allin);
            const i64 want = hunt ? 1100 : (M.hand > 0 ? 3600 : 6200);
            i64 rad = dist > want + 500 ? 3 : dist < want - 500 ? -3 : 0;
            wx = dx * rad - dy * strafe;
            wy = dy * rad + dx * strafe;
            gx = -1;
            // 摆"回位带刀"：自己的回溯好了、地上有刀时，走到"刀 → 对手"连线的延长线上去——刀飞回来的头几步正好穿过他，他来不及反应
            if (ALIGN && can_rewind && cf.rewind_knives > 0 && !hunt && !G.invuln(e)) {
                i64 bc = 5200, bx = 0, by = 0;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.my_knives()[i];
                    if (D.st != KN_GROUND || D.prime > 0) continue;
                    const i64 dke = ilen(E.x - D.x, E.y - D.y);
                    if (dke < 900 || dke > 7000 || wall_between(gi.M(), D.x, D.y, E.x, E.y)) continue;
                    static const i64 RR[3] = {3400, 2600, 1900};
                    for (int j = 0; j < 3; ++j) {
                        const i64 tx = E.x + (E.x - D.x) * RR[j] / dke, ty = E.y + (E.y - D.y) * RR[j] / dke;
                        if (!spot_ok(tx, ty) || wall_between(gi.M(), E.x, E.y, tx, ty)) continue;
                        const i64 c = ilen(tx - M.x, ty - M.y) + (dke > 4300 ? (dke - 4300) / 2 : 0) + j * 300;
                        if (c < bc) bc = c, bx = tx, by = ty;
                        break;
                    }
                }
                if (bc < 5200) gx = bx, gy = by;
            }
        } else if (ghost >= 0) {
            gx = seen_x[ghost], gy = seen_y[ghost];
            // 他刚消失在掩体后面、离得又近：别直着走过去。他在掩体后面起手，等绕出来我才看见，那时刀已经出手了。
            // 隔开 5 米绕着走，逼他先露面；过了 4 秒还没动静再去找。
            if (o.t - seen_t[ghost] < 80 && gdist < 5600) {
                const i64 dx = gx - M.x, dy = gy - M.y;
                const i64 rad = gdist < 4600 ? -3 : gdist > 5400 ? 2 : 0;
                wx = dx * rad - dy * strafe;
                wy = dy * rad + dx * strafe;
                gx = -1;
            }
        }
        if (gx >= 0) {
            i64 px = gx, py = gy;
            if (!walk_clear(M.x, M.y, gx, gy) && !nav_next(M.x, M.y, gx, gy, px, py)) path_next(gi, M.x, M.y, gx, gy, o.t, px, py);
            wx = px - M.x, wy = py - M.y;
        }
        i64 ux = 0, uy = 0;
        scale_to(wx, wy, 1000, ux, uy);

        // 对手的刀要飞回去的路线：落地的刀 → 他本人（飞刀回溯好了时）
        struct Line { i64 ax, ay, bx, by; };
        Line lines[MAXP * MAXK * 2];
        int nl = 0;
        for (int k = 0; k < o.n; ++k) {
            if (k == me || is_mate(gi, k) || !G.p[k].alive || !vis[k]) continue;
            const Player& E = G.p[k];
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = G.kn[k][i];
                if (D.st != KN_GROUND || D.prime > 0 || ilen(D.x - M.x, D.y - M.y) > 6000) continue;
                if (E.rcd <= 8) lines[nl++] = {D.x, D.y, E.x, E.y};
            }
        }

        // 要躲着走的刀：主人看不见时，他落地的刀（他一回溯，刀第一步就窜出 1.5 米）、被点名或正在飞回的刀（不知道往哪飞）
        struct Fear { i64 x, y, r, w; };
        Fear fears[MAXP * MAXK];
        int nf = 0;
        for (int k = 0; k < o.n; ++k) {
            if (k == me || is_mate(gi, k) || !G.p[k].alive || vis[k]) continue;
            const bool rw_ready = back && cf.rewind_knives > 0 && est_wcd[k] <= 8;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = G.kn[k][i];
                if (ilen(D.x - M.x, D.y - M.y) > 6000) continue;
                if (D.prime > 0 && D.st != KN_BACK) fears[nf++] = {D.x, D.y, 3600, 300000};   // 被点名、马上起飞，却不知道往哪飞：离远点
                else if (D.st == KN_BACK) fears[nf++] = {D.x, D.y, 2600, 2000};
                else if ((D.st == KN_GROUND || D.st == KN_OUT) && rw_ready) fears[nf++] = {D.x, D.y, 2300, 1600};
            }
        }

        // ---- 候选走法
        static const i64 DX[16] = {1000, 924, 707, 383, 0, -383, -707, -924, -1000, -924, -707, -383, 0, 383, 707, 924};
        static const i64 DY[16] = {0, 383, 707, 924, 1000, 924, 707, 383, 0, -383, -707, -924, -1000, -924, -707, -383};
        const int H = threat ? 14 : 7, keep = threat ? 14 : 4;
        const int stepd = threat ? 1 : 2;
        auto score = [&](const Roll& r, bool still) -> i64 {
            if (r.cut) return -(i64(1) << 40);
            i64 s = 0;
            if (r.dead >= 0) s -= 10000000 - r.dead * 100000;
            else s -= sweep_pen(r);
            if (r.stun) s -= 4000;
            if (threat) s += imin(r.clear, 1400) * 2;
            // 擦着刀过去的不算躲开：追着主人飞的回溯刀，模拟里的路线会差出十几厘米
            if (r.dead < 0 && r.clear < 130) s -= 4000;
            else if (r.dead < 0 && r.clear < 300) s -= 1500;
            const i64 prog = ((r.x - M.x) * ux + (r.y - M.y) * uy) / 1000 * 4 / keep;   // 朝想去的方向实际走出了多远
            s += hold ? (still ? 900 : -ilen(r.x - cx, r.y - cy)) : prog;
            for (int i = 0; i < nl; ++i)
                if (seg_dist(lines[i].ax, lines[i].ay, lines[i].bx, lines[i].by, r.x, r.y) < 750) s -= 700;
            for (int i = 0; i < nf; ++i) {
                const i64 d = ilen(fears[i].x - r.x, fears[i].y - r.y);
                if (d < fears[i].r && !wall_between(gi.M(), fears[i].x, fears[i].y, r.x, r.y)) s -= fears[i].w * (fears[i].r - d) / fears[i].r;
            }
            return s;
        };
        Action best;
        Roll bestr;
        i64 bests = -(i64(1) << 50);
        {
            Action a;   // 站着不动
            Roll r = roll(G, a, keep, H);
            bests = score(r, true) - (hold ? 0 : 150);
            best = a, bestr = r;
        }
        for (int i = 0; i < 16; i += stepd) {
            Action a;
            a.mx = DX[i], a.my = DY[i];
            Roll r = roll(G, a, keep, H);
            const i64 s = score(r, false);
            if (s > bests) bests = s, best = a, bestr = r;
        }
        bool escape = false;   // 用了冲刺、抢踢或回溯保命：这一步不再做别的
        {
            // 对手朝我冲刺过来（多半要接踢）：算下来能抢先踢中他就踢。不等"走不掉"才试——
            // 模拟里刚好走得掉的那种，下一步重新算时往往就走不掉了。
            if (M.st == S_FREE && M.safe == 0 && bestr.dead < 0)
                for (int k = 0; k < o.n; ++k) {
                    if (k == me || is_mate(gi, k) || !G.p[k].alive || !vis[k] || G.p[k].st != S_DASH) continue;
                    if (ilen(G.p[k].x - M.x, G.p[k].y - M.y) > 4500) continue;
                    if ((M.x - G.p[k].x) * G.p[k].ax + (M.y - G.p[k].y) * G.p[k].ay <= 0) continue;
                    Action a = best;
                    a.act = A_KICK, a.ax = G.p[k].x - M.x, a.ay = G.p[k].y - M.y;
                    Roll r = roll(G, a, 0, 12);
                    if (r.dead < 0 && r.estun && !r.stun) {
                        const i64 s = score(r, false) + 3000;
                        if (s > bests) bests = s, best = a, bestr = r, escape = true, kick_t = o.t, kick_who = k;
                    }
                }
        }
        if (!escape && (bestr.dead >= 0 || bestr.stun)) {
            // 走不掉：试冲刺
            if (M.st == S_FREE && M.cd == 0 && (bestr.dead >= 0 || bestr.stun)) {
                for (int i = 0; i < 16; i += 2) {
                    Action a;
                    a.mx = DX[i], a.my = DY[i], a.act = A_DASH, a.ax = DX[i], a.ay = DY[i];
                    Roll r = roll(G, a, 14, 14);
                    const i64 s = score(r, false) - 300;
                    if (s > bests) bests = s, best = a, bestr = r, escape = true;
                }
            }
        }
        // 对手正在回位、他的刀正扫过来，而最好的走法也只是擦边躲开：模拟里他的路线不一定准，当成躲不掉
        bool sweeping = false;
        for (int k = 0; k < o.n; ++k)
            if (k != me && !is_mate(gi, k) && G.p[k].alive && G.p[k].st == S_REWIND) sweeping = true;
        const bool graze = sweeping && bestr.dead < 0 && bestr.clear < 300;
        if (!escape && (bestr.dead >= 0 || bestr.stun || graze)) {
            // 还是不行：回溯（全程无敌）
            if ((bestr.dead >= 0 || (bestr.stun && M.st == S_STUN) || graze) && can_rewind) {
                Action a;
                a.skill = SK_REWIND;
                Roll r = roll(G, a, 0, 16);
                const i64 s = score(r, false) - 600;
                if (s > bests) bests = s, best = a, bestr = r, escape = true;
            }
        }
        out = best;
#ifdef FDEBUG
        if (o.t >= FDEBUG_T0 && o.t <= FDEBUG_T1) {
            std::cerr << "t" << o.t << " me " << M.x << "," << M.y << " best mv " << best.mx << "," << best.my << " act " << best.act << " sk " << best.skill << " dead " << bestr.dead << " stun " << bestr.stun
                      << " clear " << bestr.clear << " score " << bests << " threat " << threat << " H " << H << " budget " << budget << " ncurve " << ncurve << " e " << e << " go_amp " << go_amp << " u " << ux << "," << uy;
            for (int k = 0; k < o.n; ++k)
                if (k != me) for (int i = 0; i < cf.knives; ++i) if (knife_flying(G.kn[k][i].st)) std::cerr << " K" << k << i << " st" << G.kn[k][i].st << " " << G.kn[k][i].x << "," << G.kn[k][i].y;
            std::cerr << std::endl;
        }
        for (int k = 0; k < o.n; ++k)
            if (k != me && o.p[k].alive && !o.p[k].vis && ghost_rw[k])
                std::cerr << "t" << o.t << " ghost" << k << " rw age " << ghost_age[k] << " lastP_t " << last_P_t[k] << " hn " << last_P[k].hn << " G pos " << G.p[k].x << "," << G.p[k].y
                          << " st " << G.p[k].st << " tm " << G.p[k].timer << " kn1 " << G.kn[k][1].x << "," << G.kn[k][1].y << " st" << G.kn[k][1].st << " | best dead " << bestr.dead << " canrw " << can_rewind << " skill " << best.skill << std::endl;
        for (int k = 0; k < o.n; ++k)
            if (k != me && o.p[k].alive && o.p[k].vis && o.p[k].st == S_REWIND)
                std::cerr << "t" << o.t << " foe" << k << " rewinding tm" << o.p[k].timer << " hn" << o.p[k].hn << " hx0 " << o.p[k].hx[0] << "," << o.p[k].hy[0]
                          << " rw " << o.p[k].rwx << "," << o.p[k].rwy << " | best dead " << bestr.dead << " escape " << escape << " canrw " << can_rewind
                          << " skill " << best.skill << " Gfoe " << G.p[k].x << "," << G.p[k].y << " kn0 " << G.kn[k][0].x << "," << G.kn[k][0].y << std::endl;
#endif
        // 被挡住走不动：换个方向绕
        if (!threat && !hold && e >= 0 && ((bestr.x - M.x) * ux + (bestr.y - M.y) * uy) / 1000 < 250 && o.t - last_flip > 10) strafe = -strafe, last_flip = o.t;

        bool knives_out = false;
        for (int i = 0; i < cf.knives; ++i)
            if (o.my_knives()[i].st == KN_GROUND || o.my_knives()[i].st == KN_OUT) knives_out = true;

        // 自己冲刺途中：够得着就起脚（冲刺接踢）
        if (!escape && M.st == S_DASH && G.dash_moving(M) && M.timer <= cf.dash_t + cf.dash_post - 1 && M.safe == 0 && cf.dash_kick) {
            for (int k = 0; k < o.n; ++k) {
                if (k == me || is_mate(gi, k) || !G.p[k].alive || !vis[k] || G.invuln(k)) continue;
                const Player& E = G.p[k];
                if (ilen(E.x - M.x, E.y - M.y) > 2700 || E.st == S_STUN || (E.st == S_FREE && E.timer > 0)) continue;
                Action a;
                a.act = A_KICK;
                a.ax = E.x + E.vx * 2 - M.x;
                a.ay = E.y + E.vy * 2 - M.y;
                Roll r = roll(G, a, 0, 8);
                if (r.estun && r.dead < 0) { kick_t = o.t; kick_who = k; remember(o, a); return a; }
            }
            if (bestr.dead >= 0) {   // 冲到底要出事（多半是坑）：起脚能把冲刺停下来
                Action a;
                a.act = A_KICK;
                a.ax = -M.ax, a.ay = -M.ay;
                Roll r = roll(G, a, 0, 12);
                if (r.dead < 0 && !r.cut) { remember(o, a); return a; }
            }
        }

        // 踢中了：他还在被我踢中的硬直里。哪怕自己还在后摇里，回溯带回来的刀扫得到他就按——"踢到回溯刀上"
        const bool kicked_mine = kick_who >= 0 && G.p[kick_who].alive && vis[kick_who] && G.p[kick_who].st == S_STUN &&
                                 G.p[kick_who].kicked_by == me;
        if (!escape && kicked_mine && can_rewind && knives_out && cf.rewind_knives > 0) {
            Action a;
            a.skill = SK_REWIND;
            Roll r = roll(G, a, 0, 14);
            if (r.pts > 0 && r.dead < 0) { remember(o, a); return a; }
        }
        if (escape || M.st != S_FREE) { remember(o, out); return out; }

        // 踢空要硬直 KICK_POST 步。踢空了会挨打（他手里有刀、马上能出，或者四人局里旁边还有带刀的人）、自己又没有回溯兜底时，
        // 只踢"他这一刻掉头就跑也踢得中"的
        bool kick_strict = false;
        if (KICKSTRICT && e >= 0 && !can_rewind && !allin) {
            const Player& E = G.p[e];
            if (E.hand > 0 && E.tcd <= cf.kick_pre + cf.kick_post) kick_strict = true;
            for (int k = 0; k < o.n; ++k)
                if (k != me && k != e && !is_mate(gi, k) && G.p[k].alive && vis[k] && G.p[k].hand > 0 && ilen(G.p[k].x - M.x, G.p[k].y - M.y) < 6000) kick_strict = true;
        }
        auto strict_ok = [&](const Action& ka) -> bool {
            if (!kick_strict) return true;
            flee_start = 0;
            Roll r = roll(G, ka, 0, 6, -1, 0, 0, nullptr, -1, -1, -1, 0, e);
            flee_start = 3;
            return r.estun && r.dead < 0 && !r.cut;
        };
        // ---- 技能和动作（自由状态）
        // 1. 几套得分的打法各模拟一遍，取自己得分最高的（引擎在模拟里照常按手法计分）
        {
            i64 best_pts = 0;
            Action best_a;
            bool best_kick = false;
            const bool rw_ok = can_rewind && knives_out && cf.rewind_knives > 0;
            Action rw;
            rw.skill = SK_REWIND;
            if (rw_ok && e >= 0) {   // 现在回溯：回位带刀
                Roll r = roll(G, rw, 0, 14);
                if (r.dead < 0 && r.pts > best_pts) best_pts = r.pts, best_a = rw, best_kick = false;
            }
            if (e >= 0 && M.safe == 0 && !G.invuln(e)) {
                const Player& E = G.p[e];
                const i64 er = E.st == S_FREE ? cf.run_v : (E.st == S_THROW || E.st == S_THROWN) ? cf.run_v * cf.throw_move / 100 : 0;
                Action ka = out;
                ka.skill = SK_NONE;
                ka.act = A_KICK;
                ka.ax = E.x + E.vx * cf.kick_pre - M.x;
                ka.ay = E.y + E.vy * cf.kick_pre - M.y;
                if (E.st != S_DASH && E.st != S_STUN && dist + er * cf.kick_pre / 2 < cf.kick_reach - 60 && strict_ok(ka)) {
                    {   // 只踢（踢下坑）
                        Roll r = roll(G, ka, 0, 16);
                        if (r.dead < 0 && r.estun && r.pts > best_pts) best_pts = r.pts, best_a = ka, best_kick = true;
                    }
                    if (rw_ok) {   // 先踢，踢中后回溯：踢到回溯刀上
                        const int d1 = int(cf.rewind_any ? cf.kick_pre + 1 : cf.kick_pre + cf.kick_post + 1);
                        Roll r = roll(G, ka, 0, d1 + 13, -1, 0, 0, &rw, d1, e);
                        if (r.dead < 0 && r.estun && r.pts > best_pts) best_pts = r.pts, best_a = ka, best_kick = true;
                    }
                    if (M.hand > 0 && M.tcd <= cf.kick_pre + cf.kick_post) {   // 先踢，后摇完了补一刀
                        Action th;
                        th.act = A_THROW;
                        const int d2 = int(cf.kick_pre + cf.kick_post + 1);
                        Roll r = roll(G, ka, 0, d2 + int(cf.throw_pre) + 8, -1, 0, 0, &th, d2, e);
                        if (r.dead < 0 && r.estun && r.pts > best_pts) best_pts = r.pts, best_a = ka, best_kick = true;
                    }
                }
            }
            if (best_pts > 0) {
                if (best_kick) kick_t = o.t, kick_who = e;
                remember(o, best_a);
                return best_a;
            }
        }
        // 2. 飞刀回溯：挑"刀和我之间夹着对手"的那把；手里快空了就先叫回来
        if (M.rcd == 0) {
            int pick = -1;
            i64 sc = -1;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = o.my_knives()[i];
                if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;
                if (D.st == KN_OUT && D.left > cf.knife_v * 2) continue;
                i64 s = ilen(D.x - M.x, D.y - M.y) / 100;
                if (e >= 0 && !wall_between(gi.M(), D.x, D.y, M.x, M.y)) {
                    const Player& E = G.p[e];
                    const i64 ex = E.x + E.vx * 6, ey = E.y + E.vy * 6;
                    if (seg_dist(D.x, D.y, M.x, M.y, ex, ey) < 800 || seg_dist(D.x, D.y, M.x, M.y, E.x, E.y) < 700) s += 1000;
                }
                if (s > sc) sc = s, pick = i;
            }
            if (pick >= 0 && (sc >= 1000 || M.hand <= 1 || (M.hand < cf.knives && (e < 0 || dist > 5500)))) out.skill = SK_RECALL, out.arg = pick;
        }
        if (M.safe > 0) { remember(o, out); return out; }

        // 3. 踢：模拟一次，踢得中、自己不出事才踢
        // 踢空了要硬直 KICK_POST 步，近身挨刀多半就是这么来的，所以要留余量：按他起脚这两步全速往外跑也够得着才踢
        i64 e_run = 0;
        if (e >= 0) {
            const Player& E = G.p[e];
            e_run = E.st == S_FREE ? cf.run_v : (E.st == S_THROW || E.st == S_THROWN) ? cf.run_v * cf.throw_move / 100 : 0;
            if (E.st == S_DASH || E.st == S_STUN) e_run = cf.dash_v;   // 冲刺、滑行中的位置不好说
        }
        i64 e_close = 0;   // 他朝我靠近的速度
        if (e >= 0 && dist > 0) e_close = (G.p[e].vx * (M.x - G.p[e].x) + G.p[e].vy * (M.y - G.p[e].y)) / dist;
        const bool preempt = e >= 0 && G.p[e].st == S_FREE && ((e_close >= 150 && dist - e_close * cf.kick_pre < cf.kick_reach - 200) || (allin && dist < cf.kick_reach - 80));
        if (e >= 0 && (dist + e_run * cf.kick_pre * 2 / 3 < cf.kick_reach - 100 || preempt) && !G.invuln(e)) {
            const Player& E = G.p[e];
            Action a = out;
            a.act = A_KICK;
            a.ax = E.x + E.vx * cf.kick_pre - M.x;
            a.ay = E.y + E.vy * cf.kick_pre - M.y;
            Roll r = roll(G, a, 4, 12);
            const bool sok = (r.estun || r.kills > 0) && r.dead < 0 && strict_ok(a);
            if (sok && r.estun && !r.stun) { kick_t = o.t; kick_who = e; remember(o, a); return a; }
            if (sok && r.kills > 0) { kick_t = o.t; kick_who = e; remember(o, a); return a; }
        }

        // 3b. 冲刺接踢：离得不远、他来不及躲（照原样走、掉头就跑都踢得中）就上
        if (DASHKICK && e >= 0 && M.cd == 0 && cf.dash_kick && dist > 1500 && dist < 3900 && !G.invuln(e) &&
            (M.hand > 0 || (can_rewind && knives_out))) {
            const Player& E = G.p[e];
            const bool prot = E.st == S_STUN || (E.st == S_FREE && E.timer > 0) || E.st == S_DASH;
            // 冲刺 8 步里改不了方向，迎着刀冲就是送：只在他这几步出不了刀的时候上
            const bool disarmed = E.hand == 0 || E.tcd >= 7 || (E.st == S_THROWN && E.tcd >= 5) || E.st == S_KICKED;
            if (!prot && disarmed && !wall_between(gi.M(), M.x, M.y, E.x, E.y)) {
                Action a;
                a.act = A_DASH;
                a.ax = E.x + E.vx * 3 - M.x;
                a.ay = E.y + E.vy * 3 - M.y;
                a.mx = a.ax, a.my = a.ay;
                // 他被硬直锁住几步（这几步里反踢不了）
                const i64 lock = E.st == S_THROW ? E.timer + cf.throw_post : (E.st == S_THROWN || E.st == S_KICKED) ? E.timer : E.st == S_KICK ? E.timer + cf.kick_post : 0;
                bool ok = true;
                for (int v = 0; v < 4 && ok; ++v) {
                    if (v == 3) {   // 没踢成、冲到底：落点不能是坑
                        Roll r = roll(G, a, 0, 10);
                        ok = r.dead < 0 && !r.cut;
                        break;
                    }
                    // 照原样走 / 掉头就跑 / 看见我冲刺就反踢（最早第 3 步，硬直没完就等硬直完）
                    Roll r = roll(G, a, 0, 13, -1, 0, 0, nullptr, -1, -1, e, 2150, v == 1 ? e : -1, v == 2 ? int(imax(3, lock)) : -1);
                    ok = r.estun && r.dead < 0 && !r.stun && !r.cut && r.clear > 600 && sweep_pen(r) < 1000000;   // 擦着刀过去的不算数：模拟里对手的位置有误差
                }
                if (ok) { remember(o, a); return a; }
            }
        }

        // 4. 丢刀
        if (M.hand > 0 && M.tcd == 0 && e >= 0 && dist < 6500 && !G.invuln(e)) {
            const Player& E = G.p[e];
            // 提前量：起手 THROW_PRE 步 + 飞行时间，迭代两次
            i64 tx = E.x, ty = E.y, T = cf.throw_pre + dist / imax(1, cf.knife_v);
            const bool sliding = E.st == S_STUN || E.st == S_DASH;
            for (int it = 0; it < 2; ++it) {
                if (sliding) {
                    predict(G, e, int(imin(T, 18)), tx, ty);   // 滑行、冲刺：按引擎算他到时候在哪
                } else {
                    i64 evx = E.vx, evy = E.vy;
                    if (E.st == S_KICK || E.st == S_KICKED) evx = evy = 0;
                    tx = E.x + evx * T, ty = E.y + evy * T;
                }
                T = cf.throw_pre + ilen(tx - M.x, ty - M.y) / imax(1, cf.knife_v);
            }
            // 他在这段时间里最多能横着挪开多远：看到起手要 DELAY 步；硬直中走得慢或者动不了
            i64 busy = 0, slow = 0;   // busy 步以内：速度是 slow（0 = 动不了）
            if (E.st == S_THROW) busy = E.timer + cf.throw_post, slow = cf.run_v * cf.throw_move / 100;
            else if (E.st == S_THROWN) busy = E.timer, slow = cf.run_v * cf.throw_move / 100;
            else if (E.st == S_KICK) busy = E.timer + cf.kick_post;
            else if (E.st == S_KICKED || E.st == S_STUN || E.st == S_DASH) busy = E.timer;
            i64 esc = 0;
            for (i64 s = cf.delay + 1; s < T; ++s) esc += s < busy ? slow : cf.run_v;
            const bool e_dash = E.st == S_FREE && E.cd <= cf.delay && T - cf.delay >= cf.dash_pre + 2;
            const bool e_rw = back && E.wcd <= cf.delay && (E.st == S_FREE || cf.rewind_any);
            const i64 need = cf.body_r + cf.knife_r;
            int conf = esc < need - 100 ? 2 : esc < need + 350 ? 1 : 0;
            if (conf > 0 && (e_dash || e_rw)) --conf;
            // 我起手时只能半速走，是最容易挨刀的时候：对手这会儿能出手、离得又近，就不抢着丢
            const bool e_armed = E.st == S_FREE && E.hand > 0 && E.tcd <= cf.throw_pre && dist < 4800;
            bool want = false;
            if (!wall_between(gi.M(), M.x, M.y, tx, ty)) {
                if (conf == 2 || E.st == S_STUN) want = true;
                else if (conf == 1) want = M.hand >= 2 || !e_armed;
                else want = !e_armed && dist < 5600 && (M.hand >= 3 || (M.hand == 2 && o.t - last_throw > 30));
            }
            if (want) {
                Action a = out;
                a.act = A_THROW;
                a.ax = tx - M.x;
                a.ay = ty - M.y;
                Roll r = roll(G, a, 8, int(imin(18, T + 3)));
                const bool swept = r.dead < 0 && sweep_pen(r) >= 1000000 && sweep_pen(bestr) < 1000000;
                if (r.dead < 0 && !r.stun && !r.cut && (r.kills > 0 || (conf == 0 && E.st != S_STUN && !swept))) {
                    last_throw = o.t;
                    remember(o, a);
                    return a;
                }
            }
        } else if (M.hand >= 3 && M.tcd == 0 && e < 0 && ghost >= 0 && o.t - seen_t[ghost] < 30 && gdist < 7000 && gdist > 1500 &&
                   wall_between(gi.M(), M.x, M.y, seen_x[ghost], seen_y[ghost]) && !threat) {
            // 他刚躲到障碍物后面：把掩体打掉
            out.act = A_THROW;
            out.ax = seen_x[ghost] - M.x;
            out.ay = seen_y[ghost] - M.y;
            last_throw = o.t;
        }
        remember(o, out);
        return out;
    }
};
NINJA_MAIN(Fable)
