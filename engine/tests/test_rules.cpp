// 规则自测：直接用 ninja::Game 摆局面、给动作，核对规则草案 v0.3 里写的每一条。
// 编译运行：g++ -std=c++17 -O2 -I../workspace test_rules.cpp -o test_rules.exe && test_rules.exe
#define NINJA_NO_MAIN
#include "ninja.hpp"

#include <cstdio>
#include <functional>

using namespace ninja;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...)                                              \
    do {                                                              \
        if (cond) {                                                   \
            ++g_pass;                                                 \
        } else {                                                      \
            ++g_fail;                                                 \
            std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                 \
            std::printf("\n");                                        \
        }                                                             \
    } while (0)

// 一张 40×24 格（20×12 米）的空地；可选：中间一道竖墙、右边一条坑
// 机制测试用的固定数值（v0.5 及以前的默认值）。默认值以后再调，这些测试也不用跟着改；新默认值由 test_defaults 核对。
static void legacy(Config& cf) {
    cf.knife_v = 600; cf.throw_pre = 2; cf.kick_reach = 1500; cf.wall_hp = 2; cf.daze_v = 250; cf.amp_start = 600;
    cf.rewind_knives = 0; cf.rewind_kv = 0;   // v0.7 起默认开
    cf.delay = 4; cf.rewind_t = 60; cf.rewind_min = 0;   // v0.7 起默认：反应 2 步、4 秒自动回位、2 秒后可以主动回位
    cf.amp_speed = 130; cf.amp_dash = 0; cf.amp_throw = 0; cf.amp_safe = 0; cf.amp_dur = 200;   // v0.7 起增幅装置改成过载
    cf.rewind_back = 0; cf.rewind_any = 0; cf.rewind_start = 0; cf.rewind_cd = 120; cf.los_wall = 0; cf.los_grass = 0;   // v0.8 起默认：随时回到 3 秒前、挡视线
}

// index = true：给墙编号，墙就能被飞刀打坏（不编号的墙打不坏，老的测试用）
static std::shared_ptr<Map> make_map(bool wall = false, bool pit = false, bool index = false) {
    auto M = std::make_shared<Map>(default_map(40, 24));
    for (auto& w : M->w) w = -1;  // 不塌
    M->nwave = 0;
    if (wall)
        for (int y = 8; y < 16; ++y) M->c[size_t(y) * M->nx + 20] = C_WALL;
    if (pit)
        for (int y = 0; y < 24; ++y)
            for (int x = 30; x < 34; ++x) M->c[size_t(y) * M->nx + x] = C_PIT;
    if (index) index_objects(*M);
    return M;
}

struct Sim {
    Game g;
    Action a[MAXP];
    explicit Sim(std::shared_ptr<Map> M, int mode = 0) {
        Config cf;
        cf.mode = mode;
        cf.spawn_jit = 0;
        cf.steps = 4000;
        legacy(cf);
        cf.wall_thin = 0;   // 老的测试按"每个障碍物 WALL_HP 点"写的；分档另有 test_wall_tiers
        cf.wall_big = 0;
        g = Game(cf, M, true, 0);
    }
    Sim(std::shared_ptr<Map> M, const Config& cf) { g = Game(cf, M, true, 0); }   // 调用方自己决定用哪套数值
    void place(int k, i64 x, i64 y) {
        g.p[k].x = x; g.p[k].y = y; g.p[k].px = x; g.p[k].py = y;
        for (int i = 0; i < MAXK; ++i)
            if (g.kn[k][i].st == KN_HAND) { g.kn[k][i].x = x; g.kn[k][i].y = y; }
    }
    void clear() { for (auto& x : a) x = Action(); }
    void step() {
        if (g.over) {  // 对局已结束：不再推进（调用方的 while 循环要自己看 g.over）
            clear();
            return;
        }
        g.step(a);
        clear();
    }
    void idle(int n) { for (int i = 0; i < n; ++i) step(); }
    void run(int n, const std::function<void(int)>& f) {
        for (int i = 0; i < n; ++i) { f(i); step(); }
    }
    int count_ev(i64 type, i64 who = -1) const {
        int c = 0;
        for (const Event& e : g.events)
            if (e.type == type && (who < 0 || e.a == who)) ++c;
        return c;
    }
    i64 ev_time(i64 type, i64 who = -1, int nth = 0) const {
        for (const Event& e : g.events)
            if (e.type == type && (who < 0 || e.a == who) && nth-- == 0) return e.t;
        return -1;
    }
};

static void test_throw() {
    std::printf("[丢刀] 起手、飞行、落地、冷却、手里的刀数\n");
    Sim s(make_map());
    s.place(0, 3000, 6000);
    s.place(1, 3000, 11000);  // 不在刀的路线上
    s.a[0].act = A_THROW; s.a[0].ax = 1000;
    const i64 t0 = s.g.t;
    s.step();
    CHECK(s.g.p[0].st == S_THROW, "st=%lld", s.g.p[0].st);
    CHECK(s.g.p[0].tcd == 19, "tcd=%lld", s.g.p[0].tcd);
    s.step();  // 起手第 2 步末出刀
    CHECK(s.g.kn[0][0].st == KN_OUT, "knife st=%lld", s.g.kn[0][0].st);
    CHECK(s.g.p[0].hand == 2, "hand=%lld", s.g.p[0].hand);
    CHECK(s.g.kn[0][0].x == 3000, "出刀那一步刀不动 x=%lld", s.g.kn[0][0].x);
    s.step();
    CHECK(s.g.kn[0][0].x == 3600, "每步 600 x=%lld", s.g.kn[0][0].x);
    s.idle(14);
    CHECK(s.g.kn[0][0].st == KN_GROUND && s.g.kn[0][0].x == 12000, "飞 9 米落地 st=%lld x=%lld", s.g.kn[0][0].st, s.g.kn[0][0].x);
    CHECK(s.ev_time(EV_GROUND, 0) == t0 + 16, "落地在第 %lld 步", s.ev_time(EV_GROUND, 0));
    // 冷却：接受后 20 步内再给丢刀被忽略
    Sim s2(make_map());
    s2.place(0, 3000, 6000);
    s2.place(1, 3000, 11000);
    s2.run(60, [&](int) { s2.a[0].act = A_THROW; s2.a[0].ax = 1000; });
    CHECK(s2.g.p[0].n_throw == 3, "60 步里每步都按丢刀，丢出 %lld 把（应为 3）", s2.g.p[0].n_throw);
    CHECK(s2.ev_time(EV_THROW, 0, 1) - s2.ev_time(EV_THROW, 0, 0) == 20, "两次出手间隔 %lld 步", s2.ev_time(EV_THROW, 0, 1) - s2.ev_time(EV_THROW, 0, 0));
    CHECK(s2.g.p[0].hand == 0, "三把丢完 hand=%lld", s2.g.p[0].hand);
    s2.run(40, [&](int) { s2.a[0].act = A_THROW; s2.a[0].ax = 1000; });
    CHECK(s2.g.p[0].n_throw == 3, "手里没刀不能再丢 n=%lld", s2.g.p[0].n_throw);
}

static void test_hit() {
    std::printf("[命中] 一击必杀、击杀归属\n");
    Sim s(make_map());
    s.place(0, 3000, 6000);
    s.place(1, 8000, 6000);
    s.a[0].act = A_THROW; s.a[0].ax = 1000;
    s.idle(12);
    CHECK(!s.g.p[1].alive, "1 号应出局");
    CHECK(s.g.p[1].cause == K_KNIFE && s.g.p[1].killer == 0, "cause=%lld killer=%lld", s.g.p[1].cause, s.g.p[1].killer);
    CHECK(s.g.over && s.g.winner == 0, "winner=%lld", s.g.winner);
    CHECK(s.g.p[0].kills == 1, "kills=%lld", s.g.p[0].kills);
}

static void test_recall() {
    std::printf("[飞刀回溯] 指定一把、延迟 10 步、追着主人飞、接住补刀、冷却\n");
    Sim s(make_map(), 1);
    s.place(0, 3000, 6000);
    for (int k = 1; k < 4; ++k) s.place(k, 2000 + 2000 * k, 11000);
    s.a[0].act = A_THROW; s.a[0].ax = 1000;
    s.idle(20);  // 刀落在 x = 12000
    CHECK(s.g.kn[0][0].st == KN_GROUND, "st=%lld", s.g.kn[0][0].st);
    s.a[0].skill = SK_RECALL; s.a[0].arg = 0;
    const i64 tc = s.g.t;
    s.step();
    CHECK(s.g.kn[0][0].prime == 10, "prime=%lld", s.g.kn[0][0].prime);
    CHECK(s.g.p[0].rcd == 59, "rcd=%lld", s.g.p[0].rcd);
    // 延迟期间主人往下走：刀应当追着新位置
    s.run(9, [&](int) { s.a[0].my = 1000; });
    CHECK(s.g.kn[0][0].st == KN_GROUND && s.g.kn[0][0].prime == 1, "起飞前一步 st=%lld prime=%lld", s.g.kn[0][0].st, s.g.kn[0][0].prime);
    s.a[0].my = 1000;
    s.step();
    CHECK(s.g.kn[0][0].st == KN_BACK, "第 %lld 步起飞 st=%lld", s.g.t - 1, s.g.kn[0][0].st);
    CHECK(s.ev_time(EV_CALL, 0) == tc + 10, "起飞步 %lld（应为 %lld）", s.ev_time(EV_CALL, 0), tc + 10);
    const i64 ky = s.g.kn[0][0].y;
    CHECK(ky > 6000, "刀朝主人现在的位置飞（y 增大）y=%lld", ky);
    s.idle(30);
    CHECK(s.g.kn[0][0].st == KN_HAND && s.g.p[0].hand == 3, "接住补刀 st=%lld hand=%lld", s.g.kn[0][0].st, s.g.p[0].hand);
    // 冷却 60 步内不能再回溯
    Sim s2(make_map(), 1);
    s2.place(0, 3000, 6000);
    for (int k = 1; k < 4; ++k) s2.place(k, 2000 + 2000 * k, 11000);
    s2.run(45, [&](int) { s2.a[0].act = A_THROW; s2.a[0].ax = 1000; });  // 丢出三把
    s2.a[0].skill = SK_RECALL; s2.a[0].arg = 0;
    s2.step();
    s2.a[0].skill = SK_RECALL; s2.a[0].arg = 1;
    s2.step();
    CHECK(s2.g.kn[0][1].prime == 0, "冷却中第二把不该被点名 prime=%lld", s2.g.kn[0][1].prime);
    CHECK(s2.count_ev(EV_PRIME, 0) == 1, "只点名了 %d 把", s2.count_ev(EV_PRIME, 0));
    s2.idle(58);
    s2.a[0].skill = SK_RECALL; s2.a[0].arg = 1;
    s2.step();
    CHECK(s2.count_ev(EV_PRIME, 0) == 2, "60 步后可以再点名 %d", s2.count_ev(EV_PRIME, 0));
}

static void test_recall_kill_and_wall() {
    std::printf("[飞刀回溯] 飞回途中伤人；不穿墙\n");
    {
        Sim s(make_map());
        s.place(0, 3000, 6000);
        s.place(1, 3000, 11000);
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(20);                 // 刀在 (12000, 6000)
        s.place(1, 7000, 6000);     // 敌人站到刀和主人之间
        s.a[0].skill = SK_RECALL;
        s.idle(30);
        CHECK(!s.g.p[1].alive && s.g.p[1].killer == 0, "回溯的刀应打中途中的人 alive=%lld", s.g.p[1].alive);
        CHECK(s.g.p[0].ret_kills == 1, "ret_kills=%lld", s.g.p[0].ret_kills);
    }
    {
        Sim s(make_map(true));      // x = 10000..10500 有一道竖墙（y 4000..8000）
        s.place(0, 12000, 6000);
        s.place(1, 3000, 11000);
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(20);                 // 刀落在 x = 21000 > 20 米？地图宽 20 米：飞出场外也照常落地
        CHECK(s.g.kn[0][0].st == KN_GROUND, "st=%lld x=%lld", s.g.kn[0][0].st, s.g.kn[0][0].x);
        s.place(0, 3000, 6000);     // 主人挪到墙的另一侧
        s.a[0].skill = SK_RECALL;
        s.idle(40);
        CHECK(s.g.kn[0][0].st == KN_GROUND, "撞墙应落地 st=%lld", s.g.kn[0][0].st);
        CHECK(s.g.kn[0][0].x > 10500, "停在墙的这一侧 x=%lld", s.g.kn[0][0].x);
        CHECK(s.g.p[0].hand == 2, "没接到不补刀 hand=%lld", s.g.p[0].hand);
        CHECK(s.count_ev(EV_DROP, 0) == 1, "DROP 事件 %d", s.count_ev(EV_DROP, 0));
    }
}

static void test_clash() {
    std::printf("[刀撞刀] 迎面相撞双双落地\n");
    Sim s(make_map());
    s.place(0, 3000, 6000);
    s.place(1, 15000, 6000);
    s.a[0].act = A_THROW; s.a[0].ax = 1000;
    s.a[1].act = A_THROW; s.a[1].ax = -1000;
    s.idle(14);
    CHECK(s.g.kn[0][0].st == KN_GROUND && s.g.kn[1][0].st == KN_GROUND, "st=%lld %lld", s.g.kn[0][0].st, s.g.kn[1][0].st);
    CHECK(s.count_ev(EV_CLASH) == 2, "CLASH 事件 %d", s.count_ev(EV_CLASH));
    CHECK(s.g.p[0].alive && s.g.p[1].alive, "两人都没事");
    CHECK(iabs(s.g.kn[0][0].x - 9000) < 600, "撞在中间 x=%lld", s.g.kn[0][0].x);
}

static void test_rewind() {
    std::printf("[自身回溯] 3 秒后沿原路倒放、用时 10 步、无敌、落地后不能攻击、冷却\n");
    Sim s(make_map());
    s.place(0, 3000, 2000);
    s.place(1, 3000, 11000);
    const i64 t0 = s.g.t;
    s.a[0].skill = SK_REWIND;
    s.a[0].mx = 1000;
    s.step();
    CHECK(s.g.p[0].rw_on == 1 && s.g.p[0].rwx == 3000 && s.g.p[0].rwy == 2000, "落点 (%lld,%lld)", s.g.p[0].rwx, s.g.p[0].rwy);
    CHECK(s.g.p[0].rw_left == 59, "rw_left=%lld", s.g.p[0].rw_left);
    // 先往右 30 步，再往下 29 步：路线是个直角
    s.run(29, [&](int) { s.a[0].mx = 1000; });
    s.run(30, [&](int) { s.a[0].my = 1000; });
    CHECK(s.g.t == t0 + 60, "t=%lld", s.g.t);
    CHECK(s.g.p[0].st == S_FREE && s.g.p[0].rw_left == 0, "到点前 st=%lld left=%lld", s.g.p[0].st, s.g.p[0].rw_left);
    const i64 cx = s.g.p[0].x, cy = s.g.p[0].y;
    CHECK(cx > 3000 + 29 * 250 && cx < 3000 + 31 * 250 && cy > 2000 + 28 * 250, "拐角后的位置 (%lld,%lld)", cx, cy);  // 掉头要两步，拐角是圆的
    s.step();  // 第 t0+60 步：开始回位
    CHECK(s.g.p[0].st == S_REWIND, "st=%lld", s.g.p[0].st);
    CHECK(s.ev_time(EV_REWIND, 0) == t0 + 60, "REWIND 在第 %lld 步", s.ev_time(EV_REWIND, 0));
    // 倒放第 1 步：走了路线的 1/10 = 6 个记录点 → 还在竖的那一段上，x 不变
    CHECK(s.g.p[0].x == cx && s.g.p[0].y == cy - 6 * 250, "倒放第 1 步 (%lld,%lld)", s.g.p[0].x, s.g.p[0].y);
    s.idle(4);  // 倒放到一半：正好在拐角
    CHECK(s.g.p[0].x == 3000 + 30 * 250 && s.g.p[0].y == 2000, "倒放一半应在拐角 (%lld,%lld)", s.g.p[0].x, s.g.p[0].y);
    // 回位中往他身上丢刀：不会命中
    s.place(1, s.g.p[0].x - 3000, 2000);
    s.a[1].act = A_THROW; s.a[1].ax = 1000;
    s.idle(5);
    CHECK(s.g.p[0].st == S_FREE && s.g.p[0].x == 3000 && s.g.p[0].y == 2000, "10 步后落在落点 st=%lld (%lld,%lld)", s.g.p[0].st, s.g.p[0].x, s.g.p[0].y);
    CHECK(s.ev_time(EV_LAND, 0) == t0 + 69, "LAND 在第 %lld 步（应为 %lld）", s.ev_time(EV_LAND, 0), t0 + 69);
    CHECK(s.g.t == t0 + 70 && s.g.p[0].safe == 6 && s.g.p[0].wcd == 120, "t=%lld safe=%lld wcd=%lld", s.g.t, s.g.p[0].safe, s.g.p[0].wcd);
    CHECK(s.g.p[0].alive, "回位中不会被刀命中");
    // 落地后 6 步里不能丢刀、不能踢
    s.a[0].act = A_THROW; s.a[0].ax = 1000;
    s.step();
    CHECK(s.g.p[0].st == S_FREE && s.g.p[0].n_throw == 0, "无敌期间丢刀被忽略 st=%lld", s.g.p[0].st);
    s.a[0].act = A_KICK; s.a[0].ax = 1000;
    s.step();
    CHECK(s.g.p[0].n_kick == 0, "无敌期间踢被忽略");
    s.idle(4);
    CHECK(s.g.p[0].safe == 0 && s.g.t == t0 + 76, "t=%lld safe=%lld", s.g.t, s.g.p[0].safe);
    s.a[0].act = A_THROW; s.a[0].ax = -1000;
    s.step();
    CHECK(s.g.p[0].st == S_THROW, "无敌结束后可以丢刀 st=%lld", s.g.p[0].st);
    // 冷却：t0+190 才能再放
    while (s.g.t < t0 + 189 && !s.g.over) s.step();
    s.a[0].skill = SK_REWIND;
    s.step();
    CHECK(s.g.p[0].rw_on == 0, "t0+189 还在冷却 wcd=%lld", s.g.p[0].wcd);
    s.a[0].skill = SK_REWIND;
    s.step();
    CHECK(s.g.p[0].rw_on == 1, "t0+190 可以再放");
}

static void test_rewind_safe_window() {
    std::printf("[自身回溯] 落地后的无敌挡得住刀，过了就挡不住\n");
    for (int late = 0; late < 2; ++late) {
        Sim s(make_map());
        s.place(0, 9000, 6000);
        s.place(1, 3000, 11000);
        const i64 t0 = s.g.t;
        s.a[0].skill = SK_REWIND;
        s.step();
        while (s.g.t < t0 + 70 && !s.g.over) s.step();   // 原地不动：落点 = 当前位置
        CHECK(s.g.p[0].safe == 6, "safe=%lld", s.g.p[0].safe);
        // 敌人站在 1.5 米外丢刀：起手 2 步，之后两步穿过身体（每步 600，命中半径 650），第 4 步已经飞过去——都在 6 步无敌以内
        s.place(1, 9000 - 1500, 6000);
        if (late) s.idle(6);
        s.a[1].act = A_THROW; s.a[1].ax = 1000;
        s.idle(10);
        if (!late) CHECK(s.g.p[0].alive && s.g.p[0].dodges >= 1, "无敌期间刀穿过去 alive=%lld dodges=%lld", s.g.p[0].alive, s.g.p[0].dodges);
        else CHECK(!s.g.p[0].alive, "无敌过后会被打中 alive=%lld", s.g.p[0].alive);
    }
}

static void test_kick_and_save() {
    std::printf("[踢击] 踢下平台；挂着落点的人滑行中到点被拉回来\n");
    {
        Sim s(make_map(false, true));  // x = 15000..17000 是坑
        s.place(0, 12000, 6000);
        s.place(1, 13000, 6000);
        s.a[0].act = A_KICK; s.a[0].ax = 1000;
        s.idle(20);
        CHECK(!s.g.p[1].alive && s.g.p[1].cause == K_FALL && s.g.p[1].killer == 0, "被踢下去 alive=%lld cause=%lld killer=%lld",
              s.g.p[1].alive, s.g.p[1].cause, s.g.p[1].killer);
    }
    {
        Sim s(make_map(false, true));
        s.place(0, 12000, 6000);
        s.place(1, 13000, 6000);
        s.a[1].skill = SK_REWIND;     // 1 号先挂落点
        s.step();
        s.idle(51);                   // 第 52 步起踢：2 步起手，第 53 步踢中，滑行 12 步到第 65 步；回位在第 60 步开始
        s.a[0].act = A_KICK; s.a[0].ax = 1000;
        s.idle(30);
        CHECK(s.g.p[1].alive, "滑行中到点应被拉回来 alive=%lld cause=%lld", s.g.p[1].alive, s.g.p[1].cause);
        CHECK(s.g.p[1].x == 13000 && s.g.p[1].y == 6000, "回到落点 (%lld,%lld)", s.g.p[1].x, s.g.p[1].y);
        CHECK(s.count_ev(EV_SAVE, 1) == 1, "SAVE 事件 %d", s.count_ev(EV_SAVE, 1));
    }
    {
        // 回位中、落地后的无敌里踢不动
        Sim s(make_map());
        s.place(0, 9000, 6000);
        s.place(1, 10000, 6000);
        const i64 t0 = s.g.t;
        s.a[1].skill = SK_REWIND;
        s.step();
        while (s.g.t < t0 + 68 && !s.g.over) s.step();
        s.a[0].act = A_KICK; s.a[0].ax = 1000;   // 第 69 步判定：对方正落地
        s.idle(3);
        CHECK(s.g.p[1].st != S_STUN && s.count_ev(EV_KICKHIT, 0) == 0, "无敌时踢不中 st=%lld", s.g.p[1].st);
    }
}

static void test_anchor_collapsed() {
    std::printf("[自身回溯] 落点塌了：照常回去然后掉下去\n");
    auto M = make_map();
    for (int y = 0; y < M->ny; ++y)
        for (int x = 0; x < 8; ++x) M->w[size_t(y) * M->nx + x] = 0;  // 左边 4 米是第 0 波
    M->nwave = 1;
    Config cf;
    cf.spawn_jit = 0;
    cf.steps = 4000;
    cf.col_start = 50;
    cf.rewind_t = 60; cf.rewind_min = 0;   // 这一项按 3 秒自动回位来数步数
    cf.rewind_back = 0; cf.rewind_any = 0; cf.rewind_start = 0; cf.los_wall = 0; cf.los_grass = 0;   // 老的"先挂落点"玩法
    Sim s(M);
    s.g = Game(cf, M, true, 0);
    s.place(0, 2000, 6000);
    s.place(1, 15000, 11000);
    s.a[0].skill = SK_REWIND;
    s.a[0].mx = 1000;
    s.step();
    s.run(40, [&](int) { s.a[0].mx = 1000; });   // 走到 x = 12250，安全区
    s.idle(19);
    CHECK(s.g.p[0].alive, "到点前还活着（站在没塌的地方）");
    s.idle(12);
    CHECK(!s.g.p[0].alive && s.g.p[0].cause == K_FALL && s.g.p[0].killer == -1, "落点塌了应掉下去 alive=%lld cause=%lld", s.g.p[0].alive, s.g.p[0].cause);
    CHECK(s.g.p[0].dead_t == 69, "在落地那一步掉下去 dead_t=%lld", s.g.p[0].dead_t);
}

static void test_recall_follows_rewind() {
    std::printf("[连招] 飞刀回溯的刀追着正在倒放的主人\n");
    Sim s(make_map());
    s.place(0, 3000, 6000);
    s.place(1, 3000, 11500);
    const i64 t0 = s.g.t;
    s.a[0].skill = SK_REWIND;
    s.step();
    // 往右走 6 米，途中往右丢一把刀
    s.run(24, [&](int) { s.a[0].mx = 1000; });
    s.a[0].act = A_THROW; s.a[0].ax = 1000;
    s.step();
    while (s.g.t < t0 + 50 && !s.g.over) s.step();
    CHECK(s.g.kn[0][0].st == KN_GROUND, "刀已落地 st=%lld", s.g.kn[0][0].st);
    s.a[0].skill = SK_RECALL;       // 第 50 步点名：第 60 步起飞，正好和回位同时
    s.step();
    while (s.g.t < t0 + 60 && !s.g.over) s.step();
    const i64 kx0 = s.g.kn[0][0].x;
    s.idle(4);
    CHECK(s.g.p[0].st == S_REWIND && s.g.kn[0][0].st == KN_BACK, "人在倒放、刀在飞回 st=%lld knife=%lld", s.g.p[0].st, s.g.kn[0][0].st);
    CHECK(s.g.kn[0][0].x < kx0, "刀跟着人往左飞 x=%lld (起飞时 %lld)", s.g.kn[0][0].x, kx0);
    s.idle(40);
    CHECK(s.g.kn[0][0].st == KN_HAND && s.g.p[0].hand == 3, "最后接住 st=%lld hand=%lld", s.g.kn[0][0].st, s.g.p[0].hand);
}

static void test_owner_death() {
    std::printf("[出局] 主人出局后地上的刀消失，飞出去的刀飞完再消失\n");
    Sim s(make_map(), 1);
    s.place(0, 3000, 3000);
    s.place(1, 3000, 9000);
    s.place(2, 12000, 3000);     // 0 号的第二把刀会打中 2 号
    s.place(3, 18000, 11000);
    s.a[0].act = A_THROW; s.a[0].ay = -1000;     // 第一把往上丢，落在场外
    s.idle(22);
    s.a[0].act = A_THROW; s.a[0].ax = 1000;      // 第二把往右
    s.step();
    s.a[1].act = A_THROW; s.a[1].ay = -1000;     // 1 号往上丢，打中 0 号
    s.idle(11);
    CHECK(!s.g.p[0].alive, "0 号出局");
    CHECK(s.g.kn[0][0].st == KN_GONE, "地上的刀消失 st=%lld", s.g.kn[0][0].st);
    CHECK(s.g.kn[0][1].st == KN_OUT && s.g.kn[0][1].orphan == 1, "飞着的刀继续飞 st=%lld", s.g.kn[0][1].st);
    s.idle(12);
    CHECK(!s.g.p[2].alive && s.g.p[2].killer == 0, "飞着的刀仍然伤人 alive=%lld", s.g.p[2].alive);
    CHECK(s.g.kn[0][1].st == KN_GONE, "飞完消失 st=%lld", s.g.kn[0][1].st);
}

static void test_determinism() {
    std::printf("[确定性] 同样的动作两次结果逐位相同；选手从观察重建的局面和裁判一致\n");
    std::string d[2];
    for (int r = 0; r < 2; ++r) {
        Sim s(make_map(true, true, true), 1);
        SplitMix64 rng(12345);
        for (int i = 0; i < 400 && !s.g.over; ++i) {
            for (int k = 0; k < 4; ++k) {
                Action& a = s.a[k];
                a.mx = rng.range(-1000, 1000); a.my = rng.range(-1000, 1000);
                a.act = rng.range(0, 9) < 3 ? rng.range(1, 3) : 0;
                a.ax = rng.range(-1000, 1000); a.ay = rng.range(-1000, 1000);
                a.skill = rng.range(0, 9) < 2 ? rng.range(1, 2) : 0;
                a.arg = rng.range(0, 2);
            }
            s.step();
        }
        d[r] = s.g.digest();
    }
    CHECK(d[0] == d[1], "%s vs %s", d[0].c_str(), d[1].c_str());
    // DELAY = 0 时，选手用观察 + 路线记录重建的 Game 往前推一步，应当和裁判逐位相同
    {
        auto M = make_map(true, true, true);
        Config cf;
        cf.mode = 0; cf.spawn_jit = 0; cf.delay = 0; cf.steps = 4000;
        cf.amp_start = 60; cf.amp_dur = 50; cf.amp_respawn = 20;
        cf.los_wall = 0; cf.los_grass = 0;   // 逐位重建要求一直看得见对手；挡视线另有 test_los
        Game g(cf, M, false, 0);
        GameInfo gi = g.info_for(0, 10, 1000);
        PathTracker tr;
        SplitMix64 rng(777);
        int same = 0, total = 0;
        for (int i = 0; i < 600 && !g.over; ++i) {
            Action a[MAXP];
            for (int k = 0; k < 2; ++k) {
                a[k].mx = rng.range(-1000, 1000); a[k].my = rng.range(-1000, 1000);
                a[k].act = rng.range(0, 9) < 3 ? rng.range(1, 3) : 0;
                a[k].ax = rng.range(-1000, 1000); a[k].ay = rng.range(-1000, 1000);
                a[k].skill = rng.range(0, 9) < 3 ? rng.range(1, 2) : 0;
                a[k].arg = rng.range(0, 2);
            }
            Obs o = g.observe(0);
            tr.feed(o, cf.rewind_back);
            Game sim(gi, o);
            sim.step(a);
            g.step(a);
            ++total;
            if (sim.digest() == g.digest()) ++same;
        }
        CHECK(same == total, "重建后推一步与裁判一致 %d / %d", same, total);
    }
}

static void test_wall_break() {
    std::printf("[场景破坏] 障碍物挨 2 刀碎掉变平地；草丛打不坏；WALL_HP=0 打不坏\n");
    {
        Sim s(make_map(true, false, true));
        CHECK(s.g.M().nobj == 1 && s.g.whp[0] == 2, "nobj=%d hp=%lld", s.g.M().nobj, s.g.whp[0]);
        s.place(0, 7000, 6000);
        s.place(1, 3000, 11000);
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(12);
        CHECK(s.g.kn[0][0].st == KN_GROUND && s.g.kn[0][0].x == 9999, "撞墙落地 st=%lld x=%lld", s.g.kn[0][0].st, s.g.kn[0][0].x);
        CHECK(s.g.whp[0] == 1 && s.count_ev(EV_CHIP) == 1 && s.count_ev(EV_SMASH) == 0, "挨一刀 hp=%lld", s.g.whp[0]);
        CHECK(s.g.LM().at(20, 12) == C_WALL, "还剩 1 点时仍然是墙");
        s.idle(10);
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(12);
        CHECK(s.g.whp[0] == 0 && s.count_ev(EV_SMASH) == 1, "挨两刀碎 hp=%lld", s.g.whp[0]);
        CHECK(s.g.kn[0][1].st == KN_GROUND && s.g.kn[0][1].x == 9999, "打碎它的那把刀照常落地 x=%lld", s.g.kn[0][1].x);
        CHECK(s.g.LM().at(20, 12) == C_FLOOR && s.g.LM().at(20, 8) == C_FLOOR && s.g.LM().at(20, 15) == C_FLOOR, "整个障碍物变成平地");
        CHECK(s.g.p[0].wall_breaks == 1 && s.g.p[0].wall_hits == 2, "统计 breaks=%lld hits=%lld", s.g.p[0].wall_breaks, s.g.p[0].wall_hits);
        s.idle(10);
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(20);
        CHECK(s.g.kn[0][2].st == KN_GROUND && s.g.kn[0][2].x == 16000, "第三把刀从原来的墙那里飞过去 x=%lld", s.g.kn[0][2].x);
        // 人也能走过去
        s.run(20, [&](int) { s.a[0].mx = 1000; });
        CHECK(s.g.p[0].x > 11000, "人能走过原来的墙 x=%lld", s.g.p[0].x);
        // 选手那边：sync_map 把碎掉的格子换成平地
        GameInfo gi = s.g.info_for(0, 10, 1000);
        Obs o = s.g.observe(0);
        CHECK(o.nobj == 1 && o.whp[0] == 0, "观察里的耐久 n=%d hp=%lld", o.nobj, o.whp[0]);
        sync_map(gi, o);
        CHECK(gi.M().at(20, 12) == C_FLOOR && gi.M().object(20, 12) == 0, "sync_map 之后 info 里的地图是当前的");
    }
    {   // 飞回来的刀撞上去也算
        Sim s(make_map(true, false, true));
        s.place(0, 7000, 3500);   // 墙占 y 4000..8000：站在墙上沿的外面
        s.place(1, 3000, 11000);
        s.a[0].act = A_THROW; s.a[0].ax = 1000;   // 从墙的上沿外面平着飞过去
        s.idle(22);
        CHECK(s.g.kn[0][0].st == KN_GROUND && s.g.kn[0][0].x > 11000 && s.g.whp[0] == 2, "刀落在墙后面 x=%lld hp=%lld", s.g.kn[0][0].x, s.g.whp[0]);
        s.run(12, [&](int) { s.a[0].my = 1000; });   // 往下走到墙的正前方（y = 6500）
        s.a[0].skill = SK_RECALL; s.a[0].arg = 0;
        s.idle(30);
        CHECK(s.g.whp[0] == 1 && s.g.kn[0][0].st == KN_GROUND, "飞回的刀撞墙：墙掉 1 点 hp=%lld st=%lld", s.g.whp[0], s.g.kn[0][0].st);
    }
    {   // 草丛打不坏；WALL_HP = 0 的墙打不坏
        auto M = make_map(true, false, false);
        for (int y = 10; y < 14; ++y) M->c[size_t(y) * M->nx + 16] = C_GRASS;
        index_objects(*M);
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.wall_hp = 0;
        Sim s(M, cf);
        s.place(0, 7000, 6000);
        s.place(1, 3000, 11000);
        s.run(70, [&](int) { s.a[0].act = A_THROW; s.a[0].ax = 1000; });
        CHECK(s.g.p[0].n_throw == 3 && s.g.LM().at(20, 12) == C_WALL && s.count_ev(EV_SMASH) == 0, "WALL_HP=0 三刀都打不坏");
        CHECK(s.g.LM().at(16, 12) == C_GRASS, "草丛还在");
    }
}

static void test_amp() {
    std::printf("[增幅装置] 到点出现在正中、最近的人拿走、跑速 +30%%、技能冷却减半、过后再出现\n");
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0; cf.steps = 4000; cf.amp_start = 50; cf.amp_dur = 40; cf.amp_respawn = 20;
    cf.amp_hold = 1;   // 这一组先按"走到就拿"测；站满 AMP_HOLD 步的规则在 test_amp_hold
    {
        Sim s(make_map(), cf);
        s.place(0, 8000, 6000);
        s.place(1, 3000, 11000);
        s.idle(49);
        CHECK(s.g.amp_on == 0 && s.g.amp_next == 50, "第 49 步还没出现 on=%lld next=%lld", s.g.amp_on, s.g.amp_next);
        s.idle(1);
        CHECK(s.g.t == 50 && s.g.amp_on == 1 && s.g.amp_x() == 10000 && s.g.amp_y() == 6000, "第 50 步出现在正中 on=%lld", s.g.amp_on);
        s.a[0].act = A_THROW; s.a[0].ay = 1000;       // 先丢一把刀在地上，等会儿试冷却
        s.idle(6);                                     // 出手的 4 步只能半速，等它过去
        s.run(3, [&](int) { s.a[0].mx = 1000; });
        CHECK(s.g.amp_on == 1 && s.g.p[0].amp == 0, "还差一点没拿到 x=%lld", s.g.p[0].x);
        s.run(3, [&](int) { s.a[0].mx = 1000; });
        CHECK(s.g.amp_on == 0 && s.g.p[0].amp > 0 && s.count_ev(EV_AMP, 0) == 1, "走到 0.8 米内拿到 x=%lld amp=%lld", s.g.p[0].x, s.g.p[0].amp);
        const i64 tp = s.ev_time(EV_AMP, 0);
        CHECK(s.g.amp_next == tp + 1 + 40 + 20, "下一个出现的时间 next=%lld tp=%lld", s.g.amp_next, tp);
        s.run(3, [&](int) { s.a[0].mx = 1000; });
        CHECK(s.g.p[0].vx == 325, "增幅中跑速 325 vx=%lld", s.g.p[0].vx);
        s.idle(8);
        s.a[0].skill = SK_RECALL; s.a[0].arg = 0;
        s.step();
        CHECK(s.g.p[0].rcd == 29, "增幅中飞刀回溯冷却 30 步 rcd=%lld", s.g.p[0].rcd);
        Obs o = s.g.observe(1);
        CHECK(o.amp_on == 0 && o.amp_next == s.g.amp_next, "观察里的增幅装置状态");
        while (s.g.t < tp + 1 + 40) s.step();
        CHECK(s.g.p[0].amp == 0, "40 步后效果结束 amp=%lld", s.g.p[0].amp);
        s.run(3, [&](int) { s.a[0].mx = 1000; });
        CHECK(s.g.p[0].vx == 250, "结束后跑速回到 250 vx=%lld", s.g.p[0].vx);
        while (s.g.t < tp + 1 + 60) s.step();
        CHECK(s.g.amp_on == 1 && s.count_ev(EV_AMPUP) == 2, "过 20 步再出现一个 on=%lld t=%lld", s.g.amp_on, s.g.t);
    }
    {   // 两个人一样近：谁也拿不到；拿到那一刻剩下的冷却减半
        Sim s(make_map(), cf);
        s.place(0, 9500, 6000);
        s.place(1, 10500, 6000);
        s.idle(60);
        CHECK(s.g.amp_on == 1 && s.g.p[0].amp == 0 && s.g.p[1].amp == 0, "范围里有两个人：谁也拿不到 on=%lld", s.g.amp_on);
        s.g.p[0].wcd = 101;   // 假装自身回溯还有 101 步冷却
        const i64 w0 = s.g.p[0].wcd;
        s.place(1, 3000, 11000);   // 1 号离开，范围里只剩 0 号
        s.step();
        CHECK(s.g.p[0].amp > 0 && s.g.p[1].amp == 0, "范围里只剩 0 号：拿到");
        CHECK(s.g.p[0].wcd == (w0 - 1 + 1) / 2, "拿到那一刻剩下的冷却减半 %lld -> %lld", w0, s.g.p[0].wcd);
    }
}

static void test_amp_hold() {
    std::printf("[增幅装置] 要独自站满 AMP_HOLD 步；走出去清零；范围里有别人不计时\n");
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0; cf.steps = 4000; cf.amp_start = 10; cf.amp_dur = 40; cf.amp_respawn = 20;
    CHECK(cf.amp_hold == 20, "默认：站满 20 步 hold=%lld", cf.amp_hold);
    Sim s(make_map(), cf);
    s.place(0, 9600, 6000);    // 离正中 0.4 米：在范围里
    s.place(1, 3000, 11000);
    s.idle(10);
    CHECK(s.g.amp_on == 1 && s.g.p[0].hold == 0, "出现的那一步还没开始计时 hold=%lld", s.g.p[0].hold);
    s.idle(10);
    CHECK(s.g.p[0].hold == 10 && s.g.amp_on == 1, "站了 10 步 hold=%lld", s.g.p[0].hold);
    Obs o = s.g.observe(1);
    CHECK(o.p[0].hold == 10 - cf.delay, "别人看到的进度（晚 DELAY 步）hold=%lld", o.p[0].hold);
    s.place(1, 10400, 6000);   // 1 号也进来：两个人都不计时，也不清零
    s.idle(8);
    CHECK(s.g.p[0].hold == 10 && s.g.p[1].hold == 0 && s.g.amp_on == 1, "范围里有两个人：停表 %lld / %lld", s.g.p[0].hold, s.g.p[1].hold);
    s.place(1, 3000, 11000);
    s.idle(9);
    CHECK(s.g.p[0].hold == 19 && s.g.p[0].amp == 0, "1 号走了接着计时 hold=%lld", s.g.p[0].hold);
    s.place(0, 8000, 6000);    // 0 号走出范围：清零
    s.idle(1);
    CHECK(s.g.p[0].hold == 0 && s.g.amp_on == 1, "走出去清零 hold=%lld", s.g.p[0].hold);
    s.place(0, 9600, 6000);
    s.idle(19);
    CHECK(s.g.p[0].hold == 19 && s.g.p[0].amp == 0, "重新站了 19 步还没拿到");
    s.idle(1);
    CHECK(s.g.p[0].amp > 0 && s.g.p[0].hold == 0 && s.g.amp_on == 0 && s.count_ev(EV_AMP, 0) == 1, "第 20 步拿到 amp=%lld", s.g.p[0].amp);
}

static void test_wall_tiers() {
    std::printf("[场景破坏] 耐久分档：机柜 2、细长的管道墙 3、超过 4 格的每多 4 格再加 1\n");
    auto M = std::make_shared<Map>(default_map(40, 24));
    auto wall = [&](int x0, int y0, int w, int h) {
        for (int y = y0; y < y0 + h; ++y)
            for (int x = x0; x < x0 + w; ++x) M->c[size_t(y) * M->nx + x] = C_WALL;
    };
    wall(4, 4, 2, 2);     // 0：机柜 2×2
    wall(10, 4, 1, 4);    // 1：管道墙 1×4
    wall(14, 4, 1, 8);    // 2：长墙 1×8
    wall(18, 4, 3, 2);    // 3：大机柜 3×2
    wall(24, 4, 1, 1);    // 4：单格
    index_objects(*M);
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0;
    Game g(cf, M, false, 0);
    CHECK(M->nobj == 5, "nobj=%d", M->nobj);
    CHECK(g.whp[0] == 2, "机柜 2×2 = %lld", g.whp[0]);
    CHECK(g.whp[1] == 3, "管道墙 1×4 = %lld", g.whp[1]);
    CHECK(g.whp[2] == 4, "长墙 1×8 = %lld", g.whp[2]);
    CHECK(g.whp[3] == 3, "大机柜 3×2（6 格）= %lld", g.whp[3]);
    CHECK(g.whp[4] == 3, "单格（算细长）= %lld", g.whp[4]);
    CHECK(wall_max_hp(cf, *M, 2) == 4, "wall_max_hp");
}

static void test_daze() {
    std::printf("[踢击] 被踢撞上障碍物：就地眩晕 WALL_DAZE 步，会被刀命中；没撞上的不晕\n");
    {
        Sim s(make_map(true));      // 竖墙占 x 10000..10500、y 4000..8000
        s.place(0, 8000, 6000);
        s.place(1, 9000, 6000);
        s.a[0].act = A_KICK; s.a[0].ax = 1000;
        s.idle(8);
        const i64 td = s.ev_time(EV_DAZE, 1);
        CHECK(td >= 0 && s.count_ev(EV_DAZE) == 1, "应有一次眩晕 t=%lld", td);
        CHECK(s.g.p[1].st == S_STUN && s.g.p[1].vx == 0 && s.g.p[1].x == 9600, "晕在墙边 st=%lld vx=%lld x=%lld", s.g.p[1].st, s.g.p[1].vx, s.g.p[1].x);
        CHECK(s.g.p[0].dazes == 1, "记在踢的人头上 %lld", s.g.p[0].dazes);
        while (s.g.t < td + 15) { s.a[1].mx = -1000; s.step(); }
        CHECK(s.g.p[1].st == S_STUN && s.g.p[1].x == 9600, "眩晕 15 步里动不了 st=%lld x=%lld t=%lld", s.g.p[1].st, s.g.p[1].x, s.g.t - td);
        s.run(3, [&](int) { s.a[1].mx = -1000; });
        CHECK(s.g.p[1].st == S_FREE && s.g.p[1].x < 9600, "之后恢复行动 st=%lld x=%lld", s.g.p[1].st, s.g.p[1].x);
    }
    {   // 眩晕中会被刀命中
        Sim s(make_map(true));
        s.place(0, 8000, 6000);
        s.place(1, 9000, 6000);
        s.a[0].act = A_KICK; s.a[0].ax = 1000;
        s.idle(8);
        s.run(12, [&](int) { s.a[0].act = A_THROW; s.a[0].ax = 1000; });
        CHECK(!s.g.p[1].alive && s.g.p[1].cause == K_KNIFE, "踢晕后补一刀 alive=%lld", s.g.p[1].alive);
    }
    {   // 空地上被踢：不晕
        Sim s(make_map());
        s.place(0, 8000, 6000);
        s.place(1, 9000, 6000);
        s.a[0].act = A_KICK; s.a[0].ax = 1000;
        s.idle(20);
        CHECK(s.count_ev(EV_DAZE) == 0 && s.g.p[1].st == S_FREE && s.g.p[1].x > 11000, "没撞上不晕 x=%lld", s.g.p[1].x);
    }
}

static void test_anchor_public() {
    std::printf("[自身回溯] 落点对所有人公开：人藏在线缆丛里，落点照样看得见\n");
    auto M = make_map();
    for (int y = 8; y < 16; ++y)
        for (int x = 24; x < 32; ++x) M->c[size_t(y) * M->nx + x] = C_GRASS;
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0;
    Sim s(M, cf);
    s.place(0, 3000, 6000);
    s.place(1, 14000, 6000);   // 在线缆丛中间，离 0 号 11 米
    s.a[1].skill = SK_REWIND;
    s.idle(3);
    Obs o = s.g.observe(0);
    CHECK(o.p[1].vis == 0 && o.p[1].x == 0, "人看不见 vis=%lld x=%lld", o.p[1].vis, o.p[1].x);
    CHECK(o.p[1].rw_on == 1 && o.p[1].rwx == 14000 && o.p[1].rwy == 6000 && o.p[1].rw_left == s.g.p[1].rw_left,
          "落点和倒计时看得见 on=%lld x=%lld left=%lld", o.p[1].rw_on, o.p[1].rwx, o.p[1].rw_left);
}

static void test_rewind_knives() {
    std::printf("[回溯连招] REWIND_KNIVES：开始回位时把不在手里的刀一起带回来；REWIND_KV：回位期间回溯刀提速。v0.7 起默认开\n");
    CHECK(Config().rewind_knives == 1 && Config().rewind_kv == 1500, "默认开：带刀回来、回位期间刀速 1500");
    for (int on = 0; on < 2; ++on) {
        auto M = make_map();
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.rewind_knives = on;
        Sim s(M, cf);
        s.place(0, 3000, 6000);
        s.place(1, 16000, 11000);
        s.a[0].skill = SK_REWIND;
        s.idle(1);
        s.a[0].skill = SK_NONE;
        s.a[0].act = A_THROW; s.a[0].ax = 1000; s.a[0].ay = 0;   // 往右丢一把，飞到头落地
        s.idle(1);
        s.a[0].act = A_NONE;
        s.idle(40);
        CHECK(s.g.kn[0][0].st == KN_GROUND && s.g.p[0].rcd == 0, "刀落地、没用过飞刀回溯 st=%lld", s.g.kn[0][0].st);
        const i64 kx = s.g.kn[0][0].x;
        int guard = 0;
        while (s.g.p[0].st != S_REWIND && guard++ < 100) s.idle(1);
        CHECK(s.g.p[0].st == S_REWIND, "开始回位");
        if (on) {
            CHECK(s.g.kn[0][0].st == KN_BACK && s.g.kn[0][0].x < kx, "开：刀同一步起飞往回 st=%lld x=%lld", s.g.kn[0][0].st, s.g.kn[0][0].x);
            CHECK(s.g.p[0].rcd == 0, "开：不占飞刀回溯的冷却 rcd=%lld", s.g.p[0].rcd);
            s.idle(40);
            CHECK(s.g.kn[0][0].st == KN_HAND && s.g.p[0].hand == 3, "开：刀回到手里 st=%lld hand=%lld", s.g.kn[0][0].st, s.g.p[0].hand);
        } else {
            CHECK(s.g.kn[0][0].st == KN_GROUND && s.g.kn[0][0].x == kx, "关：刀留在原地 st=%lld", s.g.kn[0][0].st);
        }
    }
    {   // REWIND_KV：回位期间回溯刀每步飞 REWIND_KV
        auto M = make_map();
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.rewind_knives = 1; cf.rewind_kv = 1400; cf.rewind_dur = 20;
        Sim s(M, cf);
        s.place(0, 3000, 6000);
        s.place(1, 16000, 11000);
        s.a[0].skill = SK_REWIND;
        s.idle(1);
        s.a[0].skill = SK_NONE;
        s.a[0].act = A_THROW; s.a[0].ax = 1000; s.a[0].ay = 0;
        s.idle(1);
        s.a[0].act = A_NONE;
        int guard = 0;
        while (s.g.p[0].st != S_REWIND && guard++ < 100) s.idle(1);
        const i64 x0 = s.g.kn[0][0].x;
        s.idle(1);
        CHECK(s.g.kn[0][0].st == KN_BACK && x0 - s.g.kn[0][0].x > 1300, "回位期间每步约 1400 dx=%lld", x0 - s.g.kn[0][0].x);
    }
}

static void test_rewind_min() {
    std::printf("[原型] REWIND_MIN：挂上落点满 REWIND_MIN 步后再放一次就主动回位；不放照旧到点自动回。默认关\n");
    CHECK(Config().rewind_min == 40 && Config().rewind_t == 80 && Config().delay == 2, "默认：2 秒后可以主动回位、4 秒自动、反应 2 步");
    for (int mode = 0; mode < 3; ++mode) {   // 0 关；1 开、太早按；2 开、够时间再按
        auto M = make_map();
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.rewind_t = 80; cf.rewind_min = mode ? 40 : 0;
        CHECK(cfg_problem(cf).empty(), "参数自洽：%s", cfg_problem(cf).c_str());
        Sim s(M, cf);
        s.place(0, 3000, 6000);
        s.place(1, 16000, 11000);
        s.a[0].skill = SK_REWIND;
        s.idle(1);
        s.a[0].skill = SK_NONE;
        s.a[0].mx = 1000;
        s.idle(mode == 1 ? 20 : 45);
        CHECK(s.g.p[0].rw_on == 1 && s.g.p[0].st == S_FREE && s.g.p[0].x > 3000, "挂着落点、走开了 x=%lld", s.g.p[0].x);
        s.a[0].skill = SK_REWIND;
        s.idle(1);
        s.a[0].skill = SK_NONE;
        if (mode == 2) {
            CHECK(s.g.p[0].st == S_REWIND, "满 40 步后再按：立刻回位 st=%lld", s.g.p[0].st);
            s.idle(cf.rewind_dur);
            CHECK(s.g.p[0].st == S_FREE && s.g.p[0].x == 3000 && s.g.p[0].rw_on == 0 && s.g.p[0].wcd > 0, "回到落点、开始冷却 x=%lld", s.g.p[0].x);
        } else {
            CHECK(s.g.p[0].st == S_FREE && s.g.p[0].rw_on == 1, "%s：不回位 st=%lld", mode ? "不满 40 步" : "关着", s.g.p[0].st);
            int guard = 0;
            while (s.g.p[0].st != S_REWIND && guard++ < 100) s.idle(1);
            CHECK(s.g.p[0].st == S_REWIND && s.g.t >= 80 && s.g.t <= 83, "到 80 步自动回位 t=%lld", s.g.t);
        }
    }
}

static void test_overload() {
    std::printf("[过载] 拿到增幅装置：先无敌 AMP_SAFE 步（刀打不中、踢不动，自己照常能出手），跑速 +50%%，冲刺冷却也减半\n");
    Config d;
    CHECK(d.amp_speed == 150 && d.amp_safe == 20 && d.amp_dash == 1 && d.amp_throw == 1 && d.amp_cd == 50 && d.amp_dur == 300, "默认值");
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.amp_start = 5; cf.amp_hold = 1; cf.amp_dur = 200;
    cf.amp_speed = 150; cf.amp_dash = 1; cf.amp_safe = 20;
    Sim s(make_map(), cf);
    s.place(0, 10000, 6000);       // 0 号就站在正中
    s.place(1, 10000, 9000);       // 1 号在下方 3 米
    while (s.g.p[0].amp == 0 && s.g.t < 30) s.step();
    CHECK(s.g.p[0].amp == 200 && s.count_ev(EV_AMP, 0) == 1, "拿到 amp=%lld", s.g.p[0].amp);
    CHECK(s.g.invuln(0) && !s.g.invuln(1), "拿到后无敌");
    s.a[1].act = A_THROW; s.a[1].ax = 0; s.a[1].ay = -1000;       // 1 号朝 0 号丢刀：起手 2 步，飞 3 米约 5 步
    s.step();
    s.a[1].act = A_NONE;
    s.a[0].act = A_THROW; s.a[0].ax = 1000; s.a[0].ay = 0;        // 无敌中照常能出手
    s.step();
    s.a[0].act = A_NONE;
    CHECK(s.g.p[0].st == S_THROW, "无敌中可以出手 st=%lld", s.g.p[0].st);
    s.idle(12);
    CHECK(s.g.p[0].alive && s.count_ev(EV_HIT) == 0, "无敌的 20 步里刀打不中");
    CHECK(s.g.invuln(0), "第 14 步还在无敌 amp=%lld", s.g.p[0].amp);
    while (s.g.p[0].amp > 180) s.step();
    CHECK(!s.g.invuln(0) && s.g.p[0].amp == 180, "20 步后无敌结束 amp=%lld", s.g.p[0].amp);
    s.a[0].act = A_DASH; s.a[0].ax = -1000; s.a[0].ay = 0;
    s.step();
    s.a[0].act = A_NONE;
    CHECK(s.g.p[0].cd == (cf.dash_cd + 1) / 2 || s.g.p[0].cd == (cf.dash_cd + 1) / 2 - 1, "过载中冲刺冷却减半 cd=%lld（平时 %lld）", s.g.p[0].cd, cf.dash_cd);
    s.idle(30);
    s.run(4, [&](int) { s.a[0].mx = 1000; });
    CHECK(s.g.p[0].vx == 375, "过载中跑速 375 vx=%lld", s.g.p[0].vx);
    // 拿到那一刻剩下的冲刺冷却也减半
    Sim s2(make_map(), cf);
    s2.place(0, 10000, 6000);
    s2.place(1, 3000, 11000);
    s2.g.p[0].cd = 100;
    while (s2.g.p[0].amp == 0 && s2.g.t < 30) s2.step();
    CHECK(s2.g.p[0].cd > 40 && s2.g.p[0].cd <= 50, "拿到时剩下的冲刺冷却减半 cd=%lld", s2.g.p[0].cd);
}

static void test_rewind_pre() {
    std::printf("[主动回位的预兆] REWIND_PRE：按下后倒计时改成 REWIND_PRE 步，到点才开始回位。默认 0\n");
    CHECK(Config().rewind_pre == 0, "默认关");
    auto M = make_map();
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.rewind_t = 80; cf.rewind_min = 40; cf.rewind_pre = 3;
    CHECK(cfg_problem(cf).empty(), "参数自洽：%s", cfg_problem(cf).c_str());
    Sim s(M, cf);
    s.place(0, 3000, 6000);
    s.place(1, 16000, 11000);
    s.a[0].skill = SK_REWIND;
    s.idle(1);
    s.a[0].skill = SK_NONE;
    s.a[0].mx = 1000;
    s.idle(45);
    s.a[0].skill = SK_REWIND;
    s.idle(1);
    s.a[0].skill = SK_NONE;
    CHECK(s.g.p[0].st == S_FREE && s.g.p[0].rw_on == 1 && s.g.p[0].rw_left == 2, "按下后没有立刻回位，倒计时变成 3（本步末已减 1）left=%lld", s.g.p[0].rw_left);
    Obs o = s.g.observe(1);
    CHECK(o.p[0].rw_left == 2, "别人看得见倒计时变小 left=%lld", o.p[0].rw_left);
    s.idle(2);
    CHECK(s.g.p[0].st == S_FREE, "第 2 步还没回位");
    s.idle(1);
    CHECK(s.g.p[0].st == S_REWIND, "按下后第 3 步开始回位 st=%lld", s.g.p[0].st);
}

static void test_los() {
    std::printf("[视线] LOS_WALL、LOS_GRASS：障碍物和线缆丛挡视线。v0.8 起默认开\n");
    CHECK(Config().los_wall == 1 && Config().los_grass == 1, "v0.8 起默认开");
    {   // 障碍物：x = 10000..10500 有一道竖墙（y 4000..8000）
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.los_wall = 1;
        Sim s(make_map(true), cf);
        s.place(0, 3000, 6000);
        s.place(1, 14000, 6000);
        CHECK(!s.g.can_see(0, 1) && !s.g.can_see(1, 0), "隔着障碍物互相看不见");
        s.g.p[1].expose = 10;
        CHECK(!s.g.can_see(0, 1), "障碍物后面的人出过手也看不见");
        s.g.p[1].expose = 0;
        Obs o = s.g.observe(0);
        CHECK(o.p[1].vis == 0 && o.p[1].x == 0, "观察里看不见 vis=%lld x=%lld", o.p[1].vis, o.p[1].x);
        s.place(1, 14000, 10500);   // 连线在墙那一列的高度是 8.9 米左右，墙只到 8 米
        CHECK(s.g.can_see(0, 1) && s.g.can_see(1, 0), "绕出墙角就互相看见");
        cf.los_wall = 0;
        Sim s2(make_map(true), cf);
        s2.place(0, 3000, 6000);
        s2.place(1, 14000, 6000);
        CHECK(s2.g.can_see(0, 1) && s2.g.can_see(1, 0), "开关关着：隔着障碍物照样看得见");
    }
    {   // 被打碎的障碍物不再挡视线
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.los_wall = 1; cf.wall_hp = 1; cf.wall_thin = 0; cf.wall_big = 0;
        Sim s(make_map(true, false, true), cf);
        s.place(0, 3000, 6000);
        s.place(1, 14000, 6000);
        CHECK(!s.g.can_see(0, 1), "障碍物还在：看不见");
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(30);
        CHECK(s.g.whp[0] <= 0, "障碍物被打碎了 whp=%lld", s.g.whp[0]);
        CHECK(s.g.can_see(0, 1) && s.g.can_see(1, 0), "碎了以后互相看得见");
    }
    {   // 过载期间单向全图视野（AMP_VISION）
        CHECK(Config().amp_vision == 0, "AMP_VISION 默认关");
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.los_wall = 1; cf.amp_vision = 1;
        Sim s(make_map(true), cf);
        s.place(0, 3000, 6000);
        s.place(1, 14000, 6000);
        CHECK(!s.g.can_see(0, 1) && !s.g.can_see(1, 0), "没过载：隔着障碍物互相看不见");
        s.g.p[0].amp = 100;
        CHECK(s.g.can_see(0, 1), "0 号过载中：隔着障碍物也看得见 1 号");
        CHECK(!s.g.can_see(1, 0), "单向：1 号照样看不见 0 号");
        s.g.p[0].amp = 0;
        CHECK(!s.g.can_see(0, 1), "过载结束：又看不见了");
    }
    {   // 线缆丛：x = 12000..14000、y = 4000..8000 一片
        auto M = make_map();
        for (int y = 8; y < 16; ++y)
            for (int x = 24; x < 28; ++x) M->c[size_t(y) * M->nx + x] = C_GRASS;
        Config cf;
        legacy(cf);
        cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.los_grass = 1;
        Sim s(M, cf);
        s.place(0, 3000, 6000);
        s.place(1, 17000, 6000);    // 1 号站在线缆丛后面的空地上
        CHECK(!s.g.can_see(0, 1) && !s.g.can_see(1, 0), "隔着线缆丛互相看不见");
        s.g.p[1].expose = 10;
        CHECK(s.g.can_see(0, 1), "线缆丛后面的人出过手就暴露");
        s.g.p[1].expose = 0;
        s.place(0, 11800, 6000);    // 贴着线缆丛：整片都在 2.5 米以内
        CHECK(s.g.can_see(0, 1), "贴近线缆丛就看得穿");
        CHECK(!s.g.can_see(1, 0), "对面离得远，照样看不穿");
        s.place(0, 13000, 6000);    // 0 号站进线缆丛
        CHECK(s.g.can_see(0, 1), "丛里的人看得见外面");
        CHECK(!s.g.can_see(1, 0), "外面看不见丛里的人");
        cf.los_grass = 0;
        Sim s2(M, cf);
        s2.place(0, 3000, 6000);
        s2.place(1, 17000, 6000);
        CHECK(s2.g.can_see(0, 1) && s2.g.can_see(1, 0), "开关关着：线缆丛后面的人照样看得见");
    }
}

static void test_rewind_back() {
    std::printf("[自身回溯 v0.8] REWIND_BACK：随时回到 N 步以前；REWIND_ANY：硬直中也能放。v0.8 起默认 60 步、能放\n");
    CHECK(Config().rewind_back == 60 && Config().rewind_any == 1 && Config().rewind_cd == 200, "v0.8 默认值");
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0; cf.rewind_back = 60; cf.rewind_cd = 200;
    {
        Sim s(make_map(), cf);
        s.place(0, 1500, 6000);
        s.place(1, 3000, 11000);
        i64 xs[200] = {};
        for (int i = 0; i < 66; ++i) { s.a[0].mx = 1000; s.step(); xs[i + 1] = s.g.p[0].x; }   // xs[i] = 第 i 步末的位置
        xs[0] = 1500;
        CHECK(s.g.p[0].rw_on == 0 && s.g.p[0].rwx == xs[6], "平时没有落点，rwx 一直是 60 步前的位置 rwx=%lld 应为 %lld", s.g.p[0].rwx, xs[6]);
        CHECK(s.count_ev(EV_REWIND, 0) == 0, "不按就不会回位");
        s.a[0].skill = SK_REWIND; s.a[0].mx = 1000;
        s.step();   // 第 67 步：按下的这一步就开始倒放
        CHECK(s.g.p[0].st == S_REWIND && s.g.p[0].rw_on == 1 && s.g.p[0].rwx == xs[6], "按下立刻回位，落点是 60 步前 st=%lld rwx=%lld", s.g.p[0].st, s.g.p[0].rwx);
        CHECK(s.g.invuln(0), "回位中无敌");
        s.idle(int(cf.rewind_dur) - 1);
        CHECK(s.g.p[0].st == S_FREE && s.g.p[0].x == xs[6] && s.g.p[0].y == 6000, "10 步后落在 60 步前的位置 x=%lld 应为 %lld", s.g.p[0].x, xs[6]);
        CHECK(s.g.p[0].wcd >= 198 && s.g.p[0].rw_on == 0, "冷却从落地算 200 步 wcd=%lld", s.g.p[0].wcd);
        s.a[0].skill = SK_REWIND;
        s.step();
        CHECK(s.g.p[0].st == S_FREE && s.count_ev(EV_REWIND, 0) == 1, "冷却中按了没用");
        // 开局不满 60 步：回到出生的位置
        for (int i = 0; i < 10; ++i) { s.a[1].my = -1000; s.step(); }
        CHECK(s.g.p[1].rwx == 3000 && s.g.p[1].rwy == 11000, "走得不够久：落点是最早记下的位置");
    }
    {   // 影子（N 步前的位置）只有当时就看得见他的人才知道：隔着墙看不见，绕出来以后要再过 N 步才看得到影子
        Config c2 = cf;
        c2.los_wall = 1;
        Sim s(make_map(true), c2);     // x = 10000..10500 有一道竖墙（y 4000..8000）
        s.place(0, 3000, 6000);
        s.place(1, 14000, 6000);       // 1 号在墙后面
        s.idle(70);                    // 站满 N 步以上（开局的出生点人人都知道，那一点不算）
        Obs o = s.g.observe(0);
        CHECK(o.p[1].vis == 0 && o.p[1].rwx == 0 && o.p[1].rwy == 0, "看不见的人：影子也不公开 vis=%lld rwx=%lld", o.p[1].vis, o.p[1].rwx);
        for (int i = 0; i < 18; ++i) { s.a[1].my = 1000; s.step(); }   // 往下走 4.5 米，绕出墙角（墙只到 y = 8000）
        o = s.g.observe(0);
        CHECK(o.p[1].vis == 1 && o.p[1].rwx == 0 && o.p[1].rwy == 0, "刚露面：人看得见，影子还看不见 vis=%lld rwx=%lld", o.p[1].vis, o.p[1].rwx);
        CHECK(s.g.observe(1).p[1].rwx == 14000, "自己的影子自己一直知道");
        s.idle(int(c2.rewind_back) + 1);
        o = s.g.observe(0);
        CHECK(o.p[1].vis == 1 && o.p[1].rwx == s.g.p[1].rwx && o.p[1].rwx != 0, "一直看着满 N 步：影子看得见了 rwx=%lld", o.p[1].rwx);
        // 他按下回溯：正在回位的人，落点看得见
        s.a[1].skill = SK_REWIND;
        s.step();
        o = s.g.observe(0);
        CHECK(o.p[1].rw_on == 1 && o.p[1].rwx == s.g.p[1].rwx, "回位中：落点看得见");
    }
    {   // 选手这边按观察记的路线和裁判逐点相同，回位落地以后也是
        Sim s(make_map(), cf);
        s.place(0, 1500, 6000);
        s.place(1, 3000, 11000);
        PathTracker tr;
        bool same = true;
        for (int i = 0; i < 120; ++i) {
            Obs o = s.g.observe(0);
            tr.feed(o, cf.rewind_back);
            if (s.g.p[0].st != S_REWIND && i > 0) {
                if (o.p[0].hn != s.g.p[0].hn && !(s.g.p[0].hn == 0 && o.p[0].hn == 1)) same = false;   // 刚落地那一步裁判还没开始记，选手这边先记了落点
                for (i64 j = 0; j < imin(o.p[0].hn, s.g.p[0].hn); ++j)
                    if (o.p[0].hx[j] != s.g.p[0].hx[j] || o.p[0].hy[j] != s.g.p[0].hy[j]) same = false;
            }
            s.a[0].mx = (i / 15) % 2 ? -1000 : 1000;
            s.a[0].my = 300;
            if (i == 40) s.a[0].skill = SK_REWIND;
            s.step();
        }
        CHECK(s.count_ev(EV_LAND, 0) == 1, "中途回过一次位");
        CHECK(same, "选手记的路线和裁判一致（含回位落地之后）");
    }
    {   // 开局冷却 REWIND_START
        CHECK(Config().rewind_start == 100 && Config().rewind_uses == 0, "REWIND_START 默认 100（5 秒）、不限次数");
        Config c5 = cf;
        c5.rewind_start = 30;
        Sim s(make_map(), c5);
        CHECK(s.g.p[0].wcd == 30 && s.g.p[1].wcd == 30, "开局带着冷却 wcd=%lld", s.g.p[0].wcd);
        for (int i = 0; i < 10; ++i) { s.a[0].mx = 1000; s.step(); }
        s.a[0].skill = SK_REWIND;
        s.step();
        CHECK(s.count_ev(EV_REWIND, 0) == 0, "冷却没好：按了没用");
        s.idle(25);
        s.a[0].skill = SK_REWIND;
        s.step();
        CHECK(s.count_ev(EV_REWIND, 0) == 1, "过了开局冷却就能用");
    }
    {   // 每局次数上限 REWIND_USES：用完以后 wcd 一直是 REWIND_SPENT，再按没用
        CHECK(Config().rewind_uses == 0, "REWIND_USES 默认不限");
        Config c3 = cf;
        c3.rewind_uses = 2; c3.rewind_cd = 20;
        Sim s(make_map(), c3);
        s.place(0, 1500, 6000);
        s.place(1, 3000, 11000);
        for (int r = 0; r < 3; ++r) {
            for (int i = 0; i < 40; ++i) { s.a[0].mx = 1000; s.step(); }   // 每次回位都回到左边，所以一直往右走就行
            s.a[0].skill = SK_REWIND;
            s.idle(14);
            if (r == 0) CHECK(s.count_ev(EV_REWIND, 0) == 1 && s.g.p[0].wcd < 100, "第 1 次：照常冷却 wcd=%lld", s.g.p[0].wcd);
            if (r == 1) CHECK(s.count_ev(EV_REWIND, 0) == 2 && s.g.p[0].wcd == REWIND_SPENT, "第 2 次用完：wcd = REWIND_SPENT（%lld）", s.g.p[0].wcd);
            if (r == 2) CHECK(s.count_ev(EV_REWIND, 0) == 2 && s.g.p[0].wcd == REWIND_SPENT, "第 3 次按了没用，wcd 不变");
        }
        CHECK(s.g.observe(1).p[0].wcd == REWIND_SPENT, "别人也看得到他用完了");
    }
    {   // 出手硬直中：REWIND_ANY=0 放不出来，=1 能放
        for (int any = 0; any < 2; ++any) {
            cf.rewind_any = any;
            Sim s(make_map(), cf);
            s.place(0, 3000, 6000);
            s.place(1, 3000, 11000);
            for (int i = 0; i < 30; ++i) { s.a[0].mx = 1000; s.step(); }
            s.a[0].act = A_THROW; s.a[0].ax = 1000;
            s.step();
            CHECK(s.g.p[0].st == S_THROW, "起手中");
            s.a[0].skill = SK_REWIND;
            s.step();
            CHECK((s.g.p[0].st == S_REWIND) == (any == 1), "REWIND_ANY=%d：起手中%s st=%lld", any, any ? "能放" : "放不出来", s.g.p[0].st);
        }
    }
}

static void test_score() {
    std::printf("[计分] 击杀 = SCORE_KILL + 手法加成（只取一项）；名次分在结束时另算；打满时限活着的人不拿名次分\n");
    Config cf;
    legacy(cf);
    cf.spawn_jit = 0; cf.steps = 4000; cf.delay = 0;
    auto setup = [&](Sim& s) { s.place(0, 3000, 6000); s.place(1, 6000, 6000); };
    {   // 直线刀
        Sim s(make_map(), cf);
        setup(s);
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(14);
        i64 rs[MAXP];
        s.g.rank_scores(rs);
        CHECK(!s.g.p[1].alive && s.g.p[0].score == 2 && s.g.p[0].how[0] == 1, "直线刀 2 分 score=%lld", s.g.p[0].score);
        CHECK(rs[0] == 2 && rs[1] == 0, "一对一赢了名次分 2，输了 0：%lld %lld", rs[0], rs[1]);
        CHECK(s.count_ev(EV_SCORE, 0) == 1, "有 SCORE 事件");
        CHECK(replay_end(s.g).find("SCORE 0 4 2 2 1 0 0 0 0 0") != std::string::npos, "回放结尾有 SCORE 行：%s", replay_end(s.g).c_str());
    }
    for (int sweep = 0; sweep < 2; ++sweep) {   // 飞刀回溯的刀 / 回位带回来的刀
        Sim s(make_map(), cf);
        setup(s);
        Knife& D = s.g.kn[0][0];
        D.st = KN_BACK; D.x = 9000; D.y = 6000; D.sweep = sweep;
        s.idle(8);
        CHECK(!s.g.p[1].alive && s.g.p[0].score == 3 && s.g.p[0].how[sweep ? 2 : 1] == 1, "%s 3 分 score=%lld", sweep ? "回位带刀" : "飞刀回溯", s.g.p[0].score);
    }
    for (int back = 0; back < 2; ++back) {      // 对手还在被自己踢中的硬直里：直线刀 +2，回溯刀 +3
        Sim s(make_map(), cf);
        setup(s);
        s.g.p[1].st = S_STUN; s.g.p[1].timer = 30; s.g.p[1].kicked_by = 0;
        if (back) {
            Knife& D = s.g.kn[0][0];
            D.st = KN_BACK; D.x = 9000; D.y = 6000;
        } else {
            s.a[0].act = A_THROW; s.a[0].ax = 1000;
        }
        s.idle(14);
        CHECK(!s.g.p[1].alive && s.g.p[0].score == (back ? 5 : 4) && s.g.p[0].how[back ? 5 : 4] == 1, "%s score=%lld", back ? "踢到回溯刀上 5 分" : "踢中后补刀 4 分", s.g.p[0].score);
    }
    for (int order = 0; order < 2; ++order) {   // 同一步两把刀（一把直线、一把回溯）打中同一个人：取加成高的，和刀的编号无关
        Sim s(make_map(), cf);
        setup(s);
        Knife& A = s.g.kn[0][order ? 1 : 0];
        Knife& B = s.g.kn[0][order ? 0 : 1];
        A.st = KN_OUT; A.x = 5400; A.y = 6000; A.vx = 1000; A.vy = 0; A.left = 3000;   // 下一步飞到 6000
        B.st = KN_BACK; B.x = 6700; B.y = 6000;                                         // 下一步飞回到 6000
        s.idle(2);
        CHECK(!s.g.p[1].alive && s.g.p[0].score == 3, "两把刀同一步命中：按飞刀回溯算 3 分（刀槽顺序 %d）score=%lld", order, s.g.p[0].score);
    }
    {   // 改了分值以后"只取最高的一项"仍然成立
        Config c4 = cf;
        c4.score_recall = 5; c4.score_kickback = 1;
        Sim s(make_map(), c4);
        setup(s);
        s.g.p[1].st = S_STUN; s.g.p[1].timer = 30; s.g.p[1].kicked_by = 0;
        Knife& D = s.g.kn[0][0];
        D.st = KN_BACK; D.x = 9000; D.y = 6000;
        s.idle(14);
        CHECK(!s.g.p[1].alive && s.g.p[0].score == 7, "回溯刀加成比踢击连招高时取回溯刀的：score=%lld", s.g.p[0].score);
    }
    {   // 被别人踢的不算踢击连招
        Sim s(make_map(), cf);
        setup(s);
        s.g.p[1].st = S_STUN; s.g.p[1].timer = 30; s.g.p[1].kicked_by = 1;
        s.a[0].act = A_THROW; s.a[0].ax = 1000;
        s.idle(14);
        CHECK(!s.g.p[1].alive && s.g.p[0].score == 2, "不是自己踢的：只算直线刀 score=%lld", s.g.p[0].score);
    }
    {   // 踢下坑：x = 15000..17000 是坑
        Sim s(make_map(false, true), cf);
        s.place(0, 12700, 6000);
        s.place(1, 13800, 6000);   // 滑行约 2.8 米，停在坑里
        s.a[0].act = A_KICK; s.a[0].ax = 1000;
        s.idle(20);
        CHECK(!s.g.p[1].alive && s.g.p[1].cause == K_FALL && s.g.p[0].score == 3 && s.g.p[0].how[3] == 1, "踢下坑 3 分 score=%lld cause=%lld", s.g.p[0].score, s.g.p[1].cause);
    }
    {   // 打满时限：都活着，谁也没有名次分
        Config c2 = cf;
        c2.steps = 6;
        Sim s(make_map(), c2);
        setup(s);
        s.idle(8);
        i64 rs[MAXP];
        s.g.rank_scores(rs);
        CHECK(s.g.over && rs[0] == 0 && rs[1] == 0, "时限平局名次分 0：%lld %lld", rs[0], rs[1]);
    }
    {   // 四人局名次分 3 / 2 / 1 / 0；同一步出局的并列平分（向下取整）；打满时限活着的人 0
        Sim s(make_map(), 1);
        for (int k = 0; k < 4; ++k) s.place(k, 3000 + 4000 * k, 3000);
        s.g.p[3].alive = 0; s.g.p[3].dead_t = 10;
        s.g.p[2].alive = 0; s.g.p[2].dead_t = 20;
        s.g.p[1].alive = 0; s.g.p[1].dead_t = 30;
        i64 rs[MAXP];
        s.g.rank_scores(rs);
        CHECK(rs[0] == 3 && rs[1] == 2 && rs[2] == 1 && rs[3] == 0, "3/2/1/0：%lld %lld %lld %lld", rs[0], rs[1], rs[2], rs[3]);
        s.g.p[2].dead_t = 30;   // 2 号和 1 号同一步出局：并列第 2，各拿 (2 + 1) / 2 = 1
        s.g.rank_scores(rs);
        CHECK(rs[0] == 3 && rs[1] == 1 && rs[2] == 1 && rs[3] == 0, "并列：%lld %lld %lld %lld", rs[0], rs[1], rs[2], rs[3]);
        s.g.p[1].alive = 1; s.g.p[1].dead_t = -1;   // 两人活到时限
        s.g.rank_scores(rs);
        CHECK(rs[0] == 0 && rs[1] == 0 && rs[2] == 0 && rs[3] == 0, "打满时限：所有人的名次分都是 0（已经出局的也一样）：%lld %lld %lld %lld", rs[0], rs[1], rs[2], rs[3]);
        // 自己掉下去的不拿名次分：只剩 0、1 号时 1 号自己跳坑 —— 0 号照拿第 1 名的 3 分，1 号 0 分（被人踢下去的照拿）
        s.g.p[1].alive = 0; s.g.p[1].dead_t = 40; s.g.p[1].cause = K_FALL; s.g.p[1].killer = -1;
        s.g.rank_scores(rs);
        CHECK(rs[0] == 3 && rs[1] == 0 && rs[2] == 1 && rs[3] == 0, "自己掉下去的名次分 0：%lld %lld %lld %lld", rs[0], rs[1], rs[2], rs[3]);
        s.g.p[1].killer = 0;
        s.g.rank_scores(rs);
        CHECK(rs[0] == 3 && rs[1] == 2 && rs[2] == 1 && rs[3] == 0, "被踢下去的照拿名次分：%lld %lld %lld %lld", rs[0], rs[1], rs[2], rs[3]);
        CHECK(Config().score_self == 0, "SCORE_SELF 默认 0");
    }
}

static void test_defaults() {
    std::printf("[默认数值] v0.8：刀速 750、起手 5 步、踢程 1.7 米、机柜 1 刀碎、眩晕阈值 125、过载装置第 200 步出现\n");
    Config cf;
    CHECK(cf.knife_v == 750 && cf.throw_pre == 5 && cf.kick_reach == 1700 && cf.wall_hp == 1 && cf.daze_v == 125 && cf.amp_start == 200 &&
          cf.amp_hold == 20 && cf.wall_daze == 15 && cf.steps == 1800, "默认值");
    CHECK(cfg_problem(cf).empty(), "默认值自洽：%s", cfg_problem(cf).c_str());
    // 用默认值走一遍出刀：第 5 步末出刀，之后每步 750
    auto M = make_map();
    cf.spawn_jit = 0;
    Sim s(M, cf);
    s.place(0, 3000, 6000);
    s.place(1, 3000, 11000);
    s.a[0].act = A_THROW; s.a[0].ax = 1000;
    s.idle(4);
    CHECK(s.g.kn[0][0].st == KN_HAND && s.g.p[0].st == S_THROW, "起手第 4 步还没出刀 st=%lld", s.g.p[0].st);
    s.idle(1);
    CHECK(s.g.kn[0][0].st == KN_OUT && s.g.kn[0][0].x == 3000, "第 5 步末出刀");
    s.idle(1);
    CHECK(s.g.kn[0][0].x == 3750, "每步 750 x=%lld", s.g.kn[0][0].x);
    // 默认耐久：机柜 1、管道墙 2
    auto W = std::make_shared<Map>(default_map(40, 24));
    for (int y = 4; y < 6; ++y) for (int x = 4; x < 6; ++x) W->c[size_t(y) * W->nx + x] = C_WALL;
    for (int y = 4; y < 8; ++y) W->c[size_t(y) * W->nx + 10] = C_WALL;
    index_objects(*W);
    Game g(Config(), W, false, 0);
    CHECK(g.whp[0] == 1 && g.whp[1] == 2, "机柜 %lld、管道墙 %lld", g.whp[0], g.whp[1]);
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    test_throw();
    test_hit();
    test_recall();
    test_recall_kill_and_wall();
    test_clash();
    test_rewind();
    test_rewind_safe_window();
    test_anchor_public();
    test_kick_and_save();
    test_anchor_collapsed();
    test_recall_follows_rewind();
    test_owner_death();
    test_wall_break();
    test_wall_tiers();
    test_rewind_knives();
    test_rewind_min();
    test_rewind_pre();
    test_overload();
    test_los();
    test_score();
    test_rewind_back();
    test_defaults();
    test_amp();
    test_amp_hold();
    test_daze();
    test_determinism();
    std::printf("\n通过 %d 项，失败 %d 项\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
