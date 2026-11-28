// template.cpp —— 最简单的能跑的程序（也是弱档陪练）。从它改起：复制成 player.cpp。
//
// 打法：盯着最近的那个看得见的对手，保持四五米的距离绕着走；手里有刀、冷却好了、中间没墙就朝他丢；
// 地上有自己的刀就叫回来一把；贴身了就踢。不躲刀、不用自身回溯、不预判——这些留给你。
#include "ninja.hpp"
using namespace ninja;

struct Bot {
    void init(const GameInfo&) {}

    // 想往 (mx, my) 走：前面 0.5 米和 1 米都站得住就照走；否则依次试左右各 45、90、135 度和掉头，取第一个站得住的方向。
    // look 是给会塌的地图留的（按"过 look 步以后还站不站得住"算）；现在的地图都不塌，它不起作用。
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

    Action decide(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Player& me = o.me();
        Action a;
        if (!me.alive) return a;

        // 最近的看得见的对手
        int e = -1;
        i64 best = -1;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || !o.p[k].vis || is_mate(gi, k)) continue;
            const i64 d = ilen(o.p[k].x - me.x, o.p[k].y - me.y);
            if (best < 0 || d < best) best = d, e = k;
        }

        // 技能：冷却好了就把地上的一把刀叫回来
        if (me.rcd == 0)
            for (int i = 0; i < cf.knives; ++i)
                if (o.my_knives()[i].st == KN_GROUND && o.my_knives()[i].prime == 0) {
                    a.skill = SK_RECALL;
                    a.arg = i;
                    break;
                }

        const i64 cx = gi.M().width() / 2, cy = gi.M().height() / 2;
        if (e < 0) {  // 谁也看不见：往场地中间靠
            a.mx = cx - me.x;
            a.my = cy - me.y;
            steer(me, o.t, a.mx, a.my);
            return a;
        }
        const Player& E = o.p[e];
        const i64 dx = E.x - me.x, dy = E.y - me.y;
        const i64 dist = best;

        // 移动：太远就靠近，太近就后退，其余时间绕着他横着走
        i64 mx, my;
        if (dist > 5500) mx = dx, my = dy;
        else if (dist < 3500) mx = -dx, my = -dy;
        else mx = -dy, my = dx;
        if (!standable(gi, me.x, me.y, o.t + 30)) mx = cx - me.x, my = cy - me.y;  // 给会塌的地图留的，现在不起作用
        steer(me, o.t, mx, my);  // 前面是坑、场外：换个方向
        a.mx = mx;
        a.my = my;

        // 动作：贴身踢；否则有刀就丢
        if (me.st == S_FREE && me.safe == 0) {
            if (dist < 1300) {
                a.act = A_KICK;
                a.ax = dx;
                a.ay = dy;
            } else if (me.hand > 0 && me.tcd == 0 && dist < cf.range - 500 && !wall_between(gi.M(), me.x, me.y, E.x, E.y)) {
                a.act = A_THROW;
                a.ax = dx;
                a.ay = dy;
            }
        }
        return a;
    }
};
NINJA_MAIN(Bot)
