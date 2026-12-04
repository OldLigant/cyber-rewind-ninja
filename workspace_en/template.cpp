// template.cpp: the simplest program that works (also the weak sparring bot). Start from it: copy it to player.cpp.
//
// How it plays: it watches the nearest opponent it can see and circles at four or five meters; with a knife in hand, the cooldown ready and no wall between, it throws;
// if one of its knives is on the ground it calls one back; at close range it kicks. It does not dodge, use Rewind or predict; that is left to you.
#include "ninja.hpp"
using namespace ninja;

struct Bot {
    void init(const GameInfo&) {}

    // Wants to walk toward (mx, my): if it can stand 0.5 m and 1 m ahead, go; otherwise try 45, 90 and 135 degrees left and right and turning back, and take the first direction that works.
    // look exists for maps that collapse (can it still stand there look steps from now); none of the current maps collapse, so it has no effect.
    // Can stand at this point and 0.2 m around it (checking only the point straight ahead misses grazing the corner of a pit diagonally)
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

        // nearest opponent it can see
        int e = -1;
        i64 best = -1;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || !o.p[k].vis || is_mate(gi, k)) continue;
            const i64 d = ilen(o.p[k].x - me.x, o.p[k].y - me.y);
            if (best < 0 || d < best) best = d, e = k;
        }

        // Skill: when the cooldown is ready, call back one knife from the ground
        if (me.rcd == 0)
            for (int i = 0; i < cf.knives; ++i)
                if (o.my_knives()[i].st == KN_GROUND && o.my_knives()[i].prime == 0) {
                    a.skill = SK_RECALL;
                    a.arg = i;
                    break;
                }

        const i64 cx = gi.M().width() / 2, cy = gi.M().height() / 2;
        if (e < 0) {  // nobody in sight: head for the middle of the arena
            a.mx = cx - me.x;
            a.my = cy - me.y;
            steer(me, o.t, a.mx, a.my);
            return a;
        }
        const Player& E = o.p[e];
        const i64 dx = E.x - me.x, dy = E.y - me.y;
        const i64 dist = best;

        // Movement: approach when too far, back off when too close, otherwise circle sideways
        i64 mx, my;
        if (dist > 5500) mx = dx, my = dy;
        else if (dist < 3500) mx = -dx, my = -dy;
        else mx = -dy, my = dx;
        if (!standable(gi, me.x, me.y, o.t + 30)) mx = cx - me.x, my = cy - me.y;  // for maps that collapse; has no effect now
        steer(me, o.t, mx, my);  // pit or outside ahead: pick another direction
        a.mx = mx;
        a.my = my;

        // Action: kick at close range; otherwise throw if it has a knife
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
