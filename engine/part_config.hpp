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

