// mid.cpp —— 中档陪练。比模板多四件事：
//   1. 丢刀带提前量：按对手现在的速度，把延迟的 DELAY 步和刀飞过去的时间都算上；
//   2. 躲刀：别人的刀（飞出去的、飞回的、被点名即将起飞的）下一秒会经过自己身边时，朝垂直方向闪，来得及就冲刺；
//   3. 飞刀回溯会挑刀：优先叫回"刀和自己之间夹着对手"的那一把；
//   4. 自身回溯：准备贴上去之前先挂落点；看到对手身上的回位快到点了就别去踢他。
//   v0.7 起回位会把刀一起带回来：对手快到点时，躲开他每把刀和落点之间的连线；自己快到点时不再另外叫刀。
//   mid_los：在 mid 的基础上记住每个对手最后一次被看见的位置。看不见人时朝那里找过去，
//   刚消失在障碍物后面的就照着那里丢刀打掉掩体；飞回的刀按主人最后出现的位置估。给"障碍物、线缆丛挡视线"用。
//   REWIND_BACK > 0（原型：自身回溯 = 随时回到 N 步以前）时换一套用法：刀快到了就回溯躲开；
//   某把刀和"N 步前的位置"之间夹着对手就回溯打连招；对手的回溯好了时，别站在他落地的刀和他 N 步前的位置之间。
// 仍然是纯反应式的规则程序：不做搜索，不模拟。
#include "ninja.hpp"
using namespace ninja;

struct Bot {
    i64 strafe = 1;      // 绕圈方向
    i64 last_flip = 0;
    i64 seen_x[MAXP], seen_y[MAXP], seen_t[MAXP];   // 每个对手最后一次被看见的位置和时间（没见过 = 出生点、-1000）
    bool init = false;

    // 想往 (mx, my) 走：前面 0.5 米和 1 米都站得住就照走；否则依次试左右各 45、90、135 度和掉头，取第一个站得住的方向。
    // 脚下这块地快塌了（LOOK 步以内）时，"站得住"按塌了以后算，所以会自己往里面走。
    // 这个点连同四周 0.2 米都站得住（斜着擦过坑角时，光看正前方的点会漏掉）
    static bool clear(i64 x, i64 y, i64 t) {
        const i64 m = 200;
        return standable(info(), x, y, t) && standable(info(), x - m, y - m, t) && standable(info(), x + m, y - m, t) &&
               standable(info(), x - m, y + m, t) && standable(info(), x + m, y + m, t);
    }
    static void steer(const Player& me, i64 t, i64& mx, i64& my, i64 look = 30) {
        if (!scale_to(mx, my, 1000, mx, my)) return;
        static const i64 C[8] = {1000, 707, 707, 0, 0, -707, -707, -1000}, S[8] = {0, 707, -707, 1000, -1000, 707, -707, 0};
        for (int pass = 0; pass < 2; ++pass) {
            const i64 tt = t + (pass == 0 ? look : 2);
            for (int i = 0; i < 8; ++i) {
                const i64 ux = (mx * C[i] - my * S[i]) / 1000, uy = (mx * S[i] + my * C[i]) / 1000;
                if (clear(me.x + ux / 4, me.y + uy / 4, tt) && clear(me.x + ux / 2, me.y + uy / 2, tt) &&
                    standable(info(), me.x + ux, me.y + uy, tt) &&
                    !circle_hits_wall(info().M(), info().cfg.body_r, me.x + ux / 2, me.y + uy / 2)) {
                    mx = ux;
                    my = uy;
                    return;
                }
            }
        }
    }

    // 点 (px, py) 到线段 a→b 的距离
    static i64 seg_dist(i64 ax, i64 ay, i64 bx, i64 by, i64 px, i64 py) {
        const i64 dx = bx - ax, dy = by - ay;
        const i64 dd = dx * dx + dy * dy;
        if (dd == 0) return ilen(px - ax, py - ay);
        i64 tn = (px - ax) * dx + (py - ay) * dy;
        tn = iclamp(tn, 0, dd);
        const i64 qx = ax + rdiv(dx * tn, dd), qy = ay + rdiv(dy * tn, dd);
        return ilen(px - qx, py - qy);
    }

    Action decide(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Player& me = o.me();
        Action a;
        if (!me.alive || me.st == S_REWIND) return a;
        const i64 cx = gi.M().width() / 2, cy = gi.M().height() / 2;

        if (!init) {
            init = true;
            for (int k = 0; k < MAXP; ++k) seen_x[k] = gi.spx[k], seen_y[k] = gi.spy[k], seen_t[k] = -1000;
        }
        int e = -1;
        i64 dist = -1;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || !o.p[k].vis || is_mate(gi, k)) continue;
            seen_x[k] = o.p[k].x, seen_y[k] = o.p[k].y, seen_t[k] = o.t;
            const i64 d = ilen(o.p[k].x - me.x, o.p[k].y - me.y);
            if (dist < 0 || d < dist) dist = d, e = k;
        }
        // 一个都看不见：记住最近的那个"最后出现的位置"
        int ghost = -1;
        i64 gdist = -1;
        if (e < 0)
            for (int k = 0; k < o.n; ++k) {
                if (k == o.seat || !o.p[k].alive || is_mate(gi, k)) continue;
                const i64 d = ilen(seen_x[k] - me.x, seen_y[k] - me.y);
                if (gdist < 0 || d < gdist) gdist = d, ghost = k;
            }

        // ---- 躲刀：看别人的每把刀接下来 12 步的路线离我多近
        i64 dodge_x = 0, dodge_y = 0;
        bool danger = false, urgent = false;
        const i64 R = cf.body_r + cf.knife_r + 250;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || is_mate(gi, k)) continue;
            // v0.7：对手快到点回位（或者正在回位）时，他不在手里的刀会一起飞回去
            const bool snap = cf.rewind_knives > 0 && o.p[k].alive && o.p[k].rw_on && o.p[k].rw_left <= cf.delay + 8;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = o.kn[k][i];
                i64 x0 = D.x, y0 = D.y, x1, y1;
                if (D.st == KN_OUT && !snap) {
                    // 观察是 DELAY 步以前的：先把它往前推 DELAY 步
                    const i64 adv = imin(D.left, cf.knife_v * cf.delay);
                    x0 += rdiv(D.vx * adv, UNIT);
                    y0 += rdiv(D.vy * adv, UNIT);
                    const i64 rest = imin(D.left - adv, cf.knife_v * 12);
                    x1 = x0 + rdiv(D.vx * rest, UNIT);
                    y1 = y0 + rdiv(D.vy * rest, UNIT);
                } else if (snap && D.st != KN_HAND && D.st != KN_GONE) {
                    x1 = o.p[k].rwx;  // 他要回位了：不在手里的刀都会朝落点飞（落点是公开的，人看不见也知道）
                    y1 = o.p[k].rwy;
                } else if (cf.rewind_back > 0 && D.st == KN_GROUND && D.prime == 0 && o.p[k].alive && o.p[k].vis && o.p[k].wcd <= cf.delay &&
                           o.p[k].st != S_REWIND) {
                    x1 = o.p[k].rwx;  // 原型：他随时能回到 N 步前，地上的刀会跟着扫过去
                    y1 = o.p[k].rwy;
                    if (ilen(x0 - me.x, y0 - me.y) > 5000) continue;
                } else if (D.st == KN_BACK || D.prime > 0) {
                    if (!o.p[k].alive) continue;
                    x1 = o.p[k].vis ? o.p[k].x : seen_x[k];  // 飞回主人那里（看不见主人就按他最后出现的位置）
                    y1 = o.p[k].vis ? o.p[k].y : seen_y[k];
                    if (D.prime > cf.delay + 6) continue;  // 还早
                } else {
                    continue;
                }
                if (wall_between(gi.M(), x0, y0, me.x, me.y) && seg_dist(x0, y0, x1, y1, me.x, me.y) > cf.body_r) continue;
                const i64 d = seg_dist(x0, y0, x1, y1, me.x, me.y);
                if (d > R) continue;
                danger = true;
                const i64 away = ilen(me.x - x0, me.y - y0);
                if (away < 3000) urgent = true;
                // 垂直于刀的路线、朝离路线更远的那一侧
                i64 lx = x1 - x0, ly = y1 - y0;
                i64 nx = -ly, ny = lx;
                if ((me.x - x0) * nx + (me.y - y0) * ny < 0) nx = -nx, ny = -ny;
                scale_to(nx, ny, 1000, nx, ny);
                dodge_x += nx;
                dodge_y += ny;
            }
        }

        // 原型 REWIND_ANY：硬直中也能回溯——被踢飞（滑行、眩晕）时，或者出手、冲刺硬直里刀快到了
        if (cf.rewind_back > 0 && cf.rewind_any && me.st != S_FREE && me.wcd == 0 && !me.rw_on && (me.st == S_STUN || urgent) &&
            ilen(me.rwx - me.x, me.rwy - me.y) > 1000 && standable(gi, me.rwx, me.rwy, o.t + cf.rewind_dur + 2))
            a.skill = SK_REWIND;
        // ---- 技能
        if (me.st == S_FREE) {
            // 飞刀回溯：挑"夹着对手"的那把；没有就叫最远的一把（省得跑去不了的地方）
            // v0.7：自己马上要回位了，刀会自己飞回来，不用再花一次飞刀回溯
            const bool own_snap = cf.rewind_knives > 0 && me.rw_on && me.rw_left < 25;
            if (me.rcd == 0 && !own_snap) {
                int pick = -1;
                i64 score = -1;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.my_knives()[i];
                    if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;
                    if (D.st == KN_OUT && D.left > cf.knife_v * 2) continue;  // 还在飞、还有机会打中：先不叫
                    i64 s = ilen(D.x - me.x, D.y - me.y) / 100;                // 越远越该叫回来
                    if (e >= 0 && !wall_between(gi.M(), D.x, D.y, me.x, me.y)) {
                        const i64 dl = seg_dist(D.x, D.y, me.x, me.y, o.p[e].x, o.p[e].y);
                        if (dl < 900) s += 1000;                               // 路线正好穿过对手
                    }
                    if (s > score) score = s, pick = i;
                }
                // 手里还有刀、又没有好路线时不急着叫；手里空了就叫
                if (pick >= 0 && (score >= 1000 || me.hand == 0 || (me.hand < cf.knives && dist > 6000))) {
                    a.skill = SK_RECALL;
                    a.arg = pick;
                }
            }
            // 自身回溯：准备靠近对手之前先挂落点（离对手 5～8 米、脚下安全）
            if (cf.rewind_back <= 0 && a.skill == SK_NONE && me.wcd == 0 && !me.rw_on && e >= 0 && dist > 5000 && dist < 8000 &&
                standable(gi, me.x, me.y, o.t + cf.rewind_t + cf.rewind_dur + 2))
                a.skill = SK_REWIND;
            // 主动回位（REWIND_MIN > 0 时才有）：挂着落点、过了最短时间，再放一次就立刻回去
            if (cf.rewind_back > 0 && me.wcd == 0 && !me.rw_on) {
                // 原型：随时回到 N 步前（me.rwx, me.rwy）。落点要站得住、离现在至少 1.5 米才值得
                const i64 back = ilen(me.rwx - me.x, me.rwy - me.y);
                bool go = false;
                if (back > 1500 && standable(gi, me.rwx, me.rwy, o.t + cf.rewind_dur + 2)) {
                    go = urgent;  // 刀快到了：回溯躲（全程无敌）
                    if (!go && e >= 0 && cf.rewind_knives > 0) {  // 连招：某把刀和落点之间正好夹着对手
                        const i64 ex = o.p[e].x + o.p[e].vx * cf.delay, ey = o.p[e].y + o.p[e].vy * cf.delay;
                        for (int i = 0; i < cf.knives && !go; ++i) {
                            const Knife& D = o.my_knives()[i];
                            if (D.st != KN_GROUND && D.st != KN_OUT) continue;
                            if (wall_between(gi.M(), D.x, D.y, me.rwx, me.rwy)) continue;
                            if (seg_dist(D.x, D.y, me.rwx, me.rwy, ex, ey) < 600 && ilen(D.x - ex, D.y - ey) < 5000) go = true;
                        }
                    }
                }
                if (go) a.skill = SK_REWIND;
            }
            if (cf.rewind_back <= 0 && cf.rewind_min > 0 && me.rw_on && cf.rewind_t - me.rw_left >= cf.rewind_min) {
                bool go = urgent;  // 刀快到了：回位躲（回位全程无敌）
                if (!go && e >= 0 && cf.rewind_knives > 0) {  // 连招：某把刀和落点之间正好夹着对手
                    const i64 ex = o.p[e].x + o.p[e].vx * cf.delay, ey = o.p[e].y + o.p[e].vy * cf.delay;
                    for (int i = 0; i < cf.knives && !go; ++i) {
                        const Knife& D = o.my_knives()[i];
                        if (D.st != KN_GROUND && D.st != KN_OUT) continue;
                        if (wall_between(gi.M(), D.x, D.y, me.rwx, me.rwy)) continue;
                        if (seg_dist(D.x, D.y, me.rwx, me.rwy, ex, ey) < 600 && ilen(D.x - ex, D.y - ey) < 5000) go = true;
                    }
                }
                if (go) a.skill = SK_REWIND;
            }
        }

        if (e < 0) {
            a.mx = cx - me.x;
            a.my = cy - me.y;
            if (ghost >= 0) {
                // 朝他最后出现的地方绕过去；到了还没看见就把那个位置作废（改成正中），免得原地打转
                if (gdist < 1500) seen_x[ghost] = cx, seen_y[ghost] = cy;
                const i64 gx = seen_x[ghost] - me.x, gy = seen_y[ghost] - me.y;
                if (o.t - last_flip > 35) strafe = -strafe, last_flip = o.t;
                a.mx = gx * 2 - gy * strafe;
                a.my = gy * 2 + gx * strafe;
                // 增幅装置摆在正中（或者 3 秒内就要出现）：去抢
                if (me.amp == 0 && (o.amp_on || (o.amp_next >= 0 && o.amp_next - o.t < 60))) a.mx = cx - me.x, a.my = cy - me.y;
            }
            if (danger) a.mx = dodge_x, a.my = dodge_y;
            steer(me, o.t, a.mx, a.my, danger ? 2 : 30);
            if (me.st != S_FREE) return a;
            if (urgent && me.cd == 0) {  // 刀已经很近：朝闪避方向冲刺
                i64 ux, uy;
                if (scale_to(dodge_x, dodge_y, 1000, ux, uy)) {
                    const i64 L = cf.dash_v * cf.dash_t;
                    if (standable(gi, me.x + rdiv(ux * L, 1000), me.y + rdiv(uy * L, 1000), o.t + 10) &&
                        !wall_between(gi.M(), me.x, me.y, me.x + rdiv(ux * L, 1000), me.y + rdiv(uy * L, 1000))) {
                        a.act = A_DASH;
                        a.ax = ux;
                        a.ay = uy;
                        return a;
                    }
                }
            }
            // 他刚消失在障碍物后面（1.5 秒内）：手里刀够就照着那里丢，把掩体打掉
            if (ghost >= 0 && me.safe == 0 && me.hand >= 2 && me.tcd == 0 && o.t - seen_t[ghost] < 30 && gdist < 7000 && gdist > 1500 &&
                wall_between(gi.M(), me.x, me.y, seen_x[ghost], seen_y[ghost])) {
                a.act = A_THROW;
                a.ax = seen_x[ghost] - me.x;
                a.ay = seen_y[ghost] - me.y;
            }
            return a;
        }
        const Player& E = o.p[e];
        const i64 dx = E.x - me.x, dy = E.y - me.y;

        // ---- 移动
        i64 mx, my;
        const bool anchored = cf.rewind_back > 0 ? (me.wcd == 0) : (me.rw_on && me.rw_left > 12);   // 有退路（挂着落点、离回位还早；或者回溯好了）：可以压上去
        const i64 want = anchored ? 2600 : 4800;
        if (o.t - last_flip > 35) {  // 隔一阵换个方向绕
            strafe = -strafe;
            last_flip = o.t;
        }
        if (danger) {
            mx = dodge_x;
            my = dodge_y;
        } else if (dist > want + 900) {
            mx = dx * 3 - dy * strafe;
            my = dy * 3 + dx * strafe;
        } else if (dist < want - 900) {
            mx = -dx * 3 - dy * strafe;
            my = -dy * 3 + dx * strafe;
        } else {
            mx = -dy * strafe;
            my = dx * strafe;
        }
        if (!danger && !standable(gi, me.x, me.y, o.t + 30)) mx = cx - me.x, my = cy - me.y;  // 脚下快塌了：先往里走
        // 增幅装置摆在正中（或者 3 秒内就要出现）：去抢
        if (!danger && me.amp == 0 && (o.amp_on || (o.amp_next >= 0 && o.amp_next - o.t < 60))) mx = cx - me.x, my = cy - me.y;
        {
            i64 wx = mx, wy = my;
            scale_to(wx, wy, 1000, wx, wy);
            steer(me, o.t, mx, my, danger ? 2 : 30);
            if (wx * mx + wy * my < 500000 && o.t - last_flip > 8) {  // 被迫拐了大弯：换个方向绕
                strafe = -strafe;
                last_flip = o.t;
            }
        }
        a.mx = mx;
        a.my = my;

        // ---- 动作
        if (me.st != S_FREE) return a;
        if (urgent && me.cd == 0) {  // 刀已经很近：朝闪避方向冲刺（落点要站得住）
            i64 ux, uy;
            if (scale_to(dodge_x, dodge_y, 1000, ux, uy)) {
                const i64 L = cf.dash_v * cf.dash_t;
                if (standable(gi, me.x + rdiv(ux * L, 1000), me.y + rdiv(uy * L, 1000), o.t + 10) &&
                    !wall_between(gi.M(), me.x, me.y, me.x + rdiv(ux * L, 1000), me.y + rdiv(uy * L, 1000))) {
                    a.act = A_DASH;
                    a.ax = ux;
                    a.ay = uy;
                    return a;
                }
            }
        }
        if (me.safe > 0) return a;
        const bool e_safe = E.st == S_REWIND || E.safe > 0;
        if (dist < 1350 && !e_safe && !(E.rw_on && E.rw_left < 16)) {  // 贴身：踢（他马上要回位就不白踢）
            a.act = A_KICK;
            a.ax = dx;
            a.ay = dy;
            return a;
        }
        if (me.hand > 0 && me.tcd == 0 && !e_safe && dist < cf.range - 800 && !wall_between(gi.M(), me.x, me.y, E.x, E.y)) {
            // 提前量：观察晚了 DELAY 步，起手 THROW_PRE 步，刀飞 dist / KNIFE_V 步
            const i64 lead = cf.delay + cf.throw_pre + dist / imax(1, cf.knife_v);
            i64 tx = E.x + E.vx * lead, ty = E.y + E.vy * lead;
            if (E.st == S_STUN || E.st == S_DASH) tx = E.x + E.vx * 3, ty = E.y + E.vy * 3;  // 滑行、冲刺很快就停
            if (E.rw_on && E.rw_left <= lead) tx = E.rwx, ty = E.rwy;                        // 他要回位了：别丢（回去是无敌的）
            if (!(E.rw_on && E.rw_left <= lead + cf.rewind_dur + cf.rewind_safe)) {
                a.act = A_THROW;
                a.ax = tx - me.x;
                a.ay = ty - me.y;
            }
        } else if (me.hand >= 2 && me.tcd == 0 && !e_safe && dist < 7000 && wall_between(gi.M(), me.x, me.y, E.x, E.y)) {
            // 对手躲在障碍物后面：手里刀够就照着他丢，把掩体打掉（挨 WALL_HP 刀就碎）
            a.act = A_THROW;
            a.ax = dx;
            a.ay = dy;
        }
        return a;
    }
};
NINJA_MAIN(Bot)
