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

