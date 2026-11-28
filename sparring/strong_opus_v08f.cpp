// strong_opus_v08f.cpp —— 强档陪练（Claude Opus 5.5 写），按定稿规则 v0.8。从 strong_opus_v07.cpp 改来，说明见 opus_v08f_notes.md。
//
// v0.8 的改动：
//   - 单体模拟按 REWIND_BACK 做自身回溯：路线是最近 REWIND_BACK + 1 个点的滑动窗口，按下就倒放回窗口起点，落地后冷却 REWIND_CD；
//     REWIND_ANY = 1 时硬直中也能按。冷却 wcd 也在模拟里倒数。
//   - 防对手回位带刀：看得见的对手，从他冷却好的那一步起，逐步假设"这一步回位"（最多 NRWV 条），他所有不在手里的刀都按回位刀追着他飞；
//     看不见的对手，假设他站在最后看见的地方、冷却按时间往下数。另外走位分里避开"他的刀和他本人之间的线段"（SEG_R 以内扣分）：
//     刀以 1.5 米 / 步飞回，加上 0.1 秒反应延迟，站在线上是躲不开的。
//   - 自己的回位：躲不开的刀两步内就到（或者马上掉坑）时按；现在回位带回来的刀能扫中对手的成数够高时按（踢中的人门槛低一档）；
//     手里没刀、外面有两把以上时按，一次收回来。回溯快好了（≤ CHEAP_RW 步）时出刀门槛放低。
//   - 对手的逃法里加"看见刀就回位"（他冷却快好时）。
//   - 看不见人：按对手的出生点、正中、四个象限轮流找人（以前会站在正中等，对面也不动就耗到时限）。
//   - 不拖局：URG_T0 步（35 秒）以后，出刀门槛和想保持的距离在 30 秒里逐渐放低。
//   - 掉坑在走位分里比"可能挨刀"更糟（以前被逼急了会冲刺跳坑）。
//
// v0.7 的改动（"把刀一起带回来"、回位期间刀提速、候选的主动回位、反应延迟从 cfg 读）：
//   - 单体模拟 bstep 支持主动回位（REWIND_MIN > 0），轨迹记下"第几步开始回位"和"哪几步在回位"；
//     刀的模拟在主人开始回位那一步把飞着的、地上的、被点名的刀都转成回溯刀，回位期间按 REWIND_KV 飞。
//   - 防：对手挂着落点时，他所有不在手里的刀都按"到点一起飞回来"当威胁；能主动回位时，再按"第几步主动回位"加几条轨迹；
//     看不见但挂着落点的对手，按"站在最后看见的地方、到点直线回落点"粗算。
//   - 攻：出刀评估看到 HT 步，算上"自己回位时刀沿路线扫回来"；挂着落点、刀丢了会自己回来时出刀门槛放低；
//     手里没刀、地上有两把以上就挂落点（3 秒后一次收回）；快回位时不再叫回溯（会一起回来）；
//     能主动回位时，每步评估"现在回位，扫回来的刀能不能打中对手 / 能不能躲开躲不掉的刀"，够好就回。
//   - 反应延迟 DL 从 cfg.delay 读（轨迹数组按最多 OFF = 8 步留位置）。
// v0.7 定稿（主动回位、DELAY=2 成为默认，增幅装置改成"过载"）：
//   - 单体模拟补上过载：AMP_SAFE 步无敌（amp > AMP_DUR - AMP_SAFE），过载期间冲刺 / 出刀冷却按 AMP_CD 缩短；参数全从 cfg 读。
//   - 抢装置的门槛放低（有刀的对手离正中 2.2 米以外、没人在 1.5 米以内就去站）；有人在站、他手里没刀时挤进圈里打断。
//   - 自己过载无敌的那 1 秒压上去打（保持 2 米、不防踢）；对手过载无敌时退到 5.2 米、找掩体，不白丢刀（出刀评估里他本来就打不中）。
//   - HOLDPRESS：对手在站装置时贴上去，试过没用，默认关（0）。
//
// 思路：一切按引擎的结算顺序做短程前向模拟（自己写的单体运动模拟，逐行对照 ninja.hpp 的 Game::step），
//   1. 躲刀：把别人的每把刀（飞出去的、飞回来的、被点名的、看到起手动作但还没看到出刀的）推到"现在"，
//      再对几十个走位方案（16 个方向 × 走 4 / 8 / 16 步 + 站住 + 冲刺）逐步判命中、判落坑，挑不挨刀里位置分最高的。
//      飞回主人的刀会跟着主人拐弯，所以按"主人照原样走 / 站住不动（不算墙）/ 马上往 8 个方向跑 / 往 4 个方向冲刺"各算一条轨迹，都当威胁；
//   2. 出刀：不乱丢。对每个候选的出手方向，模拟对手"还没反应过来之前照原样走、反应过来以后往 16 个方向跑 / 站住 / 冲刺"
//      这一组逃法，算有几成逃法躲不掉（反应时刻分两档：看见起手就躲 = 第 5 步，看见刀才躲 = 第 9 步），
//      成数够高、而且自己出手这 7 步半速期间对手的反击也躲得开，才出手。对手被踢硬直、撞墙眩晕、
//      正在出刀半速、冲刺中、回位落地，这些"动不了"的时刻在模拟里自然就是高命中；
//   3. 踢：只在踢得中、而且踢完对手会掉坑 / 撞墙眩晕（手里有刀可以补）/ 被踢开以后自己能补刀时踢；
//   4. 飞刀回溯：冷却好了就叫回一把，优先叫"刀和自己之间夹着对手"的那把；出刀的命中评估也把正飞回来的刀算进去（前后夹击）；
//   5. 自身回溯：要压上去之前在安全的地方挂落点（防踢下坑、到点无敌）；落点快到点时不出刀、不踢（会被打断）；
//   6. 走位分：和对手保持"能杀他、他杀不了我"的距离（手里有刀压到 4 米左右，空手退开躲掩体，对手空手就贴上去），
//      远离坑边，对手贴近时不站在"被踢就掉坑 / 撞墙"的位置，线缆丛里藏身，安全时抢增幅装置。
// 全部是整数运算、没有随机、不看时钟：同样的输入给同样的输出。
// 下面几个宏是调过的参数（编译时可以用 -D 改，做对照实验用）：AMPGO_FAR / AMPGO_NEAR = 有刀的对手离中心多远以内就不去抢增幅装置；
// DSTAR = 手里有两把以上刀时想和对手保持的距离；THA / THB = 出刀门槛（千分比，见 TH_A / TH_B）。
// 调试：-DOPUS_DEBUG 往标准错误写日志（DBG），-DOPUS_DUMP="文件" 把收到的输入原样存下来，可以离线重放（gdb 里 run < 文件）。
#include "ninja.hpp"

#include <algorithm>
#include <cstring>
#include <vector>
using namespace ninja;
#ifndef AMPGO_FAR
#define AMPGO_FAR 2200
#endif
#ifndef AMPGO_NEAR
#define AMPGO_NEAR 1500
#endif
#ifndef DSTAR
#define DSTAR 4000
#endif
#ifndef KICK_RD
#define KICK_RD 3900
#endif
#ifndef HOT_R
#define HOT_R 0
#endif
#ifndef CHEAP_RW
#define CHEAP_RW 40
#endif
#ifndef TH_A_CHEAP
#define TH_A_CHEAP 600
#endif
#ifndef TH_B_CHEAP
#define TH_B_CHEAP 800
#endif
#ifndef RW_HIT
#define RW_HIT 650
#endif
#ifndef PRESS
#define PRESS 2000
#endif
#ifndef HOLDPRESS
#define HOLDPRESS 0
#endif
#ifndef THA
#define THA 800
#endif
#ifndef URG_T0
#define URG_T0 700
#endif
#ifndef SEG_R
#define SEG_R 1800
#endif
#ifndef THB
#define THB 950
#endif
#ifdef OPUS_DEBUG
#define DBG(...) std::fprintf(stderr, __VA_ARGS__)
#else
#define DBG(...) do {} while (0)
#endif

namespace opus {

constexpr int OFF = 8;            // 轨迹数组从相对第 -OFF 步开始（别人的观察晚 DELAY 步，DELAY 最多按 OFF 算）
inline int& DLref() { static int d = 4; return d; }
#define DL (DLref())             // 本局的反应延迟（从 cfg 读，每步设置）
constexpr int HT = 30;            // 飞刀命中评估看多少步
constexpr int HP = 16;            // 走位规划看多少步
constexpr int NS = HT + OFF + 2;  // 轨迹数组长度
constexpr int PX = 64;            // 模拟里路线最多追加几个点

// ---------------------------------------------------------------- 单体运动模拟（照抄 Game::step 里和一个人有关的部分）
struct BS {
    i64 x = 0, y = 0, vx = 0, vy = 0;
    i64 st = S_FREE, timer = 0, ax = 0, ay = 0;
    i64 safe = 0, rw_on = 0, rw_left = 0, rwx = 0, rwy = 0;
    i64 amp = 0, cd = 0, tcd = 0, hand = 0, wcd = 0;
    bool dead = false;
    const i64* bhx = nullptr;
    const i64* bhy = nullptr;
    int bn = 0;
    int en = 0;
    int b0 = 0;                   // v0.8：路线是最近 REWIND_BACK + 1 个点的滑动窗口，b0 = 窗口起点（虚拟下标）
    i64 ex[PX], ey[PX];
    int hn() const { return bn + en - b0; }
    i64 vx_(i64 v) const { return v < bn ? bhx[v] : ex[v - bn]; }
    i64 vy_(i64 v) const { return v < bn ? bhy[v] : ey[v - bn]; }
    i64 hxat(i64 i) const { return vx_(i + b0); }
    i64 hyat(i64 i) const { return vy_(i + b0); }
    void hpush(i64 px, i64 py) {
        if (hn() < MAXH && en < PX) {
            ex[en] = px;
            ey[en] = py;
            ++en;
        }
    }
    void from(const Player& P) {
        x = P.x; y = P.y; vx = P.vx; vy = P.vy; st = P.st; timer = P.timer; ax = P.ax; ay = P.ay;
        safe = P.safe; rw_on = P.rw_on; rw_left = P.rw_left; rwx = P.rwx; rwy = P.rwy;
        amp = P.amp; cd = P.cd; tcd = P.tcd; hand = P.hand; wcd = P.wcd; dead = !P.alive;
        bhx = P.hx; bhy = P.hy; bn = int(P.hn); en = 0; b0 = 0;
        if (rw_on && bn == 0) hpush(rwx, rwy);
    }
};
struct SR {
    i64 px, py;
    bool vul, dashing;
};

inline bool dash_moving(const Config& cf, const BS& b) {
    return b.st == S_DASH && b.timer > cf.dash_post && b.timer <= cf.dash_t + cf.dash_post;
}

// 走一步。act = 这一步想开始的动作（能开始才开始）。avoid_pit = 自由 / 出刀状态下要掉坑时原地站住（模拟对手不会自己跳坑）。
inline void begin_rw(const Config& cf, BS& b) {
    if (b.hn() < 1) b.hpush(b.rwx, b.rwy);
    const int n = b.hn();
    if (b.hxat(n - 1) != b.x || b.hyat(n - 1) != b.y) b.hpush(b.x, b.y);
    b.st = S_REWIND;
    b.timer = cf.rewind_dur;
    b.vx = b.vy = 0;
    b.ax = b.ay = 0;
}
// 现在放自身回溯能不能立刻回位。v0.8（REWIND_BACK > 0）：冷却好了、有路线、不在回位中（REWIND_ANY = 1 时硬直中也行）；
// v0.7：挂着落点满 REWIND_MIN 步
inline bool can_active_rw(const Config& cf, const BS& b) {
    if (b.dead) return false;
    if (cf.rewind_back > 0)
        return b.wcd == 0 && !b.rw_on && b.hn() >= 1 && b.st != S_REWIND && (b.st == S_FREE || cf.rewind_any);
    return cf.rewind_min > 0 && b.st == S_FREE && b.rw_on && cf.rewind_t - b.rw_left >= cf.rewind_min;
}
inline void press_rw(const Config& cf, BS& b) {
    if (cf.rewind_back > 0) {
        b.rw_on = 1;
        b.rwx = b.hxat(0);
        b.rwy = b.hyat(0);
        b.rw_left = 0;
    }
    begin_rw(cf, b);
}
inline void bstep(const GameInfo& gi, BS& b, i64 mx, i64 my, int act, i64 ax, i64 ay, SR& r, bool avoid_pit, bool act_rw = false) {
    const Config& cf = gi.cfg;
    const Map& m = gi.M();
    r.px = b.x;
    r.py = b.y;
    r.dashing = false;
    r.vul = false;
    if (b.dead) return;
    // 1. 回位到点 / 开始动作
    if (b.rw_on && b.rw_left <= 0 && b.st != S_REWIND) begin_rw(cf, b);
    if (act_rw && can_active_rw(cf, b)) press_rw(cf, b);  // 主动回位：这一步不再开始别的动作
    if (b.st != S_REWIND) {
        if (cf.dash_kick && act == A_KICK && b.st == S_DASH && dash_moving(cf, b) && b.safe == 0) {
            b.st = S_FREE;
            b.timer = 0;
        }
        if (act != A_NONE && b.st == S_FREE) {
            bool ok = true;
            if (act == A_DASH && b.cd > 0) ok = false;
            if ((act == A_THROW || act == A_KICK) && b.safe > 0) ok = false;
            if (act == A_THROW && (b.tcd > 0 || b.hand <= 0)) ok = false;
            if (ok) {
                i64 ux, uy;
                if (!scale_to(ax, ay, UNIT, ux, uy)) ux = UNIT, uy = 0;
                b.ax = ux;
                b.ay = uy;
                if (act == A_THROW) {
                    b.st = S_THROW;
                    b.timer = cf.throw_pre;
                    b.tcd = (cf.amp_throw && b.amp > 0) ? (cf.throw_cd * cf.amp_cd + 99) / 100 : cf.throw_cd;
                } else if (act == A_KICK) {
                    b.st = S_KICK;
                    b.timer = cf.kick_pre;
                } else {
                    b.st = S_DASH;
                    b.timer = cf.dash_pre + cf.dash_t + cf.dash_post;
                    b.cd = (cf.amp_dash && b.amp > 0) ? (cf.dash_cd * cf.amp_cd + 99) / 100 : cf.dash_cd;
                }
            }
        }
    }
    // 2. 移动
    if (b.st == S_REWIND) {
        const i64 dur = cf.rewind_dur, i = dur - b.timer + 1, N = b.hn();
        const i64 num = (N - 1) * (dur - i);
        const i64 j = num / dur, rr = num % dur;
        i64 nx = b.hxat(j), ny = b.hyat(j);
        if (rr && j + 1 < N) {
            nx += rdiv((b.hxat(j + 1) - b.hxat(j)) * rr, dur);
            ny += rdiv((b.hyat(j + 1) - b.hyat(j)) * rr, dur);
        }
        b.vx = nx - b.x;
        b.vy = ny - b.y;
        b.x = nx;
        b.y = ny;
    } else if (dash_moving(cf, b)) {
        i64 vx = rdiv(b.ax * cf.dash_v, UNIT), vy = rdiv(b.ay * cf.dash_v, UNIT);
        move_body(m, cf.body_r, b.x, b.y, vx, vy);
        r.dashing = b.timer > cf.dash_post + 1;
        if (b.timer == cf.dash_post + 1) {
            b.vx = rdiv(vx * cf.run_v, imax(1, cf.dash_v));
            b.vy = rdiv(vy * cf.run_v, imax(1, cf.dash_v));
        } else {
            b.vx = vx;
            b.vy = vy;
        }
    } else if (b.st == S_STUN) {
        i64 vx = b.vx, vy = b.vy;
        const i64 vx0 = vx, vy0 = vy;
        move_body(m, cf.body_r, b.x, b.y, vx, vy);
        if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
            b.vx = b.vy = 0;
            b.timer = imax(b.timer, cf.wall_daze + 1);
        } else {
            b.vx = rdiv(vx * cf.kick_keep, 1000);
            b.vy = rdiv(vy * cf.kick_keep, 1000);
        }
    } else {
        i64 pct = 0;
        const bool boost = b.amp > 0;
        const i64 run_v = boost ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
        if (b.st == S_FREE) pct = 100;
        else if (b.st == S_THROW || b.st == S_THROWN) pct = cf.throw_move;
        i64 tvx = 0, tvy = 0;
        if (pct > 0 && (mx || my)) {
            const i64 L = ilen(mx, my);
            const i64 sp = rdiv(run_v * pct * imin(L, 1000), 100 * 1000);
            scale_to(mx, my, sp, tvx, tvy);
        }
        i64 dvx = tvx - b.vx, dvy = tvy - b.vy;
        cap_len(dvx, dvy, boost ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc);
        i64 vx = b.vx + dvx, vy = b.vy + dvy;
        const i64 ox = b.x, oy = b.y;
        move_body(m, cf.body_r, b.x, b.y, vx, vy);
        if (avoid_pit && (b.st == S_FREE || b.st == S_THROW || b.st == S_THROWN) && cell_of_point(cf, m, b.x, b.y, 0) == C_PIT) {
            b.x = ox;
            b.y = oy;
            vx = vy = 0;
        }
        b.vx = vx;
        b.vy = vy;
    }
    // 3. 记路线
    if (cf.rewind_back > 0) {
        if (b.st != S_REWIND) {
            if (b.hn() == 0) b.hpush(r.px, r.py);
            if (b.hn() > cf.rewind_back) ++b.b0;
            b.hpush(b.x, b.y);
        }
    } else if (b.rw_on && b.st != S_REWIND) {
        b.hpush(b.x, b.y);
    }
    // 4. 计时器
    if (b.st != S_FREE) {
        if (--b.timer <= 0) {
            switch (b.st) {
                case S_REWIND:
                    b.x = b.rwx;
                    b.y = b.rwy;
                    b.rw_on = 0;
                    b.rw_left = 0;
                    b.bn = 0;
                    b.en = 0;
                    b.b0 = 0;
                    b.safe = cf.rewind_safe + 1;
                    b.wcd = (b.amp > 0 ? (cf.rewind_cd * cf.amp_cd + 99) / 100 : cf.rewind_cd) + 1;
                    b.vx = b.vy = 0;
                    b.st = S_FREE;
                    b.timer = 0;
                    b.ax = b.ay = 0;
                    break;
                case S_THROW:
                    if (b.hand > 0 && !circle_hits_wall(m, cf.body_r, b.x, b.y)) {
                        --b.hand;
                        b.st = S_THROWN;
                        b.timer = cf.throw_post;
                        if (b.timer <= 0) b.st = S_FREE, b.timer = 0, b.ax = b.ay = 0;
                    } else {
                        b.st = S_FREE, b.timer = 0, b.ax = b.ay = 0;
                    }
                    break;
                case S_KICK:
                    b.st = S_KICKED;
                    b.timer = cf.kick_post;
                    if (b.timer <= 0) b.st = S_FREE, b.timer = 0, b.ax = b.ay = 0;
                    break;
                case S_STUN:
                    b.st = S_FREE;
                    b.timer = 2;
                    break;
                default:
                    b.st = S_FREE;
                    b.timer = 0;
                    b.ax = b.ay = 0;
                    break;
            }
        }
    }
    r.vul = !(b.st == S_REWIND || b.safe > 0 || (cf.amp_safe > 0 && b.amp > cf.amp_dur - cf.amp_safe));  // 过载刚开始也无敌
    // 7. 落坑
    if (!r.dashing && b.st != S_STUN && b.st != S_REWIND && cell_of_point(cf, m, b.x, b.y, 0) == C_PIT) b.dead = true;
    // 9. 计时
    if (b.st == S_FREE && b.timer > 0) --b.timer;
    if (b.safe > 0) --b.safe;
    if (b.cd > 0) --b.cd;
    if (b.tcd > 0) --b.tcd;
    if (b.wcd > 0 && b.wcd < REWIND_SPENT) --b.wcd;
    if (b.amp > 0) --b.amp;
    if (b.rw_on && b.st != S_REWIND && b.rw_left > 0) --b.rw_left;
}

// 轨迹：下标 = 相对步号 + OFF；x[i] = 第 i-OFF 步开始时的位置；vul[i] = 那一步会不会被刀命中；dead = 第几步掉坑（没掉 = 很大）
struct Traj {
    i64 x[NS], y[NS];
    bool vul[NS];
    signed char st[NS];
    signed char prot[NS];  // 那一步开始时免踢（被踢硬直 / 硬直刚结束）
    bool rwf[NS];          // 那一步飞刀阶段时人正在回位（他飞回的刀提速）
    int dead;
    int rwb;               // 第几步开始回位（这一步他所有不在手里的刀一起往回飞）；不回位 = 很大
};

// 刀的轨迹：mv[i] = 第 i-OFF 步这把刀在飞（会伤人）
struct KT {
    i64 x[NS], y[NS];
    bool mv[NS];
    i64 rad;
    int owner;
};
enum { KS_NONE = 0, KS_OUT, KS_GROUND, KS_BACK, KS_DONE };

// 刀从 s_start 步开始模拟。prime_s = 第几步起飞回主人；rel_s = 还没出手时第几步出手（出手位置 = 主人那一步移动后的位置）
inline void trace_knife(const GameInfo& gi, KT& K, int st, i64 x, i64 y, i64 dx, i64 dy, i64 left, int s_start, int prime_s, int rel_s,
                        const Traj* own, bool back_nowall = false) {
    const Config& cf = gi.cfg;
    const Map& m = gi.M();
    for (int i = 0; i < NS; ++i) K.mv[i] = false;
    const int i0 = imax(0, s_start + OFF);
    for (int i = 0; i <= i0 && i < NS; ++i) K.x[i] = x, K.y[i] = y;
    for (int s = s_start; s < HT; ++s) {
        const int idx = s + OFF;
        if (idx < 0) continue;
        if (st == KS_NONE) {
            if (s == rel_s && own) {
                x = own->x[idx + 1];
                y = own->y[idx + 1];
                st = KS_OUT;
                left = cf.range;
            }
            K.x[idx] = x; K.y[idx] = y; K.x[idx + 1] = x; K.y[idx + 1] = y;
            continue;
        }
        if (s == prime_s && (st == KS_OUT || st == KS_GROUND)) st = KS_BACK;
        if (own && cf.rewind_knives > 0 && s == own->rwb && (st == KS_OUT || st == KS_GROUND)) st = KS_BACK;  // v0.7：主人开始回位，刀一起回来
        i64 x1 = x, y1 = y;
        bool stop = false, done = false;
        if (st == KS_OUT) {
            const i64 m1 = imin(cf.knife_v, left);
            x1 = x + rdiv(dx * m1, UNIT);
            y1 = y + rdiv(dy * m1, UNIT);
            left -= m1;
            if (left <= 0) stop = true;
        } else if (st == KS_BACK) {
            if (!own) {
                done = true;
            } else {
                const i64 tx = own->x[idx + 1], ty = own->y[idx + 1];
                const i64 gx = tx - x, gy = ty - y, gl = ilen(gx, gy);
                const i64 rv = (own->rwf[idx] && cf.rewind_kv > cf.recall_v) ? cf.rewind_kv : cf.recall_v;
                if (gl <= rv) {
                    x1 = tx, y1 = ty, done = true;
                } else {
                    x1 = x + rdiv(gx * rv, gl);
                    y1 = y + rdiv(gy * rv, gl);
                    if (ilen(x1 - tx, y1 - ty) <= cf.catch_r) done = true;
                }
            }
        }
        if (st == KS_OUT || st == KS_BACK) {
            i64 hx, hy;
            if (x1 != x || y1 != y) {
                if (!(back_nowall && st == KS_BACK) && seg_wall(m, x, y, x1, y1, hx, hy)) {
                    x1 = hx, y1 = hy;
                    stop = true;
                    done = false;
                }
                K.mv[idx] = true;
            }
        }
        K.x[idx] = x; K.y[idx] = y;
        x = x1; y = y1;
        K.x[idx + 1] = x; K.y[idx + 1] = y;
        if (done) st = KS_DONE;
        else if (stop) st = KS_GROUND;
    }
}

// K 在 [s_lo, s_hi) 里第一次打中 T 的步号；打不中 = -1
inline int first_hit(const KT& K, const Traj& T, int s_lo, int s_hi, i64 R) {
    for (int s = imax(s_lo, -OFF); s < s_hi && s < HT; ++s) {
        const int i = s + OFF;
        if (!K.mv[i]) continue;
        if (T.dead < s) break;
        if (!T.vul[i]) continue;
        if (seg_near_origin(K.x[i] - T.x[i], K.y[i] - T.y[i], K.x[i + 1] - T.x[i + 1], K.y[i + 1] - T.y[i + 1], R)) return s;
    }
    return -1;
}

inline i64 seg_dist(i64 ax, i64 ay, i64 bx, i64 by, i64 px, i64 py, i64* tpar = nullptr) {
    const i64 dx = bx - ax, dy = by - ay;
    const i64 dd = dx * dx + dy * dy;
    if (dd == 0) {
        if (tpar) *tpar = 0;
        return ilen(px - ax, py - ay);
    }
    i64 tn = (px - ax) * dx + (py - ay) * dy;
    tn = iclamp(tn, 0, dd);
    if (tpar) *tpar = rdiv(tn * 1000, dd);
    const i64 qx = ax + rdiv(dx * tn, dd), qy = ay + rdiv(dy * tn, dd);
    return ilen(px - qx, py - qy);
}

inline void rot(i64 ux, i64 uy, i64 ang, i64& rx, i64& ry) {
    const i64 c = Game::isin_raw(ang + 9000), s = Game::isin_raw(ang);
    rx = rdiv(ux * c - uy * s, 1000);
    ry = rdiv(ux * s + uy * c, 1000);
}

// 对手的一种逃法：0 = 照原样走（不反应），1 = 往某方向跑，2 = 站住，3 = 往某方向冲刺
struct Opt {
    int kind;
    i64 dx, dy;
    int rw_at = 1 << 20;  // 从这一步起一有机会就主动回位
};

}  // namespace opus

using namespace opus;

struct OpusBot {
#ifdef OPUS_DUMP
    FILE* dumpf = nullptr;
#endif
    // ---- 跨步记忆
    i64 last_x[MAXP] = {}, last_y[MAXP] = {}, last_t[MAXP] = {};
    i64 last_wcd[MAXP] = {};     // v0.8：最后一次看见时他的自身回溯冷却（看不见时按时间往下数）
    i64 my_kick_t = -1000;       // 我最近一次起脚的步号：对手在这之后不久处于被踢硬直，多半是我踢的
    i64 prev_mx = 0, prev_my = 0;
    i64 dir16x[16], dir16y[16];
    // v0.8：谁也看不见时按这几个点轮流找人（对手的出生点、正中、四个象限的中心）
    int nwp = 0, hunt_i = 0;
    i64 wpx[MAXP + 8], wpy[MAXP + 8];

    // ---- 每步的上下文
    const Obs* O = nullptr;
    int nen = 0;
    int en_id[MAXP];
    Traj en_base[MAXP];          // 每个看得见的对手"不反应"的轨迹（从第 -4 步起）
    bool en_has[MAXP] = {};
    KT th[MAXP * MAXK * 34 + MAXP];
    static constexpr int NRWV = 18;
    Traj en_rwv[MAXP][NRWV];     // 对手在第几步主动回位（候选规则）
    int n_rwv[MAXP] = {};
    Traj en_fake[MAXP];          // 看不见的对手：站在最后看见的地方（飞回他的刀朝这里飞）
    bool en_fake_ok[MAXP] = {};
    Traj en_fake_rw[MAXP];       // 看不见的对手：站在最后看见的地方、冷却一好就回位（他地上的刀一起飞回来）
    bool en_fake_rw_ok[MAXP] = {};
    static constexpr int NVAR = 12;
    Traj en_var[MAXP][NVAR];     // 对手从现在起往 8 个方向跑 / 4 个方向冲刺（他用走位把飞回的刀拐过来）
    bool en_var_ok[MAXP] = {};
    Traj en_stat[MAXP];          // 同上，但从现在起站着不动（算飞回去的刀用）   // 打我的刀
    int nth = 0;
    std::vector<int> gdist;      // 导航用的格子距离
    bool gvalid = false;

    void init(const GameInfo& gi_) {
#ifdef OPUS_DUMP
        dumpf = std::fopen(OPUS_DUMP, "wb");
        std::string h = protocol_header(gi_);
        std::fwrite(h.data(), 1, h.size(), dumpf);
#endif
        for (int k = 0; k < 16; ++k) {
            dir16x[k] = Game::isin_raw(k * 2250 + 9000);
            dir16y[k] = Game::isin_raw(k * 2250);
        }
        for (int k = 0; k < MAXP; ++k) last_t[k] = -1000, last_wcd[k] = gi_.cfg.rewind_start;
        {
            const i64 W = gi_.M().width(), H = gi_.M().height();
            for (int k = 0; k < gi_.n; ++k)
                if (k != gi_.seat && gi_.team[k] != gi_.team[gi_.seat]) wpx[nwp] = gi_.spx[k], wpy[nwp] = gi_.spy[k], ++nwp;
            const i64 qx[5] = {W / 2, W / 4, W * 3 / 4, W * 3 / 4, W / 4}, qy[5] = {H / 2, H / 4, H / 4, H * 3 / 4, H * 3 / 4};
            for (int j = 0; j < 5; ++j) wpx[nwp] = qx[j], wpy[nwp] = qy[j], ++nwp;
        }
    }

    // ------------------------------------------------------------ 工具
    static i64 pit_dist(i64 x, i64 y) {
        const Map& M = info().M();
        const int cx = cell_index(x), cy = cell_index(y);
        i64 best = 1600;
        for (int gy = cy - 3; gy <= cy + 3; ++gy)
            for (int gx = cx - 3; gx <= cx + 3; ++gx) {
                if (M.at(gx, gy) != C_PIT) continue;
                const i64 bx0 = i64(gx) * CELL, by0 = i64(gy) * CELL;
                const i64 dx = imax(imax(bx0 - x, 0), x - (bx0 + CELL));
                const i64 dy = imax(imax(by0 - y, 0), y - (by0 + CELL));
                best = imin(best, ilen(dx, dy));
            }
        return best;
    }

    // 对手 P（观察里那一刻 = 第 -4 步）不反应的轨迹；从 react 步起改用逃法 op
    void sim_enemy(const Player& P, int react, const Opt& op, Traj& T, int s_end = HT) const {
        const GameInfo& gi = info();
        BS b;
        b.from(P);
        i64 nrx = 0, nry = 0;
        if (ilen(P.vx, P.vy) >= 60) nrx = P.vx, nry = P.vy;
        bool landed = false, dashed = false;
        T.dead = 1 << 20;
        T.rwb = 1 << 20;
        for (int i = 0; i <= OFF - DL; ++i) T.x[i] = b.x, T.y[i] = b.y, T.vul[i] = true, T.st[i] = (signed char)b.st, T.prot[i] = 0, T.rwf[i] = false;
        SR r{};
        for (int s = -DL; s < s_end; ++s) {
            const int i = s + OFF;
            T.st[i] = (signed char)b.st;
            T.prot[i] = (b.st == S_STUN || (b.st == S_FREE && b.timer > 0)) ? 1 : 0;
            if (b.st == S_REWIND) landed = true;
            const bool was_rw = b.st == S_REWIND;
            i64 mx = landed ? 0 : nrx, my = landed ? 0 : nry;
            int act = A_NONE;
            if (s >= react && op.kind != 0) {
                if (op.kind == 2 || op.kind == 4) mx = my = 0;
                else mx = op.dx, my = op.dy;
                if (op.kind == 3 && !dashed && b.st == S_FREE && b.cd == 0) {
                    act = A_DASH;
                    dashed = true;
                }
            }
            bstep(gi, b, mx, my, act, op.dx, op.dy, r, true, s >= op.rw_at || (op.kind == 4 && s >= react));
            T.x[i + 1] = b.x;
            T.y[i + 1] = b.y;
            T.vul[i] = r.vul;
            T.rwf[i] = b.st == S_REWIND;
            if (!was_rw && b.st == S_REWIND && T.rwb > s) T.rwb = s;
            if (b.dead && T.dead > s) T.dead = s;
        }
        for (int i = s_end + OFF + 1; i < NS; ++i) T.x[i] = b.x, T.y[i] = b.y;
        for (int i = s_end + OFF; i < NS; ++i) T.vul[i] = r.vul, T.st[i] = (signed char)b.st, T.prot[i] = 0, T.rwf[i] = false;
    }

    // 我自己：第 0 步开始动作 act0（方向 a0），之后前 dur 步按 (mx, my) 走，再站住
    void sim_me(const Player& me, int act0, i64 ax, i64 ay, i64 mx, i64 my, int dur, Traj& T, int s_end = HP, int react = -1,
                const Opt* op = nullptr, int rw_at = 1 << 20) const {
        const GameInfo& gi = info();
        BS b;
        b.from(me);
        T.dead = 1 << 20;
        T.rwb = 1 << 20;
        for (int i = 0; i <= OFF; ++i) T.x[i] = b.x, T.y[i] = b.y, T.vul[i] = true, T.st[i] = (signed char)b.st, T.prot[i] = 0, T.rwf[i] = false;
        SR r{};
        bool dashed = false;
        for (int s = 0; s < s_end; ++s) {
            const int i = s + OFF;
            T.st[i] = (signed char)b.st;
            T.prot[i] = 0;
            i64 ix = s < dur ? mx : 0, iy = s < dur ? my : 0;
            int act = s == 0 ? act0 : A_NONE;
            if (op && s >= react) {
                if (op->kind == 2) ix = iy = 0;
                else if (op->kind != 0) ix = op->dx, iy = op->dy;
                if (op->kind == 3 && !dashed && b.st == S_FREE && b.cd == 0) {
                    act = A_DASH;
                    ax = op->dx;
                    ay = op->dy;
                    dashed = true;
                }
            }
            const bool was_rw = b.st == S_REWIND;
            bstep(gi, b, ix, iy, act, ax, ay, r, false, s == rw_at);
            T.x[i + 1] = b.x;
            T.y[i + 1] = b.y;
            T.vul[i] = r.vul;
            T.rwf[i] = b.st == S_REWIND;
            if (!was_rw && b.st == S_REWIND && T.rwb > s) T.rwb = s;
            if (b.dead && T.dead > s) T.dead = s;
        }
        for (int i = s_end + OFF + 1; i < NS; ++i) T.x[i] = b.x, T.y[i] = b.y;
        for (int i = s_end + OFF; i < NS; ++i) T.vul[i] = r.vul, T.st[i] = (signed char)b.st, T.prot[i] = 0, T.rwf[i] = false;
    }

    // 我的轨迹会不会被打我的刀打中：返回第一次命中的步号（-1 = 不会）
    int threat_hit(const Traj& T, int s_hi, i64 margin = 0) const {
        int best = -1;
        for (int k = 0; k < nth; ++k) {
            const int h = first_hit(th[k], T, 0, s_hi, th[k].rad + margin);
            if (h >= 0 && (best < 0 || h < best)) best = h;
        }
        return best;
    }

    // 这把刀在规划时间里有没有可能飞到我附近（远的不用逐个方案判）
    static bool near_me(const KT& K, const Player& me) {
        for (int s = 0; s < HP + 2; ++s) {
            const int i = s + OFF;
            if (!K.mv[i]) continue;
            if (ilen(K.x[i] - me.x, K.y[i] - me.y) < 6500 + K.rad) return true;
        }
        return false;
    }

    // 一个人有没有刀马上能用（手里有，或者有刀正飞回来 / 被点名）
    int knives_soon(const Obs& o, int k, int within) const {
        const Config& cf = info().cfg;
        int c = int(o.p[k].hand);
        for (int i = 0; i < cf.knives; ++i) {
            const Knife& D = o.kn[k][i];
            if (D.st == KN_BACK) ++c;
            else if (D.prime > 0 && D.prime + 6 <= within) ++c;
        }
        return c;
    }

    // ------------------------------------------------------------ 走位分
    struct Ctx {
        int main = -1;          // 主要对手
        i64 ex = 0, ey = 0;     // 他现在大概在哪
        bool vis = false;
        i64 dstar = 3600;
        bool want_amp = false;
        bool attack = true;     // 想打（要射界）还是想躲（要掩体）
        bool use_grid = false;
        bool kick_threat = false;
        bool e_armed = true;
        i64 kick_r = 3000;      // 他多远以内能踢到我（能冲刺时冲刺接踢够得更远）
        bool e_hot = false;     // 他手里有刀、马上能丢
        i64 dnear = -1, ex2 = 0, ey2 = 0;  // 他照原样走，规划结束时在哪
        i64 cx = 0, cy = 0;
        // v0.8：对手的刀（地上的、飞着的、被点名的）和他本人之间的线段：他一回位 / 叫回，刀就沿这条线扫过来，
        // 反应延迟加上 1.5 米 / 步的刀速，站在线上躲不开
        int nseg = 0;
        i64 sx0[MAXP * MAXK], sy0[MAXP * MAXK], sx1[MAXP * MAXK], sy1[MAXP * MAXK], sw[MAXP * MAXK];
    };

    i64 kick_danger(i64 x, i64 y, i64 ex, i64 ey, const Player& me, bool armed) const {
        i64 ux0, uy0;
        if (!scale_to(x - ex, y - ey, info().cfg.kick_v, ux0, uy0)) return 0;
        i64 worst = 0;
        for (i64 ang : {0LL, 2500LL, -2500LL}) {
            i64 ux, uy;
            rot(ux0, uy0, ang, ux, uy);
            worst = imax(worst, kick_one(x, y, ux, uy, me, armed));
        }
        return worst;
    }
    i64 kick_one(i64 x, i64 y, i64 ux, i64 uy, const Player& me, bool armed) const {
        const GameInfo& gi = info();
        BS b;
        b.x = x; b.y = y; b.vx = ux; b.vy = uy; b.st = S_STUN; b.timer = gi.cfg.kick_stun;
        b.rw_on = me.rw_on; b.rw_left = imax(0, me.rw_left - 3); b.rwx = me.rwx; b.rwy = me.rwy;
        b.bhx = me.hx; b.bhy = me.hy; b.bn = int(me.hn);
        if (b.rw_on && b.bn == 0) b.hpush(b.rwx, b.rwy);
        SR r{};
        bool dazed = false;
        for (int s = 0; s < gi.cfg.kick_stun + 2 && !b.dead; ++s) {
            bstep(gi, b, 0, 0, A_NONE, 0, 0, r, false);
            if (b.st == S_STUN && b.timer > gi.cfg.kick_stun) dazed = true;
        }
        // v0.8：硬直中也能回位，冷却好了被踢下坑也能脱身（代价是 10 秒冷却）
        const bool rw_ok = gi.cfg.rewind_back > 0 && gi.cfg.rewind_any && me.wcd <= 3;
        if (b.dead) return rw_ok ? 2500 : 9000;
        if (rw_ok) return armed ? 1200 : 300;
        if (pit_dist(b.x, b.y) < 450) return 6000;
        if (dazed) return armed ? 5000 : 1500;
        return armed ? 2000 : 500;
    }

    i64 pos_score(const Obs& o, const Ctx& c, i64 x, i64 y, i64 mx, i64 my) const {
        const GameInfo& gi = info();
        const Player& me = o.me();
        i64 sc = 0;
        const i64 pd = pit_dist(x, y);
        if (pd < 1000) sc -= (1000 - pd) * 2;
        if (c.want_amp) {
            const i64 dcen = ilen(x - c.cx, y - c.cy);
            sc -= dcen * 3;
            if (dcen <= info().cfg.amp_r - 150) sc += 1500;
        }
        if (c.main >= 0) {
            const i64 d = ilen(x - c.ex, y - c.ey);
            if (c.use_grid && gvalid) {
                const int gx = cell_index(x), gy = cell_index(y);
                if (gi.M().inside(gx, gy)) {
                    const int gd = gdist[size_t(gy) * gi.M().nx + gx];
                    sc -= gd >= 0 ? gd * 50 : 20000;
                }
            } else if (!c.want_amp) {
                sc -= iabs(d - c.dstar);
            }
            if (c.kick_threat) {
                const i64 dk = imin(d, c.dnear >= 0 ? ilen(x - c.ex2, y - c.ey2) : d);
                if (dk < c.kick_r) sc -= kick_danger(x, y, c.ex, c.ey, me, c.e_armed) * imin(1500, c.kick_r - dk) / 1000;
            }
            if (c.e_hot && d < HOT_R) sc -= (HOT_R - d) * 2;
            if (c.vis && d < 7000) {
                const bool blocked = wall_between(gi.M(), x, y, c.ex, c.ey);
                if (c.attack && blocked) sc -= 700;
                if (!c.attack && blocked) sc += 900;
            }
        } else if (gvalid) {
            const int gx = cell_index(x), gy = cell_index(y);
            if (gi.M().inside(gx, gy)) {
                const int gd = gdist[size_t(gy) * gi.M().nx + gx];
                sc -= gd >= 0 ? gd * 50 : 20000;
            }
        }
        for (int j = 0; j < c.nseg; ++j) {
            const i64 d = seg_dist(c.sx0[j], c.sy0[j], c.sx1[j], c.sy1[j], x, y);
            if (d < SEG_R) sc -= (SEG_R - d) * c.sw[j];
        }
        // 其他对手（四人局）：别挤在一起
        for (int q = 0; q < nen; ++q) {
            const int k = en_id[q];
            if (k == c.main || !o.p[k].vis) continue;
            const i64 d = ilen(x - o.p[k].x, y - o.p[k].y);
            if (d < 5000) sc -= (5000 - d) / 2;
        }
        // 线缆丛：藏起来
        if (cell_of_point(gi.cfg, gi.M(), x, y, 0) == C_GRASS) {
            bool near = false;
            for (int q = 0; q < nen; ++q) {
                const int k = en_id[q];
                if (o.p[k].vis && ilen(x - o.p[k].x, y - o.p[k].y) < gi.cfg.see_r + 600) near = true;
            }
            if (!near) sc += 350;
        }
        // 别贴墙角（卡住、被踢撞墙）
        if (circle_hits_wall(gi.M(), gi.cfg.body_r + 150, x, y)) sc -= 250;
        // 方向连贯
        if (mx || my) sc += rdiv((mx / 1000 * prev_mx + my / 1000 * prev_my) * 120, 1000000);
        return sc;
    }

    // ------------------------------------------------------------ 出刀评估
    // 逃法集合（对手 e）
    int make_opts(const Obs& o, int e, Opt* ops) const {
        int n = 0;
        ops[n++] = Opt{0, 0, 0};
        ops[n++] = Opt{2, 0, 0};
        for (int k = 0; k < 16; ++k) ops[n++] = Opt{1, dir16x[k] * 1000, dir16y[k] * 1000};
        const Player& E = o.p[e];
        i64 ux, uy;
        if (scale_to(E.x - o.me().x, E.y - o.me().y, 1000, ux, uy)) {
            ops[n++] = Opt{3, -uy, ux};
            ops[n++] = Opt{3, uy, -ux};
            ops[n++] = Opt{3, rdiv((ux - uy) * 707, 1000), rdiv((uy + ux) * 707, 1000)};
            ops[n++] = Opt{3, rdiv((ux + uy) * 707, 1000), rdiv((uy - ux) * 707, 1000)};
        }
        // v0.8：他的自身回溯快好了，看见刀就能回位躲开（回位 + 落地 16 步无敌）
        if (info().cfg.rewind_back > 0 && E.wcd < REWIND_SPENT && E.wcd <= DL + 6) ops[n++] = Opt{4, 0, 0};
        return n;
    }

    struct ThrowEval {
        i64 ax = 0, ay = 0;
        int fa = 0, fb = 0, n = 0;  // 两档反应下打中的逃法个数
    };

    // 从 rel（第 4 步出手的位置）出手打 e，my = 我的轨迹（算飞回来的刀用）
    ThrowEval eval_throw(const Obs& o, int e, const Traj& my, Opt* ops, int nops, Traj* TA, Traj* TB, const KT* mine, int nmine) {
        const Config& cf = info().cfg;
        ThrowEval best;
        const i64 rx = my.x[5 + OFF], ry = my.y[5 + OFF];
        // 基准瞄准点：不反应轨迹上的拦截点
        const Traj& base = TB[0];
        int si = 5 + int(ilen(base.x[5 + OFF] - rx, base.y[5 + OFF] - ry) / cf.knife_v);
        for (int it = 0; it < 4; ++it) {
            si = int(iclamp(si, 5, HT - 1));
            const i64 d = ilen(base.x[si + OFF] - rx, base.y[si + OFF] - ry);
            si = 5 + int((d + cf.knife_v / 2) / cf.knife_v);
        }
        si = int(iclamp(si, 5, HT - 1));
        i64 bx = base.x[si + OFF] - rx, by = base.y[si + OFF] - ry;
        if (!scale_to(bx, by, UNIT, bx, by)) return best;
        static const i64 ANG[] = {0, 250, -250, 500, -500, 800, -800, 1200, -1200, 1700, -1700, 2300, -2300};
        KT K;
        int bestv = -1;
        for (i64 ang : ANG) {
            i64 ux, uy;
            rot(bx, by, ang, ux, uy);
            trace_knife(info(), K, KS_NONE, 0, 0, ux, uy, 0, 0, 1 << 20, 4, &my);
            int ha = 0, hb = 0;
            for (int q = 0; q < nops; ++q) {
                for (int pass = 0; pass < 2; ++pass) {
                    const Traj& T = pass == 0 ? TA[q] : TB[q];
                    bool hit = first_hit(K, T, 5, HT, cf.body_r + cf.knife_r) >= 0 || T.dead < HT;
                    for (int j = 0; j < nmine && !hit; ++j) hit = first_hit(mine[j], T, 0, HT, cf.body_r + cf.knife_r) >= 0;
                    if (hit) ++(pass == 0 ? ha : hb);
                }
            }
            const int v = ha * 3 + hb * 2;
            if (v > bestv) {
                bestv = v;
                best.ax = ux;
                best.ay = uy;
                best.fa = ha;
                best.fb = hb;
                best.n = nops;
            }
        }
        return best;
    }

    // 我这样走（traj 的前 commit 步不能自由动）安不安全：对手最早能出手的那把刀照着我的轨迹瞄，我看到以后还躲不躲得开
    bool counter_safe(const Obs& o, int act0, i64 ax, i64 ay, i64 mx, i64 my, int dur, const Traj& mine, int skip_enemy) const {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Player& me = o.me();
        for (int q = 0; q < nen; ++q) {
            const int k = en_id[q];
            if (k == skip_enemy || !en_has[k]) continue;
            const Player& E = o.p[k];
            if (E.hand <= 0) continue;
            // 最早什么时候能接受出刀动作
            i64 sa = -DL + E.tcd;
            if (E.st != S_FREE) sa = imax(sa, -DL + E.timer + (E.st == S_STUN ? 1 : 0));
            if (E.st == S_THROW) continue;  // 正在出的那把已经算在看得见的威胁里，下一把至少 20 步以后
            if (E.safe > 0) sa = imax(sa, -DL + E.safe);
            const int sr = int(imax(0, sa + cf.throw_pre - 1));
            if (sr >= HP) continue;
            const Traj& ET = en_base[k];
            const i64 px = ET.x[sr + 1 + OFF], py = ET.y[sr + 1 + OFF];
            // 照我的轨迹找拦截点
            int si = sr + 1;
            for (; si < HT; ++si) {
                const i64 d = ilen(mine.x[si + OFF] - px, mine.y[si + OFF] - py);
                if (d <= i64(si - sr) * cf.knife_v) break;
            }
            if (si >= HT) continue;
            i64 ux, uy;
            if (!scale_to(mine.x[si + OFF] - px, mine.y[si + OFF] - py, UNIT, ux, uy)) continue;
            if (wall_between(gi.M(), px, py, mine.x[si + OFF], mine.y[si + OFF])) continue;
            KT K;
            trace_knife(gi, K, KS_OUT, px, py, ux, uy, cf.range, sr + 1, 1 << 20, -1000, nullptr);
            // 我看见他起手（晚 DL 步）或者刀开始飞，就能反应
            const int rs = int(imax(0, imin(sr + 1, sa + 1 + DL)));
            int esc = 0;
            Opt op;
            Traj T;
            for (int d = -1; d < 16 && esc < 2; ++d) {
                if (d < 0) op = Opt{2, 0, 0};
                else op = Opt{1, dir16x[d] * 1000, dir16y[d] * 1000};
                sim_me(me, act0, ax, ay, mx, my, dur, T, HT, rs, &op);
                if (first_hit(K, T, 0, HT, cf.body_r + cf.knife_r + 60) < 0 && T.dead >= HT) ++esc;
            }
            if (esc < 2) return false;
        }
        return true;
    }

    // ------------------------------------------------------------ 主决策
    Action decide(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Map& M = gi.M();
        const Player& me = o.me();
        O = &o;
#ifdef OPUS_DUMP
        { std::string st = protocol_step(o, int(info().cfg.knives)); std::fwrite(st.data(), 1, st.size(), dumpf); std::fflush(dumpf); }
#endif
        Action a;
        if (!me.alive) return a;
        const i64 cx = M.width() / 2, cy = M.height() / 2;

        // ---- 对手
        DLref() = int(iclamp(cf.delay, 0, OFF));
        nen = 0;
        for (int k = 0; k < o.n; ++k) {
            en_has[k] = false;
            en_fake_ok[k] = false;
            en_fake_rw_ok[k] = false;
            n_rwv[k] = 0;
            en_var_ok[k] = false;
            if (k == o.seat || !o.p[k].alive || is_mate(gi, k)) continue;
            en_id[nen++] = k;
            const Player& P = o.p[k];
            int kout = 0;   // 他不在手里的刀（回位时会一起飞回来）
            for (int i = 0; i < cf.knives; ++i) kout += (o.kn[k][i].st == KN_OUT || o.kn[k][i].st == KN_GROUND || o.kn[k][i].st == KN_BACK) ? 1 : 0;
            if (P.vis) {
                last_x[k] = P.x;
                last_y[k] = P.y;
                last_t[k] = o.t - cf.delay;
                last_wcd[k] = P.wcd;
                sim_enemy(P, 1 << 20, Opt{0, 0, 0}, en_base[k]);
                sim_enemy(P, -DL + 1, Opt{2, 0, 0}, en_stat[k]);
                en_has[k] = true;
                // 他随时可能回位把刀带回来（v0.8：冷却好了就能按；v0.7：挂着落点满 REWIND_MIN 步）
                if (cf.rewind_knives > 0 && P.st != S_REWIND && kout > 0) {
                    int s_open = 1 << 20, s_auto = HP;
                    if (cf.rewind_back > 0) {
                        if (P.wcd < REWIND_SPENT) s_open = int(imax(-DL + 1, P.wcd - DL));
                    } else if (cf.rewind_min > 0 && P.rw_on) {
                        s_open = int(imax(-DL + 1, cf.rewind_min - cf.rewind_t + P.rw_left - DL));
                        s_auto = int(P.rw_left) - DL;
                    }
                    for (int j = 0; j < NRWV; ++j) {
                        const int trig = s_open + j;
                        if (trig >= s_auto || trig >= HP) break;
                        Opt op{0, 0, 0};
                        op.rw_at = trig;
                        sim_enemy(P, 1 << 20, op, en_rwv[k][n_rwv[k]++]);
                    }
                }
            } else if (o.t - last_t[k] < 120) {
                // 看不见的人：位置、冷却都不给。假设他站在最后看见的地方；冷却按时间往下数，好了就可能回位把刀带回来
                const i64 sx = last_x[k], sy = last_y[k];
                const i64 wcd_est = last_wcd[k] >= REWIND_SPENT ? REWIND_SPENT : imax(0, last_wcd[k] - (o.t - cf.delay - last_t[k]));
                for (int f = 0; f < 2; ++f) {
                    Traj& T = f == 0 ? en_fake[k] : en_fake_rw[k];
                    const int sb = f == 0 ? (1 << 20) : int(imax(-DL + 1, wcd_est - DL));
                    if (f == 1 && (cf.rewind_back <= 0 || cf.rewind_knives <= 0 || wcd_est >= REWIND_SPENT || sb >= HP || kout == 0)) break;
                    T.dead = 1 << 20;
                    T.rwb = sb;
                    for (int i = 0; i < NS; ++i) {
                        const int st = i - OFF;
                        T.x[i] = sx;
                        T.y[i] = sy;
                        T.rwf[i] = st >= sb && st < sb + cf.rewind_dur;
                        T.vul[i] = !T.rwf[i];
                        T.st[i] = T.rwf[i] ? S_REWIND : S_FREE;
                        T.prot[i] = 0;
                    }
                    (f == 0 ? en_fake_ok[k] : en_fake_rw_ok[k]) = true;
                }
            }
        }

        // ---- 打我的刀
        nth = 0;
        for (int q = 0; q < nen; ++q) {
            const int k = en_id[q];
            const bool vis = en_has[k];
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = o.kn[k][i];
                if (D.st != KN_OUT && D.st != KN_GROUND && D.st != KN_BACK) continue;
                // 飞回主人的刀：主人怎么走决定刀怎么拐。按"照原样走"、"站着不动"、"马上往 8 个方向跑 / 4 个方向冲刺"各算一条；
                // 他可能回位时，再按"第几步回位"各算一条（地上的、飞着的刀都会一起回来），都当威胁
                const bool back = D.st == KN_BACK || D.prime > 0;
                const Traj* ows[2 + NVAR + NRWV + 2];
                i64 ext[2 + NVAR + NRWV + 2];
                bool nwl[2 + NVAR + NRWV + 2];
                int nows = 0;
                auto addo = [&](const Traj* t, i64 e, bool nw) { ows[nows] = t; ext[nows] = e; nwl[nows] = nw; ++nows; };
                if (vis) {
                    if (back) {
                        if (!en_var_ok[k]) {
                            for (int v = 0; v < NVAR; ++v) {
                                const int dk = v < 8 ? v * 2 : (v - 8) * 4;
                                sim_enemy(o.p[k], -DL + 1, Opt{v < 8 ? 1 : 3, dir16x[dk] * 1000, dir16y[dk] * 1000}, en_var[k][v]);
                            }
                            en_var_ok[k] = true;
                        }
                        addo(&en_base[k], 200, false);
                        addo(&en_stat[k], 200, true);
                        for (int v = 0; v < NVAR; ++v) addo(&en_var[k][v], 140, false);
                    } else if (D.st == KN_OUT) {
                        addo(&en_base[k], 40, false);
                    }
                    if (D.st != KN_BACK)
                        for (int j = 0; j < n_rwv[k]; ++j) addo(&en_rwv[k][j], 140, false);
                } else {
                    if (back && en_fake_ok[k]) addo(&en_fake[k], 300, false);
                    else if (D.st != KN_GROUND) addo(nullptr, D.st == KN_BACK ? 300 : 40, false);
                    if (D.st != KN_BACK && en_fake_rw_ok[k]) addo(&en_fake_rw[k], 300, false);
                }
                for (int var = 0; var < nows; ++var) {
                    const Traj* ow = ows[var];
                    KT& K = th[nth];
                    K.owner = k;
                    const int ps = D.prime > 0 ? int(-DL + D.prime - 1) : (1 << 20);
                    if (D.st == KN_OUT) {
                        trace_knife(gi, K, KS_OUT, D.x, D.y, D.vx, D.vy, D.left, -DL, ps, -1000, ow, nwl[var]);
                    } else if (D.st == KN_GROUND) {
                        trace_knife(gi, K, KS_GROUND, D.x, D.y, 0, 0, 0, -DL, ps, -1000, ow, nwl[var]);
                    } else if (ow) {
                        trace_knife(gi, K, KS_BACK, D.x, D.y, 0, 0, 0, -DL, 1 << 20, -1000, ow, nwl[var]);
                    } else {
                        // 飞回看不见的主人、又不知道他在哪：按它现在的方向直着飞一段
                        i64 ux, uy;
                        if (!scale_to(D.vx, D.vy, UNIT, ux, uy)) continue;
                        trace_knife(gi, K, KS_OUT, D.x, D.y, ux, uy, 6000, -DL, 1 << 20, -1000, nullptr);
                    }
                    K.rad = cf.body_r + cf.knife_r + ext[var];
                    if (near_me(K, me)) ++nth;
                }
            }
            if (en_has[k] && o.p[k].st == S_THROW && o.p[k].hand > 0) {
                const Player& E = o.p[k];
                KT& K = th[nth];
                K.owner = k;
                trace_knife(gi, K, KS_NONE, 0, 0, E.ax, E.ay, 0, -DL, 1 << 20, int(-DL + E.timer - 1), &en_base[k]);
                K.rad = cf.body_r + cf.knife_r + 160;
                ++nth;
            }
        }

        // ---- 局势
        Ctx c;
        c.cx = cx;
        c.cy = cy;
        {
            i64 bd = -1;
            for (int q = 0; q < nen; ++q) {
                const int k = en_id[q];
                if (!en_has[k]) continue;
                const i64 d = ilen(en_base[k].x[OFF] - me.x, en_base[k].y[OFF] - me.y);
                if (bd < 0 || d < bd) bd = d, c.main = k;
            }
            if (c.main >= 0) {
                c.vis = true;
                c.ex = en_base[c.main].x[OFF];
                c.ey = en_base[c.main].y[OFF];
            } else {
                // 谁也看不见：去最近一次看见的地方（太久以前的不算），否则去中间
                i64 bt = -1000;
                for (int q = 0; q < nen; ++q) {
                    const int k = en_id[q];
                    if (last_t[k] > bt && o.t - last_t[k] < 200) bt = last_t[k], c.main = k;
                }
                if (c.main >= 0) {
                    c.ex = last_x[c.main];
                    c.ey = last_y[c.main];
                    if (ilen(c.ex - me.x, c.ey - me.y) < 1500) c.main = -1;
                }
            }
        }
        for (int q = 0; q < nen; ++q) {
            const int k = en_id[q];
            const Player& P = o.p[k];
            i64 ex, ey, wcd_est;
            if (en_has[k]) {
                ex = en_base[k].x[OFF], ey = en_base[k].y[OFF];
                wcd_est = P.wcd >= REWIND_SPENT ? REWIND_SPENT : imax(0, P.wcd - DL);
            } else if (o.t - last_t[k] < 120) {
                ex = last_x[k], ey = last_y[k];
                wcd_est = last_wcd[k] >= REWIND_SPENT ? REWIND_SPENT : imax(0, last_wcd[k] - (o.t - last_t[k]));
            } else {
                continue;
            }
            const bool rw_threat = cf.rewind_back > 0 && cf.rewind_knives > 0 && wcd_est <= 30;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = o.kn[k][i];
                if (D.st != KN_OUT && D.st != KN_GROUND && D.st != KN_BACK) continue;
                i64 w = 0;
                if (D.st == KN_BACK || D.prime > 0) w = 3;
                else if (rw_threat) w = wcd_est <= 6 ? 4 : 2;
                if (w == 0 || c.nseg >= MAXP * MAXK) continue;
                c.sx0[c.nseg] = D.x; c.sy0[c.nseg] = D.y; c.sx1[c.nseg] = ex; c.sy1[c.nseg] = ey; c.sw[c.nseg] = w;
                ++c.nseg;
            }
        }
        const int my_soon = knives_soon(o, o.seat, 14);
        if (c.main >= 0 && c.vis) {
            const Player& E = o.p[c.main];
            const int e_soon = knives_soon(o, c.main, 16);
            const bool e_stuck = E.st == S_STUN || E.st == S_KICKED || E.st == S_KICK;
            if (my_soon == 0) {
                c.dstar = e_soon == 0 ? 3600 : 5800;
                c.attack = false;
            } else if (e_soon == 0 || e_stuck) {
                c.dstar = PRESS;
            } else {
                c.dstar = (me.hand >= 2 ? DSTAR : DSTAR + 400) - iclamp(o.t - URG_T0, 0, 600) * 1000 / 600;
            }
            c.kick_threat = E.st == S_FREE || E.st == S_THROWN || E.st == S_DASH || E.st == S_KICK || E.st == S_THROW;
            if (E.safe > 0) c.kick_threat = true;
            c.e_armed = e_soon > 0;
            if (E.cd <= cf.delay + 2 && (E.st == S_FREE || E.st == S_THROWN || E.st == S_DASH)) c.kick_r = KICK_RD;
            c.e_hot = E.hand > 0 && E.tcd <= cf.delay + 6;
            // 过载：刚拿到的那 AMP_SAFE 步无敌。我无敌时压上去打；他无敌时别白丢刀，退开等
            const i64 my_inv = cf.amp_safe > 0 ? me.amp - (cf.amp_dur - cf.amp_safe) : 0;
            const i64 e_inv = cf.amp_safe > 0 ? E.amp - DL - (cf.amp_dur - cf.amp_safe) : 0;
            if (my_inv > 6 && my_soon > 0) {
                c.dstar = PRESS;
                c.kick_threat = false;
            }
            // 他正站在装置上攒进度：贴上去（踢开 / 挤进圈里打断），别让他白拿过载
            if (HOLDPRESS > 0 && E.hold > 0 && my_inv <= 0) {
                c.dstar = HOLDPRESS;
                c.attack = true;
            }
            if (e_inv > 2 && e_soon > 0) {
                c.dstar = imax(c.dstar, 5200);
                c.attack = false;
            }
            c.dnear = 1;
            c.ex2 = en_base[c.main].x[OFF + 8];
            c.ey2 = en_base[c.main].y[OFF + 8];
        }
        const i64 dmain = c.main >= 0 ? ilen(c.ex - me.x, c.ey - me.y) : (1 << 30);
        // 增幅装置：周围没人有威胁才去
        if ((o.amp_on || (o.amp_next >= 0 && o.amp_next - o.t < 40)) && me.amp == 0) {
            bool ok = true, contest = false;
            for (int q = 0; q < nen; ++q) {
                const int k = en_id[q];
                const Player& E = o.p[k];
                i64 ex = E.x, ey = E.y;
                if (!E.vis) {
                    if (o.t - last_t[k] > 100) continue;
                    ex = last_x[k], ey = last_y[k];
                }
                const i64 dc = ilen(ex - cx, ey - cy);
                const int ks = E.vis ? knives_soon(o, k, 30) : 3;
                if (dc < AMPGO_FAR && ks > 0) ok = false;
                if (dc < AMPGO_NEAR) ok = false;
                // 有人正在站装置：挤进圈里他的进度就不走（只要我离得不远、他手里没刀马上能丢）
                if (E.vis && E.hold > 0 && dc < cf.amp_r + 300 && ilen(me.x - cx, me.y - cy) < 6000 && E.hand == 0) contest = true;
            }
            if (ok || contest) c.want_amp = true;
        }
        // 导航：远了或看不见就按格子距离走
        c.use_grid = c.main < 0 || !c.vis || dmain > 9000 ||
                     (c.vis && dmain > 4500 && wall_between(M, me.x, me.y, c.ex, c.ey) && c.attack);
        gvalid = false;
        if (c.use_grid || c.main < 0) {
            i64 gx = c.main >= 0 ? c.ex : cx, gy = c.main >= 0 ? c.ey : cy;
            if (c.main < 0 && nwp > 0 && o.t > 120) {
                // 谁也看不见：按路点轮流找，走到了就换下一个
                if (ilen(wpx[hunt_i] - me.x, wpy[hunt_i] - me.y) < 2000) hunt_i = (hunt_i + 1) % nwp;
                gx = wpx[hunt_i], gy = wpy[hunt_i];
            }
            if (c.want_amp) gx = cx, gy = cy;
            int ix = cell_index(gx), iy = cell_index(gy);
            if (!standable(gi, gx, gy, o.t)) {
                // 目标点站不住：找附近站得住的格子
                bool found = false;
                for (int r = 1; r < 6 && !found; ++r)
                    for (int dy = -r; dy <= r && !found; ++dy)
                        for (int dx = -r; dx <= r && !found; ++dx)
                            if (standable(gi, cell_center(ix + dx), cell_center(iy + dy), o.t)) ix += dx, iy += dy, found = true;
            }
            gdist = grid_dist(gi, ix, iy, o.t);
            gvalid = true;
        }

        // ---- 走位方案
        Traj T;
        i64 best_sc = 0;
        bool have = false;
        i64 bmx = 0, bmy = 0;
        int bact = A_NONE;
        i64 bax = 0, bay = 0;
        int best_hit = -1;
        static const int DURS[3] = {4, 8, HP};
        auto consider = [&](int act, i64 ax, i64 ay, i64 mx, i64 my, int dur, i64 extra) {
            sim_me(me, act, ax, ay, mx, my, dur, T);
            const int h = threat_hit(T, HP);
            i64 sc = extra;
            if (h >= 0) sc -= 100000000LL - i64(h) * 1000000;
            if (T.dead < HP) sc -= 150000000LL - i64(T.dead) * 1000000;   // 掉坑是一定死，挨刀的判断偏保守：掉坑更糟
            if (h < 0 && T.dead >= HP) sc += pos_score(o, c, T.x[HP + OFF], T.y[HP + OFF], mx, my);
            else sc += pos_score(o, c, T.x[HP + OFF], T.y[HP + OFF], mx, my) / 4;
            if (!have || sc > best_sc) {
                have = true;
                best_sc = sc;
                bmx = mx, bmy = my, bact = act, bax = ax, bay = ay;
                best_hit = h;
            }
        };
        consider(A_NONE, 0, 0, 0, 0, 0, 0);
        for (int k = 0; k < 16; ++k)
            for (int di = 0; di < 3; ++di) consider(A_NONE, 0, 0, dir16x[k] * 1000, dir16y[k] * 1000, DURS[di], 0);
        const bool free_now = me.st == S_FREE;
        if (free_now && me.cd == 0 && (best_hit >= 0 || best_sc < -20000000LL)) {
            for (int k = 0; k < 16; ++k) consider(A_DASH, dir16x[k], dir16y[k], dir16x[k] * 1000, dir16y[k] * 1000, HP, -3000);
        }
        a.mx = bmx;
        a.my = bmy;
        a.act = bact;
        a.ax = bax;
        a.ay = bay;
        const bool safe_now = best_hit < 0;

        // ---- 自身回溯（v0.8：按下就回到 3 秒前，回位 + 落地共 16 步无敌，不在手里的刀一起飞回来）
        bool rw_now = false;
        BS bme;
        bme.from(me);
        const bool rw_ready = can_active_rw(cf, bme) && (cf.rewind_back > 0 || me.st == S_FREE);
        int my_out = 0;
        for (int i = 0; i < cf.knives; ++i) my_out += (o.my_knives()[i].st == KN_GROUND || o.my_knives()[i].st == KN_OUT) ? 1 : 0;
        if (rw_ready) {
            // 1. 躲：所有走法都躲不开、马上就要挨刀（或者马上掉坑），按下去
            if (best_hit >= 0 && best_hit <= 2) rw_now = true;
            {
                Traj ST;
                sim_me(me, A_NONE, 0, 0, bmx, bmy, HP, ST);
                if (ST.dead <= 2 && best_sc < -20000000LL) rw_now = true;
            }
            if (rw_now) DBG("t=%lld RW escape hit=%d\n", (long long)o.t, best_hit);
            // 2. 打：现在回位，带回来的刀能不能扫到对手（被我踢中的人挨上 = 踢到回溯刀上，分最高）
            if (!rw_now && cf.rewind_knives > 0 && my_out > 0) {
                Traj RT;
                sim_me(me, A_NONE, 0, 0, 0, 0, 0, RT, HT, -1, nullptr, 0);
                KT mine[MAXK];
                int nmine = 0;
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.my_knives()[i];
                    if (D.st == KN_BACK) trace_knife(gi, mine[nmine++], KS_BACK, D.x, D.y, 0, 0, 0, 0, 1 << 20, -1000, &RT);
                    else if (D.st == KN_GROUND || D.st == KN_OUT)
                        trace_knife(gi, mine[nmine++], D.st == KN_OUT ? KS_OUT : KS_GROUND, D.x, D.y, D.vx, D.vy, D.left, 0, 1 << 20, -1000, &RT);
                }
                static Opt rops[40];
                static Traj RTA[40];
                for (int q = 0; q < nen && nmine > 0 && !rw_now; ++q) {
                    const int k = en_id[q];
                    if (!en_has[k]) continue;
                    // 扫得到的范围：刀到他的路线上要够近才值得算
                    bool nearby = false;
                    for (int j = 0; j < nmine && !nearby; ++j)
                        for (int s2 = 0; s2 < 14 && !nearby; ++s2)
                            if (ilen(mine[j].x[s2 + OFF] - en_base[k].x[s2 + OFF], mine[j].y[s2 + OFF] - en_base[k].y[s2 + OFF]) < 4500) nearby = true;
                    if (!nearby) continue;
                    const int nops = make_opts(o, k, rops);
                    int hit = 0;
                    for (int i = 0; i < nops; ++i) {
                        sim_enemy(o.p[k], DL + 1, rops[i], RTA[i]);
                        bool h = RTA[i].dead < HT;
                        for (int j = 0; j < nmine && !h; ++j) h = first_hit(mine[j], RTA[i], 0, HT, cf.body_r + cf.knife_r) >= 0;
                        hit += h ? 1 : 0;
                    }
                    const Player& E = o.p[k];
                    const bool kicked_mine = E.st == S_STUN && o.t - my_kick_t < cf.kick_stun + cf.wall_daze + 4;
                    const i64 need = kicked_mine ? RW_HIT - 150 : RW_HIT;
                    if (i64(hit) * 1000 >= need * nops) {
                        rw_now = true;
                        DBG("t=%lld RW sweep on %d hit=%d/%d\n", (long long)o.t, k, hit, nops);
                    }
                }
            }
            // 3. 收刀：手里没刀、两把以上在外面，一次收回来（顺便扫一遍）
            if (!rw_now && cf.rewind_knives > 0 && me.hand == 0 && my_out >= 2 && (my_out >= 3 || me.rcd > 20) && me.st == S_FREE) {
                rw_now = true;
                DBG("t=%lld RW collect\n", (long long)o.t);
            }
        }
        if (rw_now) {
            a.skill = SK_REWIND;
            a.act = A_NONE;
        }

        // ---- 踢
        bool committed = bact != A_NONE || rw_now;
        const bool can_attack = free_now && me.safe == 0;
        if (!committed && can_attack && (!me.rw_on || me.rw_left >= 3)) {
            for (int q = 0; q < nen && !committed; ++q) {
                const int k = en_id[q];
                if (!en_has[k]) continue;
                const Traj& E = en_base[k];
                const Player& P = o.p[k];
                // 踢在第 1 步生效：我在第 1 步移动后的位置，他在第 1 步移动后的位置
                Traj KT_;
                i64 kx = E.x[2 + OFF] - me.x, ky = E.y[2 + OFF] - me.y;
                if (ilen(kx, ky) > 2300) continue;
                sim_me(me, A_KICK, kx, ky, 0, 0, 0, KT_);
                const i64 mxp = KT_.x[2 + OFF], myp = KT_.y[2 + OFF];
                const i64 dx = E.x[2 + OFF] - mxp, dy = E.y[2 + OFF] - myp;
                const i64 dl = ilen(dx, dy);
                if (dl > cf.kick_reach - 100 - 70 * DL) continue;
                if (E.prot[1 + OFF] || !E.vul[1 + OFF]) continue;
                if (wall_between(M, mxp, myp, E.x[2 + OFF], E.y[2 + OFF])) continue;
                i64 ux, uy;
                scale_to(kx, ky, UNIT, ux, uy);
                if (dl > cf.body_r && (dx * ux + dy * uy) * 1000 < 800 * dl * UNIT) continue;
                // 踢完会怎样：从他第 2 步开始时的样子起滑
                BS b;
                b.from(P);
                SR r;
                {
                    i64 nrx = 0, nry = 0;
                    if (ilen(P.vx, P.vy) >= 60) nrx = P.vx, nry = P.vy;
                    for (int s = -DL; s < 2; ++s) bstep(gi, b, nrx, nry, A_NONE, 0, 0, r, true);
                }
                i64 sx, sy;
                if (!scale_to(dx, dy, cf.kick_v, sx, sy)) scale_to(ux, uy, cf.kick_v, sx, sy);
                b.st = S_STUN;
                b.timer = cf.kick_stun;
                b.vx = sx;
                b.vy = sy;
                bool dazed = false;
                for (int s = 0; s < cf.kick_stun + 3 && !b.dead; ++s) {
                    bstep(gi, b, 0, 0, A_NONE, 0, 0, r, false);
                    if (b.st == S_STUN && b.timer > cf.kick_stun) dazed = true;
                }
                int val = 0;
                if (b.dead) val = 3;
                else if (dazed && my_soon > 0) val = 2;
                else if (my_soon > 0 && me.hand > 0) val = 1;
                if (val == 0) continue;
                if (threat_hit(KT_, HP, 250) >= 0) continue;
                if (val < 3 && !counter_safe(o, A_KICK, kx, ky, 0, 0, 0, KT_, k)) continue;
                if (val == 1 && !counter_safe(o, A_KICK, kx, ky, 0, 0, 0, KT_, -1) && P.hand > 0) {
                    // 普通踢：踢不中的话要挨刀，就算了
                    continue;
                }
                a.act = A_KICK;
                my_kick_t = o.t;
                a.ax = kx;
                a.ay = ky;
                a.mx = a.my = 0;
                committed = true;
            }
        }

        // ---- 出刀
        if (!committed && can_attack && me.hand > 0 && me.tcd == 0 && (!me.rw_on || me.rw_left >= cf.throw_pre + 1)) {
            // 先挑出手期间怎么走：安全、位置好
            Traj best_t;
            bool have_t = false;
            i64 tsc = 0, tmx = 0, tmy = 0;
            for (int d = -1; d < 16; d += 2) {
                const i64 mx = d < 0 ? 0 : dir16x[d] * 1000, my = d < 0 ? 0 : dir16y[d] * 1000;
                Traj TT;
                sim_me(me, A_THROW, 1, 0, mx, my, 7, TT, HT);  // 看到 HT 步：要知道自己什么时候回位（刀一起回来）
                if (TT.dead < HP) continue;
                if (threat_hit(TT, HP, 250) >= 0) continue;
                if (circle_hits_wall(M, cf.body_r, TT.x[5 + OFF], TT.y[5 + OFF])) continue;
                const i64 sc = pos_score(o, c, TT.x[HP + OFF], TT.y[HP + OFF], 0, 0) + (d < 0 ? 300 : 0);
                if (!have_t || sc > tsc) have_t = true, tsc = sc, tmx = mx, tmy = my, best_t = TT;
            }
            // 我的正在飞回 / 被点名的刀
            KT mine[MAXK];
            int nmine = 0;
            if (have_t) {
                for (int i = 0; i < cf.knives; ++i) {
                    const Knife& D = o.my_knives()[i];
                    if (D.st == KN_BACK) {
                        trace_knife(gi, mine[nmine++], KS_BACK, D.x, D.y, 0, 0, 0, 0, 1 << 20, -1000, &best_t);
                    } else if ((D.prime > 0 || (cf.rewind_knives > 0 && best_t.rwb < HT)) && (D.st == KN_GROUND || D.st == KN_OUT)) {
                        // 被点名的刀；或者我在评估期内会回位，地上的、飞着的刀都会一起扫回来
                        trace_knife(gi, mine[nmine++], D.st == KN_OUT ? KS_OUT : KS_GROUND, D.x, D.y, D.vx, D.vy, D.left, 0,
                                    D.prime > 0 ? int(D.prime - 1) : (1 << 20), -1000, &best_t);
                    }
                }
            }
            int bk = -1;
            ThrowEval bte;
            i64 bscore = -1;
            static Opt ops[32];
            static Traj TA[32], TB[32];
            for (int q = 0; q < nen && have_t; ++q) {
                const int k = en_id[q];
                if (!en_has[k]) continue;
                const Player& P = o.p[k];
                const i64 d = ilen(en_base[k].x[OFF] - me.x, en_base[k].y[OFF] - me.y);
                if (d > cf.range + 500) continue;
                const int nops = make_opts(o, k, ops);
                for (int i = 0; i < nops; ++i) {
                    sim_enemy(P, DL + 1, ops[i], TA[i]);
                    sim_enemy(P, DL + 1 + cf.throw_pre - 1 + 1, ops[i], TB[i]);
                }
                ThrowEval te = eval_throw(o, k, best_t, ops, nops, TA, TB, mine, nmine);
                if (te.n == 0) continue;
                const i64 sc = i64(te.fa) * 1000 / te.n * 3 + i64(te.fb) * 1000 / te.n * 2;
                if (sc > bscore) bscore = sc, bk = k, bte = te;
            }
            if (bk >= 0) {
                const i64 fa = i64(bte.fa) * 1000 / bte.n, fb = i64(bte.fb) * 1000 / bte.n;
                bool go = false;
                // 不拖局：35 秒以后门槛逐渐放低（打满时限谁都拿不到名次分）
                const i64 ug = iclamp(o.t - URG_T0, 0, 600);
                const i64 tha = TH_A - ug * 200 / 600, thb = TH_B - ug * 150 / 600;
                if (fa >= tha) go = true;
                if (fb >= thb && fa >= TH_AB) go = true;
                if (me.hand >= 3 && fb >= TH_B3 - ug * 150 / 600 && fa >= TH_AB3) go = true;
                // 自身回溯快好了：丢出去的刀回位时会一起回来（还会沿路线扫一遍），丢空的代价小，门槛放低
                const bool cheap = cf.rewind_knives > 0 && (cf.rewind_back > 0 ? me.wcd <= CHEAP_RW : (me.rw_on && (me.rw_left <= CHEAP_RW || cf.rewind_min > 0)));
                if (cheap && (fa >= TH_A_CHEAP || (fb >= TH_B_CHEAP && fa >= TH_AB3))) go = true;
                if (go && counter_safe(o, A_THROW, bte.ax, bte.ay, tmx, tmy, 7, best_t, -1)) {
                    a.act = A_THROW;
                    a.ax = bte.ax;
                    a.ay = bte.ay;
                    a.mx = tmx;
                    a.my = tmy;
                    committed = true;
                }
            }
        }

        // ---- 技能：飞刀回溯
        if (free_now && me.rcd == 0 && !rw_now) {
            int pick = -1;
            i64 psc = -(1LL << 50);
            bool through = false;
            for (int i = 0; i < cf.knives; ++i) {
                const Knife& D = o.my_knives()[i];
                if ((D.st != KN_GROUND && D.st != KN_OUT) || D.prime > 0) continue;
                if (D.st == KN_OUT && D.left > cf.knife_v * 3) continue;
                if (wall_between(M, D.x, D.y, me.x, me.y)) continue;
                const i64 dk = ilen(D.x - me.x, D.y - me.y);
                i64 sc = me.hand == 0 ? -dk / 10 : dk / 20;
                bool thr = false;
                for (int q = 0; q < nen; ++q) {
                    const int k = en_id[q];
                    if (!en_has[k]) continue;
                    i64 tp = 0;
                    const i64 sd = seg_dist(D.x, D.y, me.x, me.y, en_base[k].x[OFF + 8], en_base[k].y[OFF + 8], &tp);
                    if (sd < 1100 && tp > 80 && tp < 930) sc += 5000 - sd, thr = true;
                }
                if (sc > psc) psc = sc, pick = i, through = thr;
            }
            // v0.7：自己快回位了（或者随时能主动回位），刀会一起回来，不用再叫（除非这把正好穿过对手）
            const bool rw_soon = cf.rewind_knives > 0 && cf.rewind_back <= 0 && me.rw_on && (me.rw_left < 25 || cf.rewind_min > 0);
            if (pick >= 0 && (me.hand < cf.knives || through) && (!rw_soon || through)) {
                a.skill = SK_RECALL;
                a.arg = pick;
            }
        }
        if (a.act == A_NONE || a.act == A_DASH) {
            if (a.mx || a.my) prev_mx = a.mx / 1000, prev_my = a.my / 1000;
        }
        if (!scale_to(a.mx, a.my, 1000, a.mx, a.my)) a.mx = a.my = 0;
        if (a.act != A_NONE && !a.ax && !a.ay) a.ax = 1;
        cap_len(a.ax, a.ay, 1000000);
        return a;
    }

    // 出刀门槛（千分比）：A = 对手看见起手就躲；B = 看见刀才躲
    static constexpr i64 TH_A = THA;
    static constexpr i64 TH_B = THB;
    static constexpr i64 TH_AB = 350;
    static constexpr i64 TH_B3 = 850;
    static constexpr i64 TH_AB3 = 250;
};

NINJA_MAIN(OpusBot)
