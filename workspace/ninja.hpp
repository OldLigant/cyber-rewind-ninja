// ninja.hpp —— 回溯忍者 规则引擎（规则的唯一权威实现）+ 地图文件读写 + 输入输出协议 + 回放 + 选手工具函数 + 选手主循环
//
// 由 meow-ai-arena 第 11 集《回旋镖大作战》的 dart.hpp（MIT 许可，https://github.com/chen-006/meow-ai-arena）改写：
// 整数工具、地图、撞墙、移动、踢击、冲刺、塌陷、反应延迟沿用；飞镖换成每人三把飞刀，新增飞刀回溯和自身回溯两个技能，去掉挥砍和捡镖。
// 本文件由 src/build_header.py 从几段源码拼成，改规则请改 src/ 里的分段。
//
// C++17，核心仅依赖标准库，单个头文件。裁判程序 arena.exe 和选手程序都 #include 它：
//   选手写一个带 decide(const Obs&) 的结构体，文件末尾写 NINJA_MAIN(结构体名) 即可，主循环、读写协议都在这里。
//   选手也可以直接用 ninja::Game 在自己的程序里做模拟（Game(info(), obs) 从当前局面建一份），规则与裁判是同一份代码
//   （看不见的对手除外：他们在模拟里不存在，要自己补）。
//
// 坐标：x 向右、y 向下（与地图文字的行列方向一致），整数，长度 1000 = 1 米，地图格子边长 CELL = 500。
// 时间：每秒 20 步。速度：每步多少（250 = 每步 0.25 米 = 5 米/秒）。
// 角度（只用于朝向 face）：36000 = 一圈，0 = +x，9000 = +y。方向一律用整数向量表示。
//
// 整数约定：全部 64 位有符号整数；rdiv 四舍五入（.5 远离零），isqrt 向下取整。
// 没有浮点，对局内没有随机（种子只用于出生抖动）。同样的种子、参数和动作，结果逐位相同。
//
// 反应延迟：每个程序看到的别人（含队友）和别人的刀是 DELAY 步以前的样子，自己和自己的刀是当前的（Game::observe）。
//
// 每步结算顺序（Game::step）：
//   1 自身回溯到点的人开始回位 → 放技能、开始新动作 → 2 角色移动（含墙、冲刺、被踢滑行、回位倒放）→ 3 角色互相推开、记路线
//   → 4 计时器到点的动作生效（出刀、踢、回位落地）→ 5 飞刀（被点名的倒计时和起飞、移动、刀撞刀、命中、落地、接住）
//   → 5c 被刀打中的障碍物掉耐久、碎掉（下一步起不再挡路）→ 6 被踢的人开始滑行 → 7 落坑 → 8 出局一起生效
//   → 9 计时、捡增幅装置、增幅装置出现、判定结束
//
// 踢到障碍物上（v0.5）：被踢滑行的人撞上障碍物（撞掉的速度 ≥ DAZE_V）就地眩晕 WALL_DAZE 步：动不了、不能出手，会被刀命中，不会被再踢。
// 场景破坏（v0.4）：相连的墙格算一个障碍物，每个有 WALL_HP 点耐久（细长的 + WALL_THIN，超过 4 格的每多 4 格 + WALL_BIG）；飞行中的刀（飞出去的、飞回来的都算）撞上去照常落地，
// 障碍物掉 1 点，掉到 0 整个碎掉变成平地。草丛不会被破坏。默认没有塌陷（地图文件里写了 COLLAPSE 才塌）。
// 增幅装置（v0.4 / v0.5）：第 AMP_START 步起地图正中出现一个增幅装置，独自在它 AMP_R 以内站满 AMP_HOLD 步的人拿走（范围里有别人就不计时）：进入过载：先无敌 AMP_SAFE 步，之后 AMP_DUR 步里跑速 × AMP_SPEED%，
// 飞刀回溯、自身回溯、冲刺的冷却 × AMP_CD%（v0.7）。拿走后过 AMP_DUR + AMP_RESPAWN 步再出现一个。到第 STEPS 步还没分出胜负就算平。
//
// 一击必杀：被别人的刀命中、或者圆心停在坑上（含塌陷区、场外）即出局。
// 回溯连招（v0.7）：开始回位的那一步，主人所有不在手里的刀（地上的、还在飞的、已被点名的）立刻转成回溯刀追着他飞回（REWIND_KNIVES），
// 不占飞刀回溯的冷却、没有延迟；回位期间他飞回途中的刀每步飞 REWIND_KV（比平时的 RECALL_V 快，跟得上倒放的人）。
// 自身回溯（st = 7）：回位过程中和落地后的 REWIND_SAFE 步无敌（不会被刀命中、不会被踢）；落地后的那几步不能丢刀、不能踢。
//
// 注意：本文件刻意不用 min / max / near / far / small 等会和 <windows.h> 宏冲突的名字。

#pragma once

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#pragma push_macro("near")
#pragma push_macro("far")
#pragma push_macro("small")
#include <windows.h>
#pragma pop_macro("small")
#pragma pop_macro("far")
#pragma pop_macro("near")
#endif

namespace ninja {

using i64 = long long;
using u64 = unsigned long long;

// 当前线程 CPU 时间（100ns）。仅作选手自限搜索的辅助，不参与游戏物理；失败 / 非 Windows 返回 -1。
inline i64 thread_cpu_100ns() {
#ifdef _WIN32
    FILETIME created, exited, kernel, user;
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return -1;
    auto ticks=[](FILETIME f) { return (u64(f.dwHighDateTime)<<32)|f.dwLowDateTime; };
    return i64(ticks(kernel)+ticks(user));
#else
    return -1;
#endif
}

constexpr const char* ENGINE_VERSION = "ninja-v0.8";
constexpr int MAXOBJ = 64;         // 一张图最多几个障碍物（相连的墙格算一个）
constexpr int MAX_DELAY = 20;      // DELAY 的上限（步）
constexpr int MAXP = 8;            // 一局最多几人
constexpr int MAXK = 5;            // 每人最多几把刀（KNIVES 的上限）
constexpr int MAXH = 128;          // 自身回溯记路线最多几个点（REWIND_T 的上限 + 2）
constexpr i64 TICKS = 20;          // 每秒步数
constexpr i64 FULL = 36000;        // 一圈
constexpr i64 CELL = 500;          // 格子边长（毫米）；程序勿写死格子尺寸
constexpr i64 UNIT = 1000;         // 单位向量的长度

// ------------------------------------------------------------------ 整数工具

inline i64 iabs(i64 v) { return v < 0 ? -v : v; }
inline i64 imin(i64 a, i64 b) { return a < b ? a : b; }
inline i64 imax(i64 a, i64 b) { return a > b ? a : b; }
inline i64 iclamp(i64 v, i64 lo, i64 hi) { return v < lo ? lo : (v > hi ? hi : v); }
// 四舍五入的除法（b > 0；恰好一半时远离零）
inline i64 rdiv(i64 a, i64 b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }
// 向下取整的除法（b > 0）
inline i64 fdiv(i64 a, i64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
// 向下取整的平方根
inline i64 isqrt(i64 n) {
    if (n <= 0) return 0;
    i64 r = 0, bit = 1LL << 62;
    while (bit > n) bit >>= 2;
    while (bit) {
        if (n >= r + bit) {
            n -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}
inline i64 ilen(i64 x, i64 y) { return isqrt(x * x + y * y); }
// 把向量缩放到长度 len（四舍五入）；零向量返回 false
inline bool scale_to(i64 x, i64 y, i64 len, i64& ox, i64& oy) {
    if (iabs(x) < 100000 && iabs(y) < 100000) {  // 短向量先放大 1000 倍，避免 isqrt 取整让方向和长度失真
        x *= 1000;
        y *= 1000;
    }
    const i64 L = ilen(x, y);
    if (L == 0) {
        ox = oy = 0;
        return false;
    }
    ox = rdiv(x * len, L);
    oy = rdiv(y * len, L);
    return true;
}
// 向量长度超过 cap 时缩到 cap
inline void cap_len(i64& x, i64& y, i64 cap) {
    const i64 L = ilen(x, y);
    if (L > cap) {
        x = rdiv(x * cap, L);
        y = rdiv(y * cap, L);
    }
}

// 正弦表：0..9000（0.01 度一格）→ sin × 1000000。用 1e9 定点的整数泰勒级数算，结果与机器无关。只用来算朝向角。
struct TrigTable {
    int s[9001];
    TrigTable() {
        const i64 S = 1000000000LL;
        for (int k = 0; k <= 9000; ++k) {
            const i64 x = rdiv(i64(k) * 3141592654LL, 18000);
            const i64 x2 = rdiv(x * x, S);
            i64 term = x, sum = x;
            for (int m = 1; m <= 12; ++m) {
                term = rdiv(term * x2, S);
                term = rdiv(term, i64(2 * m) * (2 * m + 1));
                sum += (m & 1) ? -term : term;
            }
            s[k] = int(rdiv(sum, 1000));
        }
        s[0] = 0;
        s[9000] = 1000000;
    }
};
inline const TrigTable& trig_table() {
    static const TrigTable t;
    return t;
}
inline i64 norm_angle(i64 a) {
    a %= FULL;
    return a < 0 ? a + FULL : a;
}
// 向量 (x, y) 的方向角，0..35999；(0,0) 返回 0
inline i64 iatan2(i64 y, i64 x) {
    if (x == 0 && y == 0) return 0;
    i64 ax = iabs(x), ay = iabs(y);
    while (ax > (1LL << 40) || ay > (1LL << 40)) {
        ax >>= 1;
        ay >>= 1;
    }
    const TrigTable& t = trig_table();
    int lo = 0, hi = 9000;
    while (lo < hi) {
        const int mid = (lo + hi + 1) / 2;
        if (i64(t.s[mid]) * ax <= i64(t.s[9000 - mid]) * ay) lo = mid;
        else hi = mid - 1;
    }
    if (lo < 9000) {
        const i64 f0 = i64(t.s[9000 - lo]) * ay - i64(t.s[lo]) * ax;
        const i64 f1 = i64(t.s[lo + 1]) * ax - i64(t.s[9000 - lo - 1]) * ay;
        if (f1 < f0) ++lo;
    }
    i64 a = lo;
    if (x < 0 && y >= 0) a = 18000 - a;
    else if (x < 0 && y < 0) a = 18000 + a;
    else if (x >= 0 && y < 0) a = 36000 - a;
    return norm_angle(a);
}

struct SplitMix64 {
    u64 s;
    explicit SplitMix64(u64 seed) : s(seed) {}
    u64 next() {
        u64 z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    i64 range(i64 lo, i64 hi) { return lo + i64(next() % u64(hi - lo + 1)); }  // 含两端
};

// ------------------------------------------------------------------ 参数

enum Mode { M_DUEL = 0, M_FFA = 1, M_TEAM = 2 };
constexpr const char* MODE_NAME[3] = {"duel", "ffa", "team"};
constexpr int MODE_PLAYERS[3] = {2, 4, 8};

struct Config {
    // 比赛
    i64 mode = 0;            // 0 = 1v1，1 = 四人各自为战，2 = 4v4
    i64 steps = 1800;        // 一小局最多多少步（90 秒）；到点还没分出胜负算平
    i64 delay = 2;           // 反应延迟：看到的别人是几步以前的（0.1 秒；v0.7 起，原来是 4）
    // 角色
    i64 body_r = 400;        // 角色半径
    i64 run_v = 250;         // 跑步最高速度（每步）
    i64 acc = 250;           // 每步速度最多改变多少（250 = 一步到全速，两步掉头）
    // 飞刀
    i64 knives = 3;          // 每人几把刀（1..MAXK）
    i64 knife_r = 250;       // 刀的半径：命中 = 刀心离人圆心 ≤ BODY_R + KNIFE_R；刀撞刀 = 两刀刀心相距 ≤ 2 × KNIFE_R
    i64 knife_v = 750;       // 飞行速度（每步），匀速（15 米/秒；v0.8 起，原来是 550）
    i64 range = 9000;        // 飞多远落地
    i64 throw_pre = 5;       // 起手步数（接受动作的那一步算第 1 步，最后一步末出刀）。0.25 秒：比反应延迟长，近距离也看得见起手
    i64 throw_post = 2;      // 出刀后的硬直步数
    i64 throw_move = 50;     // 起手和硬直时最高速度是跑步的百分之几
    i64 throw_cd = 20;       // 出手冷却：从接受丢刀动作那一步算，多少步以后才能再丢
    i64 clash = 1;           // 1 = 刀撞刀：两把飞行中的刀（主人不同）相撞，双双落地
    // 技能一：飞刀回溯
    i64 recall_delay = 10;   // 释放后过多少步刀才起飞
    i64 recall_v = 700;      // 飞回速度（每步），匀速，每步朝主人当前位置
    i64 recall_cd = 60;      // 冷却：从释放那一步算
    i64 catch_r = 600;       // 飞回的刀离主人多近算接住（回到手里）
    // 技能二：自身回溯
    i64 rewind_t = 80;       // 释放后过多少步自动开始回位（4 秒）
    i64 rewind_dur = 10;     // 回位（沿走过的路线倒放）用几步
    i64 rewind_min = 40;     // 挂上落点满这么多步（2 秒）之后，再放一次自身回溯就立刻回位（主动回位）；0 = 只能等到点
    i64 rewind_pre = 0;      // 主动回位的预兆：按下后过这么多步才开始回位（倒计时改成这个数，别人看得见）；0 = 按下就回
    i64 rewind_safe = 6;     // 落地后再无敌几步（这几步不能丢刀、不能踢）
    i64 rewind_back = 60;    // v0.8 起默认 60（3 秒）。> 0 = 自身回溯是"随时回到这么多步以前"——不用先挂落点，按下就沿最近这么多步走过的路线倒放回去；
                             // 冷却 REWIND_CD 照旧从落地算。REWIND_T、REWIND_MIN、REWIND_PRE 这时不起作用
    i64 rewind_any = 1;      // v0.8 起默认 1。 只在 REWIND_BACK > 0 时有用：1 = 出手硬直、冲刺、被踢滑行和眩晕中也能放（0 = 只有自由状态能放）
    i64 rewind_uses = 0;     // 每人每局最多用几次自身回溯（0 = 不限）。用完以后冷却 wcd 一直是 REWIND_SPENT，别人也看得到
    i64 rewind_start = 100;  // 开局时自身回溯先带着这么多步的冷却（v0.8：5 秒；0 = 开局就能用）
    i64 rewind_cd = 200;     // 冷却：从落地那一步算（v0.8：10 秒，原来是 6 秒）
    i64 rewind_knives = 1;   // 1 = 开始回位的那一步，自己所有不在手里的刀立刻一起往回飞（不占飞刀回溯的冷却、没有延迟）；0 = 关
    i64 rewind_kv = 1500;    // > 0：主人回位期间，他飞回途中的刀按这个速度飞（和 RECALL_V 取大的）；0 = 关
    // 踢
    i64 kick_pre = 2;
    i64 kick_post = 5;
    i64 kick_reach = 1700;
    i64 kick_cos = 500;      // 判定扇形半角的余弦 × 1000（500 = 左右各 60 度）
    i64 kick_v = 600;        // 被踢的人得到的速度（每步）
    i64 kick_keep = 800;     // 被踢滑行时每步速度保留千分之几
    i64 kick_stun = 12;      // 被踢硬直步数
    // 冲刺
    i64 dash_v = 750;        // 冲刺速度（每步）
    i64 dash_pre = 2;        // 冲刺前摇几步（接受的那一步算第 1 步；不能控制移动；方向在接受时定死）
    i64 dash_t = 4;          // 冲刺移动几步
    i64 dash_post = 2;       // 冲刺后收势几步
    i64 dash_cd = 20;        // 冷却：从开始冲刺算
    i64 dash_kick = 1;       // 1 = 冲刺移动中可以直接给踢击（冲刺就此结束，从这一步起手）
    // 草丛
    i64 see_r = 2500;        // 离草丛里的人这么近就能看见
    i64 expose = 20;         // 出手后暴露多少步
    i64 los_wall = 1;        // v0.8 起默认开。1 = 障碍物挡视线：两人圆心的连线上有障碍物，互相看不见（出手、回位都不会暴露）
    i64 los_grass = 1;       // v0.8 起默认开。1 = 线缆丛挡视线：连线上有离自己超过 SEE_R 的线缆丛，就看不见后面的人（出手后照样暴露）
    // 场景破坏
    i64 wall_hp = 1;         // 每个障碍物（相连的墙格）挨几刀碎掉；0 = 打不坏
    i64 wall_thin = 1;       // 细长的障碍物（里面没有 2×2 的方块，比如管道墙）多几点耐久
    i64 wall_big = 1;        // 超过 4 格的障碍物，每多 4 格（不足 4 格也算）多几点耐久
    // 踢到障碍物上
    i64 wall_daze = 15;      // 被踢滑行时撞上障碍物：就地眩晕多少步（0 = 没有这条规则）
    i64 daze_v = 125;        // 撞掉的速度（每步）至少这么多才算撞上，擦边不算
    // 增幅装置：第 AMP_START 步起出现在地图正中，走到 AMP_R 以内就拿走
    i64 amp_start = 200;     // 第一个在第几步出现（10 秒；v0.8 起，原来是 15 秒）；0 = 没有增幅装置
    i64 amp_hold = 20;       // 要独自在 AMP_R 以内连续站满多少步才拿到（范围里有别人时不计时，走出去清零）
    i64 amp_dur = 300;       // 拿到后过载多少步（15 秒）
    i64 amp_speed = 150;     // 过载期间跑速是原来的百分之几（冲刺速度不变）
    i64 amp_cd = 50;         // 过载期间技能冷却是原来的百分之几（拿到那一刻剩下的冷却也按这个比例缩短）：飞刀回溯、自身回溯，以及下面两项选中的
    i64 amp_dash = 1;        // 1 = 冲刺冷却也按 AMP_CD 缩短
    i64 amp_throw = 1;       // 1 = 出刀冷却也按 AMP_CD 缩短
    i64 amp_vision = 0;      // 1 = 过载期间单向全图视野：看得见所有对手（障碍物、线缆丛都挡不住），别人看他照旧
    // 手法计分：每次击杀 = SCORE_KILL + 手法加成（只取最高的一项），加成只挂在击杀上；对局结束再加名次分
    i64 score_kill = 2;      // 每次击杀的基础分（直线刀没有加成）
    i64 score_recall = 1;    // 加成：用飞刀回溯飞回途中的刀击杀
    i64 score_sweep = 1;     // 加成：用自身回溯带回来的刀击杀
    i64 score_pit = 1;       // 加成：踢下坑
    i64 score_kick = 2;      // 加成：对手还在被自己踢中的硬直（含撞障碍物的眩晕）里，用直线刀击杀
    i64 score_kickback = 3;  // 加成：同上，但命中的是回溯刀（飞刀回溯的或者回位带回来的）
    i64 score_win = 2;       // 名次分：一对一获胜（输了 0）
    i64 score_r1 = 3;        // 名次分：四人局第 1 名
    i64 score_r2 = 2;        //         第 2 名
    i64 score_r3 = 1;        //         第 3 名（第 4 名 0）；同一步出局的并列，各拿所占几档的平均数（向下取整）
    i64 score_time = 0;      // 打满时限时，所有人的名次分只拿百分之几（0 = 都不给：拖到时限对谁都没有好处）
    i64 score_self = 0;      // 自己掉下去的人（落坑、场外，没有人因此得分）名次分只拿百分之几（0 = 不给：快到时限时跳坑换不来名次分）
    i64 amp_safe = 20;       // 拿到后无敌多少步（不会被刀命中、不会被踢；可以照常行动和攻击）；0 = 没有
    i64 amp_respawn = 100;   // 效果结束后过多少步再出现一个（不管拿的人还在不在）
    i64 amp_r = 800;         // 圆心离装置多近算拿到
    // 塌陷（默认没有：地图文件里写了 COLLAPSE 才塌）。塌的顺序由地图的塌陷图给出（第 w 波），时间由这两个参数给出
    i64 col_start = 400;     // 第 0 波在这一步塌掉
    i64 col_every = 40;      // 之后每隔多少步塌下一波
    i64 col_warn = 30;       // 塌之前提前多少步预警（只是显示）
    // 队友消息
    i64 msg_max = 65535;
    // 出生点抖动
    i64 spawn_jit = 1000;

    bool set(const std::string& key, const std::string& val);
    std::string cfg_line() const;
    int nplayers() const { return MODE_PLAYERS[iclamp(mode, 0, 2)]; }
    i64 cstart() const { return col_start; }
    i64 cevery() const { return col_every; }
};

struct CfgItem { const char* name; i64 Config::*f; };
inline const std::vector<CfgItem>& cfg_items() {
    static const std::vector<CfgItem> v = {
        {"MODE", &Config::mode}, {"STEPS", &Config::steps}, {"DELAY", &Config::delay},
        {"BODY_R", &Config::body_r}, {"RUN_V", &Config::run_v}, {"ACC", &Config::acc},
        {"KNIVES", &Config::knives}, {"KNIFE_R", &Config::knife_r}, {"KNIFE_V", &Config::knife_v}, {"RANGE", &Config::range},
        {"THROW_PRE", &Config::throw_pre}, {"THROW_POST", &Config::throw_post}, {"THROW_MOVE", &Config::throw_move},
        {"THROW_CD", &Config::throw_cd}, {"CLASH", &Config::clash},
        {"RECALL_DELAY", &Config::recall_delay}, {"RECALL_V", &Config::recall_v}, {"RECALL_CD", &Config::recall_cd},
        {"CATCH_R", &Config::catch_r},
        {"REWIND_T", &Config::rewind_t}, {"REWIND_DUR", &Config::rewind_dur}, {"REWIND_SAFE", &Config::rewind_safe},
        {"REWIND_CD", &Config::rewind_cd}, {"REWIND_KNIVES", &Config::rewind_knives}, {"REWIND_MIN", &Config::rewind_min}, {"REWIND_PRE", &Config::rewind_pre}, {"REWIND_BACK", &Config::rewind_back}, {"REWIND_ANY", &Config::rewind_any}, {"REWIND_USES", &Config::rewind_uses}, {"REWIND_START", &Config::rewind_start}, {"REWIND_KV", &Config::rewind_kv},
        {"KICK_PRE", &Config::kick_pre}, {"KICK_POST", &Config::kick_post}, {"KICK_REACH", &Config::kick_reach},
        {"KICK_COS", &Config::kick_cos}, {"KICK_V", &Config::kick_v}, {"KICK_KEEP", &Config::kick_keep},
        {"KICK_STUN", &Config::kick_stun},
        {"DASH_V", &Config::dash_v}, {"DASH_PRE", &Config::dash_pre}, {"DASH_T", &Config::dash_t}, {"DASH_POST", &Config::dash_post},
        {"DASH_CD", &Config::dash_cd}, {"DASH_KICK", &Config::dash_kick},
        {"SEE_R", &Config::see_r}, {"EXPOSE", &Config::expose}, {"LOS_WALL", &Config::los_wall}, {"LOS_GRASS", &Config::los_grass},
        {"WALL_HP", &Config::wall_hp}, {"WALL_THIN", &Config::wall_thin}, {"WALL_BIG", &Config::wall_big},
        {"WALL_DAZE", &Config::wall_daze}, {"DAZE_V", &Config::daze_v}, {"AMP_HOLD", &Config::amp_hold},
        {"AMP_START", &Config::amp_start}, {"AMP_DUR", &Config::amp_dur}, {"AMP_SPEED", &Config::amp_speed}, {"AMP_CD", &Config::amp_cd},
        {"AMP_DASH", &Config::amp_dash}, {"AMP_THROW", &Config::amp_throw}, {"AMP_VISION", &Config::amp_vision},
        {"SCORE_KILL", &Config::score_kill}, {"SCORE_RECALL", &Config::score_recall}, {"SCORE_SWEEP", &Config::score_sweep},
        {"SCORE_PIT", &Config::score_pit}, {"SCORE_KICK", &Config::score_kick}, {"SCORE_KICKBACK", &Config::score_kickback},
        {"SCORE_WIN", &Config::score_win}, {"SCORE_R1", &Config::score_r1}, {"SCORE_R2", &Config::score_r2}, {"SCORE_R3", &Config::score_r3},
        {"SCORE_TIME", &Config::score_time}, {"SCORE_SELF", &Config::score_self}, {"AMP_SAFE", &Config::amp_safe},
        {"AMP_RESPAWN", &Config::amp_respawn}, {"AMP_R", &Config::amp_r},
        {"COL_START", &Config::col_start}, {"COL_EVERY", &Config::col_every}, {"COL_WARN", &Config::col_warn},
        {"MSG_MAX", &Config::msg_max}, {"SPAWN_JIT", &Config::spawn_jit},
    };
    return v;
}
inline bool Config::set(const std::string& key, const std::string& val) {
    char* end = nullptr;
    const long long v = std::strtoll(val.c_str(), &end, 10);
    if (val.empty() || !end || *end) return false;
    for (const CfgItem& it : cfg_items())
        if (key == it.name) {
            this->*(it.f) = v;
            return true;
        }
    return false;
}
inline std::string Config::cfg_line() const {
    std::string o;
    for (const CfgItem& it : cfg_items()) {
        if (!o.empty()) o += ' ';
        o += std::string(it.name) + "=" + std::to_string(this->*(it.f));
    }
    return o;
}
// 参数是否自洽（裁判启动时检查）。返回空串 = 没问题。
inline std::string cfg_problem(const Config& cf) {
    if (cf.mode < 0 || cf.mode > 2) return "MODE 要在 0..2";
    if (cf.steps < 20 || cf.steps > 100000) return "STEPS 要在 20..100000";
    if (cf.delay < 0 || cf.delay > MAX_DELAY) return "DELAY 要在 0..20";
    if (cf.body_r < 100 || cf.body_r > CELL) return "BODY_R 要在 100..CELL（500 毫米）";
    if (cf.run_v < 1 || cf.run_v > 900 || cf.acc < 1 || cf.acc > 2000) return "RUN_V 要在 1..900，ACC 要在 1..2000";
    if (cf.knives < 1 || cf.knives > MAXK) return "KNIVES 要在 1..5";
    if (cf.knife_r < 1 || cf.knife_r > 900) return "KNIFE_R 要在 1..900";
    if (cf.knife_v < 1 || cf.knife_v > 3000 || cf.recall_v < 1 || cf.recall_v > 3000) return "KNIFE_V、RECALL_V 要在 1..3000";
    if (cf.range < 0 || cf.range > 100000) return "RANGE 要在 0..100000";
    if (cf.catch_r < 0) return "CATCH_R 不能为负";
    if (cf.throw_pre < 1 || cf.kick_pre < 1 || cf.dash_t < 1) return "起手步数、DASH_T 至少 1";
    if (cf.throw_post < 0 || cf.kick_post < 0 || cf.dash_post < 0 || cf.dash_cd < 0 || cf.throw_cd < 0 || cf.kick_stun < 1)
        return "硬直 / 冷却步数不能为负，KICK_STUN 至少 1";
    if (cf.dash_pre < 0 || cf.dash_pre > 100 || cf.dash_t > 100 || cf.dash_post > 100) return "DASH_PRE 要在 0..100，DASH_T、DASH_POST 不超过 100";
    if (cf.dash_v < 0 || cf.dash_v > 2000) return "DASH_V 要在 0..2000";
    if (cf.throw_move < 0 || cf.throw_move > 100) return "THROW_MOVE 要在 0..100";
    if (cf.kick_cos < -1000 || cf.kick_cos > 1000) return "KICK_COS 要在 -1000..1000";
    if (cf.kick_keep < 0 || cf.kick_keep > 999 || cf.kick_v < 0 || cf.kick_v > 990) return "KICK_KEEP 要在 0..999，KICK_V 要在 0..990";
    if (cf.recall_delay < 0 || cf.recall_delay > 200 || cf.recall_cd < 0) return "RECALL_DELAY 要在 0..200，RECALL_CD 不能为负";
    if (cf.rewind_t < 1 || cf.rewind_t > MAXH - 2) return "REWIND_T 要在 1..126";
    if (cf.rewind_dur < 1 || cf.rewind_dur > 100 || cf.rewind_safe < 0 || cf.rewind_safe > 200 || cf.rewind_cd < 0)
        return "REWIND_DUR 要在 1..100，REWIND_SAFE 要在 0..200，REWIND_CD 不能为负";
    if (cf.rewind_min < 0 || cf.rewind_min > cf.rewind_t) return "REWIND_MIN 要在 0..REWIND_T";
    if (cf.rewind_pre < 0 || cf.rewind_pre > 40) return "REWIND_PRE 要在 0..40";
    if (cf.rewind_back < 0 || cf.rewind_back > MAXH - 4 || cf.rewind_any < 0 || cf.rewind_any > 1) return "REWIND_BACK 要在 0..124，REWIND_ANY 只能是 0 或 1";
    if (cf.rewind_knives < 0 || cf.rewind_knives > 1 || cf.rewind_kv < 0 || cf.rewind_kv > 3000) return "REWIND_KNIVES 只能是 0 或 1，REWIND_KV 要在 0..3000";
    if (cf.see_r < 0 || cf.expose < 0) return "SEE_R、EXPOSE 不能为负";
    if (cf.los_wall < 0 || cf.los_wall > 1 || cf.los_grass < 0 || cf.los_grass > 1) return "LOS_WALL、LOS_GRASS 只能是 0 或 1";
    if (cf.wall_hp < 0 || cf.wall_hp > 1000) return "WALL_HP 要在 0..1000";
    if (cf.wall_thin < 0 || cf.wall_thin > 100 || cf.wall_big < 0 || cf.wall_big > 100) return "WALL_THIN、WALL_BIG 要在 0..100";
    if (cf.wall_daze < 0 || cf.wall_daze > 200 || cf.daze_v < 1) return "WALL_DAZE 要在 0..200，DAZE_V 至少 1";
    if (cf.amp_hold < 1 || cf.amp_hold > 1000) return "AMP_HOLD 要在 1..1000";
    if (cf.amp_start < 0 || cf.amp_dur < 1 || cf.amp_dur > 100000 || cf.amp_respawn < 0 || cf.amp_r < 1) return "AMP_START、AMP_RESPAWN 不能为负，AMP_DUR、AMP_R 至少 1";
    if (cf.amp_dash < 0 || cf.amp_dash > 1 || cf.amp_throw < 0 || cf.amp_throw > 1 || cf.amp_safe < 0 || cf.amp_safe > cf.amp_dur)
        return "AMP_DASH、AMP_THROW 只能是 0 或 1，AMP_SAFE 要在 0..AMP_DUR";
    if (cf.amp_speed < 10 || cf.amp_speed > 300 || cf.amp_cd < 0 || cf.amp_cd > 1000) return "AMP_SPEED 要在 10..300，AMP_CD 要在 0..1000";
    if (cf.col_start < 0 || cf.col_every < 1 || cf.col_warn < 0) return "塌陷参数超出范围（COL_START ≥ 0，COL_EVERY ≥ 1）";
    if (cf.clash < 0 || cf.clash > 1 || cf.dash_kick < 0 || cf.dash_kick > 1) return "CLASH、DASH_KICK 要是 0 或 1";
    if (cf.msg_max < 0 || cf.msg_max > 1000000000) return "MSG_MAX 要在 0..1e9";
    if (cf.spawn_jit < 0 || cf.spawn_jit > 5000) return "SPAWN_JIT 要在 0..5000";
    return "";
}

// ------------------------------------------------------------------ 地图

enum CellType { C_FLOOR = 0, C_WALL = 1, C_PIT = 2, C_GRASS = 3 };
constexpr char CELL_CHAR[4] = {'.', '#', '~', '"'};  // 地图文件里的字符：地面 墙 坑 草丛

// 地图（人工设计，从地图文件读，格式见 RULES 第 4 节 / parse_map）。第三版起可以是长方形：nx 列 × ny 行。
struct Map {
    int nx = 0, ny = 0;                        // 宽（列数，x 方向）和高（行数，y 方向）；地图是 nx×ny个0.5米见方的格子
    std::string name;                          // 地图名
    std::vector<signed char> c;                // c[y * nx + x]，开局时的格子（塌陷另算）
    std::vector<signed char> w;                // w[y * nx + x]，这一格在第几波塌（0 起）；-1 = 永不塌
    int nwave = 0;                             // 一共几波（最大波号 + 1）
    std::vector<short> obj;                    // obj[y * nx + x]，这一格属于第几个障碍物（相连的墙格算一个）；-1 = 不是墙
    int nobj = 0;                              // 一共几个障碍物
    std::vector<short> osize;                  // 每个障碍物占几格
    std::vector<char> othin;                   // 每个障碍物是不是细长的（里面没有 2×2 的方块）
    bool modes[3] = {false, false, false};     // 这张图能打哪几种形式
    i64 spx[3][MAXP] = {}, spy[3][MAXP] = {};  // 每种形式的出生点（毫米）
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < nx && y < ny; }
    int at(int x, int y) const { return inside(x, y) ? c[size_t(y) * nx + x] : C_PIT; }
    // 第几波塌；-1 = 永不；地图外 -2（一直是坑）
    int wave(int x, int y) const { return inside(x, y) ? w[size_t(y) * nx + x] : -2; }
    // 这一格属于第几个障碍物；-1 = 不是墙（或者在地图外）。被打坏以后编号不变，坏没坏看 Obs::whp / Game::whp
    int object(int x, int y) const { return inside(x, y) && !obj.empty() ? obj[size_t(y) * nx + x] : -1; }
    i64 width() const { return i64(nx) * CELL; }   // 宽（毫米）
    i64 height() const { return i64(ny) * CELL; }  // 高（毫米）
};

// 第 w 波在第几步塌掉（那一步起是坑）；-1 = 永不；地图外（w = -2）返回 0
inline i64 wave_fall_step(const Config& cf, int w) {
    if (w == -2) return 0;
    if (w < 0) return -1;
    return cf.cstart() + i64(w) * cf.cevery();
}
// 第 t 步结算时格子 (x, y) 的类型（已塌的是坑）
inline int cell_at_step(const Config& cf, const Map& M, int x, int y, i64 t) {
    if (!M.inside(x, y)) return C_PIT;
    const i64 f = wave_fall_step(cf, M.wave(x, y));
    if (f >= 0 && t >= f) return C_PIT;
    return M.at(x, y);
}
inline int cell_index(i64 v) { return int(fdiv(v, CELL)); }
// 点 (x, y) 碰到的格子（闭区间）：一般 1 格；正好在格线上 2 格；正好在格点上 4 格。返回个数。
inline int point_cells(i64 x, i64 y, int* gx, int* gy) {
    const int ax = cell_index(x), ay = cell_index(y);
    const bool ex = x % CELL == 0, ey = y % CELL == 0;
    int k = 0;
    for (int i = 0; i <= (ex ? 1 : 0); ++i)
        for (int j = 0; j <= (ey ? 1 : 0); ++j) {
            gx[k] = ax - i;
            gy[k] = ay - j;
            ++k;
        }
    return k;
}
// 第 t 步时点 (x, y) 的地形：它碰到的格子全是同一种就是那一种，不一样（正好压在两种格子的分界线上）就算地面。
// 所以"站在坑上" = 圆心碰到的格子全是坑；"在草丛里" = 全是草丛。（这样定义和座位、旋转方向无关）
inline int cell_of_point(const Config& cf, const Map& M, i64 x, i64 y, i64 t) {
    int gx[4], gy[4];
    const int k = point_cells(x, y, gx, gy);
    const int c0 = cell_at_step(cf, M, gx[0], gy[0], t);
    for (int i = 1; i < k; ++i)
        if (cell_at_step(cf, M, gx[i], gy[i], t) != c0) return C_FLOOR;
    return c0;
}
// 第 t 步时的地图（已塌的都变成坑，上面的墙、草也没了）。挡人、挡镖、挡挥砍都按这张图。
inline Map live_map(const Config& cf, const Map& M, i64 t) {
    Map L = M;
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) L.c[size_t(y) * M.nx + x] = (signed char)cell_at_step(cf, M, x, y, t);
    return L;
}
// 已经塌了几波（第 0..fallen-1 波已是坑）；正在预警的是第几波（-1 = 没有）
inline void collapse_state(const Config& cf, const Map& M, i64 t, i64& fallen, i64& warn) {
    fallen = 0;
    warn = -1;
    for (int k = 0; k < M.nwave; ++k) {
        const i64 f = wave_fall_step(cf, k);
        if (t >= f) fallen = k + 1;
        else if (t >= f - cf.col_warn && warn < 0) warn = k;
    }
}

// 对称（第三版：地图可以是长方形）。k 是位掩码：bit0 = 左右翻（x → 宽 - x），bit1 = 上下翻（y → 高 - y）；
// k = 3 两个都翻 = 绕中心转 180 度。1v1、4v4 的图要求转 180 度不变；四人局的图要求左右翻、上下翻都不变。
inline void sym_cell(const Map& M, int k, int x, int y, int& ox, int& oy) {
    ox = (k & 1) ? M.nx - 1 - x : x;
    oy = (k & 2) ? M.ny - 1 - y : y;
}
// 点（毫米）：W、H = 地图的宽、高（毫米）；只变换向量时 W = H = 0
inline void sym_point(i64 W, i64 H, int k, i64 x, i64 y, i64& ox, i64& oy) {
    ox = (k & 1) ? W - x : x;
    oy = (k & 2) ? H - y : y;
}
// 座位 k 是基准座位经过哪种对称（掩码）得到的：
//   1v1：0 号不变，1 号转 180 度；四人局：0 号左上，1 号右上（左右翻），2 号右下（转 180 度），3 号左下（上下翻）；
//   4v4：0～3 号不变，4～7 号转 180 度。
inline int seat_sym(int mode, int k) {
    if (mode == 1) {
        static const int f[4] = {0, 1, 3, 2};
        return f[k & 3];
    }
    if (mode == 0) return k == 1 ? 3 : 0;
    return k >= 4 ? 3 : 0;
}
// 四人局：对称掩码 → 座位（seat_sym 的反函数）
inline int ffa_seat_of_sym(int k) {
    static const int f[4] = {0, 1, 3, 2};
    return f[k & 3];
}

// 给障碍物编号：上下左右相连的墙格算同一个障碍物，按从上到下、从左到右第一次碰到的顺序编号。
inline void index_objects(Map& M) {
    M.obj.assign(size_t(M.nx) * M.ny, -1);
    M.nobj = 0;
    std::vector<int> st;
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) {
            if (M.c[size_t(y) * M.nx + x] != C_WALL || M.obj[size_t(y) * M.nx + x] >= 0) continue;
            const short id = short(M.nobj++);
            st.assign(1, y * M.nx + x);
            M.obj[size_t(y) * M.nx + x] = id;
            while (!st.empty()) {
                const int cur = st.back();
                st.pop_back();
                const int cx = cur % M.nx, cy = cur / M.nx;
                const int ax[4] = {cx + 1, cx - 1, cx, cx}, ay[4] = {cy, cy, cy + 1, cy - 1};
                for (int d = 0; d < 4; ++d) {
                    if (!M.inside(ax[d], ay[d])) continue;
                    const size_t q = size_t(ay[d]) * M.nx + ax[d];
                    if (M.c[q] != C_WALL || M.obj[q] >= 0) continue;
                    M.obj[q] = id;
                    st.push_back(int(q));
                }
            }
        }
    M.osize.assign(size_t(M.nobj), 0);
    M.othin.assign(size_t(M.nobj), 1);
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) {
            const int id = M.obj[size_t(y) * M.nx + x];
            if (id < 0) continue;
            ++M.osize[size_t(id)];
            if (M.object(x + 1, y) == id && M.object(x, y + 1) == id && M.object(x + 1, y + 1) == id) M.othin[size_t(id)] = 0;
        }
}
// 线段撞墙的那一点 (hx, hy)（seg_wall 给的，已经往回退了 1 毫米）贴着哪几个障碍物。一般 1 个；正好撞在两个障碍物的接缝上是 2 个。
inline int objects_at(const Map& M, i64 hx, i64 hy, int* out, int cap) {
    int n = 0;
    const int cx = int((hx >= 0 ? hx : hx - CELL + 1) / CELL), cy = int((hy >= 0 ? hy : hy - CELL + 1) / CELL);
    for (int y = cy - 1; y <= cy + 1; ++y)
        for (int x = cx - 1; x <= cx + 1; ++x) {
            const int id = M.object(x, y);
            if (id < 0 || M.at(x, y) != C_WALL) continue;
            const i64 bx = i64(x) * CELL, by = i64(y) * CELL;
            if (hx < bx - 2 || hx > bx + CELL + 2 || hy < by - 2 || hy > by + CELL + 2) continue;
            bool dup = false;
            for (int i = 0; i < n; ++i) dup = dup || out[i] == id;
            if (!dup && n < cap) out[n++] = id;
        }
    return n;
}
// （回溯忍者默认不塌陷：地图文件里写了 COLLAPSE 才塌。）原版不写 COLLAPSE 时的塌陷：从外往里一圈一圈（最外圈第 0 波），最里面几圈（离边 ≥ 短边/2 - 1）不塌
inline void default_waves(Map& M) {
    M.w.assign(size_t(M.nx) * M.ny, -1);
    const int keep = int(imin(M.nx, M.ny) * CELL / 2000) - 1;
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) {
            const int r = int(imin(imin(x, y), imin(M.nx - 1 - x, M.ny - 1 - y)) * CELL / 1000);
            M.w[size_t(y) * M.nx + x] = (signed char)(r >= keep ? -1 : r);
        }
    M.nwave = 0;
    for (signed char v : M.w) M.nwave = int(imax(M.nwave, i64(v) + 1));
}
// 默认地图（没有给地图文件时用；测试用）：nx×ny 空地；三种形式的出生点。
inline Map default_map(int nx = 32, int ny = -1) {
    if (ny < 0) ny = nx;
    Map M;
    M.nx = nx;
    M.ny = ny;
    M.name = "open";
    M.c.assign(size_t(nx) * ny, C_FLOOR);
    M.w.assign(size_t(nx) * ny, -1);
    index_objects(M);
    const i64 W = M.width(), H = M.height();
    M.modes[0] = M.modes[1] = M.modes[2] = true;
    M.spx[0][0] = 2500; M.spy[0][0] = 2500;
    M.spx[0][1] = W - 2500; M.spy[0][1] = H - 2500;
    for (int k = 0; k < 4; ++k) sym_point(W, H, seat_sym(1, k), 2500, 2500, M.spx[1][k], M.spy[1][k]);
    const i64 off[4] = {W / 2 - 4500, W / 2 - 1500, W / 2 + 1500, W / 2 + 4500};
    for (int k = 0; k < 4; ++k) {
        M.spx[2][k] = off[k]; M.spy[2][k] = 2500;
        sym_point(W, H, 3, off[k], 2500, M.spx[2][k + 4], M.spy[2][k + 4]);
    }
    return M;
}

inline int wave_char_value(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'z') return 10 + (ch - 'a');
    return -1;  // '.' 或 '-'：永不塌
}
inline char wave_char(int w) { return w < 0 ? '.' : w < 10 ? char('0' + w) : char('a' + (w - 10)); }

// 读 "3.5" 这样的米数 → 毫米（最多 3 位小数）
inline bool parse_meters(const std::string& s, i64& out) {
    size_t i = 0;
    bool neg = false;
    if (i < s.size() && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
    i64 ip = 0, fp = 0, fd = 0;
    bool any = false;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ip = ip * 10 + (s[i++] - '0'), any = true;
    if (i < s.size() && s[i] == '.') {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9') {
            if (fd >= 3) return false;
            fp = fp * 10 + (s[i++] - '0');
            ++fd;
            any = true;
        }
    }
    if (!any || i != s.size() || ip > 1000) return false;
    while (fd < 3) fp *= 10, ++fd;
    out = (ip * 1000 + fp) * (neg ? -1 : 1);
    return true;
}

// 地图文件（UTF-8 文本）。见 RULES 第 4.1 节：
//   // 注释（整行）
//   NAME 名字
//   MODES 0 1 2                     能打哪几种形式（0 = 1v1，1 = 四人局，2 = 4v4）
//   SPAWN <形式> x y x y ...        这种形式每个座位的出生点（米，可带小数），按座位号
//   GRID <宽> <高>                  后面"高"行，每行"宽"个字符：. 地面  # 墙  ~ 坑  " 草丛（只写一个数 = 正方形）
//   COLLAPSE                        （可选）后面同样多行：0-9 a-z = 第几波塌，. = 永不；不写 = 不塌
// 返回空串 = 没问题，否则是错误说明。
inline std::string parse_map(const std::string& text, Map& M) {
    M = Map();
    std::vector<std::string> lines;
    {
        std::string cur;
        for (char ch : text) {
            if (ch == '\n') {
                lines.push_back(cur);
                cur.clear();
            } else if (ch != '\r') {
                cur += ch;
            }
        }
        if (!cur.empty()) lines.push_back(cur);
    }
    auto words = [](const std::string& s) {
        std::vector<std::string> v;
        std::string cur;
        for (char ch : s) {
            if (ch == ' ' || ch == '\t') {
                if (!cur.empty()) v.push_back(cur), cur.clear();
            } else {
                cur += ch;
            }
        }
        if (!cur.empty()) v.push_back(cur);
        return v;
    };
    bool have_grid = false, have_wave = false, have_spawn[3] = {false, false, false};
    for (size_t li = 0; li < lines.size(); ++li) {
        const std::string& L = lines[li];
        const std::vector<std::string> wd = words(L);
        if (wd.empty() || (L.size() >= 2 && wd[0].compare(0, 2, "//") == 0)) continue;
        const std::string& key = wd[0];
        const std::string where = "第 " + std::to_string(li + 1) + " 行";
        if (key == "NAME") {
            M.name = wd.size() > 1 ? wd[1] : "";
        } else if (key == "MODES") {
            for (size_t i = 1; i < wd.size(); ++i) {
                if (wd[i] != "0" && wd[i] != "1" && wd[i] != "2") return where + "：MODES 只能是 0 1 2";
                M.modes[wd[i][0] - '0'] = true;
            }
        } else if (key == "SPAWN") {
            if (wd.size() < 2 || (wd[1] != "0" && wd[1] != "1" && wd[1] != "2")) return where + "：SPAWN 后面先写形式 0 / 1 / 2";
            const int md = wd[1][0] - '0';
            if (int(wd.size()) != 2 + 2 * MODE_PLAYERS[md]) return where + "：形式 " + wd[1] + " 要 " + std::to_string(MODE_PLAYERS[md]) + " 个出生点（x y 成对）";
            for (int k = 0; k < MODE_PLAYERS[md]; ++k)
                if (!parse_meters(wd[size_t(2 + 2 * k)], M.spx[md][k]) || !parse_meters(wd[size_t(3 + 2 * k)], M.spy[md][k]))
                    return where + "：出生点坐标要是米数（例如 3.5）";
            have_spawn[md] = true;
        } else if (key == "CELL") {
            if (wd.size() != 2 || wd[1] != std::to_string(CELL)) return where + "：本引擎只支持CELL 500，旧图请先用地图工具转换";
        } else if (key == "GRID") {
            if (wd.size() != 2 && wd.size() != 3) return where + "：GRID 后面写宽和高（或者一个边长）";
            const int nx = std::atoi(wd[1].c_str()), ny = wd.size() == 3 ? std::atoi(wd[2].c_str()) : nx;
            if (nx < 6 || nx > 60 || ny < 6 || ny > 60) return where + "：宽、高要在 6..60";
            M.nx = nx;
            M.ny = ny;
            M.c.assign(size_t(nx) * ny, C_FLOOR);
            for (int y = 0; y < ny; ++y) {
                if (li + 1 + size_t(y) >= lines.size()) return "GRID 的行数不够";
                const std::string& row = lines[li + 1 + size_t(y)];
                if (int(row.size()) != nx) return "第 " + std::to_string(li + 2 + y) + " 行：GRID 每行要正好 " + std::to_string(nx) + " 个字符";
                for (int x = 0; x < nx; ++x) {
                    int t = -1;
                    for (int c = 0; c < 4; ++c)
                        if (row[size_t(x)] == CELL_CHAR[c]) t = c;
                    if (t < 0) return "第 " + std::to_string(li + 2 + y) + " 行：不认识的字符 '" + std::string(1, row[size_t(x)]) + "'（只能是 . # ~ \"）";
                    M.c[size_t(y) * nx + x] = (signed char)t;
                }
            }
            li += size_t(ny);
            have_grid = true;
        } else if (key == "COLLAPSE") {
            if (!have_grid) return where + "：COLLAPSE 要写在 GRID 后面";
            const int nx = M.nx, ny = M.ny;
            M.w.assign(size_t(nx) * ny, -1);
            for (int y = 0; y < ny; ++y) {
                if (li + 1 + size_t(y) >= lines.size()) return "COLLAPSE 的行数不够";
                const std::string& row = lines[li + 1 + size_t(y)];
                if (int(row.size()) != nx) return "第 " + std::to_string(li + 2 + y) + " 行：COLLAPSE 每行要正好 " + std::to_string(nx) + " 个字符";
                for (int x = 0; x < nx; ++x) {
                    const char ch = row[size_t(x)];
                    if (!(ch == '.' || ch == '-' || (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z')))
                        return "第 " + std::to_string(li + 2 + y) + " 行：COLLAPSE 只能用 0-9 a-z . -";
                    M.w[size_t(y) * nx + x] = (signed char)wave_char_value(ch);
                }
            }
            li += size_t(ny);
            have_wave = true;
        } else {
            return where + "：不认识的关键字 " + key;
        }
    }
    if (!have_grid) return "没有 GRID";
    if (!have_wave) M.w.assign(size_t(M.nx) * M.ny, -1);  // 回溯忍者：不写 COLLAPSE = 不塌
    index_objects(M);
    if (M.nobj > MAXOBJ) return "障碍物太多（相连的墙格算一个，最多 " + std::to_string(MAXOBJ) + " 个）";
    M.nwave = 0;
    for (signed char v : M.w) M.nwave = int(imax(M.nwave, i64(v) + 1));
    bool any = false;
    for (int md = 0; md < 3; ++md) {
        if (!M.modes[md]) continue;
        any = true;
        if (!have_spawn[md]) return "MODES 里有形式 " + std::to_string(md) + "，但没有它的 SPAWN";
        for (int k = 0; k < MODE_PLAYERS[md]; ++k) {
            const i64 x = M.spx[md][k], y = M.spy[md][k];
            const int ct = M.at(cell_index(x), cell_index(y));
            if (x <= 0 || y <= 0 || x >= M.width() || y >= M.height() || ct == C_WALL || ct == C_PIT)
                return "形式 " + std::to_string(md) + " 的 " + std::to_string(k) + " 号出生点不在能站的格子上";
        }
    }
    if (!any) return "MODES 至少要有一种形式";
    return "";
}
// 写成地图文件（parse_map 能读回来）
inline std::string map_file_text(const Map& M) {
    std::string o = "CELL " + std::to_string(CELL) + "\nNAME " + M.name + "\nMODES";
    for (int md = 0; md < 3; ++md)
        if (M.modes[md]) o += " " + std::to_string(md);
    o += "\n";
    char buf[64];
    for (int md = 0; md < 3; ++md) {
        if (!M.modes[md]) continue;
        o += "SPAWN " + std::to_string(md);
        for (int k = 0; k < MODE_PLAYERS[md]; ++k) {
            std::snprintf(buf, sizeof buf, " %lld.%03lld %lld.%03lld", M.spx[md][k] / 1000, M.spx[md][k] % 1000, M.spy[md][k] / 1000, M.spy[md][k] % 1000);
            o += buf;
        }
        o += "\n";
    }
    o += "GRID " + std::to_string(M.nx) + " " + std::to_string(M.ny) + "\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += CELL_CHAR[M.at(x, y)];
        o += "\n";
    }
    o += "COLLAPSE\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += wave_char(M.wave(x, y));
        o += "\n";
    }
    return o;
}
// 严格几何对称诊断（不等于公平判据，正式图可仅180度对称或经数据验证的不对称）：1v1、4v4 绕中心转 180 度不变，出生点变成对面的座位（1v1：0↔1；4v4：k ↔ k+4）；
// 四人局左右翻、上下翻都不变，出生点按 seat_sym 对应（左右翻：0↔1、2↔3；上下翻：0↔3、1↔2）。返回空串 = 对称。
inline std::string map_sym_problem(const Map& M, int md) {
    const int nk = md == 1 ? 2 : 1;
    const int ks[2] = {md == 1 ? 1 : 3, 2};
    for (int ki = 0; ki < nk; ++ki) {
        const int k = ks[ki];
        const char* nm = k == 1 ? "左右翻" : k == 2 ? "上下翻" : "转 180 度";
        for (int y = 0; y < M.ny; ++y)
            for (int x = 0; x < M.nx; ++x) {
                int ox, oy;
                sym_cell(M, k, x, y, ox, oy);
                if (M.at(x, y) != M.at(ox, oy)) return "格子 (" + std::to_string(x) + "," + std::to_string(y) + ") " + nm + "后不一样";
                if (M.wave(x, y) != M.wave(ox, oy)) return "塌陷 (" + std::to_string(x) + "," + std::to_string(y) + ") " + nm + "后不一样";
            }
        const int np = MODE_PLAYERS[md];
        for (int s = 0; s < np; ++s) {
            const int ns = md == 0 ? 1 - s : md == 2 ? (s + 4) % 8 : ffa_seat_of_sym(seat_sym(1, s) ^ k);
            i64 ox, oy;
            sym_point(M.width(), M.height(), k, M.spx[md][s], M.spy[md][s], ox, oy);
            if (ox != M.spx[md][ns] || oy != M.spy[md][ns]) return std::string("出生点 ") + std::to_string(s) + " " + nm + "后不是 " + std::to_string(ns) + " 号";
        }
    }
    return "";
}

// 线段 (x0,y0)→(x1,y1) 第一次碰到墙格（闭的方块，擦到边、角也算）的位置。返回 true = 碰到，
// (hx, hy) = 碰到的点再往回退 1 毫米（在碰到的那条边 / 那个角的外侧）。起点本身就碰着墙格的不算（不会发生）。
// 只看墙，不看坑、不看地图外。精确的有理数比较，与方向、旋转无关。
inline bool seg_wall(const Map& M, i64 x0, i64 y0, i64 x1, i64 y1, i64& hx, i64& hy) {
    const i64 dx = x1 - x0, dy = y1 - y0;
    if (dx == 0 && dy == 0) return false;
    const int gx0 = int(imax(0, cell_index(imin(x0, x1)) - 1)), gx1 = int(imin(M.nx - 1, cell_index(imax(x0, x1)) + 1));
    const int gy0 = int(imax(0, cell_index(imin(y0, y1)) - 1)), gy1 = int(imin(M.ny - 1, cell_index(imax(y0, y1)) + 1));
    bool found = false;
    i64 bn = 0, bd = 1;
    int baxes = 0;
    // 一条轴上的进入 / 离开参数（分子 / 分母，分母 > 0）；inf = 这条轴不限制
    struct Slab { bool ok, inf; i64 en, ed, xn, xd; };
    auto slab = [](i64 p0, i64 d, i64 b0, i64 b1) {
        Slab s{true, false, 0, 1, 0, 1};
        if (d == 0) {
            if (p0 < b0 || p0 > b1) s.ok = false;
            s.inf = true;
        } else if (d > 0) {
            s.en = b0 - p0; s.ed = d; s.xn = b1 - p0; s.xd = d;
        } else {
            s.en = p0 - b1; s.ed = -d; s.xn = p0 - b0; s.xd = -d;
        }
        return s;
    };
    auto less = [](i64 an, i64 ad, i64 cn, i64 cd) { return an * cd < cn * ad; };
    for (int gy = gy0; gy <= gy1; ++gy)
        for (int gx = gx0; gx <= gx1; ++gx) {
            if (M.at(gx, gy) != C_WALL) continue;
            const i64 bx0 = i64(gx) * CELL, by0 = i64(gy) * CELL;
            const Slab sx = slab(x0, dx, bx0, bx0 + CELL), sy = slab(y0, dy, by0, by0 + CELL);
            if (!sx.ok || !sy.ok) continue;
            // 进入 = 两轴进入的较大者，离开 = 较小者
            i64 inn, ind, outn, outd;
            int axes;
            if (sx.inf) { inn = sy.en; ind = sy.ed; outn = sy.xn; outd = sy.xd; axes = 2; }
            else if (sy.inf) { inn = sx.en; ind = sx.ed; outn = sx.xn; outd = sx.xd; axes = 1; }
            else {
                if (less(sx.en, sx.ed, sy.en, sy.ed)) { inn = sy.en; ind = sy.ed; axes = 2; }
                else if (less(sy.en, sy.ed, sx.en, sx.ed)) { inn = sx.en; ind = sx.ed; axes = 1; }
                else { inn = sx.en; ind = sx.ed; axes = 3; }
                if (less(sx.xn, sx.xd, sy.xn, sy.xd)) { outn = sx.xn; outd = sx.xd; }
                else { outn = sy.xn; outd = sy.xd; }
            }
            if (inn <= 0) continue;                    // 起点已经碰着（或在里面）：不算
            if (less(1, 1, inn, ind)) continue;        // 进入点在线段终点之后
            if (less(outn, outd, inn, ind)) continue;  // 没穿过
            if (!found || less(inn, ind, bn, bd)) {
                found = true;
                bn = inn; bd = ind; baxes = axes;
            } else if (!less(bn, bd, inn, ind)) {
                baxes |= axes;  // 同时碰到几个墙格：退回的方向取并集
            }
        }
    if (!found) return false;
    hx = x0 + rdiv(dx * bn, bd);
    hy = y0 + rdiv(dy * bn, bd);
    if (baxes & 1) hx -= dx > 0 ? 1 : -1;
    if (baxes & 2) hy -= dy > 0 ? 1 : -1;
    return true;
}
// 两点之间有没有墙挡着（飞刀、踢都按这个）
inline bool wall_between(const Map& M, i64 x0, i64 y0, i64 x1, i64 y1) {
    i64 hx, hy;
    return seg_wall(M, x0, y0, x1, y1, hx, hy);
}

// 圆（圆心 x,y，半径 r）被墙格推开：每轮找"压进墙最深"的墙格（离圆心最近），沿它推到刚好贴着；
// 几个墙格一样深时一起推（相同的推法只算一次）；推完再找，最多 4 轮。vx, vy 里朝墙的分量被去掉。
// 这样推的结果与墙格的遍历顺序无关（地图转过去，结果也正好转过去）。
inline void push_out_walls(const Map& M, i64 r, i64& x, i64& y, i64& vx, i64& vy) {
    for (int round = 0; round < 4; ++round) {
        const int cx = cell_index(x), cy = cell_index(y);
        i64 d2s[9];
        i64 best = -1;
        for (int i = 0; i < 9; ++i) {
            d2s[i] = -1;
            const int gx = cx - 1 + i % 3, gy = cy - 1 + i / 3;
            if (!M.inside(gx, gy) || M.at(gx, gy) != C_WALL) continue;
            const i64 qx = iclamp(x, i64(gx) * CELL, i64(gx + 1) * CELL), qy = iclamp(y, i64(gy) * CELL, i64(gy + 1) * CELL);
            const i64 d2 = (x - qx) * (x - qx) + (y - qy) * (y - qy);
            if (d2 >= r * r) continue;
            d2s[i] = d2;
            if (best < 0 || d2 < best) best = d2;
        }
        if (best < 0) break;
        i64 pxs[9], pys[9], nxs[9], nys[9];
        int np = 0;
        for (int i = 0; i < 9; ++i) {
            if (d2s[i] != best) continue;
            const int gx = cx - 1 + i % 3, gy = cy - 1 + i / 3;
            const i64 bx0 = i64(gx) * CELL, by0 = i64(gy) * CELL, bx1 = bx0 + CELL, by1 = by0 + CELL;
            // 圆心碰着 / 进了墙格（推进得太猛才会）：沿最浅的面推出去；几个面一样浅时都推
            auto add = [&](i64 nx, i64 ny, i64 pen) {
                const i64 px = rdiv(nx * pen, UNIT), py = rdiv(ny * pen, UNIT);
                for (int j = 0; j < np; ++j)
                    if (pxs[j] == px && pys[j] == py && nxs[j] == nx && nys[j] == ny) return;
                pxs[np] = px; pys[np] = py; nxs[np] = nx; nys[np] = ny; ++np;
            };
            if (best == 0) {
                const i64 l = x - bx0, rr = bx1 - x, u = y - by0, dn = by1 - y;
                const i64 m = imin(imin(l, rr), imin(u, dn));
                if (m == l) add(-UNIT, 0, l + r);
                if (m == rr) add(UNIT, 0, rr + r);
                if (m == u) add(0, -UNIT, u + r);
                if (m == dn) add(0, UNIT, dn + r);
            } else {
                const i64 qx = iclamp(x, bx0, bx1), qy = iclamp(y, by0, by1);
                i64 nx, ny;
                scale_to(x - qx, y - qy, UNIT, nx, ny);
                add(nx, ny, r - isqrt(best));
            }
        }
        for (int j = 0; j < np; ++j) {
            x += pxs[j];
            y += pys[j];
        }
        for (int j = 0; j < np; ++j) {
            const i64 vn = vx * nxs[j] + vy * nys[j];
            if (vn < 0) {
                vx -= rdiv(vn * nxs[j], UNIT * UNIT);
                vy -= rdiv(vn * nys[j], UNIT * UNIT);
            }
        }
    }
}
// 按速度 (vx, vy) 移动一个圆，每次最多走 250 毫米、走一次推一次墙（快速移动不会钻进墙里）。vx, vy 里撞墙的分量被去掉。
inline void move_body(const Map& M, i64 r, i64& x, i64& y, i64& vx, i64& vy) {
    const i64 L = ilen(vx, vy);
    const i64 ns = imax(1, (L + 249) / 250);
    for (i64 i = 1; i <= ns; ++i) {
        x += rdiv(vx * i, ns) - rdiv(vx * (i - 1), ns);
        y += rdiv(vy * i, ns) - rdiv(vy * (i - 1), ns);
        push_out_walls(M, r, x, y, vx, vy);
    }
}
// 圆是否碰到墙
inline bool circle_hits_wall(const Map& M, i64 r, i64 x, i64 y) {
    const int cx = cell_index(x), cy = cell_index(y);
    for (int gy = cy - 1; gy <= cy + 1; ++gy)
        for (int gx = cx - 1; gx <= cx + 1; ++gx) {
            if (!M.inside(gx, gy) || M.at(gx, gy) != C_WALL) continue;
            const i64 qx = iclamp(x, i64(gx) * CELL, i64(gx + 1) * CELL), qy = iclamp(y, i64(gy) * CELL, i64(gy + 1) * CELL);
            if ((x - qx) * (x - qx) + (y - qy) * (y - qy) < r * r) return true;
        }
    return false;
}

// 线段 a0→a1 离原点最近的距离的平方 ≤ R²？（相对运动的扫掠判定）
inline bool seg_near_origin(i64 ax, i64 ay, i64 bx, i64 by, i64 R) {
    const i64 dx = bx - ax, dy = by - ay;
    const i64 dd = dx * dx + dy * dy;
    const i64 R2 = R * R;
    if (ax * ax + ay * ay <= R2 || bx * bx + by * by <= R2) return true;
    if (dd == 0) return false;
    const i64 tnum = -(ax * dx + ay * dy);  // 最近点参数 = tnum / dd
    if (tnum <= 0 || tnum >= dd) return false;
    // 最近点到原点距离² = |a|² - tnum²/dd；比较 (|a|² - R²) * dd <= tnum²。数值：坐标差 ≤ 约 3e4，平方 ≤ 1e9，乘积 ≤ 1e18。
    // 精确：叉积 |a × d|² <= R² dd（用 128 位整数比较，不会溢出）
    const i64 cr = ax * dy - ay * dx;
    const __int128 l = (__int128)cr * cr, r = (__int128)R2 * dd;
    return l <= r;
}

// ------------------------------------------------------------------ 状态

enum PState {
    S_FREE = 0,     // 自由（站着或跑）
    S_THROW = 1,    // 丢刀起手
    S_THROWN = 2,   // 出刀后硬直
    S_KICK = 3,     // 踢起手
    S_KICKED = 4,   // 踢完硬直
    S_DASH = 5,     // 冲刺（前摇 DASH_PRE 步 → 移动 DASH_T 步 → 收势 DASH_POST 步；timer = 三段合计还剩几步）
    S_STUN = 6,     // 被踢硬直（滑行）
    S_REWIND = 7,   // 自身回溯：正沿走过的路线倒放回落点（不受控制、无敌；timer = 还剩几步）
    S_DEAD = 8      // 出局
};
constexpr const char* PSTATE_NAME[9] = {"free", "throw", "thrown", "kick", "kicked", "dash", "stun", "rewind", "dead"};

// 刀：在手 / 飞出去 / 落在地上 / 回溯飞回 / 没了（主人出局）
enum KState { KN_HAND = 0, KN_OUT = 1, KN_GROUND = 2, KN_BACK = 3, KN_GONE = 4 };
constexpr const char* KSTATE_NAME[5] = {"hand", "out", "ground", "back", "gone"};
inline bool knife_flying(i64 st) { return st == KN_OUT || st == KN_BACK; }

enum Act { A_NONE = 0, A_THROW = 1, A_KICK = 2, A_DASH = 3 };
enum Skill { SK_NONE = 0, SK_RECALL = 1, SK_REWIND = 2 };
enum Cause { K_NONE = 0, K_KNIFE = 1, K_FALL = 2 };
constexpr const char* CAUSE_NAME[3] = {"none", "knife", "fall"};

struct Action {
    i64 mx = 0, my = 0;  // 移动方向（长度 ≥ 1000 = 全速；更短 = 按比例慢走；0 = 停下）
    i64 act = 0;         // 0 无 1 丢刀 2 踢 3 冲刺
    i64 ax = 0, ay = 0;  // 动作方向
    i64 skill = 0;       // 0 无 1 飞刀回溯（arg = 自己的第几把刀）2 自身回溯。技能不占动作，可以和 act 同一步给
    i64 arg = 0;
    i64 msg = 0;         // 给队友的消息 0..MSG_MAX
    bool ok = true;      // false = 这一步没有合法动作（超时 / 非法输出 / 程序已结束）
};
inline bool action_in_range(const Action& a, const Config& cf) {
    const i64 B = 1000000;
    return a.mx >= -B && a.mx <= B && a.my >= -B && a.my <= B && a.act >= 0 && a.act <= 3 && a.ax >= -B && a.ax <= B &&
           a.ay >= -B && a.ay <= B && a.skill >= 0 && a.skill <= 2 && a.arg >= 0 && a.arg < MAXK && a.msg >= 0 && a.msg <= cf.msg_max;
}

struct Player {
    // —— 以下 26 项每步发给程序（看不见的对手只有 alive 和 kills，其余为 0）
    i64 alive = 1;
    i64 vis = 1;             // 只在观察里有意义：1 = 我看得见他
    i64 x = 0, y = 0;        // 位置（圆心）
    i64 vx = 0, vy = 0;      // 结算后的内部速度
    i64 face = 0;            // 朝向角
    i64 st = S_FREE;         // PState
    i64 timer = 0;           // 当前状态还剩几步（含下一步）；FREE 为 1 表示下一步免踢
    i64 ax = 0, ay = 0;      // 当前动作的方向（单位向量 × 1000）；FREE 时为 0
    i64 cd = 0;              // 冲刺冷却还剩几步
    i64 tcd = 0;             // 丢刀冷却
    i64 rcd = 0;             // 飞刀回溯冷却
    i64 wcd = 0;             // 自身回溯冷却
    i64 hand = 0;            // 手里几把刀
    i64 rw_on = 0;           // 1 = 正在回位（按下自身回溯到落地之间）
    i64 rwx = 0, rwy = 0;    // 落点
    i64 rw_left = 0;         // v0.8 不用，恒为 0（旧的"先挂落点"玩法里是还有几步开始回位）
    i64 safe = 0;            // 落地后的无敌还剩几步（期间不能丢刀、不能踢）
    i64 expose = 0;          // 还要暴露几步（草丛里也看得见）
    i64 kills = 0;
    i64 msg = 0;
    i64 amp = 0;             // 增幅还剩几步（> 0 = 跑得快、技能冷却短）
    i64 hold = 0;            // 已经独自在增幅装置旁边站了几步（站满 AMP_HOLD 步拿到）
    // —— 走过的路线（自身回溯倒放用）。裁判里是准确的；选手程序里由主循环按每步的观察自动记（见 PathTracker）
    i64 hn = 0;
    i64 hx[MAXH] = {}, hy[MAXH] = {};
    i64 hv[MAXH] = {};       // 只在 REWIND_BACK 下用：记下每个路线点的那一刻，谁看得见这个人（按座位的位图）
    // —— 以下只在裁判和回放里
    i64 team = -1;
    i64 dashing = 0;         // 这一步是冲刺移动、而且不是最后一步（不判落坑、不推人）
    i64 kicked_by = -1;
    i64 kick_t = -1;
    i64 dead_t = -1, cause = K_NONE, killer = -1;
    i64 px = 0, py = 0;      // 这一步开始时的位置
    i64 mvx = 0, mvy = 0;
    i64 retired = 0;
    i64 unknown = 0;         // 只在选手的模拟里：位置未知（看不见），不参与模拟
    i64 dash_pit = 0;
    // 统计
    i64 n_throw = 0, n_kick = 0, n_dash = 0, n_recall = 0, n_rewind = 0, n_catch = 0, n_clash = 0, n_dash_kick = 0;
    i64 k_knife = 0, k_fall = 0, k_team = 0, kick_hits = 0, ret_kills = 0, saves = 0, dodges = 0;
    i64 grass_steps = 0, dash_steps = 0, gap_dash = 0, empty_steps = 0;
    i64 wall_hits = 0, wall_breaks = 0, amps = 0, dazes = 0;
    i64 score = 0;           // 击杀得分（基础分 + 手法加成）；名次分在对局结束时另算，见 Game::rank_scores
    i64 how[6] = {};         // 各种手法各击杀了几次：0 直线刀 1 飞刀回溯 2 回位带刀 3 踢下坑 4 踢中后补刀 5 踢到回溯刀上
};

constexpr i64 REWIND_SPENT = 1000000;   // Player::wcd 等于它 = 这一局的自身回溯次数用完了（REWIND_USES）

struct Knife {
    i64 st = KN_HAND;
    i64 x = 0, y = 0;       // 位置（在手里时 = 主人位置）
    i64 vx = 0, vy = 0;     // 飞出去：方向（单位向量 × 1000）；飞回：这一步的位移
    i64 left = 0;           // 飞出去：还要飞多远
    i64 prime = 0;          // 被点名回溯：还有几步起飞（0 = 没被点名）
    i64 age = 0;            // 这一程已经飞了几步
    // 只在裁判里
    i64 hits = 0;
    i64 orphan = 0;         // 主人已出局：飞完这一程就消失
    i64 sweep = 0;          // 这一程是主人自身回溯带回来的（计分用）
};

enum EventType {
    EV_THROW, EV_RELEASE, EV_GROUND, EV_DROP, EV_CLASH, EV_PRIME, EV_CALL, EV_CATCH, EV_LOST, EV_KICK, EV_SWING, EV_DASH, EV_STOP,
    EV_HIT, EV_KICKHIT, EV_FALL, EV_DEATH, EV_WARN, EV_COLLAPSE, EV_END, EV_ANCHOR, EV_REWIND, EV_LAND, EV_SAVE,
    EV_CHIP, EV_SMASH, EV_AMPUP, EV_AMP, EV_DAZE, EV_SCORE, EV_COUNT
};
constexpr const char* EV_NAME[EV_COUNT] = {"THROW", "RELEASE", "GROUND", "DROP", "CLASH", "PRIME", "CALL", "CATCH", "LOST", "KICK", "SWING",
                                           "DASH", "STOP", "HIT", "KICKHIT", "FALL", "DEATH", "WARN", "COLLAPSE", "END",
                                           "ANCHOR", "REWIND", "LAND", "SAVE", "CRACK", "BREAK", "AMPUP", "AMP", "DAZE", "SCORE"};
struct Event { i64 t, type, a, b, c, d; };

struct GameInfo {
    Config cfg;
    std::shared_ptr<const Map> map;
    int n = 0;               // 这一局几人
    int seat = 0;            // 我是几号
    i64 team[MAXP];
    i64 spx[MAXP], spy[MAXP];
    i64 step_ms = 0, first_ms = 0;
    const Map& M() const { return *map; }
};

struct Obs {
    i64 t = 0;
    int n = 0, seat = 0;
    Player p[MAXP];
    Knife kn[MAXP][MAXK];    // kn[k][i] = k 号的第 i 把刀（i < cfg.knives）
    // 场地（当前的，没有延迟）
    int nobj = 0;
    i64 whp[MAXOBJ] = {};    // 每个障碍物还剩几点耐久（0 = 已经碎了）；哪一格属于哪个障碍物看 info().M().object(cx, cy)
    i64 amp_on = 0;          // 1 = 增幅装置现在摆在地图正中
    i64 amp_next = -1;       // 下一个增幅装置在第几步出现；-1 = 还没定（场上正摆着一个）或者没有
    const Player& me() const { return p[seat]; }
    const Knife* my_knives() const { return kn[seat]; }
};

// 第 id 个障碍物满耐久是几点：WALL_HP，细长的 + WALL_THIN，超过 4 格的每多 4 格（不足 4 格也算）+ WALL_BIG。WALL_HP = 0 时打不坏。
inline i64 wall_max_hp(const Config& cf, const Map& M, int id) {
    if (cf.wall_hp <= 0) return 1LL << 40;
    if (id < 0 || id >= M.nobj || size_t(id) >= M.osize.size()) return cf.wall_hp;
    const i64 n = M.osize[size_t(id)];
    return cf.wall_hp + (M.othin[size_t(id)] ? cf.wall_thin : 0) + (n > 4 ? (n - 1) / 4 * cf.wall_big : 0);
}

// ------------------------------------------------------------------ 对局

struct Game {
    Config cf;
    u64 seed = 0;
    std::shared_ptr<const Map> map;
    int n = 0;
    Player p[MAXP];
    Knife kn[MAXP][MAXK];
    i64 t = 0;
    bool over = false;
    i64 winner = -2;         // 结束后：1v1 = 胜者座位，4v4 = 胜队，四人局 = 最后存活者；-1 = 平局；-2 = 未结束
    bool record = false;
    std::vector<Event> events;
    std::shared_ptr<const Map> live;
    i64 live_fallen = -1;
    i64 whp[MAXOBJ] = {};    // 每个障碍物还剩几点耐久（0 = 碎了，那些格子变成平地）
    i64 wver = 0, live_wver = -1;  // 有障碍物碎掉就 +1（重建 live 用）
    i64 amp_on = 0;          // 1 = 增幅装置摆在地图正中
    i64 amp_next = -1;       // 下一个在第几步出现；-1 = 没有 / 还没定
    struct Snap {
        i64 t = -1;
        Player p[MAXP];
        Knife kn[MAXP][MAXK];
        i64 vis[MAXP];
    };
    std::shared_ptr<std::vector<Snap>> hist;
    i64 spx[MAXP] = {}, spy[MAXP] = {};  // 本局的出生点

    int K() const { return int(iclamp(cf.knives, 1, MAXK)); }
    const Map& M() const { return *map; }
    const Map& LM() {
        i64 fallen, warn;
        collapse_state(cf, M(), t, fallen, warn);
        if (!live || fallen != live_fallen || wver != live_wver) {
            Map L = fallen == 0 ? M() : live_map(cf, M(), t);
            for (size_t q = 0; q < L.obj.size() && q < L.c.size(); ++q)
                if (L.obj[q] >= 0 && L.c[q] == C_WALL && whp[L.obj[q]] <= 0) L.c[q] = C_FLOOR;  // 碎掉的障碍物：平地
            live = std::make_shared<const Map>(std::move(L));
            live_fallen = fallen;
            live_wver = wver;
        }
        return *live;
    }
    int nobj() const { return int(imin(M().nobj, MAXOBJ)); }
    // 增幅装置的位置：地图正中
    i64 amp_x() const { return M().width() / 2; }
    i64 amp_y() const { return M().height() / 2; }
    bool boosted(const Player& P) const { return P.amp > 0; }
    i64 skill_cd(const Player& P, i64 base) const { return boosted(P) ? (base * cf.amp_cd + 99) / 100 : base; }

    Game() {}
    // 裁判用：在地图 m 上开一局；seed 决定出生点抖动（0 = 不抖）
    Game(const Config& cfg, std::shared_ptr<const Map> m, bool rec, u64 seed_ = 0) : cf(cfg), seed(seed_), map(m), record(rec) {
        init_players();
        for (int i = 0; i < nobj(); ++i) whp[i] = wall_max_hp(cf, M(), i);
        amp_next = cf.amp_start > 0 ? cf.amp_start : -1;
        hist = std::make_shared<std::vector<Snap>>(size_t(iclamp(cf.delay, 0, MAX_DELAY) + 1));
        snapshot();
    }
    // 选手用：从当前局面建一份，之后自己 step。看不见的对手标记为 unknown（不移动、不会被打中、不出手）。
    // 观察里别人是 DELAY 步以前的样子，这里照原样放进来（要往前推，自己写）。
    Game(const GameInfo& gi, const Obs& o) : cf(gi.cfg), map(gi.map), n(gi.n) {
        for (int k = 0; k < n; ++k) { spx[k] = gi.spx[k]; spy[k] = gi.spy[k]; }
        t = o.t;
        for (int k = 0; k < n; ++k) {
            p[k] = o.p[k];
            p[k].team = gi.team[k];
            p[k].px = p[k].x;
            p[k].py = p[k].y;
            p[k].unknown = (p[k].alive && !o.p[k].vis) ? 1 : 0;
            if (p[k].rw_on && p[k].hn == 0) {  // 没有路线记录：当作只有落点
                p[k].hx[0] = p[k].rwx; p[k].hy[0] = p[k].rwy; p[k].hn = 1;
            }
            for (int i = 0; i < MAXK; ++i) kn[k][i] = o.kn[k][i];
        }
        for (int i = 0; i < MAXOBJ; ++i) whp[i] = i < o.nobj ? o.whp[i] : (1LL << 40);
        amp_on = o.amp_on;
        amp_next = o.amp_next;
        over = false;
    }

    static void jitter_spawns(const Config& cf, const Map& m, u64 seed, i64* sx, i64* sy) {
        const int md = int(iclamp(cf.mode, 0, 2));
        const int np = MODE_PLAYERS[md];
        for (int k = 0; k < np; ++k) {
            sx[k] = m.spx[md][k];
            sy[k] = m.spy[md][k];
        }
        if (seed == 0 || cf.spawn_jit <= 0) return;
        SplitMix64 rng(seed * 0x9E3779B97F4A7C15ULL + 0x51ED270B27C6F3A1ULL);
        const i64 W = m.width(), H = m.height();
        for (int attempt = 0; attempt < 32; ++attempt) {
            const i64 dx = rng.range(-cf.spawn_jit, cf.spawn_jit), dy = rng.range(-cf.spawn_jit, cf.spawn_jit);
            i64 tx[MAXP], ty[MAXP];
            bool ok = true;
            for (int k = 0; k < np && ok; ++k) {
                i64 ox, oy;
                sym_point(0, 0, seat_sym(md, k), dx, dy, ox, oy);
                tx[k] = m.spx[md][k] + ox;
                ty[k] = m.spy[md][k] + oy;
                const int c = cell_of_point(cf, m, tx[k], ty[k], 0);
                if ((c != C_FLOOR && c != C_GRASS) || circle_hits_wall(m, cf.body_r, tx[k], ty[k]) || tx[k] <= 0 || ty[k] <= 0 || tx[k] >= W || ty[k] >= H)
                    ok = false;
            }
            if (ok) {
                for (int k = 0; k < np; ++k) {
                    sx[k] = tx[k];
                    sy[k] = ty[k];
                }
                return;
            }
        }
    }

    void init_players() {
        n = cf.nplayers();
        const Map& m = M();
        jitter_spawns(cf, m, seed, spx, spy);
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            P = Player();
            P.x = spx[k];
            P.y = spy[k];
            P.px = P.x;
            P.py = P.y;
            P.team = cf.mode == M_TEAM ? (k < 4 ? 0 : 1) : k;
            P.face = iatan2(m.height() / 2 - P.y, m.width() / 2 - P.x);
            P.hand = K();
            P.wcd = imax(0, cf.rewind_start);
            for (int i = 0; i < MAXK; ++i) {
                kn[k][i] = Knife();
                kn[k][i].st = i < K() ? KN_HAND : KN_GONE;
                kn[k][i].x = P.x;
                kn[k][i].y = P.y;
            }
        }
    }

    void snapshot() {
        if (!hist || hist->empty()) return;
        Snap& S = (*hist)[size_t(t % i64(hist->size()))];
        S.t = t;
        for (int k = 0; k < n; ++k) {
            S.p[k] = p[k];
            for (int i = 0; i < MAXK; ++i) S.kn[k][i] = kn[k][i];
            S.vis[k] = vis_mask(k);
        }
    }

    GameInfo info_for(int seat, i64 step_ms, i64 first_ms) const {
        GameInfo gi;
        gi.cfg = cf;
        gi.map = map;
        gi.n = n;
        gi.seat = seat;
        for (int k = 0; k < MAXP; ++k) {
            gi.team[k] = k < n ? p[k].team : -1;
            gi.spx[k] = spx[k];
            gi.spy[k] = spy[k];
        }
        gi.step_ms = step_ms;
        gi.first_ms = first_ms;
        return gi;
    }

    void ev(i64 type, i64 a, i64 b = 0, i64 c = 0, i64 dd = 0) {
        if (record) events.push_back(Event{t, type, a, b, c, dd});
    }

    bool mates(int a, int b) const { return p[a].team == p[b].team; }
    bool in_grass(int k) const {
        const Player& P = p[k];
        return P.alive && cell_of_point(cf, M(), P.x, P.y, t) == C_GRASS;
    }
    // 无敌：回位过程中，或者落地后的保护时间里。不会被刀命中、不会被踢。
    // 过载刚开始的 AMP_SAFE 步也无敌（amp 从 AMP_DUR 往下数）
    bool overload_safe(const Player& P) const { return cf.amp_safe > 0 && P.amp > cf.amp_dur - cf.amp_safe; }
    bool invuln(int k) const { return p[k].st == S_REWIND || p[k].safe > 0 || overload_safe(p[k]); }
    bool any_knife_flying(int k) const {
        for (int i = 0; i < K(); ++i)
            if (knife_flying(kn[k][i].st) || kn[k][i].prime > 0) return true;
        return false;
    }
    // viewer 看不看得见 k（当前这一刻）
    // 视线上有什么挡着：两人圆心连一条线，每隔约 0.1 米取一个点（不含两端），看它落在哪种格子上。
    // 返回的第 0 位 = 有障碍物；第 1 位 = 有线缆丛，而且那一点离 viewer 超过 SEE_R（近处的线缆丛看得穿）。
    // 取点总是从座位号小的人往座位号大的人数，所以"有没有障碍物"对两个人是同一个答案。
    // 视线用的地形：和 cell_of_point 一样（压在两种格子的分界线上算地面），但已经被打碎的障碍物算平地
    int sight_cell(const Map& m, i64 x, i64 y) const {
        int gx[4], gy[4];
        const int kk = point_cells(x, y, gx, gy);
        int c0 = -1;
        for (int i = 0; i < kk; ++i) {
            int c = cell_at_step(cf, m, gx[i], gy[i], t);
            if (c == C_WALL) {
                const int ob = m.object(gx[i], gy[i]);
                if (ob >= 0 && ob < MAXOBJ && whp[ob] <= 0) c = C_FLOOR;
            }
            if (i == 0) c0 = c;
            else if (c != c0) return C_FLOOR;
        }
        return c0;
    }
    int sight_block(int viewer, int k) const {
        const Map& m = M();
        const int a = viewer < k ? viewer : k, b = viewer < k ? k : viewer;
        const i64 x0 = p[a].x, y0 = p[a].y, dx = p[b].x - x0, dy = p[b].y - y0;
        const i64 N = ilen(dx, dy) / 100 + 1;
        int r = 0;
        for (i64 i = 1; i < N && r != 3; ++i) {
            const i64 x = x0 + dx * i / N, y = y0 + dy * i / N;
            const int c = sight_cell(m, x, y);
            if (c == C_WALL) r |= 1;
            else if (c == C_GRASS && !(r & 2)) {
                const i64 ex = x - p[viewer].x, ey = y - p[viewer].y;
                if (ex * ex + ey * ey > cf.see_r * cf.see_r) r |= 2;
            }
        }
        return r;
    }
    bool can_see(int viewer, int k) const {
        if (viewer == k || mates(viewer, k)) return true;
        const Player& P = p[k];
        if (!P.alive) return true;
        if (cf.amp_vision && p[viewer].alive && p[viewer].amp > 0) return true;   // 过载中：单向全图视野
        const int blk = (cf.los_wall || cf.los_grass) ? sight_block(viewer, k) : 0;
        if (cf.los_wall && (blk & 1)) return false;                // 障碍物挡着：怎样都看不见
        if (P.expose > 0 || any_knife_flying(k) || P.st == S_REWIND) return true;  // 刚出过手、自己的刀在天上、正在回位：一直暴露
        if (cf.los_grass && (blk & 2)) return false;               // 隔着线缆丛
        if (!in_grass(k)) return true;
        const i64 dx = P.x - p[viewer].x, dy = P.y - p[viewer].y;
        return dx * dx + dy * dy <= cf.see_r * cf.see_r;
    }
    i64 vis_mask(int k) const {
        i64 m = 0;
        for (int v = 0; v < n; ++v)
            if (can_see(v, k)) m |= 1LL << v;
        return m;
    }

    // seat 号程序这一步收到的观察：自己和自己的刀是当前的；别人和别人的刀是 DELAY 步以前的样子，
    // 看不看得见也按那一刻算；队友的消息是当前的。路线（hx, hy）不在观察里。
    Obs observe(int seat) const {
        Obs o;
        o.t = t;
        o.n = n;
        o.seat = seat;
        const Snap* S = nullptr;
        if (hist && !hist->empty() && cf.delay > 0) {
            const i64 tt = imax(0, t - cf.delay);
            const Snap& C = (*hist)[size_t(tt % i64(hist->size()))];
            if (C.t == tt) S = &C;
        }
        for (int k = 0; k < n; ++k) {
            const bool old = S && k != seat;
            const Player& P = old ? S->p[k] : p[k];
            Player& Q = o.p[k];
            Q = Player();
            Q.alive = P.alive;
            Q.kills = P.kills;
            Q.team = P.team;
            const bool see = old ? ((S->vis[k] >> seat) & 1) != 0 : can_see(seat, k);
            Q.vis = see ? 1 : 0;
            if (see) {
                Q.x = P.x; Q.y = P.y; Q.vx = P.vx; Q.vy = P.vy; Q.face = P.face; Q.st = P.st; Q.timer = P.timer;
                Q.ax = P.ax; Q.ay = P.ay; Q.cd = P.cd; Q.tcd = P.tcd; Q.rcd = P.rcd; Q.wcd = P.wcd; Q.hand = P.hand;
                Q.rw_on = P.rw_on; Q.rwx = P.rwx; Q.rwy = P.rwy; Q.rw_left = P.rw_left; Q.safe = P.safe; Q.expose = P.expose;
                // REWIND_BACK：别人"N 步前的位置"（影子）只有当时就看得见他的人才知道；不知道 = 0, 0。正在回位的人，落点看得见
                if (cf.rewind_back > 0 && k != seat && !mates(seat, k) && !P.rw_on && !(P.hn > 0 && ((P.hv[0] >> seat) & 1))) Q.rwx = Q.rwy = 0;
                Q.amp = P.amp;
                Q.hold = P.hold;
            } else {
                Q.st = S_FREE;
                // 落点对所有人公开：人藏在线缆丛里看不见，落点和回位倒计时照样看得见
                if (cf.rewind_back <= 0) { Q.rw_on = P.rw_on; Q.rwx = P.rwx; Q.rwy = P.rwy; Q.rw_left = P.rw_left; }   // REWIND_BACK 下看不见的人什么都不公开
            }
            Q.msg = (mates(seat, k) || k == seat) ? p[k].msg : 0;
            for (int i = 0; i < MAXK; ++i) {
                const Knife& D = old ? S->kn[k][i] : kn[k][i];
                Knife& E = o.kn[k][i];
                E = Knife();
                E.st = D.st;
                if (D.st == KN_HAND && !see) {
                    E.x = E.y = 0;
                } else {
                    E.x = D.x; E.y = D.y; E.vx = D.vx; E.vy = D.vy; E.left = D.left; E.prime = D.prime; E.age = D.age;
                }
            }
        }
        o.nobj = nobj();
        for (int i = 0; i < o.nobj; ++i) o.whp[i] = whp[i];
        o.amp_on = amp_on;
        o.amp_next = amp_next;
        return o;
    }

    int alive_count() const {
        int c = 0;
        for (int k = 0; k < n; ++k) c += p[k].alive ? 1 : 0;
        return c;
    }

    // 程序被结束：之后无新输入，保留既有冲刺 / 回位，取消未出手的动作
    void retire(int k) {
        Player& P = p[k];
        P.retired = 1;
        if (P.st == S_THROW || P.st == S_KICK) {
            P.st = S_FREE; P.timer = 0; P.ax = P.ay = 0;
        }
        if (P.st != S_DASH && P.st != S_STUN && P.st != S_REWIND) P.vx = P.vy = 0;
    }

    bool dash_moving(const Player& P) const {
        return P.st == S_DASH && P.timer > cf.dash_post && P.timer <= cf.dash_t + cf.dash_post;
    }

    static i64 icos_face(i64 a) { return isin_raw(a + 9000); }
    static i64 isin_face(i64 a) { return isin_raw(a); }
    static i64 isin_raw(i64 a) {  // sin × 1000
        a = norm_angle(a);
        const TrigTable& T = trig_table();
        i64 v;
        if (a <= 9000) v = T.s[a];
        else if (a <= 18000) v = T.s[18000 - a];
        else if (a <= 27000) v = -T.s[a - 18000];
        else v = -T.s[36000 - a];
        return rdiv(v, 1000);
    }

    // 技能（不占动作）。飞刀回溯只有自由状态下能放；自身回溯在硬直中也能放（REWIND_ANY = 1）
    void cast_skill(int k, const Action& a) {
        Player& P = p[k];
        if (a.skill == SK_NONE) return;
        if (P.st != S_FREE && !(cf.rewind_back > 0 && cf.rewind_any && a.skill == SK_REWIND)) return;
        if (a.skill == SK_RECALL) {
            if (P.rcd > 0 || a.arg < 0 || a.arg >= K()) return;
            Knife& D = kn[k][a.arg];
            if ((D.st != KN_OUT && D.st != KN_GROUND) || D.prime > 0) return;
            D.prime = cf.recall_delay + 1;  // 本步的飞刀阶段先减 1：满 RECALL_DELAY 步后起飞
            P.rcd = skill_cd(P, cf.recall_cd);
            P.expose = imax(P.expose, cf.expose);
            ++P.n_recall;
            ev(EV_PRIME, k, a.arg, D.x, D.y);
        } else if (a.skill == SK_REWIND) {
            if (cf.rewind_back > 0) {  // 原型：随时回到 REWIND_BACK 步以前。落点 = 路线记录里最早的那一点，按下这一步就开始倒放
                if (P.wcd > 0 || P.rw_on || P.hn < 1) return;
                P.rw_on = 1;
                P.rwx = P.hx[0];
                P.rwy = P.hy[0];
                P.rw_left = 0;
                ev(EV_ANCHOR, k, P.rwx, P.rwy);
                begin_rewind(k);
                return;
            }
            if (P.rw_on) {  // 已经挂着落点：满 REWIND_MIN 步后可以主动回位
                if (cf.rewind_min > 0 && cf.rewind_t - P.rw_left >= cf.rewind_min) {
                    if (cf.rewind_pre <= 0) begin_rewind(k);
                    else if (P.rw_left > cf.rewind_pre) P.rw_left = cf.rewind_pre;  // 预兆：倒计时改成 REWIND_PRE 步，到点自动开始
                }
                return;
            }
            if (P.wcd > 0) return;
            P.rw_on = 1;
            P.rwx = P.x;
            P.rwy = P.y;
            P.rw_left = cf.rewind_t;
            P.hn = 1;
            P.hx[0] = P.x;
            P.hy[0] = P.y;
            ev(EV_ANCHOR, k, P.x, P.y);
        }
    }

    void start_action(int k, const Action& a) {
        Player& P = p[k];
        // DASH_KICK=1：冲刺移动段给踢击，冲刺就此结束，从这一步起手
        if (cf.dash_kick && a.act == A_KICK && P.st == S_DASH && dash_moving(P) && P.safe == 0) {
            P.st = S_FREE;
            P.timer = 0;
            ++P.n_dash_kick;
        }
        if (a.act == A_NONE || P.st != S_FREE) return;
        if (a.act == A_DASH && P.cd > 0) return;
        if ((a.act == A_THROW || a.act == A_KICK) && P.safe > 0) return;  // 落地后的无敌时间里不能攻击
        if (a.act == A_THROW && (P.tcd > 0 || P.hand <= 0)) return;
        i64 ux = 0, uy = 0;
        if (!scale_to(a.ax, a.ay, UNIT, ux, uy)) {
            ux = icos_face(P.face);
            uy = isin_face(P.face);
        }
        P.ax = ux;
        P.ay = uy;
        P.face = iatan2(uy, ux);
        P.expose = imax(P.expose, cf.expose);
        if (a.act == A_THROW) {
            P.st = S_THROW;
            P.timer = cf.throw_pre;
            P.tcd = cf.amp_throw ? skill_cd(P, cf.throw_cd) : cf.throw_cd;
            ++P.n_throw;
            ev(EV_THROW, k, ux, uy);
        } else if (a.act == A_KICK) {
            P.st = S_KICK;
            P.timer = cf.kick_pre;
            ++P.n_kick;
            ev(EV_KICK, k, ux, uy);
        } else if (a.act == A_DASH) {
            P.st = S_DASH;
            P.timer = cf.dash_pre + cf.dash_t + cf.dash_post;
            P.cd = cf.amp_dash ? skill_cd(P, cf.dash_cd) : cf.dash_cd;
            P.dash_pit = 0;
            ++P.n_dash;
            ev(EV_DASH, k, ux, uy);
        }
    }

    // 到点：开始沿走过的路线倒放回落点。打断当前动作；被踢滑行中的也被拉回来。
    void begin_rewind(int k) {
        Player& P = p[k];
        if (P.st == S_STUN) {
            ++P.saves;
            ev(EV_SAVE, k, P.kicked_by);
        }
        if (P.hn < 1) { P.hx[0] = P.rwx; P.hy[0] = P.rwy; P.hn = 1; }
        if (P.hx[P.hn - 1] != P.x || P.hy[P.hn - 1] != P.y) {  // 路线的最后一点应当就是现在的位置（选手模拟里路线可能不全）
            if (P.hn < MAXH) { P.hx[P.hn] = P.x; P.hy[P.hn] = P.y; ++P.hn; }
        }
        P.st = S_REWIND;
        P.timer = cf.rewind_dur;
        P.vx = P.vy = 0;
        P.ax = P.ay = 0;
        P.dashing = 0;
        P.dash_pit = 0;
        P.kicked_by = -1;
        ev(EV_REWIND, k, P.x, P.y);
        if (cf.rewind_knives > 0) {  // 把刀一起带回来：不在手里的刀这一步就往回飞
            for (int i = 0; i < K(); ++i) {
                Knife& D = kn[k][i];
                if ((D.st != KN_OUT && D.st != KN_GROUND) || D.orphan) continue;
                if (D.prime == 0) ev(EV_PRIME, k, i, D.x, D.y);
                D.prime = 0;
                D.st = KN_BACK;
                D.sweep = 1;
                D.age = 0;
                D.hits = 0;
                D.left = 0;
                ev(EV_CALL, k, i, D.x, D.y);
            }
        }
    }

    void step(const Action* acts) {
        if (over) return;
        const Map& m = LM();
        const int KN = K();
        bool kick_protected[MAXP] = {};
        for (int k = 0; k < n; ++k)
            kick_protected[k] = p[k].st == S_STUN || (p[k].st == S_FREE && p[k].timer > 0);
        // 0. 记下起点
        for (int k = 0; k < n; ++k) {
            p[k].px = p[k].x;
            p[k].py = p[k].y;
        }
        // 1. 收动作：先看自身回溯是不是到点，再放技能，再开始动作
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            P.mvx = P.mvy = 0;
            if (!P.alive || P.unknown) continue;
            Action a = acts[k];
            if (P.st != S_STUN) P.kicked_by = -1;
            if (P.retired && P.st != S_DASH && P.st != S_STUN && P.st != S_REWIND) P.vx = P.vy = 0;
            if (!a.ok || P.retired || !action_in_range(a, cf)) a = Action();
            P.msg = a.msg;
            if (P.rw_on && P.rw_left <= 0 && P.st != S_REWIND) begin_rewind(k);
            if (P.st == S_REWIND) continue;
            P.mvx = a.mx;
            P.mvy = a.my;
            cast_skill(k, a);
            if (P.st == S_REWIND) continue;  // 主动回位：这一步不再开始别的动作
            start_action(k, a);
        }
        // 2. 移动
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive || P.unknown) continue;
            P.dashing = 0;
            if (P.st == S_REWIND) {
                // 沿路线倒放：第 i 步（1..DUR）走到路线上 (N-1) × (DUR - i) / DUR 的位置，最后一步正好到落点
                const i64 dur = cf.rewind_dur, i = dur - P.timer + 1, N = P.hn;
                const i64 num = (N - 1) * (dur - i);
                const i64 j = num / dur, r = num % dur;
                i64 nx = P.hx[j], ny = P.hy[j];
                if (r && j + 1 < N) {
                    nx += rdiv((P.hx[j + 1] - P.hx[j]) * r, dur);
                    ny += rdiv((P.hy[j + 1] - P.hy[j]) * r, dur);
                }
                P.vx = nx - P.x;
                P.vy = ny - P.y;
                if (P.vx || P.vy) P.face = iatan2(-P.vy, -P.vx);  // 倒着走：脸朝着来的方向
                P.x = nx;
                P.y = ny;
                continue;
            }
            if (P.st == S_DASH && dash_moving(P)) {
                i64 vx = rdiv(P.ax * cf.dash_v, UNIT), vy = rdiv(P.ay * cf.dash_v, UNIT);
                move_body(m, cf.body_r, P.x, P.y, vx, vy);
                P.dashing = P.timer > cf.dash_post + 1 ? 1 : 0;
                ++P.dash_steps;
                if (cell_of_point(cf, m, P.x, P.y, t) == C_PIT) P.dash_pit = 1;
                if (P.timer == cf.dash_post + 1) {
                    P.vx = rdiv(vx * cf.run_v, imax(1, cf.dash_v));
                    P.vy = rdiv(vy * cf.run_v, imax(1, cf.dash_v));
                    if (P.dash_pit && cell_of_point(cf, m, P.x, P.y, t) != C_PIT) ++P.gap_dash;
                    P.dash_pit = 0;
                    ev(EV_STOP, k, P.x, P.y);
                } else {
                    P.vx = vx;
                    P.vy = vy;
                }
                continue;
            }
            if (P.st == S_STUN) {
                i64 vx = P.vx, vy = P.vy;
                const i64 vx0 = vx, vy0 = vy;
                move_body(m, cf.body_r, P.x, P.y, vx, vy);
                if (cf.wall_daze > 0 && ilen(vx0 - vx, vy0 - vy) >= cf.daze_v) {
                    // 撞上障碍物：停在原地眩晕 WALL_DAZE 步（本步的计时阶段先减 1）
                    P.vx = P.vy = 0;
                    P.timer = imax(P.timer, cf.wall_daze + 1);
                    if (P.kicked_by >= 0) ++p[P.kicked_by].dazes;
                    ev(EV_DAZE, k, P.kicked_by, P.x, P.y);
                    continue;
                }
                P.vx = rdiv(vx * cf.kick_keep, 1000);
                P.vy = rdiv(vy * cf.kick_keep, 1000);
                continue;
            }
            i64 pct = 0;
            const i64 run_v = boosted(P) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;  // 增幅：跑得快
            if (P.st == S_FREE) pct = 100;
            else if (P.st == S_THROW || P.st == S_THROWN) pct = cf.throw_move;
            i64 tvx = 0, tvy = 0;
            if (pct > 0 && (P.mvx || P.mvy)) {
                i64 L = ilen(P.mvx, P.mvy);
                const i64 sp = rdiv(run_v * pct * imin(L, 1000), 100 * 1000);
                scale_to(P.mvx, P.mvy, sp, tvx, tvy);
            }
            i64 dvx = tvx - P.vx, dvy = tvy - P.vy;
            cap_len(dvx, dvy, boosted(P) ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc);
            i64 vx = P.vx + dvx, vy = P.vy + dvy;
            move_body(m, cf.body_r, P.x, P.y, vx, vy);
            P.vx = vx;
            P.vy = vy;
            if (P.st == S_FREE && (P.vx || P.vy) && ilen(P.vx, P.vy) >= 20) P.face = iatan2(P.vy, P.vx);
        }
        // 3. 互相推开（地上的活人；冲刺移动中、回位中的不参与）
        {
            i64 sx[MAXP] = {}, sy[MAXP] = {};
            bool moved = false;
            const i64 D2 = 2 * cf.body_r;
            for (int a = 0; a < n; ++a) {
                if (!p[a].alive || p[a].unknown || p[a].dashing || p[a].st == S_REWIND) continue;
                for (int b = a + 1; b < n; ++b) {
                    if (!p[b].alive || p[b].unknown || p[b].dashing || p[b].st == S_REWIND) continue;
                    i64 dx = p[b].x - p[a].x, dy = p[b].y - p[a].y;
                    const i64 dd = dx * dx + dy * dy;
                    if (dd >= D2 * D2) continue;
                    if (dd == 0) {
                        dx = p[b].px - p[a].px; dy = p[b].py - p[a].py;
                        if (!dx && !dy) { dx = spx[b] - spx[a]; dy = spy[b] - spy[a]; }
                    }
                    const i64 dl = ilen(dx, dy);
                    if (!dl) continue;
                    const i64 half = (D2 - isqrt(dd) + 1) / 2;
                    const i64 ux = rdiv(dx * half, dl), uy = rdiv(dy * half, dl);
                    sx[a] -= ux; sy[a] -= uy;
                    sx[b] += ux; sy[b] += uy;
                    moved = true;
                }
            }
            if (moved)
                for (int k = 0; k < n; ++k) {
                    if (!sx[k] && !sy[k]) continue;
                    const i64 oldx = p[k].x, oldy = p[k].y;
                    i64 vx = sx[k], vy = sy[k];
                    move_body(m, cf.body_r, p[k].x, p[k].y, vx, vy);
                    if (circle_hits_wall(m, cf.body_r, p[k].x, p[k].y)) {
                        p[k].x = oldx; p[k].y = oldy;
                    }
                }
        }
        // 记路线：挂着落点、还没开始回位的人，这一步结束时的位置
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (cf.rewind_back > 0) {
                // 原型：每个人一直记着最近 REWIND_BACK 步走过的位置（含这一步，共 REWIND_BACK + 1 个点）；
                // rwx / rwy 一直是其中最早的那一点，也就是"现在按下会回到哪"
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                if (P.hn == 0) { P.hx[0] = P.px; P.hy[0] = P.py; P.hv[0] = -2; P.hn = 1; }   // -2 = 等下面一起填
                if (P.hn > cf.rewind_back) {
                    for (i64 i = 1; i < P.hn; ++i) { P.hx[i - 1] = P.hx[i]; P.hy[i - 1] = P.hy[i]; P.hv[i - 1] = P.hv[i]; }
                    --P.hn;
                }
                P.hx[P.hn] = P.x; P.hy[P.hn] = P.y; P.hv[P.hn] = -2; ++P.hn;
                P.rwx = P.hx[0];
                P.rwy = P.hy[0];
                continue;
            }
            if (!P.alive || P.unknown || !P.rw_on || P.st == S_REWIND) continue;
            if (P.hn < MAXH) { P.hx[P.hn] = P.x; P.hy[P.hn] = P.y; ++P.hn; }
        }
        // 所有人都走完了再算"这一刻谁看得见谁"（开局的出生点人人都知道）。只有裁判需要（它有历史快照 hist）；
        // 选手程序自己建的模拟不发观察，跳过这一步——四人局里每步要连 12 条视线，很费时间
        if (cf.rewind_back > 0 && hist)
            for (int k = 0; k < n; ++k) {
                Player& P = p[k];
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                const i64 mask = vis_mask(k);
                for (i64 i = 0; i < P.hn; ++i)
                    if (P.hv[i] == -2) P.hv[i] = (t == 0 && i == 0) ? -1 : mask;
            }
        // 在手里的刀跟着主人
        for (int k = 0; k < n; ++k)
            for (int i = 0; i < KN; ++i)
                if (kn[k][i].st == KN_HAND) {
                    kn[k][i].x = p[k].x;
                    kn[k][i].y = p[k].y;
                    kn[k][i].vx = p[k].x - p[k].px;
                    kn[k][i].vy = p[k].y - p[k].py;
                }
        // 4. 计时器
        bool dies[MAXP] = {};
        i64 dcause[MAXP] = {}, dkiller[MAXP];
        for (int k = 0; k < MAXP; ++k) dkiller[k] = -1;
        i64 dhow[MAXP] = {};
        auto how_bonus = [&](i64 how) -> i64 {
            const i64 b[6] = {0, cf.score_recall, cf.score_sweep, cf.score_pit, cf.score_kick, cf.score_kickback};
            return b[iclamp(how, 0, 5)];
        };
        auto kill = [&](int victim, i64 cause, i64 killer, i64 how = 0) {
            // 同一步被几种方式打中：飞刀 > 落坑；同种按凶手号小的。how = 手法（计分用，跟着最后认定的凶手走）
            if (!dies[victim]) {
                dies[victim] = true;
                dcause[victim] = cause;
                dkiller[victim] = killer;
                dhow[victim] = how;
                return;
            }
            auto rank = [](i64 c) { return c == K_KNIFE ? 0 : 1; };
            if (rank(cause) < rank(dcause[victim]) || (rank(cause) == rank(dcause[victim]) && killer >= 0 && (dkiller[victim] < 0 || killer < dkiller[victim]))) {
                dcause[victim] = cause;
                dkiller[victim] = killer;
                dhow[victim] = how;
            } else if (cause == dcause[victim] && killer == dkiller[victim] && how_bonus(how) > how_bonus(dhow[victim])) {
                dhow[victim] = how;   // 同一个人这一步的另一把刀也打中了：取加成高的那种手法（和刀的编号无关）
            }
        };
        i64 kick_vx[MAXP] = {}, kick_vy[MAXP] = {}, kick_by[MAXP];
        for (int k = 0; k < MAXP; ++k) kick_by[k] = -1;
        int dret[MAXP] = {};
        bool fire[MAXP] = {}, fresh[MAXP][MAXK] = {};
        // 两轮：先处理出刀、落地等，再处理踢的判定（和座位号无关）
        for (int pass = 0; pass < 2; ++pass)
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (pass == 0) {
                if (!P.alive || P.unknown || P.st == S_FREE) continue;
                if (--P.timer > 0) continue;
                if (P.st == S_KICK) {
                    fire[k] = true;
                    continue;
                }
            } else if (!fire[k]) {
                continue;
            }
            switch (P.st) {
                case S_REWIND: {
                    // 落地：回到自由状态，开始无敌保护和冷却（都 +1：本步末先减一次）
                    P.x = P.rwx;
                    P.y = P.rwy;
                    P.rw_on = 0;
                    P.rw_left = 0;
                    P.hn = 0;
                    P.safe = cf.rewind_safe + 1;
                    P.wcd = skill_cd(P, cf.rewind_cd) + 1;
                    if (cf.rewind_uses > 0 && P.n_rewind + 1 >= cf.rewind_uses) P.wcd = REWIND_SPENT;   // 次数用完：这一局再也好不了
                    P.vx = P.vy = 0;
                    ++P.n_rewind;
                    ev(EV_LAND, k, P.x, P.y);
                    set_state(P, S_FREE, 0);
                    break;
                }
                case S_THROW: {
                    int slot = -1;
                    for (int i = 0; i < KN; ++i)
                        if (kn[k][i].st == KN_HAND) { slot = i; break; }
                    if (slot < 0 || circle_hits_wall(m, cf.body_r, P.x, P.y)) {
                        set_state(P, S_FREE, 0);
                        break;
                    }
                    Knife& D = kn[k][slot];
                    D.st = KN_OUT;
                    D.x = P.x;
                    D.y = P.y;
                    D.vx = P.ax;
                    D.vy = P.ay;
                    D.left = cf.range;
                    D.age = 0;
                    D.hits = 0;
                    D.prime = 0;
                    ev(EV_RELEASE, k, slot, D.x, D.y);
                    fresh[k][slot] = true;  // 出刀的这一步刀不动
                    set_state(P, S_THROWN, cf.throw_post);
                    break;
                }
                case S_KICK: {
                    int nh = 0;
                    for (int q = 0; q < n; ++q) {
                        if (q == k || !p[q].alive || p[q].unknown) continue;
                        if (kick_protected[q] || invuln(q)) continue;
                        const i64 dx = p[q].x - P.x, dy = p[q].y - P.y;
                        const i64 dd = dx * dx + dy * dy;
                        if (dd > cf.kick_reach * cf.kick_reach) continue;
                        const i64 dl = isqrt(dd);
                        if (dl > cf.body_r) {  // 贴身（中心距 ≤ 半径）不看角度
                            if ((dx * P.ax + dy * P.ay) * 1000 < cf.kick_cos * dl * UNIT) continue;
                        }
                        if (wall_between(m, P.x, P.y, p[q].x, p[q].y)) continue;
                        ++nh;
                        i64 ux, uy;
                        if (!scale_to(dx, dy, cf.kick_v, ux, uy)) scale_to(P.ax, P.ay, cf.kick_v, ux, uy);
                        kick_vx[q] += ux;
                        kick_vy[q] += uy;
                        if (kick_by[q] < 0) kick_by[q] = k;
                        ++P.kick_hits;
                        ev(EV_KICKHIT, k, q);
                    }
                    ev(EV_SWING, k, nh);
                    set_state(P, S_KICKED, cf.kick_post);
                    break;
                }
                case S_STUN:
                    set_state(P, S_FREE, 2);  // 本步末减为 1：下一步可行动且整步免踢
                    break;
                default:
                    set_state(P, S_FREE, 0);
                    break;
            }
        }
        // 5. 飞刀。先倒计时、起飞，算每把刀这一步从哪飞到哪（含撞墙截断），再判刀撞刀，最后判命中、落地、接住。
        struct KMove { bool on = false; i64 x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool wall = false, reach = false, clash = false; i64 cn = 0, cd = 1;
                       int nw = 0, wobj[4] = {}; };
        i64 wdmg[MAXOBJ] = {}, wby[MAXOBJ], wx[MAXOBJ] = {}, wy[MAXOBJ] = {};
        for (int i = 0; i < MAXOBJ; ++i) wby[i] = -1;
        KMove mv[MAXP][MAXK];
        for (int k = 0; k < n; ++k) {
            const Player& O = p[k];
            for (int i = 0; i < K(); ++i) {
                Knife& D = kn[k][i];
                if (D.prime > 0) {
                    --D.prime;
                    if (D.prime == 0 && (D.st == KN_OUT || D.st == KN_GROUND) && O.alive && !D.orphan) {
                        D.st = KN_BACK;  // 起飞：这一步就开始往回飞
                        D.sweep = 0;
                        D.age = 0;
                        D.hits = 0;
                        D.left = 0;
                        ev(EV_CALL, k, i, D.x, D.y);
                    }
                }
                if (!knife_flying(D.st) || fresh[k][i]) continue;
                if (D.st == KN_BACK && O.unknown) continue;  // 选手的模拟里：主人位置未知，飞回的刀先停着
                KMove& Q = mv[k][i];
                Q.on = true;
                const i64 x0 = D.x, y0 = D.y;
                i64 x1, y1;
                ++D.age;
                if (D.st == KN_OUT) {
                    const i64 m1 = imin(cf.knife_v, D.left);
                    x1 = x0 + rdiv(D.vx * m1, UNIT);
                    y1 = y0 + rdiv(D.vy * m1, UNIT);
                    D.left -= m1;
                } else {
                    // 飞回：朝主人现在的位置（主人这一步移动之后的位置）
                    const i64 gx = O.x - x0, gy = O.y - y0;
                    const i64 gl = ilen(gx, gy);
                    const i64 rv = (O.st == S_REWIND && cf.rewind_kv > cf.recall_v) ? cf.rewind_kv : cf.recall_v;
                    if (gl <= rv) {
                        x1 = O.x;
                        y1 = O.y;
                        Q.reach = true;
                    } else {
                        x1 = x0 + rdiv(gx * rv, gl);
                        y1 = y0 + rdiv(gy * rv, gl);
                    }
                }
                i64 hx, hy;
                Q.wall = seg_wall(m, x0, y0, x1, y1, hx, hy);
                if (Q.wall) {
                    x1 = hx;
                    y1 = hy;
                    Q.reach = false;
                    Q.nw = objects_at(m, hx, hy, Q.wobj, 4);
                }
                Q.x0 = x0; Q.y0 = y0; Q.x1 = x1; Q.y1 = y1;
            }
        }
        // 5b. 刀撞刀（CLASH=1）：两把这一步在飞的刀（主人不同），这一步开始时相距 > 2 × KNIFE_R、按相对运动最近时 ≤ 2 × KNIFE_R 就相撞，
        //     各自停在"两者最接近的那一刻"的位置、落地。一把刀和几把相撞时取最早的那一刻。出刀那一步（刀不动）的不算。
        if (cf.clash) {
            const i64 R = 2 * cf.knife_r;
            for (int a = 0; a < n * MAXK; ++a) {
                KMove& A = mv[a / MAXK][a % MAXK];
                if (!A.on) continue;
                for (int b = a + 1; b < n * MAXK; ++b) {
                    if (b / MAXK == a / MAXK) continue;
                    KMove& B = mv[b / MAXK][b % MAXK];
                    if (!B.on) continue;
                    const i64 ax = A.x0 - B.x0, ay = A.y0 - B.y0;
                    const i64 bx = A.x1 - B.x1, by = A.y1 - B.y1;
                    if (ax * ax + ay * ay <= R * R) continue;
                    if (!seg_near_origin(ax, ay, bx, by, R)) continue;
                    const i64 ddx = bx - ax, ddy = by - ay;
                    const i64 dd = ddx * ddx + ddy * ddy;
                    i64 sn = 0, sd = 1;
                    if (dd > 0) {
                        sn = iclamp(-(ax * ddx + ay * ddy), 0, dd);
                        sd = dd;
                    }
                    for (KMove* Q : {&A, &B}) {
                        if (!Q->clash || sn * Q->cd < Q->cn * sd) {
                            Q->clash = true;
                            Q->cn = sn;
                            Q->cd = sd;
                        }
                    }
                }
            }
            for (int k = 0; k < n; ++k)
                for (int i = 0; i < K(); ++i) {
                    KMove& Q = mv[k][i];
                    if (!Q.clash) continue;
                    Q.x1 = Q.x0 + rdiv((Q.x1 - Q.x0) * Q.cn, Q.cd);
                    Q.y1 = Q.y0 + rdiv((Q.y1 - Q.y0) * Q.cn, Q.cd);
                    Q.wall = false;
                    Q.reach = false;
                }
        }
        for (int k = 0; k < n; ++k)
            for (int i = 0; i < K(); ++i) {
                if (!mv[k][i].on) continue;
                Knife& D = kn[k][i];
                Player& O = p[k];
                const KMove& Q5 = mv[k][i];
                const i64 x0 = Q5.x0, y0 = Q5.y0, x1 = Q5.x1, y1 = Q5.y1;
                // 命中：按相对运动扫掠（刀这一步 x0→x1，人这一步 px→x）。无敌的人不会被命中。
                const i64 R = cf.body_r + cf.knife_r;
                for (int q = 0; q < n; ++q) {
                    if (q == k || !p[q].alive || p[q].unknown) continue;
                    const Player& Q = p[q];
                    if (!seg_near_origin(x0 - Q.px, y0 - Q.py, x1 - Q.x, y1 - Q.y, R)) continue;
                    if (invuln(q)) {
                        ++p[q].dodges;
                        continue;
                    }
                    {   // 手法：直线刀 0、飞刀回溯 1、回位带刀 2；对手还在被自己踢中的硬直里 → 踢中后补刀 4 / 踢到回溯刀上 5
                        i64 how = D.st == KN_BACK ? (D.sweep ? 2 : 1) : 0;
                        if (p[q].st == S_STUN && p[q].kicked_by == k) {
                            const i64 hk = how == 0 ? 4 : 5;
                            if (how_bonus(hk) >= how_bonus(how)) how = hk;   // "只取最高的一项"：改了分值以后也成立
                        }
                        kill(q, K_KNIFE, k, how);
                    }
                    if (D.st == KN_BACK) dret[q] = 1;
                    ++D.hits;
                    ev(EV_HIT, k, q, i, D.st);
                }
                if (D.st == KN_BACK) {
                    D.vx = x1 - x0;
                    D.vy = y1 - y0;
                }
                D.x = x1;
                D.y = y1;
                if (Q5.wall || Q5.clash) {
                    D.st = D.orphan ? KN_GONE : KN_GROUND;
                    D.left = 0;
                    D.age = 0;
                    D.vx = D.vy = 0;
                    if (Q5.clash) {
                        ++O.n_clash;
                        ev(EV_CLASH, k, i, D.x, D.y);
                    } else {
                        ev(EV_DROP, k, i, D.x, D.y);
                        for (int w = 0; w < Q5.nw; ++w) {  // 撞上障碍物：记一点伤害（这一步的伤害一起结算）
                            const int id = Q5.wobj[w];
                            if (id < 0 || id >= MAXOBJ || whp[id] <= 0) continue;
                            ++wdmg[id];
                            if (wby[id] < 0) { wby[id] = k; wx[id] = D.x; wy[id] = D.y; }
                            ++O.wall_hits;
                        }
                    }
                    continue;
                }
                if (D.st == KN_OUT) {
                    if (D.left <= 0) {
                        D.st = D.orphan ? KN_GONE : KN_GROUND;
                        D.left = 0;
                        D.age = 0;
                        D.vx = D.vy = 0;
                        ev(EV_GROUND, k, i, D.x, D.y);
                    }
                    continue;
                }
                // 飞回：接住
                bool caught = Q5.reach;
                if (!caught && O.alive) caught = seg_near_origin(x0 - O.px, y0 - O.py, x1 - O.x, y1 - O.y, cf.catch_r);
                if (caught) {
                    D.st = KN_HAND;
                    D.x = O.x;
                    D.y = O.y;
                    D.vx = D.vy = 0;
                    D.age = 0;
                    ++O.n_catch;
                    ev(EV_CATCH, k, i, D.hits);
                }
            }
        // 5c. 障碍物掉耐久；掉到 0 整个碎掉（下一步起那些格子是平地）
        for (int id = 0; id < nobj(); ++id) {
            if (wdmg[id] <= 0 || whp[id] <= 0 || cf.wall_hp <= 0) continue;
            whp[id] = imax(0, whp[id] - wdmg[id]);
            if (whp[id] == 0) {
                ++wver;
                if (wby[id] >= 0) ++p[wby[id]].wall_breaks;
                ev(EV_SMASH, id, wby[id], wx[id], wy[id]);
            } else {
                ev(EV_CHIP, id, whp[id], wx[id], wy[id]);
            }
        }
        // 6. 被踢：打断当前动作，开始滑行
        for (int q = 0; q < n; ++q) {
            if (kick_by[q] < 0 || !p[q].alive) continue;
            Player& Q = p[q];
            Q.st = S_STUN;
            Q.dashing = 0;
            Q.dash_pit = 0;
            Q.timer = cf.kick_stun;
            Q.vx = kick_vx[q];
            Q.vy = kick_vy[q];
            cap_len(Q.vx, Q.vy, cf.kick_v);
            Q.ax = Q.ay = 0;
            Q.kicked_by = kick_by[q];
            Q.kick_t = t;
            Q.expose = imax(Q.expose, cf.expose);
        }
        // 7. 落坑（冲刺移动中、被踢硬直中、回位中的不判；被踢的只在硬直最后一步判，记给踢的人；
        //    回位落地的那一步照常判：落点已经塌了就掉下去）
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive || P.unknown || P.dashing || P.st == S_STUN || P.st == S_REWIND) continue;
            if (cell_of_point(cf, m, P.x, P.y, t) == C_PIT) {
                const i64 who = P.kicked_by;
                kill(k, K_FALL, who, 3);
                ev(EV_FALL, k, who, P.x, P.y);
            }
        }
        // 8. 出局一起生效
        for (int k = 0; k < n; ++k) {
            if (!dies[k]) continue;
            Player& P = p[k];
            P.alive = 0;
            P.st = S_DEAD;
            P.timer = 0;
            P.vx = P.vy = 0;
            P.ax = P.ay = 0;
            P.cd = P.tcd = P.rcd = P.wcd = 0;
            P.rw_on = 0;
            P.rw_left = 0;
            P.safe = 0;
            P.amp = 0;
            P.hold = 0;
            P.hn = 0;
            P.dead_t = t;
            P.cause = dcause[k];
            P.killer = dkiller[k];
            for (int i = 0; i < KN; ++i) {  // 主人出局：飞出去的刀飞完这一程再消失，其余的立刻消失
                Knife& D = kn[k][i];
                D.prime = 0;
                if (D.st == KN_OUT) {
                    D.orphan = 1;
                } else if (D.st != KN_GONE) {
                    if (D.st != KN_HAND) ev(EV_LOST, k, i, D.x, D.y);
                    D.st = KN_GONE;
                    D.vx = D.vy = 0;
                }
            }
            const i64 kr = dkiller[k];
            if (kr >= 0 && kr != k) {
                ++p[kr].kills;
                if (mates(int(kr), k)) ++p[kr].k_team;
                else {
                    const i64 hw = iclamp(dhow[k], 0, 5);
                    const i64 bonus[6] = {0, cf.score_recall, cf.score_sweep, cf.score_pit, cf.score_kick, cf.score_kickback};
                    const i64 pts = cf.score_kill + bonus[hw];
                    p[kr].score += pts;
                    ++p[kr].how[hw];
                    ev(EV_SCORE, kr, pts, hw, k);
                }
                if (dcause[k] == K_KNIFE) {
                    ++p[kr].k_knife;
                    if (dret[k]) ++p[kr].ret_kills;
                } else {
                    ++p[kr].k_fall;
                }
            }
            ev(EV_DEATH, k, dcause[k], dkiller[k]);
        }
        for (int k = 0; k < n; ++k) {
            i64 h = 0;
            for (int i = 0; i < K(); ++i) {
                if (!knife_flying(kn[k][i].st)) kn[k][i].age = 0;
                if (kn[k][i].st == KN_HAND) ++h;
            }
            p[k].hand = p[k].alive ? h : 0;
        }
        // 统计
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive) continue;
            if (in_grass(k)) ++P.grass_steps;
            if (P.hand == 0) ++P.empty_steps;
        }
        // 9. 计时、塌陷、判定结束
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (P.st == S_FREE && P.timer > 0) --P.timer;
            if (P.expose > 0) --P.expose;
            if (P.cd > 0) --P.cd;
            if (P.tcd > 0) --P.tcd;
            if (P.rcd > 0) --P.rcd;
            if (P.wcd > 0 && P.wcd < REWIND_SPENT) --P.wcd;
            if (P.safe > 0) --P.safe;
            if (P.amp > 0) --P.amp;
            if (P.rw_on && P.st != S_REWIND && P.rw_left > 0) --P.rw_left;
        }
        for (int r = 0; r < M().nwave; ++r) {
            const i64 f = wave_fall_step(cf, r);
            if (f == t + 1) ev(EV_COLLAPSE, r);
            if (f - cf.col_warn == t + 1) ev(EV_WARN, r);
        }
        // 增幅装置：独自在 AMP_R 以内连续站满 AMP_HOLD 步的人拿走。范围里有两个人以上就都不计时（也不清零）；
        // 走出范围清零；被踢硬直中不计时；回位中的人不算在范围里。
        if (amp_on) {
            int who = -1, inside = 0;
            bool in[MAXP] = {};
            for (int k = 0; k < n; ++k) {
                const Player& P = p[k];
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                const i64 dx = P.x - amp_x(), dy = P.y - amp_y();
                if (dx * dx + dy * dy > cf.amp_r * cf.amp_r) continue;
                in[k] = true;
                ++inside;
                who = k;
            }
            for (int k = 0; k < n; ++k)
                if (!in[k]) p[k].hold = 0;
            if (inside == 1) {
                Player& P = p[who];
                if (P.st != S_STUN) ++P.hold;
                if (P.hold >= cf.amp_hold) {
                    P.hold = 0;
                    P.amp = cf.amp_dur;
                    P.rcd = (P.rcd * cf.amp_cd + 99) / 100;
                    if (P.wcd < REWIND_SPENT) P.wcd = (P.wcd * cf.amp_cd + 99) / 100;
                    if (cf.amp_dash) P.cd = (P.cd * cf.amp_cd + 99) / 100;
                    if (cf.amp_throw) P.tcd = (P.tcd * cf.amp_cd + 99) / 100;
                    ++P.amps;
                    amp_on = 0;
                    amp_next = t + 1 + cf.amp_dur + cf.amp_respawn;
                    ev(EV_AMP, who, amp_x(), amp_y());
                }
            }
        } else {
            for (int k = 0; k < n; ++k) p[k].hold = 0;
            if (amp_next >= 0 && t + 1 >= amp_next) {
                amp_on = 1;
                amp_next = -1;
                ev(EV_AMPUP, amp_x(), amp_y());
            }
        }
        ++t;
        check_over();
        snapshot();
    }

    static void set_state(Player& P, i64 st, i64 timer) {
        if (timer <= 0) {
            P.st = S_FREE;
            P.timer = 0;
            P.ax = P.ay = 0;
            return;
        }
        P.st = st;
        P.timer = timer;
    }

    void check_over() {
        if (cf.mode == M_TEAM) {
            int alive_t[2] = {0, 0};
            for (int k = 0; k < n; ++k)
                if (p[k].alive) ++alive_t[p[k].team & 1];
            if (alive_t[0] == 0 || alive_t[1] == 0) {
                over = true;
                winner = alive_t[0] ? 0 : alive_t[1] ? 1 : -1;
            } else if (t >= cf.steps) {
                over = true;
                winner = alive_t[0] > alive_t[1] ? 0 : alive_t[1] > alive_t[0] ? 1 : -1;
            }
        } else {
            const int a = alive_count();
            if (a <= 1 || t >= cf.steps) {
                over = true;
                winner = -1;
                if (a == 1)
                    for (int k = 0; k < n; ++k)
                        if (p[k].alive) winner = k;
            }
        }
        if (over && record) events.push_back(Event{t - 1, EV_END, winner, 0, 0, 0});
    }

    // 名次：按出局先后，活到最后的并列第一；同一步出局的并列。rank[k] = 名次（1 起）
    void ranks(int* rank) const {
        for (int k = 0; k < n; ++k) {
            int better = 0;
            const i64 mk = p[k].alive ? (1LL << 40) : p[k].dead_t;
            for (int q = 0; q < n; ++q) {
                const i64 mq = p[q].alive ? (1LL << 40) : p[q].dead_t;
                if (mq > mk) ++better;
            }
            rank[k] = better + 1;
        }
    }

    // 对局结束后每人的名次分（击杀分在 p[k].score 里，总分 = 两者相加）。
    // 一对一：独自活到最后 SCORE_WIN。四人局：按名次 SCORE_R1 / R2 / R3 / 0，同一步出局的并列，各拿所占几档的平均数（向下取整）。
    // 打满时限（结束时还有两人以上活着）：所有人的名次分都只拿 SCORE_TIME%（默认 0），包括已经出局的——
    // 只折算活着的人的话，最后一步自己跳坑反而能多拿分。4v4 不算名次分。
    void rank_scores(i64* out) const {
        int rank[MAXP];
        ranks(rank);
        const bool timeup = alive_count() > 1;
        const i64 slot[MAXP] = {cf.score_r1, cf.score_r2, cf.score_r3};
        for (int k = 0; k < n; ++k) {
            out[k] = 0;
            if (cf.mode == M_TEAM) continue;
            i64 v = 0;
            if (n == 2) {
                v = (p[k].alive && alive_count() == 1) ? cf.score_win : 0;
            } else {
                int tie = 0;
                i64 sum = 0;
                for (int q = 0; q < n; ++q)
                    if (rank[q] == rank[k]) { sum += slot[imin(rank[k] - 1 + tie, MAXP - 1)]; ++tie; }
                v = tie ? sum / tie : 0;
            }
            if (timeup) v = v * cf.score_time / 100;
            if (!p[k].alive && p[k].cause == K_FALL && p[k].killer < 0) v = v * cf.score_self / 100;   // 自己掉下去的
            out[k] = v;
        }
    }

    std::string digest() const {
        u64 h = 1469598103934665603ULL;
        auto mix = [&](i64 v) {
            h ^= u64(v);
            h *= 1099511628211ULL;
        };
        mix(t);
        for (int k = 0; k < n; ++k) {
            const Player& P = p[k];
            for (i64 v : {P.alive, P.x, P.y, P.vx, P.vy, P.face, P.st, P.timer, P.ax, P.ay, P.cd, P.tcd, P.rcd, P.wcd, P.hand, P.rw_on,
                          P.rwx, P.rwy, P.rw_left, P.safe, P.expose, P.kills, P.msg, P.dead_t, P.cause, P.killer, P.amp, P.hold})
                mix(v);
            for (int i = 0; i < MAXK; ++i) {
                const Knife& D = kn[k][i];
                for (i64 v : {D.st, D.x, D.y, D.vx, D.vy, D.left, D.prime, D.age}) mix(v);
            }
        }
        for (int i = 0; i < nobj(); ++i) mix(whp[i]);
        mix(amp_on);
        mix(amp_next);
        char buf[32];
        std::snprintf(buf, sizeof buf, "%016llx", h);
        return buf;
    }
};

// ------------------------------------------------------------------ 协议（文本，见 RULES.md）

inline std::string map_text(const Map& M) {
    std::string o = "MAP " + std::to_string(M.nx) + " " + std::to_string(M.ny) + " " + std::to_string(CELL) + "\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += char('0' + M.at(x, y));
        o += '\n';
    }
    o += "WAVE\n";
    for (int y = 0; y < M.ny; ++y) {
        for (int x = 0; x < M.nx; ++x) o += wave_char(M.wave(x, y));
        o += '\n';
    }
    return o;
}
inline bool read_map(std::istream& is, Map& M) {
    std::string tok, rest;
    if (!(is >> tok) || tok != "MAP") return false;
    std::getline(is, rest);
    int nx = 0, ny = 0;
    {
        int cell = 0;
        const int got = std::sscanf(rest.c_str(), "%d %d %d", &nx, &ny, &cell);
        if (got != 3 || cell != CELL) return false;
    }
    if (nx < 2 || nx > 200 || ny < 2 || ny > 200) return false;
    M = Map();
    M.nx = nx;
    M.ny = ny;
    M.c.assign(size_t(nx) * ny, 0);
    M.w.assign(size_t(nx) * ny, -1);
    for (int y = 0; y < ny; ++y) {
        std::string row;
        if (!(is >> row) || int(row.size()) != nx) return false;
        for (int x = 0; x < nx; ++x) M.c[size_t(y) * nx + x] = (signed char)(row[size_t(x)] - '0');
    }
    if (!(is >> tok) || tok != "WAVE") return false;
    for (int y = 0; y < ny; ++y) {
        std::string row;
        if (!(is >> row) || int(row.size()) != nx) return false;
        for (int x = 0; x < nx; ++x) M.w[size_t(y) * nx + x] = (signed char)wave_char_value(row[size_t(x)]);
    }
    M.nwave = 0;
    for (signed char v : M.w) M.nwave = int(imax(M.nwave, i64(v) + 1));
    index_objects(M);
    return M.nobj <= MAXOBJ;
}

inline std::string protocol_header(const GameInfo& gi) {
    std::string o = "NINJA 2\nCFG " + gi.cfg.cfg_line() + "\n";
    o += "SEAT " + std::to_string(gi.seat) + " " + std::to_string(gi.n) + " " + std::to_string(gi.step_ms) + " " + std::to_string(gi.first_ms) + "\n";
    o += "TEAMS";
    for (int i = 0; i < gi.n; ++i) o += " " + std::to_string(gi.team[i]);
    o += "\n" + map_text(gi.M());
    o += "SPAWN";
    for (int i = 0; i < gi.n; ++i) o += " " + std::to_string(gi.spx[i]) + " " + std::to_string(gi.spy[i]);
    o += "\n";
    return o;
}

// 每步：一行步号；每人一行 26 项；每把刀一行 8 项（先 0 号的 KNIVES 把，再 1 号的……）；
// 最后一行场地：AMP_ON AMP_NEXT NOBJ 后面跟 NOBJ 个障碍物的耐久
inline std::string protocol_step(const Obs& ob, int knives) {
    std::string o;
    o.reserve(2048);
    auto num = [&](i64 v) {
        o += std::to_string(v);
        o += ' ';
    };
    auto nl = [&]() { o.back() = '\n'; };
    num(ob.t); nl();
    for (int i = 0; i < ob.n; ++i) {
        const Player& P = ob.p[i];
        for (i64 v : {P.alive, P.vis, P.x, P.y, P.vx, P.vy, P.face, P.st, P.timer, P.ax, P.ay, P.cd, P.tcd, P.rcd, P.wcd, P.hand,
                      P.rw_on, P.rwx, P.rwy, P.rw_left, P.safe, P.expose, P.kills, P.msg, P.amp, P.hold})
            num(v);
        nl();
    }
    for (int i = 0; i < ob.n; ++i)
        for (int j = 0; j < knives; ++j) {
            const Knife& D = ob.kn[i][j];
            for (i64 v : {D.st, D.x, D.y, D.vx, D.vy, D.left, D.prime, D.age}) num(v);
            nl();
        }
    num(ob.amp_on); num(ob.amp_next); num(ob.nobj);
    for (int i = 0; i < ob.nobj; ++i) num(ob.whp[i]);
    nl();
    return o;
}

// 解析选手的一行回复 "MX MY ACT AX AY SKILL ARG MSG"：必须恰好 8 个十进制整数，用空格或制表符隔开，且都在取值范围内。
inline Action parse_action(const std::string& line, const Config& cf) {
    Action a;
    a.ok = false;
    if (line.find('\0') != std::string::npos || line.size() > 1000) return a;
    i64 v[8];
    int n = 0;
    const char* s = line.c_str();
    while (*s) {
        while (*s == ' ' || *s == '\t' || *s == '\r') ++s;
        if (!*s) break;
        if (n >= 8) return a;
        bool neg = false;
        if (*s == '-' || *s == '+') {
            neg = *s == '-';
            ++s;
        }
        if (*s < '0' || *s > '9') return a;
        i64 x = 0;
        int digits = 0;
        while (*s >= '0' && *s <= '9') {
            if (++digits > 12) return a;
            x = x * 10 + (*s - '0');
            ++s;
        }
        if (*s && *s != ' ' && *s != '\t' && *s != '\r') return a;
        v[n++] = neg ? -x : x;
    }
    if (n != 8) return a;
    a.mx = v[0]; a.my = v[1]; a.act = v[2]; a.ax = v[3]; a.ay = v[4]; a.skill = v[5]; a.arg = v[6]; a.msg = v[7];
    a.ok = action_in_range(a, cf);
    return a;
}

inline bool read_info(std::istream& is, GameInfo& gi) {
    std::string tok, line;
    i64 ver = 0;
    if (!(is >> tok >> ver) || tok != "NINJA") return false;
    if (!(is >> tok) || tok != "CFG") return false;
    std::getline(is, line);
    {
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && (line[i] == ' ' || line[i] == '\r')) ++i;
            size_t j = i;
            while (j < line.size() && line[j] != ' ' && line[j] != '\r') ++j;
            if (j > i) {
                const std::string kv = line.substr(i, j - i);
                const size_t eq = kv.find('=');
                if (eq != std::string::npos) gi.cfg.set(kv.substr(0, eq), kv.substr(eq + 1));
            }
            i = j;
        }
    }
    if (!(is >> tok >> gi.seat >> gi.n >> gi.step_ms >> gi.first_ms) || tok != "SEAT") return false;
    if (gi.n < 1 || gi.n > MAXP) return false;
    if (!(is >> tok) || tok != "TEAMS") return false;
    for (int i = 0; i < MAXP; ++i) gi.team[i] = -1;
    for (int i = 0; i < gi.n; ++i)
        if (!(is >> gi.team[i])) return false;
    auto m = std::make_shared<Map>();
    if (!read_map(is, *m)) return false;
    const int md = int(iclamp(gi.cfg.mode, 0, 2));
    m->modes[md] = true;
    if (!(is >> tok) || tok != "SPAWN") return false;
    for (int i = 0; i < gi.n; ++i) {
        if (!(is >> gi.spx[i] >> gi.spy[i])) return false;
        m->spx[md][i] = gi.spx[i];
        m->spy[md][i] = gi.spy[i];
    }
    gi.map = m;
    return true;
}

inline bool read_obs(std::istream& is, const GameInfo& gi, Obs& o) {
    if (!(is >> o.t)) return false;
    o.n = gi.n;
    o.seat = gi.seat;
    const int KN = int(iclamp(gi.cfg.knives, 1, MAXK));
    for (int i = 0; i < gi.n; ++i) {
        Player& P = o.p[i];
        P = Player();
        if (!(is >> P.alive >> P.vis >> P.x >> P.y >> P.vx >> P.vy >> P.face >> P.st >> P.timer >> P.ax >> P.ay >> P.cd >> P.tcd >> P.rcd >>
              P.wcd >> P.hand >> P.rw_on >> P.rwx >> P.rwy >> P.rw_left >> P.safe >> P.expose >> P.kills >> P.msg >> P.amp >> P.hold))
            return false;
        P.team = gi.team[i];
    }
    for (int i = 0; i < gi.n; ++i)
        for (int j = 0; j < MAXK; ++j) {
            Knife& D = o.kn[i][j];
            D = Knife();
            if (j >= KN) {
                D.st = KN_GONE;
                continue;
            }
            if (!(is >> D.st >> D.x >> D.y >> D.vx >> D.vy >> D.left >> D.prime >> D.age)) return false;
        }
    if (!(is >> o.amp_on >> o.amp_next >> o.nobj) || o.nobj < 0 || o.nobj > MAXOBJ) return false;
    for (int i = 0; i < o.nobj; ++i)
        if (!(is >> o.whp[i])) return false;
    return true;
}

// 选手程序这边：有障碍物碎了，就把 GameInfo 里的地图换成"现在的地图"（碎掉的格子变成平地，障碍物编号不变），
// 这样 info().M()、standable、grid_dist、path_next、wall_between 用的都是当前的场地。主循环每步自动调。
inline void sync_map(GameInfo& gi, const Obs& o) {
    const Map& M = gi.M();
    bool stale = false;
    for (size_t q = 0; q < M.obj.size() && !stale; ++q)
        stale = M.obj[q] >= 0 && M.obj[q] < o.nobj && M.c[q] == C_WALL && o.whp[M.obj[q]] <= 0;
    if (!stale) return;
    auto L = std::make_shared<Map>(M);
    for (size_t q = 0; q < L->obj.size(); ++q)
        if (L->obj[q] >= 0 && L->obj[q] < o.nobj && L->c[q] == C_WALL && o.whp[L->obj[q]] <= 0) L->c[q] = C_FLOOR;
    gi.map = L;
}

// 选手程序这边按每步的观察把每个人"挂着落点以来走过的路线"记下来，填进 Obs（裁判不在观察里发路线）。
// 自己的路线和裁判逐点相同；别人的是按（延迟的）观察记的，中途看不见过就只剩"落点 + 之后看到的点"。
struct PathTracker {
    bool on[MAXP] = {};
    i64 ax[MAXP] = {}, ay[MAXP] = {};
    i64 hn[MAXP] = {};
    i64 hx[MAXP][MAXH] = {}, hy[MAXP][MAXH] = {};
    // back > 0（REWIND_BACK）：每个看得见的人记最近 back + 1 个位置（自己的和裁判逐点相同；别人的中途看不见过就从头记）
    void feed(Obs& o, i64 back = 0) {
        for (int k = 0; k < o.n; ++k) {
            Player& P = o.p[k];
            if (back > 0) {
                if (!P.alive || !P.vis) { hn[k] = 0; on[k] = false; continue; }
                if (P.st == S_REWIND) on[k] = true;                       // on = 上一次看见时正在回位
                else if (on[k]) { on[k] = false; hn[k] = 0; }              // 刚落地：裁判那边路线清空了，这里也从落点重新记
                if (P.st != S_REWIND) {
                    if (hn[k] > back) {
                        for (i64 i = 1; i < hn[k]; ++i) { hx[k][i - 1] = hx[k][i]; hy[k][i - 1] = hy[k][i]; }
                        --hn[k];
                    }
                    hx[k][hn[k]] = P.x; hy[k][hn[k]] = P.y; ++hn[k];
                }
                P.hn = hn[k];
                for (i64 i = 0; i < hn[k]; ++i) { P.hx[i] = hx[k][i]; P.hy[i] = hy[k][i]; }
                continue;
            }
            if (!P.alive || !P.vis || !P.rw_on) {
                on[k] = false;
                hn[k] = 0;
                continue;
            }
            if (!on[k] || ax[k] != P.rwx || ay[k] != P.rwy) {
                on[k] = true;
                ax[k] = P.rwx;
                ay[k] = P.rwy;
                hn[k] = 1;
                hx[k][0] = P.rwx;
                hy[k][0] = P.rwy;
            }
            if (P.st != S_REWIND && hn[k] < MAXH) {  // 回位中路线不再变
                hx[k][hn[k]] = P.x;
                hy[k][hn[k]] = P.y;
                ++hn[k];
            }
            P.hn = hn[k];
            for (i64 i = 0; i < hn[k]; ++i) {
                P.hx[i] = hx[k][i];
                P.hy[i] = hy[k][i];
            }
        }
    }
};

// ------------------------------------------------------------------ 回放（裁判写、查看器和渲染器读；格式见 回放格式.md）

inline std::string replay_header(const Game& g, const std::string* names) {
    std::string o = "NINJA-REPLAY 2\nENGINE " + std::string(ENGINE_VERSION) + "\nCFG " + g.cf.cfg_line() + "\nSEED " + std::to_string(g.seed) + "\n";
    o += "MODE " + std::to_string(g.cf.mode) + " " + MODE_NAME[iclamp(g.cf.mode, 0, 2)] + "\n";
    o += "MAPNAME " + (g.M().name.empty() ? std::string("_") : g.M().name) + "\n";
    o += map_text(g.M());
    o += "WAVES " + std::to_string(g.M().nwave);
    for (int r = 0; r < g.M().nwave; ++r) o += " " + std::to_string(wave_fall_step(g.cf, r));
    o += "\n";
    // 障碍物：每个一行，OBJ 编号 格子数 x y x y ...（格子坐标）；增幅装置的位置（毫米）
    o += "OBJECTS " + std::to_string(g.nobj()) + "\n";
    for (int id = 0; id < g.nobj(); ++id) {
        std::string cells;
        int cnt = 0;
        for (int y = 0; y < g.M().ny; ++y)
            for (int x = 0; x < g.M().nx; ++x)
                if (g.M().object(x, y) == id) cells += " " + std::to_string(x) + " " + std::to_string(y), ++cnt;
        o += "OBJ " + std::to_string(id) + " " + std::to_string(cnt) + cells + "\n";
    }
    o += "AMPPOS " + std::to_string(g.amp_x()) + " " + std::to_string(g.amp_y()) + "\n";
    o += "PLAYERS " + std::to_string(g.n) + " " + std::to_string(g.K()) + "\n";
    for (int k = 0; k < g.n; ++k) o += "PLAYER " + std::to_string(k) + " " + std::to_string(g.p[k].team) + " " + names[k] + "\n";
    return o;
}
// 第 t 步开始时的完整状态：
// S t | 每人 29 项 | ... | 每把刀 8 项（先 0 号的各把，再 1 号的……）| ... | 塌陷 2 项 | 增幅装置 2 项 + 障碍物个数 + 每个的耐久
inline std::string replay_state(const Game& g) {
    std::string o = "S ";
    auto num = [&](i64 v) {
        o += std::to_string(v);
        o += ' ';
    };
    num(g.t);
    for (int k = 0; k < g.n; ++k) {
        const Player& P = g.p[k];
        o += "| ";
        for (i64 v : {P.alive, P.x, P.y, P.vx, P.vy, P.face, P.st, P.timer, P.ax, P.ay, P.cd, P.tcd, P.rcd, P.wcd, P.hand, P.rw_on, P.rwx,
                      P.rwy, P.rw_left, P.safe, P.expose, P.kills, P.msg, g.vis_mask(k), P.dead_t, P.cause, P.killer, P.amp, P.hold})
            num(v);
    }
    for (int k = 0; k < g.n; ++k)
        for (int i = 0; i < g.K(); ++i) {
            const Knife& D = g.kn[k][i];
            o += "| ";
            for (i64 v : {D.st, D.x, D.y, D.vx, D.vy, D.left, D.prime, D.age}) num(v);
        }
    i64 fallen, warn;
    collapse_state(g.cf, g.M(), g.t, fallen, warn);
    o += "| ";
    num(fallen);
    num(warn);
    o += "| ";
    num(g.amp_on);
    num(g.amp_next);
    num(g.nobj());
    for (int i = 0; i < g.nobj(); ++i) num(g.whp[i]);
    o.back() = '\n';
    return o;
}
inline std::string replay_actions(i64 t, const Action* a, int n, const Config& cf) {
    std::string o = "A " + std::to_string(t);
    for (int k = 0; k < n; ++k) {
        Action x = a[k];
        if (!x.ok || !action_in_range(x, cf)) x = Action();
        o += " | " + std::to_string(x.mx) + " " + std::to_string(x.my) + " " + std::to_string(x.act) + " " + std::to_string(x.ax) + " " +
             std::to_string(x.ay) + " " + std::to_string(x.skill) + " " + std::to_string(x.arg) + " " + std::to_string(x.msg);
    }
    return o + "\n";
}
inline std::string replay_event(const Event& e) {
    return std::string("E ") + std::to_string(e.t) + " " + EV_NAME[e.type] + " " + std::to_string(e.a) + " " + std::to_string(e.b) + " " +
           std::to_string(e.c) + " " + std::to_string(e.d) + "\n";
}
// 结尾：END 步数 胜者 指纹，然后每人一行 RESULT 座位 名次 出局步 方式 凶手 击杀数，
// 再每人一行 SCORE 座位 总分 击杀分 名次分 六种手法各击杀几次（直线刀 飞刀回溯 回位带刀 踢下坑 踢中后补刀 踢到回溯刀上）
inline std::string replay_end(const Game& g) {
    int alive_t[2] = {0, 0};
    for (int k = 0; k < g.n; ++k)
        if (g.p[k].alive) ++alive_t[g.p[k].team & 1];
    const bool ko = g.cf.mode == M_TEAM ? (alive_t[0] == 0 || alive_t[1] == 0) : g.alive_count() <= 1;
    std::string o = "END " + std::to_string(g.t) + " " + std::to_string(g.winner) + " " + g.digest() + (ko ? " ko" : " time") + "\n";
    int rank[MAXP];
    g.ranks(rank);
    for (int k = 0; k < g.n; ++k) {
        const Player& P = g.p[k];
        o += "RESULT " + std::to_string(k) + " " + std::to_string(rank[k]) + " " + std::to_string(P.dead_t) + " " + std::to_string(P.cause) + " " +
             std::to_string(P.killer) + " " + std::to_string(P.kills) + "\n";
    }
    i64 rs[MAXP];
    g.rank_scores(rs);
    for (int k = 0; k < g.n; ++k) {
        const Player& P = g.p[k];
        o += "SCORE " + std::to_string(k) + " " + std::to_string(P.score + rs[k]) + " " + std::to_string(P.score) + " " + std::to_string(rs[k]);
        for (int i = 0; i < 6; ++i) o += " " + std::to_string(P.how[i]);
        o += "\n";
    }
    return o;
}

// ------------------------------------------------------------------ 工具函数（给选手用；裁判不用这些）
// 只给最基础的：读地图、某一步某格是什么、两点之间有没有墙、在格子上寻路。
// 预判、躲闪、算刀的轨迹这些要自己写（可以用 Game 模拟）。

// 第 t 步时点 (x, y) 是不是能站的地方（地面或草丛，没塌）
inline bool standable(const GameInfo& gi, i64 x, i64 y, i64 t) {
    const int c = cell_of_point(gi.cfg, gi.M(), x, y, t);
    return c == C_FLOOR || c == C_GRASS;
}
// 格子 (cx, cy) 在第几步塌掉；-1 = 永不；地图外返回 0
inline i64 cell_fall_step(const GameInfo& gi, int cx, int cy) { return wave_fall_step(gi.cfg, gi.M().wave(cx, cy)); }
inline i64 cell_center(int c) { return i64(c) * CELL + CELL / 2; }

// 从格子 (gx, gy) 出发，到第 t 步时每个能站的格子要走几格（四方向 + 不切墙角 / 坑角的斜向，斜向算 1.4 格 → 返回值 × 10）。
// 走不到 = -1。dist[y * nx + x]。
inline std::vector<int> grid_dist(const GameInfo& gi, int gx, int gy, i64 t) {
    const Map& M = gi.M();
    const int nx = M.nx;
    std::vector<int> dist(size_t(nx) * M.ny, -1);
    auto ok = [&](int x, int y) {
        if (!M.inside(x, y)) return false;
        const int c = cell_at_step(gi.cfg, M, x, y, t);
        return c == C_FLOOR || c == C_GRASS;
    };
    if (!ok(gx, gy)) return dist;
    // 小型 Dijkstra（权重 10 / 14）
    std::vector<int> heap;  // 存 (dist << 16) | id
    auto push = [&](int dv, int id) {
        heap.push_back((dv << 12) | id);
        size_t i = heap.size() - 1;
        while (i > 0) {
            const size_t par = (i - 1) / 2;
            if (heap[par] <= heap[i]) break;
            std::swap(heap[par], heap[i]);
            i = par;
        }
    };
    auto pop = [&]() {
        const int top = heap[0];
        heap[0] = heap.back();
        heap.pop_back();
        size_t i = 0;
        for (;;) {
            size_t l = 2 * i + 1, r = l + 1, s = i;
            if (l < heap.size() && heap[l] < heap[s]) s = l;
            if (r < heap.size() && heap[r] < heap[s]) s = r;
            if (s == i) break;
            std::swap(heap[s], heap[i]);
            i = s;
        }
        return top;
    };
    dist[size_t(gy) * nx + gx] = 0;
    push(0, gy * nx + gx);
    while (!heap.empty()) {
        const int top = pop();
        const int dv = top >> 12, id = top & 4095;
        if (dv != dist[size_t(id)]) continue;
        const int x = id % nx, y = id / nx;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                if (!dx && !dy) continue;
                const int a = x + dx, b = y + dy;
                if (!ok(a, b)) continue;
                if (dx && dy && (!ok(x + dx, y) || !ok(x, y + dy))) continue;
                const int nd = dv + ((dx && dy) ? 14 : 10);
                const int nid = b * nx + a;
                if (dist[size_t(nid)] < 0 || nd < dist[size_t(nid)]) {
                    dist[size_t(nid)] = nd;
                    push(nd, nid);
                }
            }
    }
    return dist;
}
// 从 (x, y) 去 (gx, gy)：返回下一步该朝哪个点走（世界坐标，相邻格子的中心或终点本身）。走不到返回 false。
// 只按格子算最短路，不管角色的半径、不管别人、不管飞刀。
inline bool path_next(const GameInfo& gi, i64 x, i64 y, i64 gx, i64 gy, i64 t, i64& wx, i64& wy) {
    const Map& M = gi.M();
    const int nx = M.nx;
    const int sx = cell_index(x), sy = cell_index(y), ex = cell_index(gx), ey = cell_index(gy);
    if (sx == ex && sy == ey) {
        wx = gx;
        wy = gy;
        return true;
    }
    const std::vector<int> dist = grid_dist(gi, ex, ey, t);
    if (!M.inside(sx, sy)) return false;
    int best = -1, bx = 0, by = 0;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            if (!dx && !dy) continue;
            const int a = sx + dx, b = sy + dy;
            if (!M.inside(a, b)) continue;
            const int dv = dist[size_t(b) * nx + a];
            if (dv < 0) continue;
            if (dx && dy) {
                const int c1 = dist[size_t(sy) * nx + a], c2 = dist[size_t(b) * nx + sx];
                if (c1 < 0 || c2 < 0) continue;
            }
            const int cost = dv + ((dx && dy) ? 14 : 10);
            if (best < 0 || cost < best) {
                best = cost;
                bx = a;
                by = b;
            }
        }
    if (best < 0) return false;
    if (bx == ex && by == ey) {
        wx = gx;
        wy = gy;
    } else {
        wx = cell_center(bx);
        wy = cell_center(by);
    }
    return true;
}
inline bool is_mate(const GameInfo& gi, int k) { return k != gi.seat && gi.team[k] == gi.team[gi.seat]; }
// 一个什么都不做的动作 / 朝某个方向移动的动作
inline Action move_to(i64 fromx, i64 fromy, i64 tox, i64 toy) {
    Action a;
    a.mx = tox - fromx;
    a.my = toy - fromy;
    cap_len(a.mx, a.my, 1000000);
    if (ilen(a.mx, a.my) < 1000) scale_to(a.mx, a.my, 1000, a.mx, a.my);
    return a;
}

// ------------------------------------------------------------------ 选手主循环

template <class Bot>
auto call_init(Bot& b, const GameInfo& gi, int) -> decltype(b.init(gi), void()) { b.init(gi); }
template <class Bot>
void call_init(Bot&, const GameInfo&, long) {}

inline const GameInfo*& current_info() {
    static thread_local const GameInfo* p = nullptr;
    return p;
}
// 本局的固定信息（参数、地图、谁是队友）。decide() 里随时可以调。
inline const GameInfo& info() { return *current_info(); }

template <class Bot>
int run_bot() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    static GameInfo gi;
    if (!read_info(std::cin, gi)) return 0;
    current_info() = &gi;
    static Bot bot;
    call_init(bot, gi, 0);
    static Obs o;
    static PathTracker tracker;
    while (read_obs(std::cin, gi, o)) {
        sync_map(gi, o);
        tracker.feed(o, gi.cfg.rewind_back);
        const Action a = bot.decide(o);
        std::cout << a.mx << ' ' << a.my << ' ' << a.act << ' ' << a.ax << ' ' << a.ay << ' ' << a.skill << ' ' << a.arg << ' ' << a.msg
                  << '\n' << std::flush;
    }
    return 0;
}

}  // namespace ninja

#ifndef NINJA_NO_MAIN
#define NINJA_MAIN(BotType) \
    int main() { return ninja::run_bot<BotType>(); }
#else
#define NINJA_MAIN(BotType)
#endif
