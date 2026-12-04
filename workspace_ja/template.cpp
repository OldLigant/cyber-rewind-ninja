// template.cpp：いちばん簡単な、動くプログラム（弱の練習相手でもある）。ここから直していく：player.cpp にコピーすること。
//
// 戦い方：見えている中でいちばん近い相手から4～5メートルの距離を保って回り込む。手にナイフがあり、クールダウンが終わっていて、間に壁がなければ投げる。
// 自分のナイフが落ちていれば1本呼び戻し、密着したら蹴る。ナイフを避けず、巻き戻しも先読みもしない――そこはあなたの仕事。
#include "ninja.hpp"
using namespace ninja;

struct Bot {
    void init(const GameInfo&) {}

    // (mx, my) へ進みたいとき：0.5メートル先と1メートル先に立てるならそのまま進む。だめなら左右 45、90、135 度と反転を順に試し、最初に立てた方向を使う。
    // look は床が崩れるマップのためのもの（look ステップ後も立てるかで判断する）。今のマップは崩れないので働かない。
    // この点とその周り0.2メートルに立てるか（正面の点だけを見ると、奈落の角を斜めにかすめるのを見逃す）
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

        // 見えている中でいちばん近い相手
        int e = -1;
        i64 best = -1;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || !o.p[k].vis || is_mate(gi, k)) continue;
            const i64 d = ilen(o.p[k].x - me.x, o.p[k].y - me.y);
            if (best < 0 || d < best) best = d, e = k;
        }

        // スキル：クールダウンが終わっていれば、落ちているナイフを1本呼び戻す
        if (me.rcd == 0)
            for (int i = 0; i < cf.knives; ++i)
                if (o.my_knives()[i].st == KN_GROUND && o.my_knives()[i].prime == 0) {
                    a.skill = SK_RECALL;
                    a.arg = i;
                    break;
                }

        const i64 cx = gi.M().width() / 2, cy = gi.M().height() / 2;
        if (e < 0) {  // 誰も見えない：フィールドの中央へ寄る
            a.mx = cx - me.x;
            a.my = cy - me.y;
            steer(me, o.t, a.mx, a.my);
            return a;
        }
        const Player& E = o.p[e];
        const i64 dx = E.x - me.x, dy = E.y - me.y;
        const i64 dist = best;

        // 移動：遠すぎれば近づき、近すぎれば下がり、それ以外は横に回り込む
        i64 mx, my;
        if (dist > 5500) mx = dx, my = dy;
        else if (dist < 3500) mx = -dx, my = -dy;
        else mx = -dy, my = dx;
        if (!standable(gi, me.x, me.y, o.t + 30)) mx = cx - me.x, my = cy - me.y;  // 床が崩れるマップ用。今は働かない
        steer(me, o.t, mx, my);  // 前が奈落か場外：別の方向にする
        a.mx = mx;
        a.my = my;

        // 行動：密着なら蹴る。それ以外はナイフがあれば投げる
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
