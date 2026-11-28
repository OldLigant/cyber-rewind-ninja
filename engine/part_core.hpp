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

