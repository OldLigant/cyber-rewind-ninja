// ninja.hpp：逆刃（NIREN）のルールエンジン（ルールの唯一の正式な実装）+ マップファイルの読み書き + 入出力プロトコル + リプレイ + 選手用の便利な関数 + 選手のメインループ
//
// meow-ai-arena 第11回（ブーメランのゲーム）の dart.hpp（MIT ライセンス、https://github.com/chen-006/meow-ai-arena）を改造したもの：
// 整数の関数、マップ、壁との衝突、移動、蹴り、ダッシュ、崩落、反応の遅れはそのまま。ブーメランは1人3本の投げナイフになり、呼び戻しと巻き戻しの2つのスキルを追加、斬りつけと拾う動作は廃止。
// このファイルは src/build_header.py が複数のソースをつなげて作る。ルールを変えるときは src/ の各部分を変える。
//
// C++17、中心部分は標準ライブラリだけに依存するヘッダ1つ。審判 arena.exe も選手のプログラムもこれを #include する：
//   選手は decide(const Obs&) を持つ構造体を書き、ファイルの最後に NINJA_MAIN(構造体名) と書けばよい。メインループとプロトコルの読み書きは全部ここにある。
//   選手が自分のプログラムの中で ninja::Game を使ってシミュレーションすることもできる（Game(info(), obs) で今の局面から作る）。ルールは審判とまったく同じコード
//   （見えない相手は別：シミュレーションの中には存在しないので、自分で補う必要がある）。
//
// 座標：x は右、y は下（マップの文字の列・行と同じ向き）。整数で、長さ 1000 = 1メートル、マスの1辺 CELL = 500。
// 時間：毎秒20ステップ。速さ：1ステップあたりの距離（250 = 毎ステップ0.25メートル = 5メートル/秒）。
// 角度（向き face にだけ使う）：36000 = 1周、0 = +x、9000 = +y。方向はすべて整数ベクトルで表す。
//
// 整数の決まり：すべて64ビット符号付き整数。rdiv は四捨五入（.5 は0から遠いほうへ）、isqrt は切り捨て。
// 浮動小数点は使わず、試合中にランダム要素はない（シードは出現位置のずれにだけ使う）。シード、パラメータ、行動が同じなら、結果はビット単位で同じ。
//
// 反応の遅れ：プログラムに見える他の選手（味方も）とそのナイフは DELAY ステップ前の姿で、自分と自分のナイフは今の姿（Game::observe）。
//
// 1ステップの処理順（Game::step）：
//   1 巻き戻しの時間が来た人が戻り始める → スキルを使い、新しい行動を始める → 2 移動（壁、ダッシュ、蹴られた滑り、巻き戻しの逆再生を含む）→ 3 人同士の押し合い、通った道の記録
//   → 4 タイマーが来た行動が有効になる（ナイフを放つ、蹴り、巻き戻しの着地）→ 5 ナイフ（指定されたものの待ち時間と飛び立ち、移動、ナイフ同士の衝突、命中、落下、キャッチ）
//   → 5c ナイフが当たった障害物の耐久が減り、壊れる（次のステップから邪魔にならない）→ 6 蹴られた人が滑り始める → 7 奈落への落下 → 8 脱落がまとめて有効になる
//   → 9 各タイマー、オーバーロード装置の獲得、装置の出現、終了の判定
//
// 障害物への蹴り飛ばし（v0.5）：蹴られて滑っている人が障害物にぶつかると（失った速度 ≥ DAZE_V）、その場で WALL_DAZE ステップの間スタンする：動けず、攻撃できず、ナイフには当たり、もう一度蹴られることはない。
// 壊れるフィールド（v0.4）：つながった壁のマスを1つの障害物とし、それぞれ耐久は WALL_HP（細長いものは + WALL_THIN、4マスを超えると4マスごとに + WALL_BIG）。飛んでいるナイフ（投げたものも戻るものも）が当たると、ナイフはその場に落ち、
// 障害物の耐久が1減り、0になると全体が壊れて床になる。草むら（煙）は壊れない。既定では崩落なし（マップファイルに COLLAPSE があるときだけ崩れる）。
// オーバーロード装置（v0.4 / v0.5）：第 AMP_START ステップから、マップのちょうど中央に装置が1つ出る。AMP_R 以内に1人で AMP_HOLD ステップ立ち続けた人が獲得し（範囲にほかの人がいる間は進まない）、オーバーロードに入る：最初の AMP_SAFE ステップは無敵、その後 AMP_DUR ステップの間、走る速さ × AMP_SPEED%、
// 呼び戻し・巻き戻し・ダッシュのクールダウン × AMP_CD%（v0.7）。獲得から AMP_DUR + AMP_RESPAWN ステップ後にまた1つ出る。第 STEPS ステップまでに勝敗が決まらなければ引き分け。
//
// 一撃で脱落：他人のナイフに当たるか、中心が奈落の上で止まると（崩れた場所、場外を含む）脱落する。
// 巻き戻しの連係（v0.7）：巻き戻しが始まるステップで、手にないナイフすべて（落ちているもの、飛んでいるもの、指定済みのもの）が、すぐに持ち主を追って戻るナイフに変わる（REWIND_KNIVES）。
// 呼び戻しのクールダウンは使わず、遅れもない。巻き戻し中は、戻ってくる途中のナイフが毎ステップ REWIND_KV で飛ぶ（普段の RECALL_V より速く、逆再生中の本人に追いつける）。
// 巻き戻し（st = 7）：巻き戻し中と、着地後 REWIND_SAFE ステップは無敵（ナイフにも蹴りにも当たらない）。着地後のその間は、投げも蹴りもできない。
//
// 注意：このファイルは <windows.h> のマクロとぶつかる min / max / near / far / small などの名前をわざと使っていない。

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

// 今のスレッドの CPU 時間（100ns 単位）。選手が自分の探索を抑えるための補助で、ゲームの物理には関係しない。失敗したとき・Windows 以外では -1 を返す。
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
constexpr int MAXOBJ = 64;         // 1つのマップの障害物の最大数（つながった壁のマスは1つと数える）
constexpr int MAX_DELAY = 20;      // DELAY の上限（ステップ）
constexpr int MAXP = 8;            // 1試合の最大人数
constexpr int MAXK = 5;            // 1人の最大ナイフ数（KNIVES の上限）
constexpr int MAXH = 128;          // 巻き戻し用に記録する道の点の最大数（REWIND_T の上限 + 2）
constexpr i64 TICKS = 20;          // 1秒あたりのステップ数
constexpr i64 FULL = 36000;        // 1周
constexpr i64 CELL = 500;          // マスの1辺（ミリメートル）。プログラムにマスの大きさを直接書き込まないこと
constexpr i64 UNIT = 1000;         // 単位ベクトルの長さ

// ------------------------------------------------------------------ 整数の関数

inline i64 iabs(i64 v) { return v < 0 ? -v : v; }
inline i64 imin(i64 a, i64 b) { return a < b ? a : b; }
inline i64 imax(i64 a, i64 b) { return a > b ? a : b; }
inline i64 iclamp(i64 v, i64 lo, i64 hi) { return v < lo ? lo : (v > hi ? hi : v); }
// 四捨五入の割り算（b > 0。ちょうど半分なら0から遠いほうへ）
inline i64 rdiv(i64 a, i64 b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }
// 切り下げの割り算（b > 0）
inline i64 fdiv(i64 a, i64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
// 切り捨ての平方根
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
// ベクトルを長さ len に拡大・縮小する（四捨五入）。ゼロベクトルなら false を返す
inline bool scale_to(i64 x, i64 y, i64 len, i64& ox, i64& oy) {
    if (iabs(x) < 100000 && iabs(y) < 100000) {  // 短いベクトルは先に1000倍して、isqrt の切り捨てで方向と長さがゆがむのを防ぐ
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
// ベクトルの長さが cap を超えていれば cap まで縮める
inline void cap_len(i64& x, i64& y, i64 cap) {
    const i64 L = ilen(x, y);
    if (L > cap) {
        x = rdiv(x * cap, L);
        y = rdiv(y * cap, L);
    }
}

// 正弦表：0..9000（0.01度きざみ）→ sin × 1000000。1e9 の固定小数点による整数のテイラー級数で計算するので、マシンに左右されない。向きの角度の計算にだけ使う。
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
// ベクトル (x, y) の方向の角度、0..35999。(0,0) なら 0 を返す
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
    i64 range(i64 lo, i64 hi) { return lo + i64(next() % u64(hi - lo + 1)); }  // 両端を含む
};

// ------------------------------------------------------------------ パラメータ

enum Mode { M_DUEL = 0, M_FFA = 1, M_TEAM = 2 };
constexpr const char* MODE_NAME[3] = {"duel", "ffa", "team"};
constexpr int MODE_PLAYERS[3] = {2, 4, 8};

struct Config {
    // 試合
    i64 mode = 0;            // 0 = 1対1、1 = 4人バトルロイヤル、2 = 4対4
    i64 steps = 1800;        // 1試合の最大ステップ数（90秒）。そこまでに決まらなければ引き分け
    i64 delay = 2;           // 反応の遅れ：他の選手が何ステップ前の姿に見えるか（0.1秒。v0.7 から。以前は 4）
    // キャラクター
    i64 body_r = 400;        // 体の半径
    i64 run_v = 250;         // 走る最高速度（毎ステップ）
    i64 acc = 250;           // 1ステップで変えられる速度の最大値（250 = 1ステップで全速、2ステップで反転）
    // ナイフ
    i64 knives = 3;          // 1人のナイフの数（1..MAXK）
    i64 knife_r = 250;       // ナイフの半径：命中 = ナイフの中心と体の中心の距離 ≤ BODY_R + KNIFE_R。ナイフ同士の衝突 = 中心同士の距離 ≤ 2 × KNIFE_R
    i64 knife_v = 750;       // 飛ぶ速さ（毎ステップ）、等速（15メートル/秒。v0.8 から。以前は 550）
    i64 range = 9000;        // どれだけ飛ぶと落ちるか
    i64 throw_pre = 5;       // 振りかぶりのステップ数（行動を受け付けたステップが1、最後のステップの終わりに手を離れる）。0.25秒：反応の遅れより長いので、近くでも振りかぶりが見える
    i64 throw_post = 2;      // 投げた後の硬直ステップ数
    i64 throw_move = 50;     // 振りかぶりと硬直の間の最高速度が、走る速さの何パーセントか
    i64 throw_cd = 20;       // 投げのクールダウン：投げを受け付けたステップから、次に投げられるまでのステップ数
    i64 clash = 1;           // 1 = ナイフ同士が衝突する：飛んでいるナイフ2本（持ち主が違う）がぶつかると両方落ちる
    // スキル1：呼び戻し
    i64 recall_delay = 10;   // 使ってからナイフが飛び立つまでのステップ数
    i64 recall_v = 700;      // 戻る速さ（毎ステップ）、等速。毎ステップ、持ち主の今の位置へ向かう
    i64 recall_cd = 60;      // クールダウン：使ったステップから数える
    i64 catch_r = 600;       // 戻ってきたナイフが持ち主からどれだけ近ければキャッチになるか（手に戻る）
    // スキル2：巻き戻し
    i64 rewind_t = 80;       // 使ってから自動で戻り始めるまでのステップ数（4秒）
    i64 rewind_dur = 10;     // 巻き戻し（通った道の逆再生）にかかるステップ数
    i64 rewind_min = 40;     // 着地点を置いてからこのステップ数（2秒）が過ぎると、もう一度巻き戻しを使ってすぐ戻れる（自分から戻る）。0 = 時間が来るまで待つしかない
    i64 rewind_pre = 0;      // 自分から戻るときの予告：押してからこのステップ数の後に戻り始める（カウントダウンがこの数に変わり、他の選手にも見える）。0 = 押すとすぐ戻る
    i64 rewind_safe = 6;     // 着地後さらに無敵でいるステップ数（その間は投げも蹴りもできない）
    i64 rewind_back = 60;    // v0.8 から既定は 60（3秒）。> 0 = 巻き戻しは「いつでもこのステップ数だけ前に戻る」：先に着地点を置く必要はなく、押すと直近のこのステップ数の道を逆再生して戻る。
                             // クールダウン REWIND_CD はこれまでどおり着地から数える。このとき REWIND_T、REWIND_MIN、REWIND_PRE は働かない
    i64 rewind_any = 1;      // v0.8 から既定は 1。REWIND_BACK > 0 のときだけ意味がある：1 = 攻撃の硬直、ダッシュ、蹴られた滑り、スタンの間も使える（0 = 自由状態でだけ使える）
    i64 rewind_uses = 0;     // 1人が1試合に使える巻き戻しの最大回数（0 = 無制限）。使い切るとクールダウン wcd はずっと REWIND_SPENT になり、他の選手にも見える
    i64 rewind_start = 100;  // 試合開始時、巻き戻しにこのステップ数のクールダウンが付いている（v0.8：5秒。0 = 最初から使える）
    i64 rewind_cd = 200;     // クールダウン：着地したステップから数える（v0.8：10秒。以前は6秒）
    i64 rewind_knives = 1;   // 1 = 巻き戻しが始まるステップで、手にない自分のナイフすべてがすぐ一緒に戻り始める（呼び戻しのクールダウンは使わず、遅れもない）。0 = オフ
    i64 rewind_kv = 1500;    // > 0：持ち主が巻き戻し中の間、戻ってくる途中のナイフはこの速さで飛ぶ（RECALL_V と比べて大きいほう）。0 = オフ
    // 蹴り
    i64 kick_pre = 2;
    i64 kick_post = 5;
    i64 kick_reach = 1700;
    i64 kick_cos = 500;      // 当たり判定の扇形の半分の角度の余弦 × 1000（500 = 左右それぞれ60度）
    i64 kick_v = 600;        // 蹴られた人に加わる速度（毎ステップ）
    i64 kick_keep = 800;     // 滑っている間、毎ステップ残る速度が千分のいくつか
    i64 kick_stun = 12;      // 蹴られた硬直のステップ数
    // ダッシュ
    i64 dash_v = 750;        // ダッシュの速さ（毎ステップ）
    i64 dash_pre = 2;        // ダッシュの構えのステップ数（受け付けたステップが1。移動は操作できず、方向は受け付けた時点で決まる）
    i64 dash_t = 4;          // ダッシュで移動するステップ数
    i64 dash_post = 2;       // ダッシュ後の戻しのステップ数
    i64 dash_cd = 20;        // クールダウン：ダッシュの開始から数える
    i64 dash_kick = 1;       // 1 = ダッシュの移動中にそのまま蹴れる（ダッシュはそこで終わり、そのステップから構えに入る）
    // 草むら（煙）
    i64 see_r = 2500;        // 草むら（煙）の中の人が見える距離
    i64 expose = 20;         // 行動した後に露出するステップ数
    i64 los_wall = 1;        // v0.8 から既定でオン。1 = 障害物が視線を遮る：2人の中心を結ぶ線の上に障害物があると、互いに見えない（攻撃しても巻き戻しても露出しない）
    i64 los_grass = 1;       // v0.8 から既定でオン。1 = 煙が視線を遮る：線の上に自分から SEE_R より遠い煙があると、その後ろの人が見えない（行動した後はやはり露出する）
    // 壊れるフィールド
    i64 wall_hp = 1;         // 障害物（つながった壁のマス）が何本で壊れるか。0 = 壊れない
    i64 wall_thin = 1;       // 細長い障害物（中に 2×2 の正方形がないもの、たとえば配管の壁）の耐久が何点多いか
    i64 wall_big = 1;        // 4マスを超える障害物は、4マスごとに（端数も1回と数える）耐久が何点増えるか
    // 障害物への蹴り飛ばし
    i64 wall_daze = 15;      // 蹴られて滑っている途中で障害物にぶつかると、その場で何ステップスタンするか（0 = このルールなし）
    i64 daze_v = 125;        // 失った速度（毎ステップ）がこれ以上のときだけ数え、かすっただけなら数えない
    // オーバーロード装置：第 AMP_START ステップからマップのちょうど中央に出て、AMP_R 以内で獲得する
    i64 amp_start = 200;     // 最初の1つが出るステップ（10秒。v0.8 から。以前は15秒）。0 = 装置なし
    i64 amp_hold = 20;       // AMP_R 以内に1人で何ステップ立ち続けると獲得できるか（範囲にほかの人がいる間は進まず、外に出ると0に戻る）
    i64 amp_dur = 300;       // 獲得後、オーバーロードが続くステップ数（15秒）
    i64 amp_speed = 150;     // オーバーロード中の走る速さが普段の何パーセントか（ダッシュの速さは変わらない）
    i64 amp_cd = 50;         // オーバーロード中のスキルのクールダウンが普段の何パーセントか（獲得した瞬間に残っていたクールダウンも同じ割合で短くなる）：呼び戻し、巻き戻し、それに次の2項目で選んだもの
    i64 amp_dash = 1;        // 1 = ダッシュのクールダウンも AMP_CD で短くする
    i64 amp_throw = 1;       // 1 = 投げのクールダウンも AMP_CD で短くする
    i64 amp_vision = 0;      // 1 = オーバーロード中は一方的にマップ全体が見える：相手が全員見え（障害物も煙も関係ない）、他の選手からの見え方は変わらない
    // 決め方ごとの得点：1キル = SCORE_KILL + 決め方の加点（いちばん高い1つだけ）。加点はキルにだけ付く。試合終了時に順位点を足す
    i64 score_kill = 2;      // 1キルの基本点（普通の投げに加点はない）
    i64 score_recall = 1;    // 加点：呼び戻しで戻ってくる途中のナイフで倒す
    i64 score_sweep = 1;     // 加点：巻き戻しで持ち帰るナイフで倒す
    i64 score_pit = 1;       // 加点：奈落に蹴り落とす
    i64 score_kick = 2;      // 加点：自分に蹴られて硬直中の相手（障害物にぶつかったスタンを含む）を、投げたナイフで倒す
    i64 score_kickback = 3;  // 加点：同上で、当たったのが戻ってくるナイフ（呼び戻しでも巻き戻しでも）
    i64 score_win = 2;       // 順位点：1対1の勝ち（負けは 0）
    i64 score_r1 = 3;        // 順位点：4人戦の1位
    i64 score_r2 = 2;        //         2位
    i64 score_r3 = 1;        //         3位（4位は 0）。同じステップで脱落した人は同順位で、占める順位の平均（切り捨て）をそれぞれ受け取る
    i64 score_time = 0;      // 時間切れのとき、全員が順位点の何パーセントを受け取るか（0 = なし：時間切れを狙っても誰の得にもならない）
    i64 score_self = 0;      // 自分で落ちた人（奈落や場外で、それによって得点した人がいない）が順位点の何パーセントを受け取るか（0 = なし：時間切れの直前に飛び込んでも順位点にならない）
    i64 amp_safe = 20;       // 獲得後、何ステップ無敵か（ナイフにも蹴りにも当たらない。普段どおり行動も攻撃もできる）。0 = なし
    i64 amp_respawn = 100;   // 効果が終わってから次が出るまでのステップ数（獲得した人が残っているかは関係ない）
    i64 amp_r = 800;         // 中心が装置からどれだけ近ければよいか
    // 崩落（既定ではなし：マップファイルに COLLAPSE があるときだけ崩れる）。崩れる順番はマップの崩落図（第 w 波）、時間はこの2つのパラメータで決まる
    i64 col_start = 400;     // 第0波はこのステップで崩れる
    i64 col_every = 40;      // その後、何ステップごとに次の波が崩れるか
    i64 col_warn = 30;       // 崩れる何ステップ前に予告するか（表示だけ）
    // 味方へのメッセージ
    i64 msg_max = 65535;
    // 出現位置のずれ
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
// パラメータに矛盾がないか（審判の起動時に調べる）。空文字列を返せば問題なし。
inline std::string cfg_problem(const Config& cf) {
    if (cf.mode < 0 || cf.mode > 2) return "MODE は 0..2 にしてください";
    if (cf.steps < 20 || cf.steps > 100000) return "STEPS は 20..100000 にしてください";
    if (cf.delay < 0 || cf.delay > MAX_DELAY) return "DELAY は 0..20 にしてください";
    if (cf.body_r < 100 || cf.body_r > CELL) return "BODY_R は 100..CELL（500ミリメートル）にしてください";
    if (cf.run_v < 1 || cf.run_v > 900 || cf.acc < 1 || cf.acc > 2000) return "RUN_V は 1..900、ACC は 1..2000 にしてください";
    if (cf.knives < 1 || cf.knives > MAXK) return "KNIVES は 1..5 にしてください";
    if (cf.knife_r < 1 || cf.knife_r > 900) return "KNIFE_R は 1..900 にしてください";
    if (cf.knife_v < 1 || cf.knife_v > 3000 || cf.recall_v < 1 || cf.recall_v > 3000) return "KNIFE_V、RECALL_V は 1..3000 にしてください";
    if (cf.range < 0 || cf.range > 100000) return "RANGE は 0..100000 にしてください";
    if (cf.catch_r < 0) return "CATCH_R は負の数にできません";
    if (cf.throw_pre < 1 || cf.kick_pre < 1 || cf.dash_t < 1) return "構えのステップ数と DASH_T は 1 以上にしてください";
    if (cf.throw_post < 0 || cf.kick_post < 0 || cf.dash_post < 0 || cf.dash_cd < 0 || cf.throw_cd < 0 || cf.kick_stun < 1)
        return "硬直・クールダウンのステップ数は負の数にできません。KICK_STUN は 1 以上にしてください";
    if (cf.dash_pre < 0 || cf.dash_pre > 100 || cf.dash_t > 100 || cf.dash_post > 100) return "DASH_PRE は 0..100、DASH_T と DASH_POST は 100 以下にしてください";
    if (cf.dash_v < 0 || cf.dash_v > 2000) return "DASH_V は 0..2000 にしてください";
    if (cf.throw_move < 0 || cf.throw_move > 100) return "THROW_MOVE は 0..100 にしてください";
    if (cf.kick_cos < -1000 || cf.kick_cos > 1000) return "KICK_COS は -1000..1000 にしてください";
    if (cf.kick_keep < 0 || cf.kick_keep > 999 || cf.kick_v < 0 || cf.kick_v > 990) return "KICK_KEEP は 0..999、KICK_V は 0..990 にしてください";
    if (cf.recall_delay < 0 || cf.recall_delay > 200 || cf.recall_cd < 0) return "RECALL_DELAY は 0..200 にしてください。RECALL_CD は負の数にできません";
    if (cf.rewind_t < 1 || cf.rewind_t > MAXH - 2) return "REWIND_T は 1..126 にしてください";
    if (cf.rewind_dur < 1 || cf.rewind_dur > 100 || cf.rewind_safe < 0 || cf.rewind_safe > 200 || cf.rewind_cd < 0)
        return "REWIND_DUR は 1..100、REWIND_SAFE は 0..200 にしてください。REWIND_CD は負の数にできません";
    if (cf.rewind_min < 0 || cf.rewind_min > cf.rewind_t) return "REWIND_MIN は 0..REWIND_T にしてください";
    if (cf.rewind_pre < 0 || cf.rewind_pre > 40) return "REWIND_PRE は 0..40 にしてください";
    if (cf.rewind_back < 0 || cf.rewind_back > MAXH - 4 || cf.rewind_any < 0 || cf.rewind_any > 1) return "REWIND_BACK は 0..124、REWIND_ANY は 0 か 1 にしてください";
    if (cf.rewind_knives < 0 || cf.rewind_knives > 1 || cf.rewind_kv < 0 || cf.rewind_kv > 3000) return "REWIND_KNIVES は 0 か 1、REWIND_KV は 0..3000 にしてください";
    if (cf.see_r < 0 || cf.expose < 0) return "SEE_R、EXPOSE は負の数にできません";
    if (cf.los_wall < 0 || cf.los_wall > 1 || cf.los_grass < 0 || cf.los_grass > 1) return "LOS_WALL、LOS_GRASS は 0 か 1 にしてください";
    if (cf.wall_hp < 0 || cf.wall_hp > 1000) return "WALL_HP は 0..1000 にしてください";
    if (cf.wall_thin < 0 || cf.wall_thin > 100 || cf.wall_big < 0 || cf.wall_big > 100) return "WALL_THIN、WALL_BIG は 0..100 にしてください";
    if (cf.wall_daze < 0 || cf.wall_daze > 200 || cf.daze_v < 1) return "WALL_DAZE は 0..200、DAZE_V は 1 以上にしてください";
    if (cf.amp_hold < 1 || cf.amp_hold > 1000) return "AMP_HOLD は 1..1000 にしてください";
    if (cf.amp_start < 0 || cf.amp_dur < 1 || cf.amp_dur > 100000 || cf.amp_respawn < 0 || cf.amp_r < 1) return "AMP_START、AMP_RESPAWN は負の数にできません。AMP_DUR、AMP_R は 1 以上にしてください";
    if (cf.amp_dash < 0 || cf.amp_dash > 1 || cf.amp_throw < 0 || cf.amp_throw > 1 || cf.amp_safe < 0 || cf.amp_safe > cf.amp_dur)
        return "AMP_DASH、AMP_THROW は 0 か 1、AMP_SAFE は 0..AMP_DUR にしてください";
    if (cf.amp_speed < 10 || cf.amp_speed > 300 || cf.amp_cd < 0 || cf.amp_cd > 1000) return "AMP_SPEED は 10..300、AMP_CD は 0..1000 にしてください";
    if (cf.col_start < 0 || cf.col_every < 1 || cf.col_warn < 0) return "崩落のパラメータが範囲外です（COL_START ≥ 0、COL_EVERY ≥ 1）";
    if (cf.clash < 0 || cf.clash > 1 || cf.dash_kick < 0 || cf.dash_kick > 1) return "CLASH、DASH_KICK は 0 か 1 にしてください";
    if (cf.msg_max < 0 || cf.msg_max > 1000000000) return "MSG_MAX は 0..1e9 にしてください";
    if (cf.spawn_jit < 0 || cf.spawn_jit > 5000) return "SPAWN_JIT は 0..5000 にしてください";
    return "";
}

// ------------------------------------------------------------------ マップ

enum CellType { C_FLOOR = 0, C_WALL = 1, C_PIT = 2, C_GRASS = 3 };
constexpr char CELL_CHAR[4] = {'.', '#', '~', '"'};  // マップファイルの文字：床 壁 奈落 草むら（煙）

// マップ（手作りで、マップファイルから読む。形式は RULES 第4節 / parse_map）。第3版から長方形でもよい：nx 列 × ny 行。
struct Map {
    int nx = 0, ny = 0;                        // 幅（列数、x 方向）と高さ（行数、y 方向）。マップは 0.5 メートル四方のマスが nx×ny 個
    std::string name;                          // マップ名
    std::vector<signed char> c;                // c[y * nx + x]：開始時のマス（崩落は別に扱う）
    std::vector<signed char> w;                // w[y * nx + x]：このマスが第何波で崩れるか（0 から）。-1 = 崩れない
    int nwave = 0;                             // 波の数（最大の波番号 + 1）
    std::vector<short> obj;                    // obj[y * nx + x]：このマスが何番の障害物か（つながった壁のマスは1つと数える）。-1 = 壁ではない
    int nobj = 0;                              // 障害物の数
    std::vector<short> osize;                  // 各障害物のマス数
    std::vector<char> othin;                   // 各障害物が細長いか（中に 2×2 の正方形がない）
    bool modes[3] = {false, false, false};     // このマップがどの種目に対応するか
    i64 spx[3][MAXP] = {}, spy[3][MAXP] = {};  // 種目ごとの出現位置（ミリメートル）
    bool inside(int x, int y) const { return x >= 0 && y >= 0 && x < nx && y < ny; }
    int at(int x, int y) const { return inside(x, y) ? c[size_t(y) * nx + x] : C_PIT; }
    // 第何波で崩れるか。-1 = 崩れない。マップの外は -2（常に奈落）
    int wave(int x, int y) const { return inside(x, y) ? w[size_t(y) * nx + x] : -2; }
    // このマスが何番の障害物か。-1 = 壁ではない（またはマップの外）。壊れても番号は変わらない。壊れたかどうかは Obs::whp / Game::whp で見る
    int object(int x, int y) const { return inside(x, y) && !obj.empty() ? obj[size_t(y) * nx + x] : -1; }
    i64 width() const { return i64(nx) * CELL; }   // 幅（ミリメートル）
    i64 height() const { return i64(ny) * CELL; }  // 高さ（ミリメートル）
};

// 第 w 波が崩れるステップ（そのステップから奈落）。-1 = 崩れない。マップの外（w = -2）は 0 を返す
inline i64 wave_fall_step(const Config& cf, int w) {
    if (w == -2) return 0;
    if (w < 0) return -1;
    return cf.cstart() + i64(w) * cf.cevery();
}
// 第 t ステップの処理時のマス (x, y) の種類（崩れたものは奈落）
inline int cell_at_step(const Config& cf, const Map& M, int x, int y, i64 t) {
    if (!M.inside(x, y)) return C_PIT;
    const i64 f = wave_fall_step(cf, M.wave(x, y));
    if (f >= 0 && t >= f) return C_PIT;
    return M.at(x, y);
}
inline int cell_index(i64 v) { return int(fdiv(v, CELL)); }
// 点 (x, y) が触れているマス（閉区間）：普通は1つ、ちょうど格子線の上なら2つ、格子点の上なら4つ。数を返す。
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
// 第 t ステップでの点 (x, y) の地形：触れているマスが全部同じ種類ならその種類、違っていれば（ちょうど2種類の境目の上）床とする。
// つまり「奈落の上に立つ」= 中心が触れているマスがすべて奈落、「草むら（煙）の中」= すべて草むら。（こう決めると、席や回転の向きに左右されない）
inline int cell_of_point(const Config& cf, const Map& M, i64 x, i64 y, i64 t) {
    int gx[4], gy[4];
    const int k = point_cells(x, y, gx, gy);
    const int c0 = cell_at_step(cf, M, gx[0], gy[0], t);
    for (int i = 1; i < k; ++i)
        if (cell_at_step(cf, M, gx[i], gy[i], t) != c0) return C_FLOOR;
    return c0;
}
// 第 t ステップのマップ（崩れた所はすべて奈落になり、上の壁や草むらもなくなる）。人やナイフを遮る判定はこのマップで行う。
inline Map live_map(const Config& cf, const Map& M, i64 t) {
    Map L = M;
    for (int y = 0; y < M.ny; ++y)
        for (int x = 0; x < M.nx; ++x) L.c[size_t(y) * M.nx + x] = (signed char)cell_at_step(cf, M, x, y, t);
    return L;
}
// すでに崩れた波の数（第 0..fallen-1 波はもう奈落）。今予告しているのは第何波か（-1 = なし）
inline void collapse_state(const Config& cf, const Map& M, i64 t, i64& fallen, i64& warn) {
    fallen = 0;
    warn = -1;
    for (int k = 0; k < M.nwave; ++k) {
        const i64 f = wave_fall_step(cf, k);
        if (t >= f) fallen = k + 1;
        else if (t >= f - cf.col_warn && warn < 0) warn = k;
    }
}

// 対称（第3版：マップは長方形でもよい）。k はビットマスク：bit0 = 左右反転（x → 幅 - x）、bit1 = 上下反転（y → 高さ - y）。
// k = 3 は両方の反転 = 中心まわりに180度回転。1対1と4対4のマップは180度回転しても同じ、4人戦のマップは左右反転でも上下反転でも同じであること。
inline void sym_cell(const Map& M, int k, int x, int y, int& ox, int& oy) {
    ox = (k & 1) ? M.nx - 1 - x : x;
    oy = (k & 2) ? M.ny - 1 - y : y;
}
// 点（ミリメートル）：W、H = マップの幅・高さ（ミリメートル）。ベクトルだけを変換するときは W = H = 0
inline void sym_point(i64 W, i64 H, int k, i64 x, i64 y, i64& ox, i64& oy) {
    ox = (k & 1) ? W - x : x;
    oy = (k & 2) ? H - y : y;
}
// 席 k は、基準の席をどの対称（マスク）で移したものか：
//   1対1：0番はそのまま、1番は180度回転。4人戦：0番は左上、1番は右上（左右反転）、2番は右下（180度回転）、3番は左下（上下反転）。
//   4対4：0～3番はそのまま、4～7番は180度回転。
inline int seat_sym(int mode, int k) {
    if (mode == 1) {
        static const int f[4] = {0, 1, 3, 2};
        return f[k & 3];
    }
    if (mode == 0) return k == 1 ? 3 : 0;
    return k >= 4 ? 3 : 0;
}
// 4人戦：対称マスク → 席（seat_sym の逆関数）
inline int ffa_seat_of_sym(int k) {
    static const int f[4] = {0, 1, 3, 2};
    return f[k & 3];
}

// 障害物に番号を付ける：上下左右につながった壁のマスを1つの障害物とし、上から下、左から右へ見て最初に出会った順に番号を付ける。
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
// 線分が壁に当たった点 (hx, hy)（seg_wall が返すもので、すでに1ミリ手前に戻してある）がどの障害物に接しているか。普通は1つ、ちょうど2つの障害物の継ぎ目に当たると2つ。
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
// （逆刃は既定では崩れない：マップファイルに COLLAPSE があるときだけ。）元のゲームで COLLAPSE を書かないときの崩落：外側から1周ずつ（いちばん外が第0波）。いちばん内側の何周か（端からの距離 ≥ 短辺/2 - 1）は崩れない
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
// 既定のマップ（マップファイルがないときに使う。テスト用）：nx×ny の何もない床。3種目の出現位置つき。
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
    return -1;  // '.' か '-'：崩れない
}
inline char wave_char(int w) { return w < 0 ? '.' : w < 10 ? char('0' + w) : char('a' + (w - 10)); }

// "3.5" のようなメートルの数を読む → ミリメートル（小数は最大3桁）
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

// マップファイル（UTF-8 テキスト）。RULES 第4節を参照：
//   // コメント（行全体）
//   NAME 名前
//   MODES 0 1 2                     対応する種目（0 = 1対1、1 = 4人戦、2 = 4対4）
//   SPAWN <種目> x y x y ...        この種目の各席の出現位置（メートル、小数可）、席の順
//   GRID <幅> <高さ>                 続けて「高さ」行、1行に「幅」文字：. 床  # 壁  ~ 奈落  " 草むら（煙）（数を1つだけ書くと正方形）
//   COLLAPSE                        （省略可）続けて同じ行数：0-9 a-z = 第何波で崩れるか、. = 崩れない。書かなければ崩れない
// 空文字列を返せば問題なし。そうでなければエラーの説明。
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
        const std::string where = "" + std::to_string(li + 1) + " 行目";
        if (key == "NAME") {
            M.name = wd.size() > 1 ? wd[1] : "";
        } else if (key == "MODES") {
            for (size_t i = 1; i < wd.size(); ++i) {
                if (wd[i] != "0" && wd[i] != "1" && wd[i] != "2") return where + "：MODES は 0 1 2 だけです";
                M.modes[wd[i][0] - '0'] = true;
            }
        } else if (key == "SPAWN") {
            if (wd.size() < 2 || (wd[1] != "0" && wd[1] != "1" && wd[1] != "2")) return where + "：SPAWN の後にはまず種目 0 / 1 / 2 を書いてください";
            const int md = wd[1][0] - '0';
            if (int(wd.size()) != 2 + 2 * MODE_PLAYERS[md]) return where + "：種目 " + wd[1] + " に必要なのは " + std::to_string(MODE_PLAYERS[md]) + " 個の出現位置です（x y の組）";
            for (int k = 0; k < MODE_PLAYERS[md]; ++k)
                if (!parse_meters(wd[size_t(2 + 2 * k)], M.spx[md][k]) || !parse_meters(wd[size_t(3 + 2 * k)], M.spy[md][k]))
                    return where + "：出現位置の座標はメートルの数にしてください（例：3.5）";
            have_spawn[md] = true;
        } else if (key == "CELL") {
            if (wd.size() != 2 || wd[1] != std::to_string(CELL)) return where + "：このエンジンが対応するのは CELL 500 だけです。古いマップは先に変換してください";
        } else if (key == "GRID") {
            if (wd.size() != 2 && wd.size() != 3) return where + "：GRID の後には幅と高さ（または1辺の長さ）を書いてください";
            const int nx = std::atoi(wd[1].c_str()), ny = wd.size() == 3 ? std::atoi(wd[2].c_str()) : nx;
            if (nx < 6 || nx > 60 || ny < 6 || ny > 60) return where + "：幅と高さは 6..60 にしてください";
            M.nx = nx;
            M.ny = ny;
            M.c.assign(size_t(nx) * ny, C_FLOOR);
            for (int y = 0; y < ny; ++y) {
                if (li + 1 + size_t(y) >= lines.size()) return "GRID の行数が足りません";
                const std::string& row = lines[li + 1 + size_t(y)];
                if (int(row.size()) != nx) return "" + std::to_string(li + 2 + y) + " 行目：GRID の1行の文字数はちょうど " + std::to_string(nx) + " 文字にしてください";
                for (int x = 0; x < nx; ++x) {
                    int t = -1;
                    for (int c = 0; c < 4; ++c)
                        if (row[size_t(x)] == CELL_CHAR[c]) t = c;
                    if (t < 0) return "" + std::to_string(li + 2 + y) + " 行目：知らない文字 '" + std::string(1, row[size_t(x)]) + "'（使えるのは . # ~ \" だけ）";
                    M.c[size_t(y) * nx + x] = (signed char)t;
                }
            }
            li += size_t(ny);
            have_grid = true;
        } else if (key == "COLLAPSE") {
            if (!have_grid) return where + "：COLLAPSE は GRID の後に書いてください";
            const int nx = M.nx, ny = M.ny;
            M.w.assign(size_t(nx) * ny, -1);
            for (int y = 0; y < ny; ++y) {
                if (li + 1 + size_t(y) >= lines.size()) return "COLLAPSE の行数が足りません";
                const std::string& row = lines[li + 1 + size_t(y)];
                if (int(row.size()) != nx) return "" + std::to_string(li + 2 + y) + " 行目：COLLAPSE の1行の文字数はちょうど " + std::to_string(nx) + " 文字にしてください";
                for (int x = 0; x < nx; ++x) {
                    const char ch = row[size_t(x)];
                    if (!(ch == '.' || ch == '-' || (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z')))
                        return "" + std::to_string(li + 2 + y) + " 行目：COLLAPSE に使えるのは 0-9 a-z . - だけです";
                    M.w[size_t(y) * nx + x] = (signed char)wave_char_value(ch);
                }
            }
            li += size_t(ny);
            have_wave = true;
        } else {
            return where + "：知らないキーワード " + key;
        }
    }
    if (!have_grid) return "GRID がありません";
    if (!have_wave) M.w.assign(size_t(M.nx) * M.ny, -1);  // 逆刃：COLLAPSE を書かなければ崩れない
    index_objects(M);
    if (M.nobj > MAXOBJ) return "障害物が多すぎます（つながった壁のマスは1つと数えて、最大 " + std::to_string(MAXOBJ) + " 個）";
    M.nwave = 0;
    for (signed char v : M.w) M.nwave = int(imax(M.nwave, i64(v) + 1));
    bool any = false;
    for (int md = 0; md < 3; ++md) {
        if (!M.modes[md]) continue;
        any = true;
        if (!have_spawn[md]) return "MODES に書かれた種目 " + std::to_string(md) + " の SPAWN がありません";
        for (int k = 0; k < MODE_PLAYERS[md]; ++k) {
            const i64 x = M.spx[md][k], y = M.spy[md][k];
            const int ct = M.at(cell_index(x), cell_index(y));
            if (x <= 0 || y <= 0 || x >= M.width() || y >= M.height() || ct == C_WALL || ct == C_PIT)
                return "種目 " + std::to_string(md) + " の席 " + std::to_string(k) + " の出現位置が、立てないマスの上にあります";
        }
    }
    if (!any) return "MODES には種目を1つ以上書いてください";
    return "";
}
// マップファイルとして書き出す（parse_map で読み戻せる）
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
// 幾何学的な対称性の厳密な検査（公平かどうかの基準ではない。正式なマップは180度の対称だけ、またはデータで確かめた非対称でもよい）：1対1と4対4は中心まわりに180度回しても同じで、出現位置は向かいの席になる（1対1：0↔1、4対4：k ↔ k+4）。
// 4人戦は左右反転でも上下反転でも同じで、出現位置は seat_sym のとおりに対応する（左右：0↔1、2↔3。上下：0↔3、1↔2）。空文字列を返せば対称。
inline std::string map_sym_problem(const Map& M, int md) {
    const int nk = md == 1 ? 2 : 1;
    const int ks[2] = {md == 1 ? 1 : 3, 2};
    for (int ki = 0; ki < nk; ++ki) {
        const int k = ks[ki];
        const char* nm = k == 1 ? "左右反転" : k == 2 ? "上下反転" : "180度回転";
        for (int y = 0; y < M.ny; ++y)
            for (int x = 0; x < M.nx; ++x) {
                int ox, oy;
                sym_cell(M, k, x, y, ox, oy);
                if (M.at(x, y) != M.at(ox, oy)) return "マス (" + std::to_string(x) + "," + std::to_string(y) + ") " + nm + "すると変わります";
                if (M.wave(x, y) != M.wave(ox, oy)) return "崩落 (" + std::to_string(x) + "," + std::to_string(y) + ") " + nm + "すると変わります";
            }
        const int np = MODE_PLAYERS[md];
        for (int s = 0; s < np; ++s) {
            const int ns = md == 0 ? 1 - s : md == 2 ? (s + 4) % 8 : ffa_seat_of_sym(seat_sym(1, s) ^ k);
            i64 ox, oy;
            sym_point(M.width(), M.height(), k, M.spx[md][s], M.spy[md][s], ox, oy);
            if (ox != M.spx[md][ns] || oy != M.spy[md][ns]) return std::string("出現位置 ") + std::to_string(s) + " " + nm + "しても対応する席に来ません：" + std::to_string(ns) + " 番";
        }
    }
    return "";
}

// 線分 (x0,y0)→(x1,y1) が最初に壁のマス（閉じた正方形。辺や角をかすめても当たり）に触れる位置。true を返せば触れている。
// (hx, hy) = 触れた点から1ミリ手前に戻した点（触れた辺・角の外側）。始点そのものが触れている壁は数えない（起こらない）。
// 壁だけを見て、奈落やマップの外は見ない。有理数を厳密に比べるので、向きや回転に左右されない。
inline bool seg_wall(const Map& M, i64 x0, i64 y0, i64 x1, i64 y1, i64& hx, i64& hy) {
    const i64 dx = x1 - x0, dy = y1 - y0;
    if (dx == 0 && dy == 0) return false;
    const int gx0 = int(imax(0, cell_index(imin(x0, x1)) - 1)), gx1 = int(imin(M.nx - 1, cell_index(imax(x0, x1)) + 1));
    const int gy0 = int(imax(0, cell_index(imin(y0, y1)) - 1)), gy1 = int(imin(M.ny - 1, cell_index(imax(y0, y1)) + 1));
    bool found = false;
    i64 bn = 0, bd = 1;
    int baxes = 0;
    // 1つの軸での入る・出るパラメータ（分子 / 分母、分母 > 0）。inf = この軸は制限しない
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
            // 入る = 2つの軸の入るうち大きいほう、出る = 小さいほう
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
            if (inn <= 0) continue;                    // 始点がすでに触れている（または中にある）：数えない
            if (less(1, 1, inn, ind)) continue;        // 入る点が線分の終点より先にある
            if (less(outn, outd, inn, ind)) continue;  // 通っていない
            if (!found || less(inn, ind, bn, bd)) {
                found = true;
                bn = inn; bd = ind; baxes = axes;
            } else if (!less(bn, bd, inn, ind)) {
                baxes |= axes;  // 同時に複数の壁のマスに触れた：戻す方向を合わせる
            }
        }
    if (!found) return false;
    hx = x0 + rdiv(dx * bn, bd);
    hy = y0 + rdiv(dy * bn, bd);
    if (baxes & 1) hx -= dx > 0 ? 1 : -1;
    if (baxes & 2) hy -= dy > 0 ? 1 : -1;
    return true;
}
// 2点の間に壁があるか（ナイフも蹴りもこれで判定する）
inline bool wall_between(const Map& M, i64 x0, i64 y0, i64 x1, i64 y1) {
    i64 hx, hy;
    return seg_wall(M, x0, y0, x1, y1, hx, hy);
}

// 円（中心 x,y、半径 r）を壁のマスから押し出す：毎回「いちばん深くめり込んだ」壁のマス（中心にいちばん近いもの）を探し、ちょうど接するまで押し戻す。
// 同じ深さのマスが複数あれば一緒に押す（同じ押し方は1回だけ数える）。押したらまた探し、最大4回。vx, vy の壁に向かう成分は取り除く。
// こうすると、結果は壁のマスを調べる順番に左右されない（マップを回せば、結果もちょうど同じだけ回る）。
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
            // 中心が壁のマスに触れた・入った（強く押し込まれたときだけ起こる）：いちばん浅い面から押し出す。同じ浅さの面が複数あれば全部に押す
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
// 速度 (vx, vy) で円を動かす。1回に最大250ミリ進んでは壁から押し出す（速く動いても壁に入り込まない）。vx, vy の壁にぶつかる成分は取り除く。
inline void move_body(const Map& M, i64 r, i64& x, i64& y, i64& vx, i64& vy) {
    const i64 L = ilen(vx, vy);
    const i64 ns = imax(1, (L + 249) / 250);
    for (i64 i = 1; i <= ns; ++i) {
        x += rdiv(vx * i, ns) - rdiv(vx * (i - 1), ns);
        y += rdiv(vy * i, ns) - rdiv(vy * (i - 1), ns);
        push_out_walls(M, r, x, y, vx, vy);
    }
}
// 円が壁に触れるか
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

// 線分 a0→a1 と原点の最短距離の2乗 ≤ R² か？（相対的な動きのスイープ判定）
inline bool seg_near_origin(i64 ax, i64 ay, i64 bx, i64 by, i64 R) {
    const i64 dx = bx - ax, dy = by - ay;
    const i64 dd = dx * dx + dy * dy;
    const i64 R2 = R * R;
    if (ax * ax + ay * ay <= R2 || bx * bx + by * by <= R2) return true;
    if (dd == 0) return false;
    const i64 tnum = -(ax * dx + ay * dy);  // いちばん近い点のパラメータ = tnum / dd
    if (tnum <= 0 || tnum >= dd) return false;
    // いちばん近い点と原点の距離² = |a|² - tnum²/dd。(|a|² - R²) * dd <= tnum² を比べる。数値の大きさ：座標の差 ≤ 約 3e4、2乗 ≤ 1e9、積 ≤ 1e18。
    // 厳密：外積 |a × d|² <= R² dd（128ビット整数で比べるので、あふれない）
    const i64 cr = ax * dy - ay * dx;
    const __int128 l = (__int128)cr * cr, r = (__int128)R2 * dd;
    return l <= r;
}

// ------------------------------------------------------------------ 状態

enum PState {
    S_FREE = 0,     // 自由（立っているか走っている）
    S_THROW = 1,    // 投げの振りかぶり
    S_THROWN = 2,   // 投げた後の硬直
    S_KICK = 3,     // 蹴りの構え
    S_KICKED = 4,   // 蹴った後の硬直
    S_DASH = 5,     // ダッシュ（構え DASH_PRE ステップ → 移動 DASH_T ステップ → 戻し DASH_POST ステップ。timer = 3つを合わせた残りステップ数）
    S_STUN = 6,     // 蹴られた硬直（滑り）
    S_REWIND = 7,   // 巻き戻し：通った道を逆再生して着地点へ戻る途中（操作不能、無敵。timer = 残りステップ数）
    S_DEAD = 8      // 脱落
};
constexpr const char* PSTATE_NAME[9] = {"free", "throw", "thrown", "kick", "kicked", "dash", "stun", "rewind", "dead"};

// ナイフ：手の中 / 飛んでいる / 地面に落ちている / 戻ってくる途中 / なくなった（持ち主が脱落）
enum KState { KN_HAND = 0, KN_OUT = 1, KN_GROUND = 2, KN_BACK = 3, KN_GONE = 4 };
constexpr const char* KSTATE_NAME[5] = {"hand", "out", "ground", "back", "gone"};
inline bool knife_flying(i64 st) { return st == KN_OUT || st == KN_BACK; }

enum Act { A_NONE = 0, A_THROW = 1, A_KICK = 2, A_DASH = 3 };
enum Skill { SK_NONE = 0, SK_RECALL = 1, SK_REWIND = 2 };
enum Cause { K_NONE = 0, K_KNIFE = 1, K_FALL = 2 };
constexpr const char* CAUSE_NAME[3] = {"none", "knife", "fall"};

struct Action {
    i64 mx = 0, my = 0;  // 移動方向（長さ ≥ 1000 = 全速。短ければ比例してゆっくり。0 = 止まる）
    i64 act = 0;         // 0 なし 1 投げ 2 蹴り 3 ダッシュ
    i64 ax = 0, ay = 0;  // 行動の方向
    i64 skill = 0;       // 0 なし 1 呼び戻し（arg = 自分の何番目のナイフか）2 巻き戻し。スキルは行動を使わないので、act と同じステップで出せる
    i64 arg = 0;
    i64 msg = 0;         // 味方へのメッセージ 0..MSG_MAX
    bool ok = true;      // false = このステップに正しい行動がない（時間超過 / 不正な出力 / プログラム終了済み）
};
inline bool action_in_range(const Action& a, const Config& cf) {
    const i64 B = 1000000;
    return a.mx >= -B && a.mx <= B && a.my >= -B && a.my <= B && a.act >= 0 && a.act <= 3 && a.ax >= -B && a.ax <= B &&
           a.ay >= -B && a.ay <= B && a.skill >= 0 && a.skill <= 2 && a.arg >= 0 && a.arg < MAXK && a.msg >= 0 && a.msg <= cf.msg_max;
}

struct Player {
    // ―― 以下の26項目は毎ステッププログラムに送られる（見えない相手は alive と kills だけで、残りは 0）
    i64 alive = 1;
    i64 vis = 1;             // 観測の中でだけ意味がある：1 = 自分から見える
    i64 x = 0, y = 0;        // 位置（中心）
    i64 vx = 0, vy = 0;      // 処理後の内部速度
    i64 face = 0;            // 向きの角度
    i64 st = S_FREE;         // PState
    i64 timer = 0;           // 今の状態の残りステップ数（次のステップを含む）。FREE で 1 なら次のステップは蹴りを受けない
    i64 ax = 0, ay = 0;      // 今の行動の方向（単位ベクトル × 1000）。FREE のときは 0
    i64 cd = 0;              // ダッシュのクールダウンの残りステップ数
    i64 tcd = 0;             // 投げのクールダウン
    i64 rcd = 0;             // 呼び戻しのクールダウン
    i64 wcd = 0;             // 巻き戻しのクールダウン
    i64 hand = 0;            // 手にあるナイフの数
    i64 rw_on = 0;           // 1 = 巻き戻し中（巻き戻しを押してから着地まで）
    i64 rwx = 0, rwy = 0;    // 着地点
    i64 rw_left = 0;         // v0.8 では使わず、常に 0（先に着地点を置く旧ルールでは、戻り始めるまでの残りステップ数）
    i64 safe = 0;            // 着地後の無敵の残りステップ数（その間は投げも蹴りも不可）
    i64 expose = 0;          // 露出の残りステップ数（煙の中でも見える）
    i64 kills = 0;
    i64 msg = 0;
    i64 amp = 0;             // オーバーロードの残りステップ数（> 0 = 走るのが速く、スキルのクールダウンが短い）
    i64 hold = 0;            // オーバーロード装置のそばに1人で立ち続けたステップ数（AMP_HOLD で獲得）
    // ―― 通った道（巻き戻しの逆再生に使う）。審判の中では正確。選手のプログラムの中では、メインループが毎ステップの観測から自動で記録する（PathTracker を参照）
    i64 hn = 0;
    i64 hx[MAXH] = {}, hy[MAXH] = {};
    i64 hv[MAXH] = {};       // REWIND_BACK のときだけ使う：道の各点を記録した瞬間に、誰からこの人が見えていたか（席のビット列）
    // ―― 以下は審判とリプレイの中だけ
    i64 team = -1;
    i64 dashing = 0;         // このステップはダッシュの移動で、しかも最後のステップではない（落下の判定も人を押すこともない）
    i64 kicked_by = -1;
    i64 kick_t = -1;
    i64 dead_t = -1, cause = K_NONE, killer = -1;
    i64 px = 0, py = 0;      // このステップの開始時の位置
    i64 mvx = 0, mvy = 0;
    i64 retired = 0;
    i64 unknown = 0;         // 選手のシミュレーションの中だけ：位置が不明（見えない）で、シミュレーションに加わらない
    i64 dash_pit = 0;
    // 集計
    i64 n_throw = 0, n_kick = 0, n_dash = 0, n_recall = 0, n_rewind = 0, n_catch = 0, n_clash = 0, n_dash_kick = 0;
    i64 k_knife = 0, k_fall = 0, k_team = 0, kick_hits = 0, ret_kills = 0, saves = 0, dodges = 0;
    i64 grass_steps = 0, dash_steps = 0, gap_dash = 0, empty_steps = 0;
    i64 wall_hits = 0, wall_breaks = 0, amps = 0, dazes = 0;
    i64 score = 0;           // キルの得点（基本点 + 決め方の加点）。順位点は試合終了時に別に計算する。Game::rank_scores を参照
    i64 how[6] = {};         // 決め方ごとのキル数：0 投げ 1 呼び戻し 2 巻き戻し 3 奈落落とし 4 蹴り→追撃 5 蹴り→呼び戻し
};

constexpr i64 REWIND_SPENT = 1000000;   // Player::wcd がこれと等しい = この試合の巻き戻しの回数を使い切った（REWIND_USES）

struct Knife {
    i64 st = KN_HAND;
    i64 x = 0, y = 0;       // 位置（手の中にあるとき = 持ち主の位置）
    i64 vx = 0, vy = 0;     // 飛んでいる：方向（単位ベクトル × 1000）。戻ってくる途中：このステップの移動量
    i64 left = 0;           // 飛んでいる：あとどれだけ飛ぶか
    i64 prime = 0;          // 呼び戻しの指定済み：あと何ステップで飛び立つか（0 = 指定されていない）
    i64 age = 0;            // 今回の飛行で飛んだステップ数
    // 審判の中だけ
    i64 hits = 0;
    i64 orphan = 0;         // 持ち主はもう脱落：この飛行が終わると消える
    i64 sweep = 0;          // 今回の飛行は持ち主の巻き戻しで持ち帰っているもの（得点計算に使う）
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
    int n = 0;               // この試合の人数
    int seat = 0;            // 自分の席番号
    i64 team[MAXP];
    i64 spx[MAXP], spy[MAXP];
    i64 step_ms = 0, first_ms = 0;
    const Map& M() const { return *map; }
};

struct Obs {
    i64 t = 0;
    int n = 0, seat = 0;
    Player p[MAXP];
    Knife kn[MAXP][MAXK];    // kn[k][i] = k 番の席の i 番目のナイフ（i < cfg.knives）
    // フィールド（今の状態、遅れなし）
    int nobj = 0;
    i64 whp[MAXOBJ] = {};    // 各障害物の残り耐久（0 = もう壊れた）。どのマスがどの障害物かは info().M().object(cx, cy) で分かる
    i64 amp_on = 0;          // 1 = オーバーロード装置が今マップの中央にある
    i64 amp_next = -1;       // 次のオーバーロード装置が出るステップ。-1 = まだ決まっていない（今フィールドに1つある）、またはなし
    const Player& me() const { return p[seat]; }
    const Knife* my_knives() const { return kn[seat]; }
};

// id 番の障害物の最大耐久：WALL_HP、細長いものは + WALL_THIN、4マスを超えると4マスごとに（端数も1回と数える）+ WALL_BIG。WALL_HP = 0 なら壊れない。
inline i64 wall_max_hp(const Config& cf, const Map& M, int id) {
    if (cf.wall_hp <= 0) return 1LL << 40;
    if (id < 0 || id >= M.nobj || size_t(id) >= M.osize.size()) return cf.wall_hp;
    const i64 n = M.osize[size_t(id)];
    return cf.wall_hp + (M.othin[size_t(id)] ? cf.wall_thin : 0) + (n > 4 ? (n - 1) / 4 * cf.wall_big : 0);
}

// ------------------------------------------------------------------ 試合

struct Game {
    Config cf;
    u64 seed = 0;
    std::shared_ptr<const Map> map;
    int n = 0;
    Player p[MAXP];
    Knife kn[MAXP][MAXK];
    i64 t = 0;
    bool over = false;
    i64 winner = -2;         // 終了後：1対1 = 勝者の席、4対4 = 勝ったチーム、4人戦 = 最後の生存者。-1 = 引き分け。-2 = 終わっていない
    bool record = false;
    std::vector<Event> events;
    std::shared_ptr<const Map> live;
    i64 live_fallen = -1;
    i64 whp[MAXOBJ] = {};    // 各障害物の残り耐久（0 = 壊れて、そのマスは床になった）
    i64 wver = 0, live_wver = -1;  // 障害物が壊れるたびに +1（live の作り直しに使う）
    i64 amp_on = 0;          // 1 = オーバーロード装置がマップの中央にある
    i64 amp_next = -1;       // 次が出るステップ。-1 = なし / まだ決まっていない
    struct Snap {
        i64 t = -1;
        Player p[MAXP];
        Knife kn[MAXP][MAXK];
        i64 vis[MAXP];
    };
    std::shared_ptr<std::vector<Snap>> hist;
    i64 spx[MAXP] = {}, spy[MAXP] = {};  // この試合の出現位置

    int K() const { return int(iclamp(cf.knives, 1, MAXK)); }
    const Map& M() const { return *map; }
    const Map& LM() {
        i64 fallen, warn;
        collapse_state(cf, M(), t, fallen, warn);
        if (!live || fallen != live_fallen || wver != live_wver) {
            Map L = fallen == 0 ? M() : live_map(cf, M(), t);
            for (size_t q = 0; q < L.obj.size() && q < L.c.size(); ++q)
                if (L.obj[q] >= 0 && L.c[q] == C_WALL && whp[L.obj[q]] <= 0) L.c[q] = C_FLOOR;  // 壊れた障害物：床
            live = std::make_shared<const Map>(std::move(L));
            live_fallen = fallen;
            live_wver = wver;
        }
        return *live;
    }
    int nobj() const { return int(imin(M().nobj, MAXOBJ)); }
    // オーバーロード装置の位置：マップのちょうど中央
    i64 amp_x() const { return M().width() / 2; }
    i64 amp_y() const { return M().height() / 2; }
    bool boosted(const Player& P) const { return P.amp > 0; }
    i64 skill_cd(const Player& P, i64 base) const { return boosted(P) ? (base * cf.amp_cd + 99) / 100 : base; }

    Game() {}
    // 審判用：マップ m で試合を始める。seed が出現位置のずれを決める（0 = ずらさない）
    Game(const Config& cfg, std::shared_ptr<const Map> m, bool rec, u64 seed_ = 0) : cf(cfg), seed(seed_), map(m), record(rec) {
        init_players();
        for (int i = 0; i < nobj(); ++i) whp[i] = wall_max_hp(cf, M(), i);
        amp_next = cf.amp_start > 0 ? cf.amp_start : -1;
        hist = std::make_shared<std::vector<Snap>>(size_t(iclamp(cf.delay, 0, MAX_DELAY) + 1));
        snapshot();
    }
    // 選手用：今の局面から1つ作り、あとは自分で step する。見えない相手には unknown の印が付く（動かず、当たらず、攻撃しない）。
    // 観測の中の他の選手は DELAY ステップ前の姿で、ここにはそのまま入れる（先へ進めたければ自分で書く）。
    Game(const GameInfo& gi, const Obs& o) : cf(gi.cfg), map(gi.map), n(gi.n) {
        for (int k = 0; k < n; ++k) { spx[k] = gi.spx[k]; spy[k] = gi.spy[k]; }
        t = o.t;
        for (int k = 0; k < n; ++k) {
            p[k] = o.p[k];
            p[k].team = gi.team[k];
            p[k].px = p[k].x;
            p[k].py = p[k].y;
            p[k].unknown = (p[k].alive && !o.p[k].vis) ? 1 : 0;
            if (p[k].rw_on && p[k].hn == 0) {  // 道の記録がない：着地点だけがあるものとして扱う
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
    // 無敵：巻き戻し中、または着地後の保護時間の中。ナイフにも蹴りにも当たらない。
    // オーバーロードが始まったばかりの AMP_SAFE ステップも無敵（amp は AMP_DUR から減っていく）
    bool overload_safe(const Player& P) const { return cf.amp_safe > 0 && P.amp > cf.amp_dur - cf.amp_safe; }
    bool invuln(int k) const { return p[k].st == S_REWIND || p[k].safe > 0 || overload_safe(p[k]); }
    bool any_knife_flying(int k) const {
        for (int i = 0; i < K(); ++i)
            if (knife_flying(kn[k][i].st) || kn[k][i].prime > 0) return true;
        return false;
    }
    // viewer から k が見えるか（今この瞬間）
    // 視線の上に何があるか：2人の中心を線で結び、約0.1メートルごとに点を取って（両端は除く）、どの種類のマスに入るかを見る。
    // 戻り値の第0ビット = 障害物がある。第1ビット = 煙があり、その点が viewer から SEE_R より遠い（近くの煙は透けて見える）。
    // 点はいつも席番号の小さい人から大きい人へ数えるので、「障害物があるか」の答えは2人とも同じになる。
    // 視線に使う地形：cell_of_point と同じ（2種類の境目の上は床）。ただし壊れた障害物は床とする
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
        if (cf.amp_vision && p[viewer].alive && p[viewer].amp > 0) return true;   // オーバーロード中：一方的にマップ全体が見える
        const int blk = (cf.los_wall || cf.los_grass) ? sight_block(viewer, k) : 0;
        if (cf.los_wall && (blk & 1)) return false;                // 障害物の向こう：どうやっても見えない
        if (P.expose > 0 || any_knife_flying(k) || P.st == S_REWIND) return true;  // 行動したばかり、自分のナイフが空中にある、巻き戻し中：ずっと露出している
        if (cf.los_grass && (blk & 2)) return false;               // 煙の向こう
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

    // 席 seat のプログラムがこのステップに受け取る観測：自分と自分のナイフは今の状態。他の選手とそのナイフは DELAY ステップ前の姿で、
    // 見えるかどうかもその時点で判定する。味方のメッセージは今のもの。道（hx, hy）は観測に入らない。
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
                // REWIND_BACK：他の選手の「N ステップ前の位置」（影）は、その時点で見えていた人だけが知っている。知らない = 0, 0。巻き戻し中の人の着地点は見える
                if (cf.rewind_back > 0 && k != seat && !mates(seat, k) && !P.rw_on && !(P.hn > 0 && ((P.hv[0] >> seat) & 1))) Q.rwx = Q.rwy = 0;
                Q.amp = P.amp;
                Q.hold = P.hold;
            } else {
                Q.st = S_FREE;
                // 着地点は全員に公開：本人が煙に隠れて見えなくても、着地点とカウントダウンは見える
                if (cf.rewind_back <= 0) { Q.rw_on = P.rw_on; Q.rwx = P.rwx; Q.rwy = P.rwy; Q.rw_left = P.rw_left; }   // REWIND_BACK では、見えない人の情報は何も公開しない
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

    // プログラムが終了させられた：以後は新しい入力なし。始まっているダッシュ・巻き戻しは続け、まだ手を離れていない行動は取り消す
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

    // スキル（行動を使わない）。呼び戻しは自由状態でだけ使える。巻き戻しは硬直中でも使える（REWIND_ANY = 1）
    void cast_skill(int k, const Action& a) {
        Player& P = p[k];
        if (a.skill == SK_NONE) return;
        if (P.st != S_FREE && !(cf.rewind_back > 0 && cf.rewind_any && a.skill == SK_REWIND)) return;
        if (a.skill == SK_RECALL) {
            if (P.rcd > 0 || a.arg < 0 || a.arg >= K()) return;
            Knife& D = kn[k][a.arg];
            if ((D.st != KN_OUT && D.st != KN_GROUND) || D.prime > 0) return;
            D.prime = cf.recall_delay + 1;  // このステップのナイフ処理で先に1減る：RECALL_DELAY ステップがまるまる過ぎると飛び立つ
            P.rcd = skill_cd(P, cf.recall_cd);
            P.expose = imax(P.expose, cf.expose);
            ++P.n_recall;
            ev(EV_PRIME, k, a.arg, D.x, D.y);
        } else if (a.skill == SK_REWIND) {
            if (cf.rewind_back > 0) {  // いつでも REWIND_BACK ステップ前に戻る。着地点 = 道の記録でいちばん古い点で、押したステップから逆再生が始まる
                if (P.wcd > 0 || P.rw_on || P.hn < 1) return;
                P.rw_on = 1;
                P.rwx = P.hx[0];
                P.rwy = P.hy[0];
                P.rw_left = 0;
                ev(EV_ANCHOR, k, P.rwx, P.rwy);
                begin_rewind(k);
                return;
            }
            if (P.rw_on) {  // すでに着地点がある：REWIND_MIN ステップが過ぎれば自分から戻れる
                if (cf.rewind_min > 0 && cf.rewind_t - P.rw_left >= cf.rewind_min) {
                    if (cf.rewind_pre <= 0) begin_rewind(k);
                    else if (P.rw_left > cf.rewind_pre) P.rw_left = cf.rewind_pre;  // 予告：カウントダウンが REWIND_PRE ステップに変わり、時間が来ると自動で始まる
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
        // DASH_KICK=1：ダッシュの移動中に蹴りを出すと、ダッシュはそこで終わり、このステップから構えに入る
        if (cf.dash_kick && a.act == A_KICK && P.st == S_DASH && dash_moving(P) && P.safe == 0) {
            P.st = S_FREE;
            P.timer = 0;
            ++P.n_dash_kick;
        }
        if (a.act == A_NONE || P.st != S_FREE) return;
        if (a.act == A_DASH && P.cd > 0) return;
        if ((a.act == A_THROW || a.act == A_KICK) && P.safe > 0) return;  // 着地後の無敵時間の中では攻撃できない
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

    // 時間が来た：通った道を逆再生して着地点へ戻り始める。今の動作は中断され、蹴られて滑っている人も引き戻される。
    void begin_rewind(int k) {
        Player& P = p[k];
        if (P.st == S_STUN) {
            ++P.saves;
            ev(EV_SAVE, k, P.kicked_by);
        }
        if (P.hn < 1) { P.hx[0] = P.rwx; P.hy[0] = P.rwy; P.hn = 1; }
        if (P.hx[P.hn - 1] != P.x || P.hy[P.hn - 1] != P.y) {  // 道の最後の点は今の位置になるはず（選手のシミュレーションでは道が完全でないことがある）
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
        if (cf.rewind_knives > 0) {  // ナイフも持ち帰る：手にないナイフはこのステップから戻り始める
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
        // 0. 開始位置を記録する
        for (int k = 0; k < n; ++k) {
            p[k].px = p[k].x;
            p[k].py = p[k].y;
        }
        // 1. 行動を受け取る：まず巻き戻しの時間が来たかを見て、次にスキル、その後で行動を始める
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
            if (P.st == S_REWIND) continue;  // 自分から戻る：このステップではほかの行動を始めない
            start_action(k, a);
        }
        // 2. 移動
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive || P.unknown) continue;
            P.dashing = 0;
            if (P.st == S_REWIND) {
                // 道を逆再生する：第 i ステップ（1..DUR）で道の (N-1) × (DUR - i) / DUR の位置へ行き、最後のステップでちょうど着地点に着く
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
                if (P.vx || P.vy) P.face = iatan2(-P.vy, -P.vx);  // 後ろ向きに進む：顔は来た方向を向く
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
                    // 障害物にぶつかった：その場で止まり WALL_DAZE ステップの間スタン（このステップのタイマー処理で先に1減る）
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
            const i64 run_v = boosted(P) ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;  // オーバーロード：走るのが速い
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
        // 3. 押し合い（地上の生存者。ダッシュの移動中と巻き戻し中の人は加わらない）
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
        // 道を記録：着地点を置いてまだ戻り始めていない人の、このステップの終わりの位置
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (cf.rewind_back > 0) {
                // 全員について、直近 REWIND_BACK ステップに通った位置をいつも記録している（このステップを含め、全部で REWIND_BACK + 1 点）。
                // rwx / rwy はいつもその中でいちばん古い点、つまり「今押したら戻る位置」
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                if (P.hn == 0) { P.hx[0] = P.px; P.hy[0] = P.py; P.hv[0] = -2; P.hn = 1; }   // -2 = 下でまとめて入れる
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
        // 全員が動き終わってから「この瞬間に誰から誰が見えるか」を計算する（開始時の出現位置は全員が知っている）。必要なのは審判だけ（過去の記録 hist を持っている）。
        // 選手が自分で作ったシミュレーションは観測を送らないので、ここを飛ばす――4人戦では毎ステップ12本の視線を調べることになり、とても時間がかかる
        if (cf.rewind_back > 0 && hist)
            for (int k = 0; k < n; ++k) {
                Player& P = p[k];
                if (!P.alive || P.unknown || P.st == S_REWIND) continue;
                const i64 mask = vis_mask(k);
                for (i64 i = 0; i < P.hn; ++i)
                    if (P.hv[i] == -2) P.hv[i] = (t == 0 && i == 0) ? -1 : mask;
            }
        // 手の中のナイフは持ち主についていく
        for (int k = 0; k < n; ++k)
            for (int i = 0; i < KN; ++i)
                if (kn[k][i].st == KN_HAND) {
                    kn[k][i].x = p[k].x;
                    kn[k][i].y = p[k].y;
                    kn[k][i].vx = p[k].x - p[k].px;
                    kn[k][i].vy = p[k].y - p[k].py;
                }
        // 4. タイマー
        bool dies[MAXP] = {};
        i64 dcause[MAXP] = {}, dkiller[MAXP];
        for (int k = 0; k < MAXP; ++k) dkiller[k] = -1;
        i64 dhow[MAXP] = {};
        auto how_bonus = [&](i64 how) -> i64 {
            const i64 b[6] = {0, cf.score_recall, cf.score_sweep, cf.score_pit, cf.score_kick, cf.score_kickback};
            return b[iclamp(how, 0, 5)];
        };
        auto kill = [&](int victim, i64 cause, i64 killer, i64 how = 0) {
            // 同じステップで複数の方法で倒された：ナイフ > 落下。同じ種類なら倒した人の席番号が小さいほう。how = 決め方（得点計算に使い、最終的に認められた倒した人に従う）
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
                dhow[victim] = how;   // 同じ人の別のナイフもこのステップで当たった：加点の高いほうの決め方を取る（ナイフの番号は関係ない）
            }
        };
        i64 kick_vx[MAXP] = {}, kick_vy[MAXP] = {}, kick_by[MAXP];
        for (int k = 0; k < MAXP; ++k) kick_by[k] = -1;
        int dret[MAXP] = {};
        bool fire[MAXP] = {}, fresh[MAXP][MAXK] = {};
        // 2回に分ける：先にナイフを放つ・着地などを処理し、次に蹴りを判定する（席番号は関係ない）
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
                    // 着地：自由状態に戻り、無敵の保護とクールダウンが始まる（どちらも +1：このステップの終わりに1回減る）
                    P.x = P.rwx;
                    P.y = P.rwy;
                    P.rw_on = 0;
                    P.rw_left = 0;
                    P.hn = 0;
                    P.safe = cf.rewind_safe + 1;
                    P.wcd = skill_cd(P, cf.rewind_cd) + 1;
                    if (cf.rewind_uses > 0 && P.n_rewind + 1 >= cf.rewind_uses) P.wcd = REWIND_SPENT;   // 回数を使い切った：この試合ではもう使えない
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
                    fresh[k][slot] = true;  // 手を離れたステップではナイフは動かない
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
                        if (dl > cf.body_r) {  // 密着（中心の距離 ≤ 半径）では角度を見ない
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
                    set_state(P, S_FREE, 2);  // このステップの終わりに 1 になる：次のステップは行動でき、ステップの間ずっと蹴りを受けない
                    break;
                default:
                    set_state(P, S_FREE, 0);
                    break;
            }
        }
        // 5. ナイフ。先に待ち時間と飛び立ち、各ナイフがこのステップでどこからどこへ飛ぶかを計算し（壁で打ち切る）、次にナイフ同士の衝突、最後に命中・落下・キャッチを判定する。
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
                        D.st = KN_BACK;  // 飛び立つ：このステップから戻り始める
                        D.sweep = 0;
                        D.age = 0;
                        D.hits = 0;
                        D.left = 0;
                        ev(EV_CALL, k, i, D.x, D.y);
                    }
                }
                if (!knife_flying(D.st) || fresh[k][i]) continue;
                if (D.st == KN_BACK && O.unknown) continue;  // 選手のシミュレーションの中：持ち主の位置が分からないので、戻るナイフはいったん止めておく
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
                    // 戻る：持ち主の今の位置へ向かう（持ち主がこのステップで動いた後の位置）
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
        // 5b. ナイフ同士の衝突（CLASH=1）：このステップで飛んでいるナイフ2本（持ち主が違う）が、開始時に 2 × KNIFE_R より離れていて、相対的な動きでいちばん近づいたとき 2 × KNIFE_R 以下なら衝突し、
        //     それぞれ「両者がいちばん近づいた瞬間」の位置で止まって落ちる。1本が何本かと衝突するときは、いちばん早い瞬間を取る。手を離れたステップ（ナイフは動かない）は数えない。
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
                // 命中：相対的な動きでスイープする（ナイフはこのステップで x0→x1、人は px→x）。無敵の人には当たらない。
                const i64 R = cf.body_r + cf.knife_r;
                for (int q = 0; q < n; ++q) {
                    if (q == k || !p[q].alive || p[q].unknown) continue;
                    const Player& Q = p[q];
                    if (!seg_near_origin(x0 - Q.px, y0 - Q.py, x1 - Q.x, y1 - Q.y, R)) continue;
                    if (invuln(q)) {
                        ++p[q].dodges;
                        continue;
                    }
                    {   // 決め方：投げ 0、呼び戻し 1、巻き戻し 2。相手がまだ自分の蹴りで硬直中 → 蹴り→追撃 4 / 蹴り→呼び戻し 5
                        i64 how = D.st == KN_BACK ? (D.sweep ? 2 : 1) : 0;
                        if (p[q].st == S_STUN && p[q].kicked_by == k) {
                            const i64 hk = how == 0 ? 4 : 5;
                            if (how_bonus(hk) >= how_bonus(how)) how = hk;   // 「いちばん高い1つだけ」：点数を変えても成り立つ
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
                        for (int w = 0; w < Q5.nw; ++w) {  // 障害物に当たった：傷を1つ記録する（このステップの傷はまとめて処理する）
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
                // 戻る：キャッチ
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
        // 5c. 障害物の耐久が減り、0 になると全体が壊れる（次のステップからそのマスは床）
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
        // 6. 蹴られた：今の動作を中断して滑り始める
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
        // 7. 奈落への落下（ダッシュの移動中、蹴られた硬直中、巻き戻し中は判定しない。蹴られた人は硬直の最後のステップだけ判定し、蹴った人の得点になる。
        //    巻き戻しの着地したステップは普通に判定する：着地点が崩れていれば落ちる）
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive || P.unknown || P.dashing || P.st == S_STUN || P.st == S_REWIND) continue;
            if (cell_of_point(cf, m, P.x, P.y, t) == C_PIT) {
                const i64 who = P.kicked_by;
                kill(k, K_FALL, who, 3);
                ev(EV_FALL, k, who, P.x, P.y);
            }
        }
        // 8. 脱落がまとめて有効になる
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
            for (int i = 0; i < KN; ++i) {  // 持ち主が脱落：飛んでいるナイフはこの飛行を終えてから消え、残りはすぐ消える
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
        // 集計
        for (int k = 0; k < n; ++k) {
            Player& P = p[k];
            if (!P.alive) continue;
            if (in_grass(k)) ++P.grass_steps;
            if (P.hand == 0) ++P.empty_steps;
        }
        // 9. 各タイマー、崩落、終了の判定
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
        // オーバーロード装置：AMP_R 以内に1人で AMP_HOLD ステップ立ち続けた人が獲得する。範囲に2人以上いると誰も進まない（0にも戻らない）。
        // 範囲を出ると0に戻る。蹴られた硬直中は進まない。巻き戻し中の人は範囲内の人数に数えない。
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

    // 順位：脱落の早い遅いで決め、最後まで残った人は同率1位。同じステップで脱落した人も同順位。rank[k] = 順位（1 から）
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

    // 試合終了後の各人の順位点（キル点は p[k].score にあり、合計点 = 両方の和）。
    // 1対1：1人だけ最後まで残れば SCORE_WIN。4人戦：順位に応じて SCORE_R1 / R2 / R3 / 0。同じステップで脱落した人は同順位で、占める順位の平均（切り捨て）をそれぞれ受け取る。
    // 時間切れ（終了時に2人以上生存）：全員の順位点が SCORE_TIME% だけになる（既定 0）。すでに脱落した人も含む――
    // 生きている人だけ減らすと、最後のステップで自分から飛び込んだほうが得になってしまう。4対4に順位点はない。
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
            if (!p[k].alive && p[k].cause == K_FALL && p[k].killer < 0) v = v * cf.score_self / 100;   // 自分で落ちた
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

// ------------------------------------------------------------------ プロトコル（テキスト、RULES.md を参照）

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

// 毎ステップ：ステップ番号が1行。1人1行で26項目。ナイフ1本1行で8項目（先に0番の KNIVES 本、次に1番の……）。
// 最後の1行はフィールド：AMP_ON AMP_NEXT NOBJ、続けて NOBJ 個の障害物の耐久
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

// 選手の返事1行 "MX MY ACT AX AY SKILL ARG MSG" を読み取る：ちょうど8個の10進整数で、空白かタブで区切られ、すべて範囲内でなければならない。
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

// 選手プログラムの側：障害物が壊れたら、GameInfo の中のマップを「今のマップ」に替える（壊れたマスは床になり、障害物の番号は変わらない）。
// これで info().M()、standable、grid_dist、path_next、wall_between はすべて今のフィールドで計算する。メインループが毎ステップ自動で呼ぶ。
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

// 選手プログラムの側では、毎ステップの観測から各人が「着地点を置いてから通った道」を記録し、Obs に入れる（審判は観測で道を送らない）。
// 自分の道は審判と1点ずつ一致する。他の選手のものは（遅れた）観測から記録するので、途中で見えなくなると「着地点 + その後に見えた点」だけになる。
struct PathTracker {
    bool on[MAXP] = {};
    i64 ax[MAXP] = {}, ay[MAXP] = {};
    i64 hn[MAXP] = {};
    i64 hx[MAXP][MAXH] = {}, hy[MAXP][MAXH] = {};
    // back > 0（REWIND_BACK）：見えている各人の直近 back + 1 個の位置を記録する（自分のものは審判と1点ずつ一致。他の選手は途中で見えなくなると最初から記録し直す）
    void feed(Obs& o, i64 back = 0) {
        for (int k = 0; k < o.n; ++k) {
            Player& P = o.p[k];
            if (back > 0) {
                if (!P.alive || !P.vis) { hn[k] = 0; on[k] = false; continue; }
                if (P.st == S_REWIND) on[k] = true;                       // on = 最後に見えたとき巻き戻し中だった
                else if (on[k]) { on[k] = false; hn[k] = 0; }              // 着地したばかり：審判の側では道が消されたので、ここでも着地点から記録し直す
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
            if (P.st != S_REWIND && hn[k] < MAXH) {  // 巻き戻し中は道が変わらない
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

// ------------------------------------------------------------------ リプレイ（審判が書き、ビューアとレンダラが読む）

inline std::string replay_header(const Game& g, const std::string* names) {
    std::string o = "NINJA-REPLAY 2\nENGINE " + std::string(ENGINE_VERSION) + "\nCFG " + g.cf.cfg_line() + "\nSEED " + std::to_string(g.seed) + "\n";
    o += "MODE " + std::to_string(g.cf.mode) + " " + MODE_NAME[iclamp(g.cf.mode, 0, 2)] + "\n";
    o += "MAPNAME " + (g.M().name.empty() ? std::string("_") : g.M().name) + "\n";
    o += map_text(g.M());
    o += "WAVES " + std::to_string(g.M().nwave);
    for (int r = 0; r < g.M().nwave; ++r) o += " " + std::to_string(wave_fall_step(g.cf, r));
    o += "\n";
    // 障害物：1つ1行、OBJ 番号 マス数 x y x y ...（マスの座標）。オーバーロード装置の位置（ミリメートル）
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
// 第 t ステップ開始時の完全な状態：
// S t | 1人29項目 | ... | ナイフ1本8項目（先に0番の分、次に1番の……）| ... | 崩落の2項目 | オーバーロード装置の2項目 + 障害物の数 + それぞれの耐久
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
// 終わり：END ステップ数 勝者 ハッシュ、続けて1人1行 RESULT 席 順位 脱落ステップ 原因 倒した人 キル数、
// さらに1人1行 SCORE 席 合計点 キル点 順位点 6種類の決め方ごとのキル数（投げ 呼び戻し 巻き戻し 奈落落とし 蹴り→追撃 蹴り→呼び戻し）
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

// ------------------------------------------------------------------ 便利な関数（選手用。審判は使わない）
// いちばん基本的なものだけ：マップを読む、あるステップであるマスが何か、2点の間に壁があるか、マス目の上の経路探索。
// 先読み、回避、ナイフの軌道の計算は自分で書くこと（Game でシミュレーションできる）。

// 第 t ステップに点 (x, y) に立てるか（床か草むら（煙）で、崩れていない）
inline bool standable(const GameInfo& gi, i64 x, i64 y, i64 t) {
    const int c = cell_of_point(gi.cfg, gi.M(), x, y, t);
    return c == C_FLOOR || c == C_GRASS;
}
// マス (cx, cy) が崩れるステップ。-1 = 崩れない。マップの外は 0 を返す
inline i64 cell_fall_step(const GameInfo& gi, int cx, int cy) { return wave_fall_step(gi.cfg, gi.M().wave(cx, cy)); }
inline i64 cell_center(int c) { return i64(c) * CELL + CELL / 2; }

// マス (gx, gy) から、第 t ステップに立てる各マスまで何マス歩くか（4方向 + 壁や奈落の角を切らない斜め。斜めは1.4マスと数える → 戻り値は × 10）。
// たどり着けない = -1。dist[y * nx + x]。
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
    // 小さなダイクストラ法（重み 10 / 14）
    std::vector<int> heap;  // (dist << 16) | id を入れる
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
// (x, y) から (gx, gy) へ：次に向かうべき点を返す（ワールド座標。隣のマスの中心か、目的地そのもの）。たどり着けなければ false を返す。
// マスだけで最短経路を計算し、体の半径、ほかの人、ナイフは考えない。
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
// 何もしない行動 / ある方向へ動く行動
inline Action move_to(i64 fromx, i64 fromy, i64 tox, i64 toy) {
    Action a;
    a.mx = tox - fromx;
    a.my = toy - fromy;
    cap_len(a.mx, a.my, 1000000);
    if (ilen(a.mx, a.my) < 1000) scale_to(a.mx, a.my, 1000, a.mx, a.my);
    return a;
}

// ------------------------------------------------------------------ 選手プログラムのメインループ

template <class Bot>
auto call_init(Bot& b, const GameInfo& gi, int) -> decltype(b.init(gi), void()) { b.init(gi); }
template <class Bot>
void call_init(Bot&, const GameInfo&, long) {}

inline const GameInfo*& current_info() {
    static thread_local const GameInfo* p = nullptr;
    return p;
}
// この試合の固定情報（パラメータ、マップ、誰が味方か）。decide() の中でいつでも呼べる。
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
