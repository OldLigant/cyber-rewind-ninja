#include "ninja.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

using namespace ninja;

namespace {

struct Vec {
    i64 x = 0;
    i64 y = 0;
    Vec operator+(Vec b) const { return {x + b.x, y + b.y}; }
    Vec operator-(Vec b) const { return {x - b.x, y - b.y}; }
    Vec operator-() const { return {-x, -y}; }
    Vec operator*(i64 k) const { return {x * k, y * k}; }
    bool operator==(Vec b) const { return x == b.x && y == b.y; }
    i64 sq() const { return x * x + y * y; }
    i64 len() const { return ilen(x, y); }
    Vec scaled(i64 size) const {
        Vec result;
        scale_to(x, y, size, result.x, result.y);
        return result;
    }
    Vec ratio(i64 a, i64 b) const { return {rdiv(x * a, b), rdiv(y * a, b)}; }
    Vec perp() const { return {-y, x}; }
};

Vec pos(const Player& p) { return {p.x, p.y}; }
Vec pos(const Knife& k) { return {k.x, k.y}; }
Vec vel(const Player& p) { return {p.vx, p.vy}; }
Vec vel(const Knife& k) { return {k.vx, k.vy}; }
Vec aim(const Player& p) { return {p.ax, p.ay}; }
i64 dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }

Vec blend(Vec a, Vec b, i64 weight) { return (a * (1000 - weight) + b * weight).ratio(1, 1000); }

float ramp(float v, float a, float b) { return std::clamp((v - a) / (b - a), 0.0f, 1.0f); }

bool wall(const Map& map, Vec a, Vec b) { return wall_between(map, a.x, a.y, b.x, b.y); }

Vec moved(const Map& map, const Config& cfg, Vec p, Vec& v) {
    move_body(map, cfg.body_r, p.x, p.y, v.x, v.y);
    return p;
}

float passing2(Vec a, Vec b) {
    const Vec d = b - a;
    const i64 denom = d.sq();
    if (!denom) return float(a.sq());
    const i64 proj = -dot(a, d);
    if (proj <= 0) return float(a.sq());
    if (proj >= denom) return float(b.sq());
    const float cross = float(a.x * d.y - a.y * d.x);
    return cross * cross / float(denom);
}

constexpr int Directions = 20;
constexpr int Horizon = 19;
constexpr int Models = 6;
constexpr int BadDistance = 100000000;

std::array<Vec, Directions> compass() {
    std::array<Vec, Directions> d{};
    for (int i = 0; i < Directions; ++i) {
        const double angle = 6.283185307179586 * i / Directions;
        d[i] = {i64(std::lround(1000 * std::cos(angle))), i64(std::lround(1000 * std::sin(angle)))};
    }
    return d;
}

const auto dirs = compass();

Action control(Vec move, int act = A_NONE, Vec attack = {}) {
    Action a;
    a.mx = move.x;
    a.my = move.y;
    a.act = act;
    a.ax = attack.x;
    a.ay = attack.y;
    return a;
}

bool vulnerable(const Player& p, const Config& c) {
    return p.st != S_REWIND && p.safe == 0 && !(c.amp_safe && p.amp > c.amp_dur - c.amp_safe);
}

bool dash_moving(const Player& p, const Config& c) {
    return p.st == S_DASH && p.timer > c.dash_post && p.timer <= c.dash_t + c.dash_post;
}

bool able_kick(const Player& p, const Config& c) {
    return p.safe == 0 && (p.st == S_FREE || (c.dash_kick && dash_moving(p, c)));
}

// Fast movement projection. Interactions between actors are checked separately with Game.
struct Frame {
    Vec p, v, axis;
    int state = S_FREE, timer = 0, safe = 0, amp = 0;
    bool pit = false;
    bool unkick = false;
    bool invuln(const Config& c) const {
        return state == S_REWIND || safe > 0 || (c.amp_safe > 0 && amp > c.amp_dur - c.amp_safe);
    }
};

Frame frame(const Player& p) {
    return {pos(p), vel(p), aim(p), int(p.st), int(p.timer), int(p.safe), int(p.amp), false, false};
}

void move_one(Frame& f, Vec command, const Player& anchor, const Map& map, const Config& c, i64 t) {
    f.unkick = f.state == S_STUN || (f.state == S_FREE && f.timer > 0);
    const bool dash = f.state == S_DASH && f.timer > c.dash_post && f.timer <= c.dash_t + c.dash_post;
    const bool protected_pit = (dash && f.timer > c.dash_post + 1);
    if (f.state == S_REWIND) {
        const i64 count = std::max<i64>(1, anchor.hn);
        const i64 phase = std::clamp<i64>(f.timer - 1, 0, c.rewind_dur);
        const i64 numerator = (count - 1) * phase;
        const i64 i = numerator / c.rewind_dur;
        Vec next{anchor.hx[i], anchor.hy[i]};
        if (numerator % c.rewind_dur != 0 && i + 1 < count) {
            const Vec w{anchor.hx[i + 1], anchor.hy[i + 1]};
            next = blend(next, w, 1000 * (numerator % c.rewind_dur) / c.rewind_dur);
        }
        f.v = next - f.p;
        f.p = next;
    } else if (dash) {
        f.v = f.axis.ratio(c.dash_v, UNIT);
        f.p = moved(map, c, f.p, f.v);
        if (f.timer == c.dash_post + 1) f.v = f.v.ratio(c.run_v, c.dash_v);
    } else if (f.state == S_STUN) {
        const Vec old = f.v;
        if (f.v.sq()) f.p = moved(map, c, f.p, f.v);
        if (c.wall_daze && (old - f.v).sq() >= c.daze_v * c.daze_v) {
            f.v = {};
            f.timer = int(std::max<i64>(f.timer, c.wall_daze + 1));
        } else {
            f.v = f.v.ratio(c.kick_keep, 1000);
        }
    } else {
        const i64 pct = f.state == S_FREE ? 100 : (f.state == S_THROW || f.state == S_THROWN ? c.throw_move : 0);
        const i64 run = f.amp > 0 ? rdiv(c.run_v * c.amp_speed, 100) : c.run_v;
        const i64 acc = f.amp > 0 ? rdiv(c.acc * c.amp_speed, 100) : c.acc;
        const Vec goal = pct > 0 ? command.scaled(rdiv(run * pct * std::min(command.len(), UNIT), 100 * UNIT)) : Vec{};
        const Vec diff = goal - f.v;
        f.v = f.v + (diff.sq() > acc * acc ? diff.scaled(acc) : diff);
        if (f.v.sq()) f.p = moved(map, c, f.p, f.v);
    }
    if (f.state != S_FREE && --f.timer <= 0) {
        switch (f.state) {
            case S_THROW: f.state = S_THROWN; f.timer = int(c.throw_post); break;
            case S_KICK: f.state = S_KICKED; f.timer = int(c.kick_post); break;
            case S_REWIND: f.p = {anchor.rwx, anchor.rwy}; f.v = {}; f.safe = int(c.rewind_safe + 1);
                           f.state = S_FREE; break;
            case S_STUN: f.state = S_FREE; f.timer = 2; break;
            default: f.state = S_FREE; break;
        }
        if (f.timer <= 0) f.state = S_FREE;
    }
    f.pit = !protected_pit && f.state != S_REWIND && f.state != S_STUN &&
        cell_of_point(c, map, f.p.x, f.p.y, t) == C_PIT;
    if (f.state == S_FREE && f.timer > 0) --f.timer;
    if (f.safe > 0) --f.safe;
    if (f.amp > 0) --f.amp;
}

// Body-clearance graph on a half-cell lattice. Dash links only cross actual gaps.
struct Navigator {
    struct RouteQueue {
        using Entry=std::pair<int,int>;
        std::array<std::vector<Entry>,32> bucket;
        unsigned floor=0;
        int size=0;

        static int slot(unsigned bits) {
            if (!bits) return 0;
            int i=1;
            if (bits>=65536u) { bits>>=16; i+=16; }
            if (bits>=256u) { bits>>=8; i+=8; }
            if (bits>=16u) { bits>>=4; i+=4; }
            if (bits>=4u) { bits>>=2; i+=2; }
            if (bits>=2u) ++i;
            return i;
        }
        void reset() {
            for (auto& items:bucket) items.clear();
            floor=0;
            size=0;
        }
        void push(int key,int value) {
            const int id=slot(unsigned(key)^floor);
            bucket[id].emplace_back(key,value);
            ++size;
        }
        bool empty() const { return size==0; }
        Entry pop() {
            if (bucket[0].empty()) {
                int id=1;
                while (bucket[id].empty()) ++id;
                unsigned next=std::numeric_limits<unsigned>::max();
                for (const Entry& e:bucket[id]) next=std::min(next,unsigned(e.first));
                floor=next;
                for (const Entry& e:bucket[id]) bucket[slot(unsigned(e.first)^floor)].push_back(e);
                bucket[id].clear();
            }
            Entry e=bucket[0].back();
            bucket[0].pop_back();
            --size;
            return e;
        }
    };

    RouteQueue open;
    std::shared_ptr<const Map> map;
    int nx = 0, ny = 0;
    std::vector<int> terrain, edges, pit, distance;
    Vec goal{-100000, -100000};
    int goalCell = -1;

    std::vector<std::vector<int>> dashIncoming;
    int dashCost=3100;
    static constexpr i64 NavStep=CELL/2;

    int x_node(i64 x) const { return int(fdiv(x+NavStep/2,NavStep))-1; }
    int y_node(i64 y) const { return int(fdiv(y+NavStep/2,NavStep))-1; }

    int pit_near(Vec p) const {
        const int x=cell_index(p.x),y=cell_index(p.y);
        if (!map->inside(x,y)) return 0;
        return pit[y*map->nx+x];
    }

    i64 route_distance(Vec p) const {
        if (distance.empty()) return BadDistance;
        const int x=x_node(p.x),y=y_node(p.y);
        i64 best=BadDistance;
        for (int j=-1;j<=1;++j) for (int i=-1;i<=1;++i) {
            const int q=id(x+i,y+j);
            if (!ready(q) || distance[q]>=BadDistance) continue;
            const i64 cost=distance[q]+(at(q)-p).len();
            best=std::min(best,cost);
        }
        return best;
    }

    void add_dash_links(const Config& c) {
        dashIncoming.assign(nx*ny,{});
        if (c.dash_t<1 || c.dash_t>12 || c.dash_v<100) return;
        for (int q=0;q<nx*ny;++q) {
            if (!ready(q)) continue;
            const Vec from=at(q);
            if ((from.x%CELL==0 && from.y%CELL==0) || pit_near(from)>2) continue;
            for (int i=0;i<Directions;i+=2) {
                const Vec d=dirs[i];
                const Vec v=d.ratio(c.dash_v,UNIT);
                const Vec proposed=from+v*c.dash_t;
                const int end=index(proposed);
                if (!ready(end) || (at(end)-proposed).sq()>NavStep*NavStep ||
                    !clear(proposed,std::max<i64>(1,c.body_r-5))) continue;
                bool gap=false;
                for (int step=1;step<=c.dash_t;++step) {
                    const Vec mid=from+v*step;
                    if (map->at(cell_index(mid.x),cell_index(mid.y))==C_PIT) gap=true;
                }
                if (!gap || wall(*map,from,proposed)) continue;
                Vec land=from;
                for (int j=0;j<c.dash_t;++j) {
                    Vec speed=v;
                    land=moved(*map,c,land,speed);
                }
                if ((land-proposed).sq()>100*100 || !clear(land,c.body_r-5)) continue;
                dashIncoming[end].push_back(q);
            }
        }
    }


    static constexpr int X[8] = {1, 0, -1, 0, 1, 1, -1, -1};
    static constexpr int Y[8] = {0, 1, 0, -1, 1, -1, 1, -1};

    int id(int x, int y) const {
        return x >= 0 && y >= 0 && x < nx && y < ny ? y * nx + x : -1;
    }
    int index(Vec p) const { return id(x_node(p.x), y_node(p.y)); }
    Vec at(int q) const { return {NavStep*(1+q%nx),NavStep*(1+q/nx)}; }
    bool ready(int q) const { return q >= 0 && terrain[q] >= 0; }
    bool clear(Vec p, i64 r) const {
        const int v = map->at(cell_index(p.x), cell_index(p.y));
        return v != C_PIT && v != C_WALL && !circle_hits_wall(*map, r, p.x, p.y);
    }

    void update(const GameInfo& gi) {
        if (map == gi.map) return;
        const auto previous=map;
        const bool first=!previous;
        map=gi.map;
        nx = map->nx*2-1;
        ny = map->ny*2-1;
        const int count = nx * ny;
        if (first) {
            terrain.resize(count);
            edges.assign(count,0);
        }
        distance.clear();
        // Geometry queries touch nearby tiles only. Keep the unchanged graph after a wall breaks.
        std::vector<unsigned char> dirty;
        if (!first) {
            dirty.assign(count,0);
            for (int k=0;k<int(map->c.size());++k) {
                if (map->c[k]==previous->c[k]) continue;
                const int x=2*(k%map->nx),y=2*(k/map->nx);
                for (int j=std::max(0,y-6);j<=std::min(ny-1,y+6);++j)
                    for (int i=std::max(0,x-6);i<=std::min(nx-1,x+6);++i) dirty[j*nx+i]=1;
            }
        }
        if (first) {
            pit.resize(map->nx*map->ny);
            for (int q=0; q<int(pit.size()); ++q) {
                const int x=q%map->nx, y=q/map->nx;
                int best = 25;
                for (int j = -4; j <= 4; ++j) for (int i = -4; i <= 4; ++i) {
                    if (map->at(x+i, y+j) != C_PIT) continue;
                    best = std::min(best, i*i+j*j);
                }
                pit[q] = best;
            }
        }
        const i64 r = gi.cfg.body_r;
        for (int q=0;q<count;++q) {
            if (!first && !dirty[q]) continue;
            const Vec p=at(q);
            if (!clear(p, std::max<i64>(1, r - 8))) {
                terrain[q] = -1;
                continue;
            }
            const int wallPenalty = circle_hits_wall(*map,r+130,p.x,p.y) ? 24 : 0;
            const int nearby=pit_near(p);
            const int pitPenalty=nearby<=1 ? 63 : nearby<=4 ? 18 : 0;
            terrain[q] = wallPenalty + pitPenalty;
        }
        for (int q=0;q<count;++q) {
            if (!first && !dirty[q]) continue;
            edges[q]=0;
            if (!ready(q)) continue;
            const Vec p=at(q);
            for (int i = 0; i < 8; ++i) {
                const int next = id(q % nx + X[i], q / nx + Y[i]);
                if (!ready(next)) continue;
                if (i >= 4 && (!ready(id(q % nx + X[i],q / nx)) || !ready(id(q % nx,q / nx + Y[i])))) continue;
                if (clear(blend(p, at(next), 500), std::max<i64>(1, r - 8))) edges[q] |= 1 << i;
            }
        }
        dashCost=int((gi.cfg.dash_pre+gi.cfg.dash_t+gi.cfg.dash_post)*gi.cfg.run_v+1100);
        if (first) add_dash_links(gi.cfg);
    }

    void route(Vec target) {
        const int q = index(target);
        if (ready(q) && q == goalCell && !distance.empty()) { goal = target; return; }
        if (!ready(q) && !distance.empty() && (target - goal).sq() < CELL * CELL) return;
        goal = target;
        goalCell = q;
        distance.assign(nx * ny, BadDistance);
        open.reset();
        if (ready(q)) {
            distance[q] = 0;
            open.push(0, q);
        } else {
            for (int v = 0; v < nx * ny; ++v) {
                if (!ready(v) || (at(v) - target).sq() > 16 * CELL * CELL) continue;
                const int cost = int(2 * (at(v) - target).len());
                distance[v] = cost;
                open.push(cost, v);
            }
        }
        while (!open.empty()) {
            const auto [cost,v] = open.pop();
            if (cost != distance[v]) continue;
            for (int i = 0; i < 8; ++i) {
                if (!(edges[v] & (1 << i))) continue;
                const int next = v + X[i] + Y[i] * nx;
                const int cand=cost+terrain[v]+(i<4 ? int(NavStep) : int(NavStep*1414/1000));
                if (cand < distance[next]) {
                    distance[next] = cand;
                    open.push(cand, next);
                }
            }
            for (int q:dashIncoming[v]) {
                const int cand=cost+dashCost+terrain[v]*4;
                if (cand>=distance[q]) continue;
                distance[q]=cand;
                open.push(cand,q);
            }
        }
    }

    bool line(Vec a, Vec b, i64 r) const {
        const i64 n = (b - a).len() / (CELL / 3) + 1;
        for (i64 i = 1; i <= n; ++i) {
            const Vec p = a + (b-a).ratio(i,n);
            if (!clear(p, r)) return false;
        }
        return true;
    }

    Vec waypoint(Vec p, Vec target, i64 r) const {
        if ((target - p).sq() < 64 * CELL * CELL && line(p, target, r)) return target;
        if (distance.empty()) return target;
        const int x=x_node(p.x),y=y_node(p.y);
        int best=BadDistance;
        Vec answer = target;
        for (int j=-6;j<=6;++j) for (int i=-6;i<=6;++i) {
            const int q = id(x+i, y+j);
            if (!ready(q) || distance[q] >= best) continue;
            const Vec dest=at(q);
            if ((dest-p).sq()<155*155) continue;
            const int option = distance[q] + int((p - dest).len()) * 8 / 10;
            if (option >= best || !line(p, dest, r)) continue;
            answer = dest;
            best = option;
        }
        return answer;
    }

    float exposure(Vec p) const {
        const int nearby=pit_near(p);
        if (nearby<=1) return 1.f;
        if (nearby<=2) return 0.63f;
        if (nearby<=4) return 0.27f;
        return 0.0f;
    }
};

struct Track {
    bool known = false, visible = false;
    i64 seen = -1000;
    Player last;
    Vec wish;
    Vec predicted;
    Vec inferred;
    i64 inferredAt=-1000;
    float orbit = 0;
    float still = 0;
};

using Path = std::array<Frame, Horizon + 1>;

struct KnifeStep {
    Vec a, b;
    float uncertainty = 0;
    int owner = 0;
};

struct Threats {
    std::array<std::array<KnifeStep, MAXP * MAXK * 3 + MAXP>, Horizon + 1> knife{};
    std::array<int, Horizon + 1> count{};

    void add(int t, Vec a, Vec b, float uncertainty, int owner) {
        if (t > 0 && t <= Horizon && count[t] < int(knife[t].size()))
            knife[t][count[t]++] = {a,b,uncertainty,owner};
    }
};

struct Plan {
    Action a;
    Vec d;
    Path path;
    float value = -1e9f;
    float danger = 0;
    float quality = 0;
    bool fatal = false;
    Vec follow;
    int turn = Horizon+1;
};

struct OwnHistory {
    i64 t = -1;
    Player p;
    std::array<Knife, MAXK> knives{};
    Action a;
};

struct Bot {
    Navigator nav;
    std::array<Track, MAXP> track{};
    std::array<OwnHistory, MAX_DELAY+1> history{};
    std::array<std::array<Path, Models>, MAXP> enemy{};
    std::array<std::array<float, Models>, MAXP> weights{};
    Threats threat;
    mutable int engineRemaining=0;
    bool rebuildingNav=false;

    bool reserve_engine(int steps,int keep=0) const {
        if (steps<0 || engineRemaining<steps+keep) return false;
        engineRemaining-=steps;
        return true;
    }
    struct SweepStep { KnifeStep knife; float prior; int origin; };
    std::array<std::array<SweepStep, MAXP*MAXK*10>, 14> sweepLines;
    std::array<int, 14> sweepCount{};
    int seat = 0;
    int focus = -1;
    int previousFocus = -1;
    int orbitSign = 1;
    int alive = 0;
    bool ampGoal = false;
    bool ampNow = false;
    bool traveling = false, routed=false;
    bool pressured = false;
    i64 navTime = -100;
    i64 lastProgress = 0;
    i64 lastAttack = -100;
    float chasePressure=0.f;
    i64 kickTime = -100;
    Vec roam, waypoint, center, steering, lastMove;
    Vec previousPosition;
    std::array<int, MAXP> stunBy{};
    std::array<Vec, MAXP> lastKickPos{};
    std::array<bool, MAXP> kickPredicted{};
    float urge = 0.0f;
    i64 turnAt=0;
    SplitMix64 rhythm{0};

    void init(const GameInfo& gi) {
        seat = gi.seat;
        center = {gi.M().width()/2, gi.M().height()/2};
        nav.update(gi);
        roam = center;
        rhythm=SplitMix64(u64(gi.spx[seat])*0x9E3779B97F4A7C15ULL ^ u64(gi.spy[seat])*0x51ED270B27C6F3A1ULL ^ u64(seat));
        for (int k=0;k<gi.n;++k) positions[k][0]={0,{gi.spx[k],gi.spy[k]}};
        stunBy.fill(-1);
    }


    struct PositionSample { i64 at = -1000; Vec p; };
    static constexpr int Stored = MAXH+MAX_DELAY+4;
    std::array<std::array<PositionSample,Stored>,MAXP> positions{};
    std::array<i64,MAXP> trailStart{};

    void record_enemy(int k, i64 time, const Player& p, const Config& c) {
        if (p.st == S_REWIND) return;
        const Track& tr = track[k];
        if (tr.known && tr.last.st == S_REWIND && time > 0) {
            trailStart[k] = time;
        }
        positions[k][time % Stored] = {time,pos(p)};
    }

    void reconstruct(Player& p, int k, i64 sampleTime, const Config& c) const {
        if (c.rewind_back <= 0) return;
        const i64 end = p.st == S_REWIND ? std::max<i64>(0,sampleTime - c.rewind_dur + p.timer) : sampleTime;
        const i64 begin = std::max({i64(0),trailStart[k],end-c.rewind_back});
        if (begin > end) return;
        const int count = int(std::min<i64>(MAXH, end-begin+1));
        std::array<Vec, MAXH> nodes{};
        std::array<bool, MAXH> found{};
        for (int i=0;i<count;++i) {
            const i64 t = begin+i;
            const auto& q = positions[k][t % Stored];
            if (q.at == t) {
                nodes[i] = q.p;
                found[i] = true;
            }
        }
        if (p.st == S_REWIND && (p.rwx || p.rwy)) {
            nodes[0] = {p.rwx,p.rwy};
            found[0] = true;
        } else if (p.rwx || p.rwy) {
            nodes[0] = {p.rwx,p.rwy};
            found[0] = true;
        }
        if (!found[0]) {
            for (int i=1;i<count;++i) {
                if (!found[i]) continue;
                nodes[0] = nodes[i];
                found[0] = true;
                break;
            }
        }
        if (p.st != S_REWIND || !found[count-1]) {
            const Vec v = track[k].wish.scaled(c.run_v);
            const i64 delta = sampleTime - end;
            nodes[count-1] = pos(p) + v*std::min<i64>(6,delta*3);
            found[count-1] = true;
        }
        if (!found[0]) { nodes[0]=nodes[count-1]; found[0]=true; }
        int last = 0;
        for (int i=1;i<count;++i) {
            if (!found[i]) continue;
            for (int j=last+1;j<i;++j) nodes[j] = nodes[last] + (nodes[i]-nodes[last]).ratio(j-last,i-last);
            last=i;
        }
        for (int i=0; i<count; ++i) { p.hx[i]=nodes[i].x; p.hy[i]=nodes[i].y; }
        p.hn = count;
    }

    void unseen_return(const Game& g, int k, const Knife& d, Vec at, int start) {
        const auto& c = g.cf;
        const Vec here = pos(g.p[seat]);
        const Track& tr = track[k];
        const i64 ago=g.t-tr.seen;
        const bool locationRecent=g.t-tr.inferredAt<7;
        const i64 initialSpeed = d.st==KN_BACK ? std::max(c.recall_v,std::min(c.rewind_kv,vel(d).len())) : c.recall_v;
        if ((at-here).sq() > 10500LL*10500LL || start > 13) return;
        for (int t=start;t<=std::min(13,start+5);++t) {
            if ((!tr.known || ago>15) && !locationRecent) {
                if ((at-here).sq() <= 4900*4900 && !wall(g.M(),at,here)) {
                    const Vec endpoint = at+(here-at).scaled(t-start<4 ? initialSpeed : c.recall_v);
                    threat.add(t,at,endpoint,410.f+95.f*(t-start),k);
                }
                continue;
            }
            Vec toward=locationRecent ? tr.inferred : tr.predicted+vel(tr.last)*std::min<i64>(ago+t,7);
            if (d.st == KN_BACK && d.vx*d.vx+d.vy*d.vy >= 300*300)
                toward = blend(toward,at+vel(d)*3,600);
            const Vec v = toward-at;
            const Vec b = at+v.scaled(std::min(t-start<4 ? initialSpeed : c.recall_v,v.len()));
            i64 x,y;
            if (seg_wall(g.M(),at.x,at.y,b.x,b.y,x,y)) {
                threat.add(t,at,{x,y},310.f+40.f*(t-start),k);
                if ((at-here).sq() < 2300*2300 && !wall(g.M(),at,here))
                    threat.add(t,at,at+(here-at).scaled(c.recall_v),215.f,k);
                break;
            }
            threat.add(t,at,b,330.f+50.f*(t-start),k);
            if (t == start && (at-here).sq()<2300*2300 && !wall(g.M(),at,here))
                threat.add(t,at,at+(here-at).scaled(c.recall_v),135.f,k);
            at=b;
            if ((toward-at).sq()<c.catch_r*c.catch_r) break;
        }
    }

    void remember(const Obs& o, const Action& a) {
        OwnHistory& h = history[o.t % history.size()];
        h.t = o.t;
        h.p = o.me();
        std::copy_n(o.my_knives(), MAXK, h.knives.begin());
        h.a = a;
    }


    void infer_hidden(const Obs& o, int k) {
        Track& tr=track[k];
        const Config& c=info().cfg;
        const i64 sample=std::max<i64>(0,o.t-c.delay);
        const Knife* first=nullptr;
        for (int j=0;j<c.knives;++j) {
            const Knife& d=o.kn[k][j];
            if (d.st==KN_OUT && d.age<=8) {
                const i64 t=sample-d.age;
                if (t>tr.inferredAt && t>tr.seen-c.delay) {
                    tr.inferredAt=t;
                    tr.inferred=pos(d)-vel(d).ratio(c.knife_v*d.age,UNIT);
                }
            }
            if (d.st!=KN_BACK || vel(d).sq()<300*300) continue;
            if (!first) { first=&d; continue; }
            const Vec a=vel(*first), b=vel(d);
            const i64 det=dot(a,b.perp());
            if (iabs(det)<50000) continue;
            const Vec gap=pos(d)-pos(*first);
            const i64 u=rdiv(dot(gap,b.perp())*1000,iabs(det))*(det<0?-1:1);
            const i64 v=rdiv(dot(gap,a.perp())*1000,iabs(det))*(det<0?-1:1);
            if (u<0 || v<0 || u>35000 || v>35000) continue;
            const Vec result=pos(*first)+a.ratio(u,1000);
            if (!standable(info(),result.x,result.y,o.t) || wall(info().M(),result,pos(*first))) continue;
            tr.inferredAt=sample;
            tr.inferred=result;
        }
    }

    void update_tracks(const Obs& o) {
        const Config& c = info().cfg;
        const Vec me = pos(o.me());
        for (int k = 0; k < o.n; ++k) {
            if (k == seat) continue;
            Track& m = track[k];
            const Player& p = o.p[k];
            m.visible = p.vis && p.alive;
            if (!m.visible) {
                if (o.n>2 && p.alive) infer_hidden(o,k);
                continue;
            }
            record_enemy(k, std::max<i64>(0,o.t-c.delay), p, c);
            const bool recent = m.seen == o.t - 1;
            if (p.st == S_FREE || p.st == S_THROW || p.st == S_THROWN) {
                const Vec v = vel(p);
                const Vec step = recent ? pos(p) - pos(m.last) : v;
                const Vec measured = (step - v).sq() < 170 * 170 ? blend(v, step, 300) : v;
                const i64 speed = p.amp ? rdiv(c.run_v*c.amp_speed,100) : c.run_v;
                const Vec next = measured.ratio(UNIT, std::max<i64>(1, speed));
                if (!recent) m.wish = next;
                else if (p.st == S_FREE) {
                    const Vec anticipate = m.last.st == S_FREE ? next + (v - vel(m.last)).ratio(520, speed) : next;
                    m.wish = blend(m.wish, anticipate, 700);
                    if (m.wish.sq() > 1000 * 1000) m.wish = m.wish.scaled(1000);
                } else if (v.sq() > 100 * 100) {
                    m.wish = blend(m.wish, v.scaled(UNIT), 330);
                }
                const Vec toward = (me - pos(p)).scaled(1000);
                const double side = dot(toward.perp(), m.wish) / 1e6;
                m.orbit = 0.93f * m.orbit + 0.07f * float(side);
                m.still = 0.96f * m.still + (v.sq() < 60 * 60 ? 0.04f : 0.0f);
            }
            if (p.st == S_STUN && (!recent || m.last.st != S_STUN)) {
                stunBy[k] = -1;
                if (kickPredicted[k] && o.t - kickTime <= c.delay + c.kick_pre + 2 &&
                    (pos(p) - lastKickPos[k]).sq() < 800 * 800) stunBy[k] = seat;
            }
            if (p.st != S_STUN) stunBy[k] = -1;
            m.last = p;
            m.seen = o.t;
            m.known = true;
            m.predicted = pos(p);
        }
    }

    // Advance the delayed observation with recent self actions, then restore current self state.
    Game aligned(const Obs& o) {
        const auto& gi = info();
        const auto& c = gi.cfg;
        Game g(gi, o);
        g.live = gi.map;
        g.live_fallen = 0;
        g.live_wver = 0;
        const i64 past = o.t - std::min(o.t, c.delay);
        for (int k = 0; k < o.n; ++k) {
            if (k == seat) continue;
            if (g.p[k].alive && !g.p[k].unknown) {
                reconstruct(g.p[k],k,past,c);
                g.p[k].kicked_by = stunBy[k];
            }
            if (!g.p[k].alive)
                for (int j = 0; j < c.knives; ++j) g.kn[k][j].orphan = 1;
        }
        if (past == o.t || history[past % history.size()].t != past) return g;
        bool relevant = false;
        for (int k = 0; k < o.n && !relevant; ++k) {
            if (k == seat) continue;
            relevant = o.p[k].alive && o.p[k].vis;
            for (int i = 0; i < c.knives; ++i)
                relevant = relevant || knife_flying(o.kn[k][i].st) || o.kn[k][i].prime > 0;
        }
        if (!relevant) return g;
        reserve_engine(int(o.t-past));
        g.t=past;
        for (i64 t=past; t<o.t; ++t) {
            const OwnHistory& h = history[t % history.size()];
            if (h.t != t) break;
            g.p[seat] = h.p;
            for (int i = 0; i < c.knives; ++i) g.kn[seat][i] = h.knives[i];
            Action a[MAXP]{};
            a[seat] = h.a;
            for (int k = 0; k < o.n; ++k) {
                if (k == seat) continue;
                a[k] = control(track[k].wish);
                if (g.p[k].unknown) {
                    for (int j = 0; j < c.knives; ++j) {
                        Knife& d = g.kn[k][j];
                        if (d.st == KN_BACK && vel(d).sq() > 1) {
                            d.x += d.vx; d.y += d.vy;
                        }
                    }
                }
            }
            g.over = false;
            g.step(a);
        }
        g.p[seat] = o.me();
        for (int i = 0; i < c.knives; ++i) g.kn[seat][i] = o.kn[seat][i];
        for (int k = 0; k < o.n; ++k) {
            if (k == seat || !o.p[k].alive) continue;
            if (!g.p[k].alive) {
                const Vec predicted = pos(g.p[k]);
                g.p[k] = o.p[k];
                g.p[k].x = predicted.x; g.p[k].y = predicted.y;
                g.p[k].unknown = !o.p[k].vis;
                reconstruct(g.p[k],k,past,c);
                for (int j = 0; j < c.knives; ++j)
                    if (g.kn[k][j].st == KN_GONE) g.kn[k][j] = o.kn[k][j];
            }
            if (!g.p[k].unknown) track[k].predicted = pos(g.p[k]);
        }
        std::copy_n(o.whp,o.nobj,g.whp);
        g.live = gi.map;
        g.live_wver = g.wver;
        g.amp_on = o.amp_on;
        g.amp_next = o.amp_next;
        g.t = o.t;
        g.over = false;
        return g;
    }


    std::array<int,MAXP> likelyOpponent{};

    void assign_opponents(const Game& g) {
        likelyOpponent.fill(seat);
        if (g.n<=2) return;
        for (int k=0;k<g.n;++k) {
            const Player& p=g.p[k];
            if (k==seat || !p.alive || p.unknown) continue;
            float lowest=1e9f;
            for (int j=0;j<g.n;++j) {
                if (k==j || !g.p[j].alive || g.p[j].unknown) continue;
                const Player& e=g.p[j];
                const Vec axis=pos(e)-pos(p);
                const i64 dist=axis.len();
                float cost=float(dist);
                if (wall(g.M(),pos(p),pos(e))) cost+=3400.f;
                if (p.st==S_KICK || p.st==S_THROW || p.st==S_THROWN || p.st==S_KICKED) {
                    const float front=float(dot(axis,aim(p)))/float(UNIT*std::max<i64>(1,dist));
                    cost+=1.9e3f*(1.f-front);
                }
                if (e.st==S_STUN) cost-=650.f;
                if (e.st==S_REWIND) cost+=1050.f;
                if (cost<lowest) { lowest=cost; likelyOpponent[k]=j; }
            }
        }
    }

    float crossfire_lane(const Game& g, Vec p, int tick) const {
        if (g.n<3 || alive<2) return 0.f;
        float risk=0.f;
        for (int k=0;k<g.n;++k) {
            if (k==seat || !g.p[k].alive || g.p[k].unknown || g.p[k].hand==0) continue;
            const int target=likelyOpponent[k];
            if (target==seat || target==k || !g.p[target].alive || g.p[target].unknown) continue;
            const Vec from=enemy[k][0][tick].p;
            const Vec receiver=enemy[target][0][tick].p;
            const Vec delta=receiver-from;
            const i64 length=delta.len();
            if (length<1200 || length>7600 || (p-from).sq()>10300*10300) continue;
            const float onRay=float(dot(p-from,delta))/float(length);
            if (onRay<1000.f || onRay>float(g.cf.range+300)) continue;
            const float perpendicular=std::abs(float(dot(p-from,delta.perp()))/float(length));
            if (perpendicular>1600.f || wall(g.M(),from,p)) continue;
            const float stretch=1.f-ramp(onRay,float(g.cf.range-1600),float(g.cf.range+300));
            const float timing=g.p[k].tcd<=5 || g.p[k].st==S_THROW ? 1.f : 0.68f;
            risk=std::max(risk,timing*stretch*(1.f-ramp(perpendicular,480.f,1600.f)));
        }
        return risk;
    }

    Vec want_enemy(const Game& g, int k, int model, const Frame& f, int t) const {
        const auto& c = g.cf;
        const Track& tr = track[k];
        const int other=likelyOpponent[k];
        const Player& pursued=g.p[other];
        const Vec target=pos(pursued)+vel(pursued).ratio(std::min(t,6),2);
        const Vec toward = (target - f.p).scaled(UNIT);
        const Vec recent = tr.wish;
        if (model == 0) return recent;
        if (model == 1) {
            if (g.amp_on && (f.p - center).sq() < 5000 * 5000) {
                if ((f.p - center).sq() < (c.amp_r - 120) * (c.amp_r - 120)) return {};
                return (center - f.p).scaled(UNIT);
            }
            return blend(recent, toward, 300).scaled(std::min<i64>(UNIT, recent.len() + 220));
        }
        if (model == 2) return blend(recent, toward, 850).scaled(UNIT);
        if (model == 3) return blend(recent, -toward, 850).scaled(UNIT);
        if (model == 4) return blend(recent, toward.perp(), 850).scaled(UNIT);
        return blend(recent, -toward.perp(), 850).scaled(UNIT);
    }

    void forecast_enemies(const Game& g) {
        for (int k = 0; k < g.n; ++k) {
            const Player& p = g.p[k];
            if (k == seat || !p.alive || p.unknown) continue;
            const auto& tr = track[k];
            const Vec relative=(pos(g.p[likelyOpponent[k]])-pos(p)).scaled(UNIT);
            const float approach = float(dot(tr.wish, relative)) / 1e6f;
            auto& w = weights[k];
            w={0.39f,0.13f,0.09f,0.09f,0.15f,0.15f};
            if (likelyOpponent[k]!=seat) w[1]+=0.07f;
            w[2] += std::max(approach, 0.0f) * 0.12f;
            w[3] += std::max(-approach, 0.0f) * 0.12f;
            w[4] += std::max(tr.orbit, 0.0f) * 0.15f;
            w[5] += std::max(-tr.orbit, 0.0f) * 0.15f;
            w[0] += tr.still * 0.13f;
            float sum = 0;
            for (float a : w) sum += a;
            for (float& a : w) a /= sum;
            for (int m = 0; m < Models; ++m) {
                Path& path = enemy[k][m];
                path[0] = frame(p);
                for (int t = 1; t <= Horizon; ++t) {
                    Frame f = path[t-1];
                    const Vec command = want_enemy(g, k, m, f, t);
                    move_one(f, command, p, g.M(), g.cf, g.t + t - 1);
                    if (f.pit && path[t-1].state == S_FREE) {
                        f = path[t-1];
                        move_one(f, {}, p, g.M(), g.cf, g.t + t - 1);
                    }
                    path[t] = f;
                }
            }
        }
    }


    void forecast_crowd(const Game& root) {
        if (root.n<=2) return;
        bool collision=false;
        for (int k=0;k<root.n && !collision;++k) {
            const Player& a=root.p[k];
            if (k==seat || !a.alive || a.unknown) continue;
            for (int j=k+1;j<root.n;++j) {
                const Player& b=root.p[j];
                if (j==seat || !b.alive || b.unknown) continue;
                const i64 gap=(pos(a)-pos(b)).sq();
                if (gap<4300*4300 || (gap<6400*6400 && (a.st==S_KICK || b.st==S_KICK))) {
                    collision=true;
                    break;
                }
            }
        }
        if (!collision || !reserve_engine(2*Horizon,110)) return;
        const auto& c=root.cf;
        for (int model : {0,2}) {
            Game g=root;
            g.p[seat].unknown=1;
            Action a[MAXP]{};
            for (int t=0;t<Horizon;++t) {
                for (int k=0;k<root.n;++k) {
                    const Player& p=g.p[k];
                    if (k==seat || !p.alive || p.unknown) continue;
                    a[k]=control(want_enemy(root,k,model,frame(p),t+1));
                    if (model==0 || t>5 || !able_kick(p,c)) continue;
                    int selected=-1;
                    Vec toward;
                    i64 min=c.kick_reach*c.kick_reach;
                    for (int j=0;j<root.n;++j) {
                        if (j==seat || j==k || !g.p[j].alive || g.p[j].unknown || !vulnerable(g.p[j],c) ||
                            g.p[j].st==S_STUN || (g.p[j].st==S_FREE && g.p[j].timer>0)) continue;
                        const Vec d=pos(g.p[j])+vel(g.p[j])-pos(p);
                        if (d.sq()>=min || wall(g.M(),pos(p),pos(g.p[j]))) continue;
                        toward=d; selected=j; min=d.sq();
                    }
                    if (selected>=0) {
                        a[k].act=A_KICK; a[k].ax=toward.x; a[k].ay=toward.y;
                    }
                }
                g.over=false;
                g.step(a);
                for (int k=0;k<root.n;++k) {
                    if (k==seat || !root.p[k].alive || root.p[k].unknown) continue;
                    const Player& p=g.p[k];
                    Frame f=frame(p);
                    if (!p.alive) f.pit=true;
                    f.unkick=p.st==S_STUN || (p.st==S_FREE && p.timer>0);
                    enemy[k][model][t+1]=f;
                }
            }
        }
    }

    void line_threat(const Game& g, int k, Vec at, Vec axis, i64 range, int start, float fuzz) {
        const Vec end = at + axis.ratio(range, UNIT);
        i64 x, y;
        if (seg_wall(g.M(), at.x, at.y, end.x, end.y, x, y)) range = std::min(range, (Vec{x,y} - at).len());
        for (int t = start; range > 0 && t <= Horizon; ++t) {
            const i64 advance = std::min(range, g.cf.knife_v);
            const Vec b = at + axis.ratio(advance, UNIT);
            threat.add(t, at, b, fuzz, k);
            at = b;
            range -= advance;
        }
    }

    void forecast_threats(const Game& g) {
        const Config& c = g.cf;
        const Vec me = pos(g.p[seat]);
        threat.count.fill(0);
        for (int k = 0; k < g.n; ++k) {
            if (k == seat) continue;
            const Player& owner = g.p[k];
            const bool known = owner.alive && !owner.unknown;
            if (known && owner.st == S_THROW && owner.timer > 0 && (pos(owner) - me).sq() < (c.range + 4200) * (c.range + 4200)) {
                const int pre = int(std::min<i64>(Horizon, owner.timer));
                const Vec release = enemy[k][0][pre].p;
                if (!circle_hits_wall(g.M(), c.body_r, release.x, release.y))
                    line_threat(g,k,release,aim(owner),c.range,pre+1,195.0f);
            }
            for (int j = 0; j < c.knives; ++j) {
                const Knife& d = g.kn[k][j];
                if (!knife_flying(d.st) && d.prime <= 0) continue;
                const Vec start = pos(d);
                if ((start - me).sq() > 21000LL * 21000LL) continue;
                if (!known && (d.st == KN_BACK || d.prime > 0)) {
                    const int startTick = d.st == KN_BACK ? 1 : int(d.prime);
                    if (d.st == KN_OUT) line_threat(g,k,start,vel(d),std::min(d.left,c.knife_v*(startTick-1)),1,70.0f);
                    unseen_return(g,k,d,advance_knife(g,d,startTick-1),startTick);
                    continue;
                }
                if (d.st == KN_OUT && d.prime <= 0) {
                    line_threat(g,k,start,vel(d),d.left,1,55.0f);
                    continue;
                }
                int state = int(d.st);
                i64 left = d.left;
                Vec at = start;
                for (int t = 1; t <= Horizon; ++t) {
                    if (d.prime > 0 && t == d.prime) state = KN_BACK;
                    if (!knife_flying(state)) continue;
                    Vec b;
                    bool catchup = false;
                    if (state == KN_OUT) {
                        const i64 advance = std::min(c.knife_v, left);
                        b = at + vel(d).ratio(advance, UNIT);
                        left -= advance;
                    } else if (known) {
                        const Frame& f = enemy[k][0][t];
                        const Vec v = f.p - at;
                        const i64 speed = f.state == S_REWIND ? std::max(c.rewind_kv,c.recall_v) : c.recall_v;
                        const i64 l = v.len();
                        b = l <= speed ? f.p : at + v.ratio(speed, l);
                        catchup = l <= speed + c.catch_r;
                    } else {
                        if (vel(d).sq() < 10 * 10 || t > 7) break;
                        b = at + vel(d);
                    }
                    i64 x, y;
                    const bool hitWall = seg_wall(g.M(), at.x, at.y, b.x, b.y, x, y);
                    if (hitWall) b = {x,y};
                    threat.add(t,at,b,state == KN_OUT ? 60.0f : (known ? 95.0f + 20.0f*t : 190.0f + 40.0f*t),k);
                    at = b;
                    if (hitWall || (state == KN_OUT && left <= 0)) state = KN_GROUND;
                    if (catchup || (hitWall && d.prime < t)) break;
                }
            }
        }
    }


    Vec rewind_track_point(const Game& g, const Player& p, int k, int index) const {
        const int latest = int(p.hn) - 1;
        if (index > latest) return enemy[k][0][std::min(Horizon,index-latest)].p;
        if (index >= 0) return {p.hx[index],p.hy[index]};
        return pos(p);
    }

    Vec rewind_position(const Game& g, const Player& p, int k, int cast, int step) const {
        const Config& c = g.cf;
        const int end = std::max(0,int(p.hn)-1+cast);
        const int begin = std::max(0,end-int(c.rewind_back));
        const int phase = int(c.rewind_dur) - step;
        const int num = (end-begin)*phase;
        const int index = begin + num/int(c.rewind_dur);
        const Vec a = rewind_track_point(g,p,k,index);
        if (num % c.rewind_dur == 0) return a;
        const Vec b = rewind_track_point(g,p,k,index+1);
        return a + (b-a).ratio(num % c.rewind_dur,c.rewind_dur);
    }

    Vec advance_knife(const Game& g, const Knife& d, int elapsed) const {
        if (!knife_flying(d.st) || elapsed <= 0) return pos(d);
        if (d.st == KN_BACK) return pos(d) + vel(d)*elapsed;
        const i64 distance = std::min(d.left,g.cf.knife_v*elapsed);
        const Vec end = pos(d) + vel(d).ratio(distance,UNIT);
        i64 x,y;
        return seg_wall(g.M(),d.x,d.y,end.x,end.y,x,y) ? Vec{x,y} : end;
    }


    void forecast_world_threats(const Game& root) {
        const auto& c=root.cf;
        const Vec us=pos(root.p[seat]);
        int blades=0, winding=0;
        bool fragile=false;
        for (int k=0;k<root.n;++k) {
            if (k!=seat && root.p[k].alive && !root.p[k].unknown && root.p[k].st==S_THROW &&
                (pos(root.p[k])-us).sq()<6500*6500) ++winding;
            for (int j=0;j<c.knives;++j) {
                const Knife& d=root.kn[k][j];
                if (!knife_flying(d.st) || (pos(d)-us).sq()>7800*7800) continue;
                ++blades;
                if (d.st!=KN_OUT || root.M().nobj==0) continue;
                const Vec dest=pos(d)+vel(d).ratio(std::min(d.left,3*c.knife_v),UNIT);
                i64 x,y;
                if (!seg_wall(root.M(),d.x,d.y,dest.x,dest.y,x,y)) continue;
                int object[4];
                const int count=objects_at(root.M(),x,y,object,4);
                for (int i=0;i<count;++i)
                    if (root.whp[object[i]]<=2) fragile=true;
            }
        }
        if (!fragile && blades+winding<2) return;
        if (blades==0 && winding==0) return;
        Game g=root;
        Action a[MAXP]{};
        const int span=fragile ? 13 : 9;
        if (!reserve_engine(span,70)) return;
        for (int t=1;t<=span;++t) {
            Knife prior[MAXP][MAXK];
            for (int k=0;k<root.n;++k) {
                for (int j=0;j<c.knives;++j) prior[k][j]=g.kn[k][j];
                if (k==seat) a[k]=control(vel(root.p[k]).scaled(UNIT));
                else if (g.p[k].alive && !g.p[k].unknown) a[k]=control(want_enemy(root,k,0,frame(g.p[k]),t));
                else a[k]=control({});
            }
            g.over=false;
            g.step(a);
            for (int k=0;k<root.n;++k) {
                if (k==seat) continue;
                for (int j=0;j<c.knives;++j) {
                    const Knife& a=prior[k][j];
                    const Knife& b=g.kn[k][j];
                    if (!knife_flying(a.st) && !(a.prime==1 && (a.st==KN_GROUND || a.st==KN_OUT))) continue;
                    const Vec x=pos(a),y=pos(b);
                    if ((x-y).sq()<4 || ((x-us).sq()>8000*8000 && (y-us).sq()>8000*8000)) continue;
                    bool covered=false;
                    for (int q=0;q<threat.count[t];++q) {
                        const auto& h=threat.knife[t][q];
                        if (h.owner==k && (x-h.a).sq()<185*185 && (y-h.b).sq()<245*245) {
                            covered=true; break;
                        }
                    }
                    if (!covered) threat.add(t,x,y,b.st==KN_BACK?180.f+15.f*t:110.f+9.f*t,k);
                }
            }
        }
    }

    float blade_space(const Game& g, const Path& line) const {
        if (!vulnerable(g.p[seat],g.cf)) return 0.0f;
        const auto& c=g.cf;
        const i64 gap=c.body_r+c.knife_r+135;
        float pressure=0.f;
        for (int k=0;k<g.n;++k) {
            if (k==seat || !g.p[k].alive || g.p[k].unknown || g.p[k].wcd>9 || g.p[k].st==S_REWIND) continue;
            const int frame=std::clamp<int>(int(g.p[k].wcd)+2,3,8);
            const Vec p=line[frame].p;
            for (int j=0;j<c.knives;++j) {
                const auto& d=g.kn[k][j];
                if (d.st!=KN_GROUND || (pos(d)-p).sq()>(gap+600)*(gap+600)) continue;
                if (wall(g.M(),pos(d),p)) continue;
                pressure=std::max(pressure,1.f-ramp(float((pos(d)-p).len()),float(gap-150),float(gap+580)));
            }
        }
        return 1.23f*pressure;
    }

    // Test hostile rewind start times across the visibility delay and the next few turns.
    void forecast_sweeps(const Game& g, const Obs& o) {
        sweepCount.fill(0);
        const auto& c = g.cf;
        if (!c.rewind_knives || !c.rewind_back || c.rewind_dur < 1) return;
        const Vec here = pos(g.p[seat]);
        const int delay = int(std::min(g.t,c.delay));
        const int end = 6;
        for (int k=0;k<g.n;++k) {
            if (k==seat || !g.p[k].alive) continue;
            const Player& p = g.p[k];
            if (p.unknown) {
                const Track& tr = track[k];
                const i64 elapsed = g.t-tr.seen;
                if ((!tr.known && g.t < c.rewind_start) ||
                    (tr.known && tr.last.wcd > elapsed + delay + end)) continue;
                for (int j=0;j<c.knives;++j) {
                    const Knife& d = g.kn[k][j];
                    if (d.st != KN_GROUND && d.st != KN_OUT) continue;
                    const Vec blade = pos(d);
                    if ((blade-here).sq() > 4300*4300 || wall(g.M(),blade,here)) continue;
                    if (!tr.known || elapsed > 8 || tr.last.st == S_REWIND) {
                        for (int t=1;t<=5;++t) add_sweep(t,blade,blade,k,320.f,0.25f);
                        continue;
                    }
                    Vec at = blade;
                    for (int t=1;t<=6;++t) {
                        const Vec dest = tr.predicted + vel(tr.last)*std::min<i64>(elapsed+delay,t+2);
                        const Vec v = dest-at;
                        const Vec next = at + v.scaled(std::min(v.len(),std::max(c.rewind_kv,c.recall_v)));
                        if (wall(g.M(),at,next)) break;
                        add_sweep(t,at,next,k,300.f+t*50.f,0.38f);
                        at = next;
                    }
                }
                continue;
            }
            if (p.st == S_REWIND || p.wcd > end || p.hn < 1) continue;
            const bool cleared = p.hn > c.rewind_back / 2;
            const int begin = std::max(-delay, int(p.wcd) > 0 ? int(p.wcd) : -delay);
            int firstHand = -1;
            for (int j=0;j<c.knives;++j) if (g.kn[k][j].st == KN_HAND) { firstHand=j; break; }
            for (int cast=begin;cast<=end;++cast) {
                const int maxStep = std::min<int>(int(c.rewind_dur)+1,12);
                std::array<Vec,14> owner{};
                for (int i=1;i<=maxStep;++i) {
                    owner[i] = rewind_position(g,p,k,cast,std::min<int>(i,int(c.rewind_dur)));
                }
                for (int j=0;j<c.knives;++j) {
                    const Knife& d = cast < 0 ? o.kn[k][j] : g.kn[k][j];
                    Vec at;
                    if (d.st == KN_GROUND || d.st == KN_OUT || d.st == KN_BACK) {
                        at = advance_knife(g,d,cast < 0 ? cast+delay : cast);
                    } else if (j == firstHand && d.st == KN_HAND && p.st == S_THROW && cast >= p.timer && cast >= 0) {
                        const int release = int(p.timer);
                        at = enemy[k][0][release].p;
                        const Vec end = at + aim(p).ratio(std::min(c.range,c.knife_v*(cast-release)),UNIT);
                        i64 x,y;
                        at = seg_wall(g.M(),at.x,at.y,end.x,end.y,x,y) ? Vec{x,y}:end;
                    } else continue;
                    if ((at-here).sq() > 21000LL*21000LL) continue;
                    for (int i=1;i<=maxStep;++i) {
                        const int tick = cast+i;
                        if (tick > 13) break;
                        const Vec v = owner[i]-at;
                        const i64 speed = i < c.rewind_dur ? std::max(c.rewind_kv,c.recall_v) : c.recall_v;
                        const i64 distance = v.len();
                        Vec b = distance <= speed ? owner[i] : at+v.ratio(speed,distance);
                        i64 x,y;
                        const bool blocked = seg_wall(g.M(),at.x,at.y,b.x,b.y,x,y);
                        if (blocked) b = {x,y};
                        if ((at-here).sq() < 7200*7200 || (b-here).sq() < 7200*7200) {
                            const float fuzz = 100.0f + (cast < 0 ? 70.f : 16.f*cast) + (cleared ? 0.f : 115.f);
                            const float prior = cast <= 0 ? 1.0f : 1.0f/(1.0f + 0.12f*cast);
                            add_sweep(tick,at,b,k,fuzz,prior,cast);
                        }
                        if (blocked || distance <= speed+c.catch_r) break;
                        at = b;
                    }
                }
            }
        }
    }

    void add_sweep(int t, Vec a, Vec b, int owner, float uncertainty, float prior, int origin=8) {
        if (t>0 && t<=13 && sweepCount[t] < int(sweepLines[t].size()))
            sweepLines[t][sweepCount[t]++] = {{a,b,uncertainty,owner},prior,origin};
    }

    float sweep_risk(const Game& g, const Path& line, int hard) const {
        const i64 radius = g.cf.body_r+g.cf.knife_r;
        float peak = 0.0f;
        for (int t=1;t<=11;++t) {
            if (line[t-1].invuln(g.cf) && line[t].invuln(g.cf)) continue;
            float risk = 0;
            for (int j=0;j<sweepCount[t];++j) {
                const auto& s = sweepLines[t][j];
                const auto& h = s.knife;
                const Vec a = h.a - line[t-1].p;
                const Vec b = h.b - line[t].p;
                const i64 bound = radius + i64(h.uncertainty) + 540;
                if ((a.x > bound && b.x > bound) || (a.x < -bound && b.x < -bound) ||
                    (a.y > bound && b.y > bound) || (a.y < -bound && b.y < -bound)) continue;
                const float dist = std::sqrt(passing2(a,b));
                const float near = 1.0f-ramp(dist,float(radius-160),float(radius)+h.uncertainty+335.f);
                const float buffer = 1.0f-ramp(dist,float(radius)+h.uncertainty+80.f,float(bound));
                risk = std::max(risk,s.prior*(near+0.16f*buffer));
            }
            const float weight = 1.0f/(1.0f+0.48f*std::max(0,t-std::max(2,hard)));
            peak = std::max(peak,risk*weight);
        }
        return peak;
    }


    float occupied_lane(const Game& g, int opponent, Vec p, int tick) const {
        const Player& e=g.p[opponent];
        const Vec they=enemy[opponent][0][tick].p;
        const Vec toward=p-they;
        const i64 dist=toward.len();
        if (dist>9800 || wall(g.M(),p,they)) return 0.f;
        float focusWeight=1.0f;
        for (int q=0;q<g.n;++q) {
            if (q==seat || q==opponent || !g.p[q].alive || g.p[q].unknown) continue;
            const Vec otherPosition=enemy[q][0][tick].p;
            const i64 distOther=(otherPosition-they).len();
            if (distOther+1400>=dist || wall(g.M(),they,otherPosition)) continue;
            focusWeight=std::min(focusWeight,0.63f);
        }
        if (e.st==S_THROW || e.st==S_KICK) {
            const double aimed=double(dot(aim(e),toward))/(1000.0*std::max<i64>(1,dist));
            if (aimed<0.50 && e.timer+3>=tick) focusWeight*=0.68f;
            else if (aimed>0.85) focusWeight*=1.15f;
        }
        const float inRange=1.f-ramp(float(dist),4100.f,9800.f);
        const float resource=(e.hand ? 0.68f : 0.27f)+(e.wcd<=8 ? 0.25f : 0.f)+(e.amp>0 ? 0.30f : 0.f);
        const float close=1.f-ramp(float(dist),1600.f,g.cf.kick_reach+1400.f);
        return focusWeight*(inRange*resource+0.52f*close);
    }

    float ffa_field(const Game& g, Vec p, int tick) const {
        if (g.n<3 || alive<2) return 0.0f;
        float sum=0;
        float worst=0;
        for (int k=0;k<g.n;++k) {
            if (k==seat || !g.p[k].alive || g.p[k].unknown) continue;
            const float value=occupied_lane(g,k,p,tick);
            worst=std::max(worst,value);
            sum+=value;
        }
        return 2.25f*(sum-worst)+0.90f*worst;
    }

    bool ffa_opening(const Game& g, const Obs& o, Vec& target) const {
        if (g.n<3 || alive<2 || o.amp_on || o.amp_next<0 || o.amp_next-g.t<54) return false;
        const auto& c=g.cf;
        const bool first=o.amp_next==c.amp_start;
        const Player& me=g.p[seat];
        if ((!first && me.hand>0) || (me.amp>c.amp_dur-c.amp_safe)) return false;
        const Vec here=pos(me);
        const i64 ring=std::clamp<i64>(std::min(g.M().width(),g.M().height())*30/100,3600,6350);
        Vec ray=(here-center).scaled(UNIT);
        if (!ray.sq()) ray=(Vec{g.spx[seat],g.spy[seat]}-center).scaled(UNIT);
        float best=-1e9f;
        Vec dest=here;
        for (int i=0;i<=Directions;++i) {
            const Vec p=center+(i==Directions ? ray : dirs[i]).ratio(ring,UNIT);
            if (!nav.clear(p,c.body_r+18)) continue;
            const int cell=g.M().at(cell_index(p.x),cell_index(p.y));
            float value= -ffa_field(g,p,7)*1.9f-0.23f*float((here-p).len())/1000.f-0.58f*nav.exposure(p);
            if (cell==C_GRASS) value+=0.42f;
            else if (circle_hits_wall(g.M(),c.body_r+425,p.x,p.y)) value+=0.25f;
            if (!nav.line(here,p,std::max<i64>(1,c.body_r-9))) value-=0.7f;
            if (value>best) { best=value; dest=p; }
        }
        target=dest;
        return true;
    }

    bool choose_kick_side(const Game& g, int target, Vec& desired) const {
        const Player& me=g.p[seat];
        const Player& victim=g.p[target];
        const Config& c=g.cf;
        const Vec here=pos(me);
        const i64 dist=(pos(victim)-here).len();
        if (dist<c.kick_reach+(g.n==2 ? 165 : 230) || dist>(g.n==2 ? 5150 : 4900) || me.st==S_STUN || me.st==S_REWIND ||
            victim.st==S_STUN || victim.st==S_REWIND || me.safe>4) return false;
        const bool protectedMe=!vulnerable(me,c);
        if (me.wcd>12 && victim.hand>0 && victim.tcd<=4 && victim.st==S_FREE && !protectedMe) return false;
        const i64 look=std::clamp<i64>((dist-c.kick_reach)/std::max<i64>(1,c.run_v),3,8);
        const Vec receiver=enemy[target][0][look].p;
        const Vec straight=(receiver-here).scaled(UNIT);
        const i64 reach=std::max<i64>(c.body_r+100,c.kick_reach-260);
        float best=-0.1f;
        for (Vec shove:dirs) {
            if (dot(shove,straight)<55000) continue;
            const Vec origin=receiver-shove.ratio(reach,UNIT);
            const i64 approach=(origin-here).len();
            if (approach>3000 || !nav.clear(origin,c.body_r+12) || wall(g.M(),origin,receiver)) continue;
            if (!nav.line(here,origin,std::max<i64>(1,c.body_r-8))) continue;
            auto [utility,fall]=kick_geometry(g,origin,receiver,victim);
            if (utility<2.65f || (fall==0.f && me.hand==0)) continue;
            float result=1.18f*utility-0.00115f*float(approach)-0.84f*nav.exposure(origin);
            if (victim.wcd==0) result-=0.75f;
            if (fall>0.f) result+=0.25f;
            if (protectedMe) result+=0.5f;
            if (g.n>2 && alive>1) result-=0.28f*ffa_field(g,origin,int(look));
            if (result<=best) continue;
            desired=origin;
            best=result;
        }
        return best>(g.n==2 ? 0.72f : 0.55f);
    }


    Vec device_spot(const Game& g, Vec here) const {
        const Config& c=g.cf;
        const i64 body=std::max<i64>(1,c.body_r-6);
        if (nav.clear(center,body)) return center;
        Vec result{-1,-1};
        float best=1e9f;
        for (int i=0;i<Directions;++i) {
            for (i64 size : {c.amp_r*3/5,c.amp_r*4/5,c.amp_r-22}) {
                if (size<0) continue;
                const Vec candidate=center+dirs[i].ratio(size,UNIT);
                if (!nav.clear(candidate,body)) continue;
                float value=float((here-candidate).len())+350.f*nav.exposure(candidate);
                if (circle_hits_wall(g.M(),c.body_r+65,candidate.x,candidate.y)) value+=270.f;
                if (!nav.line(here,candidate,body)) value+=550.f;
                if (value<best) { best=value; result=candidate; }
            }
        }
        return result;
    }

    int pickup_time(const Game& g, const Path& p) const {
        if (g.n<=2 || !g.amp_on || !ampGoal || g.cf.amp_safe<1 || g.p[seat].hold+11<g.cf.amp_hold) return Horizon+1;
        const i64 radius=g.cf.amp_r;
        int held=int(g.p[seat].hold);
        for (int t=1;t<=11;++t) {
            const Frame& own=p[t];
            if (own.pit || own.state==S_REWIND || (own.p-center).sq()>radius*radius) held=0;
            else if (own.state!=S_STUN) {
                bool alone=true;
                for (int k=0;k<g.n;++k) {
                    if (k==seat || !g.p[k].alive || g.p[k].unknown) continue;
                    const Frame& e=enemy[k][0][t];
                    if (e.state!=S_REWIND && !e.pit && (e.p-center).sq()<(radius+75)*(radius+75)) { alone=false; break; }
                }
                if (alone && ++held>=g.cf.amp_hold) return t;
            }
        }
        return Horizon+1;
    }


    void strategy(const Game& g, const Obs& o) {
        const Player& me = g.p[seat];
        const Vec here = pos(me);
        const Config& c = g.cf;
        previousFocus = focus;
        focus = -1;
        alive = 0;
        float best = 1e8f;
        for (int k = 0; k < g.n; ++k) {
            if (k == seat || !g.p[k].alive) continue;
            ++alive;
            if (g.p[k].unknown) continue;
            const Player& p = g.p[k];
            float value = float((pos(p) - here).len());
            value -= 140.0f * (c.knives - p.hand);
            if (p.st == S_STUN || p.st == S_KICKED) value -= 850;
            if (g.n>2 && likelyOpponent[k]!=seat && (p.st==S_THROW || p.st==S_THROWN)) value-=430;
            else if (g.n>2 && enemy[k][0][5].state==S_STUN) value-=710;
            if (p.amp > 0) value += g.n>2 ? 1810 : 900;
            if (!vulnerable(p,c)) value += 700;
            if (wall(g.M(),here,pos(p))) value += 1150;
            if (k == previousFocus) value -= 180;
            if (value < best) { best = value; focus = k; }
        }
        const i64 centerDist = (center-here).len();
        const i64 remaining = c.steps - g.t;
        if (g.t == 0) {
            orbitSign = (g.spx[seat] + g.spy[seat]) % 2 == 0 ? 1 : -1;
            lastProgress = 0;
        }
        if ((here - previousPosition).sq() > 130 * 130) lastProgress = g.t;
        previousPosition = here;
        urge = ramp(float(g.t), 220.f, float(std::max<i64>(400, c.steps - 350)));
        chasePressure=0.0f;
        if (alive==1) {
            chasePressure=ramp(float(g.t),float(c.steps)*0.57f,float(c.steps)*0.90f);
            if (g.t>260) chasePressure=std::max(chasePressure,0.54f*ramp(float(g.t-lastAttack),78.f,190.f));
        }
        ampNow = o.amp_on != 0;
        ampGoal = (o.amp_on || (o.amp_next >= 0 && o.amp_next - g.t <= std::max<i64>(46, centerDist / std::max<i64>(1,c.run_v) + 12))) &&
            remaining>c.amp_hold+12;
        const Vec device=ampGoal ? device_spot(g,here) : center;
        if (device.x<0 || device.y<0) ampGoal=false;
        if (focus >= 0 && ampGoal && centerDist > 2200) {
            const Player& e = g.p[focus];
            const i64 d = (pos(e)-here).len();
            if (d < (g.n > 2 && alive > 1 ? 2650 : 2000) || (d < 3800 && e.hold > c.amp_hold / 2 && (pos(e) - center).sq() > 3000 * 3000)) ampGoal = false;
        }
        if (me.amp > 0) ampGoal = false;

        Vec target = center;
        Vec preferred;
        traveling = true;
        routed=false;
        pressured = false;
        if (ampGoal) {
            target=device;
            if (centerDist<1600) {
                traveling=false;
                preferred=(device-here).scaled(std::min<i64>(UNIT,(device-here).len()*UNIT/(c.amp_r+1)));
                if (centerDist < c.amp_r / 2 && (!ampNow || focus < 0 || best > 4000)) preferred = {};
            }
        } else if (focus >= 0) {
            const Player& e = g.p[focus];
            const Vec diff = pos(e) - here;
            const i64 dist = diff.len();
            const Vec inward = diff.scaled(UNIT);
            const bool clearLine = !wall(g.M(),here,pos(e));
            target = pos(e);
            pressured = dist < 4250 && clearLine;
            if (dist < 6800 && clearLine) {
                traveling = false;
                const bool armed = e.hand > 0 && e.tcd <= 7;
                const bool favored = me.amp || ((!armed && e.st != S_FREE) || (!armed && me.hand >= 1));
                const bool chase = (me.hand > 0 && (e.st == S_STUN || (me.amp && !e.amp)));
                i64 preferredDist=favored ? 2900 : 3550;
                if (g.n==2) {
                    preferredDist=favored ? 2640 : 3740;
                    if (e.wcd<=3 && me.wcd>22 && e.hand<=1) preferredDist+=180;
                }
                if (chase) preferredDist = e.st == S_STUN ? 1900 : 2550;
                const bool freshAmp = g.n > 2 && me.amp > c.amp_dur-c.amp_safe+4 && vulnerable(e,c) && e.st!=S_STUN;
                if (freshAmp) preferredDist=1440;
                if (me.hand==0) preferredDist=g.n==2 ? 3910 : 3550;
                if (e.st == S_THROW && !chase) preferredDist += 440;
                if (g.n > 2 && alive > 1 && e.st != S_STUN && !freshAmp) preferredDist += favored ? 950 : 1550;
                preferredDist-=i64(urge*650.f+chasePressure*(me.wcd==0 ? 865.f : 635.f));
                preferredDist=std::max<i64>(1500,preferredDist);
                const i64 approach = std::clamp<i64>((dist - preferredDist) * 1000 / 1400,-1000,1000);
                if (g.n==2 && g.t>=turnAt && dist>2750 && dist<6300 && e.st==S_FREE && e.hand>0 && e.tcd<=5
                    && me.st==S_FREE && !ampGoal && !chase) {
                    turnAt=g.t+rhythm.range(8,14);
                    if (rhythm.range(0,2)!=0) orbitSign=-orbitSign;
                }
                const i64 side=(freshAmp ? 180 : chase ? 450 : 760)*orbitSign;
                preferred = inward.ratio(approach,UNIT) + inward.perp().ratio(side,UNIT);
                if (dist < 1900 && e.st != S_STUN && !me.amp && vulnerable(me,c))
                    preferred = inward.ratio(-900,UNIT) + inward.perp().ratio(side/2,UNIT);
                const Vec next = here + preferred.scaled(1100);
                if (!nav.clear(next,c.body_r - 20)) {
                    const Vec other = here + (inward.ratio(approach,UNIT) - inward.perp().ratio(side,UNIT)).scaled(1100);
                    if (nav.clear(other,c.body_r - 20)) {
                        orbitSign = -orbitSign;
                        preferred = inward.ratio(approach,UNIT) - inward.perp().ratio(side,UNIT);
                    }
                }
            }
        } else {
            i64 nearest = std::numeric_limits<i64>::max();
            int seen = -1;
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || !track[k].known || g.t - track[k].seen > 125) continue;
                const i64 v = (track[k].predicted - here).len() + 34*(g.t - track[k].seen);
                if (v < nearest) { nearest = v; seen = k; }
            }
            if (seen >= 0 && (track[seen].predicted-here).sq() > 900 * 900) target = track[seen].predicted;
            else {
                if (g.t < 70 || (centerDist > 4700 && g.t < 185)) target = center;
                else {
                    if ((roam - here).sq() < 1600*1600 || g.t % 102 == 0 || g.t - lastProgress > 13) {
                        const int start = int((g.t / 17 + 4 * seat + g.spx[seat] / CELL) % Directions);
                        for (int j = 0; j < Directions; ++j) {
                            const Vec p = center + dirs[(start + 7*j) % Directions].ratio(std::min(g.M().height(),g.M().width())/3,UNIT);
                            if (!nav.clear(p,c.body_r+25) || (p-here).sq() < 4000*4000) continue;
                            roam = p;
                            break;
                        }
                    }
                    target = roam;
                }
            }
        }
        if (!ampGoal && ffa_opening(g,o,target)) {
            if ((target-here).sq() < 800*800 && (focus < 0 || best > 3800.0f)) {
                preferred=(target-here).scaled(std::min<i64>(850,(target-here).len()));
                traveling=false;
            } else if (focus < 0 || best > 4700.f) traveling=true;
        }
        if (!ampGoal && focus>=0) {
            Vec position;
            if (choose_kick_side(g,focus,position)) {
                preferred=(position-here).scaled(std::clamp<i64>((position-here).len(),0,UNIT));
                traveling=false;
            }
        }
        if (traveling) {
            const i64 r = std::max<i64>(1,c.body_r - 7);
            if ((target - here).sq() < 10000 * 10000 && nav.line(here,target,r)) waypoint = target;
            else {
                if (nav.distance.empty() || (target - nav.goal).sq() > 2100 * 2100 || g.t - navTime >= 14) {
                    nav.route(target);
                    navTime = g.t;
                }
                waypoint = nav.waypoint(here,target,r);
                routed=true;
            }
            const Vec toward=waypoint-here;
            const i64 range=toward.len();
            const i64 speed=me.amp>0 ? rdiv(c.run_v*c.amp_speed,100) : c.run_v;
            const i64 throttle=routed ? std::clamp<i64>(range*UNIT/std::max<i64>(1,5*speed),410,UNIT) : UNIT;
            preferred=toward.scaled(throttle);
        } else {
            waypoint = here + preferred.scaled(1700);
        }
        if (preferred.sq() > UNIT * UNIT) preferred = preferred.scaled(UNIT);
        steering = preferred;
    }

    Path own_path(const Game& g, Action a, Vec d) const {
        const Player& p = g.p[seat];
        const Config& c = g.cf;
        Path path{};
        Frame f = frame(p);
        if (a.act != A_NONE) {
            f.axis = Vec{a.ax,a.ay}.scaled(UNIT);
            if (a.act == A_THROW) { f.state = S_THROW; f.timer = int(c.throw_pre); }
            else if (a.act == A_KICK) { f.state = S_KICK; f.timer = int(c.kick_pre); }
            else if (a.act == A_DASH) { f.state = S_DASH; f.timer = int(c.dash_pre+c.dash_t+c.dash_post); }
        }
        path[0] = f;
        for (int t = 1; t <= Horizon; ++t) {
            move_one(f,d,p,g.M(),c,g.t+t-1);
            path[t] = f;
        }
        return path;
    }

    float future_kick(const Game& g, const Path& path, int ownAct) const {
        const auto& c = g.cf;
        const Player& me = g.p[seat];
        if (me.st==S_STUN || me.st==S_REWIND) return 0.f;
        // Four-player matches put more value on committing during a current protection window.
        if (g.n>2 && (!vulnerable(me,c) || (me.st==S_FREE && me.timer>0))) return 0.f;
        const auto protectedNow=[&](int when) {
            if (g.n>2) return false;
            if (when==1 && (me.st==S_FREE && me.timer>0)) return true;
            return path[when].invuln(c) || path[when-1].invuln(c);
        };
        float danger = 0.0f;
        for (int k = 0; k < g.n; ++k) {
            if (k==seat || !g.p[k].alive || g.p[k].unknown) continue;
            const Player& p = g.p[k];
            if ((pos(me)-pos(p)).sq() > 6800*6800) continue;
            if (p.st==S_KICK && p.timer<=Horizon) {
                const int when=int(p.timer);
                if (when<1 || protectedNow(when)) continue;
                const Vec self = path[when].p;
                const Vec origin = enemy[k][0][when].p;
                const Vec r = self-origin;
                const i64 l = r.len();
                if (l < c.kick_reach+260 && dot(r,aim(p)) >= (c.kick_cos-65)*l && !wall(g.M(),self,origin)) {
                    const float loss = 5.4f + 7.f*nav.exposure(self+r.scaled(2100));
                    danger = std::max(danger,loss*(1.0f-ramp(float(l),float(c.kick_reach-190),float(c.kick_reach+260))));
                }
                continue;
            }
            if (p.safe > 3 || (p.st==S_STUN && p.timer > 3)) continue;
            const bool can = p.st==S_FREE || dash_moving(p,c);
            const int nextFree = can ? int(p.safe) : int(std::min<i64>(6,p.timer));
            if (nextFree>=6) continue;
            constexpr int ModelCount = 2;
            constexpr int modelChoices[ModelCount] = {0,2};
            for (int m : modelChoices) for (int start=nextFree;start<=std::min(5,nextFree+3);++start) {
                const int when=std::min(Horizon,start+int(c.kick_pre));
                if (when<1 || protectedNow(when)) continue;
                const Frame& originFrame = enemy[k][m][start];
                const Vec self = path[when].p;
                if ((self-originFrame.p).sq() > (c.kick_reach+1400)*(c.kick_reach+1400)) continue;
                Frame f = originFrame;
                f.state=S_KICK; f.timer=int(c.kick_pre);
                for (int i=0;i<c.kick_pre;++i) move_one(f,{},p,g.M(),c,g.t+start+i);
                const Vec r = self-f.p;
                const i64 d = r.len();
                if (d > c.kick_reach+470 || wall(g.M(),self,f.p)) continue;
                const float value = 1.0f-ramp(float(d),float(c.kick_reach-140),float(c.kick_reach+470));
                const float edge = nav.exposure(self + r.scaled(2140));
                float penalty = (ownAct==A_KICK ? 0.85f : ownAct==A_THROW ? 4.7f : ownAct==A_DASH ? 3.6f : 2.25f);
                penalty += (me.wcd==0 ? 3.0f : 7.5f)*edge;
                if (c.wall_daze && me.wcd>4) {
                    const Vec landing=self+r.scaled(1100);
                    if (circle_hits_wall(g.M(),c.body_r,landing.x,landing.y)) penalty+=1.6f;
                }
                if (m!=0) penalty*=0.78f;
                const int locked = ownAct==A_THROW || ownAct==A_DASH ? 2 : 0;
                penalty *= 1.f/(1.f+0.29f*std::max(0,start-locked));
                danger=std::max(danger,penalty*value);
            }
        }
        return danger;
    }


    struct PossibleLine { Vec a,b; float chance; };
    std::array<std::array<PossibleLine,MAXP*18>,Horizon+1> speculativeThrows;
    std::array<int,Horizon+1> speculativeCount{};

    // Before a windup becomes visible, its known cooldown and our older positions constrain possible shots.
    void forecast_unseen_throws(const Game& g, const Obs& o) {
        speculativeCount.fill(0);
        const auto& c=g.cf;
        const Player& me=g.p[seat];
        if (focus<0 || !vulnerable(me,c)) return;
        const int delay=int(std::min(o.t,c.delay));
        const Vec here=pos(me);
        for (int k=0;k<g.n;++k) {
            if (k==seat || !g.p[k].alive || g.p[k].unknown) continue;
            const Player& p=g.p[k];
            const Player& past=o.p[k];
            const i64 gap=(pos(p)-here).len();
            if (!p.hand || p.tcd>3 || gap>7100 || gap<c.kick_reach-200 || p.safe>1) continue;
            if (p.st!=S_FREE && p.st!=S_THROWN && p.st!=S_KICKED) continue;
            if (p.st!=S_FREE && p.timer>2) continue;
            for (int start=-delay;start<=2;++start) {
                if (start<0 && (past.st!=S_FREE || past.tcd>start+delay || !past.hand)) continue;
                if (start>=0 && (p.tcd>start || (p.st!=S_FREE && p.timer>start))) continue;
                const i64 observed=std::max<i64>(0,g.t+start-c.delay);
                const OwnHistory& h=history[observed % history.size()];
                const Player& perceived=h.t==observed ? h.p : me;
                const Vec victim=pos(perceived);
                const Vec v=vel(perceived);
                const Vec base=start>=0 ? enemy[k][0][start].p : pos(past)+vel(past)*(start+delay);
                if (wall(g.M(),base,victim)) continue;
                Frame source=start<0 ? frame(past) : enemy[k][0][start];
                source.p=base;
                source.state=S_THROW;
                source.timer=int(c.throw_pre);
                for (int t=0;t<c.throw_pre;++t)
                    move_one(source,track[k].wish,p,g.M(),c,g.t+start+t);
                const Vec launch=source.p;
                const int begin=start+int(c.throw_pre)+1;
                for (int m=0;m<3;++m) {
                    const i64 fly=std::min<i64>(c.range/c.knife_v,gap/c.knife_v);
                    const i64 lead=std::min<i64>(16,c.delay+c.throw_pre+fly);
                    const Vec offset=m==0 ? v*lead : (m==1 ? v*std::min<i64>(6,lead) : Vec{});
                    const Vec intercept=victim+offset;
                    const Vec axis=(intercept-launch).scaled(UNIT);
                    if (!axis.sq()) continue;
                    const Vec finish=launch+axis.ratio(c.range,UNIT);
                    i64 x,y;
                    i64 left=c.range;
                    if (seg_wall(g.M(),launch.x,launch.y,finish.x,finish.y,x,y)) left=std::min(left,(Vec{x,y}-launch).len());
                    Vec blade=launch;
                    const float weight=(m==0?1.0f:m==1?0.72f:0.50f)*(start<0 ? 1.0f : start==0 ? 0.8f : 0.62f);
                    for (int t=begin;t<=13 && left>0;++t) {
                        const i64 step=std::min(c.knife_v,left);
                        const Vec next=blade+axis.ratio(step,UNIT);
                        if (t>0 && speculativeCount[t]<int(speculativeThrows[t].size()) && (blade-here).sq()<7600*7600)
                            speculativeThrows[t][speculativeCount[t]++]={blade,next,weight};
                        left-=step;
                        blade=next;
                    }
                }
            }
        }
    }

    float expected_throw_risk(const Game& g, const Path& line, int act) const {
        const auto& c=g.cf;
        const i64 radius=c.body_r+c.knife_r;
        float danger=0.f;
        const int horizon=(act==A_THROW || act==A_DASH) ? 13 : 10;
        for (int t=1;t<=horizon;++t) {
            if (line[t].invuln(c) && line[t-1].invuln(c)) continue;
            const float prior=1.f/(1.f+0.13f*std::max(0,t-5));
            for (int j=0;j<speculativeCount[t];++j) {
                const PossibleLine& h=speculativeThrows[t][j];
                const Vec a=h.a-line[t-1].p, b=h.b-line[t].p;
                if (a.sq()>(radius+1500)*(radius+1500) && b.sq()>(radius+1500)*(radius+1500)) continue;
                const float d=std::sqrt(passing2(a,b));
                const float near=1.f-ramp(d,float(radius-110),float(radius+540));
                danger=std::max(danger,prior*h.chance*near);
            }
        }
        return danger*(act==A_THROW ? 2.25f : act==A_DASH ? 2.65f : act==A_KICK ? 1.20f : 0.80f);
    }

    float urgent_sweep(const Game& g, const Path& line) const {
        if (g.p[seat].safe>0 || !vulnerable(g.p[seat],g.cf)) return 0.f;
        const float radius=float(g.cf.body_r+g.cf.knife_r);
        float value=0;
        for (int t=1;t<=3;++t) {
            for (int j=0;j<sweepCount[t];++j) {
                const auto& s=sweepLines[t][j];
                if (s.prior<0.69f || s.origin>1) continue;
                const KnifeStep& h=s.knife;
                const Vec a=h.a-line[t-1].p, b=h.b-line[t].p;
                if (a.sq()>2600*2600 && b.sq()>2600*2600) continue;
                const float d=std::sqrt(passing2(a,b));
                float threat=1.f-ramp(d,radius-90.f,radius+210.f);
                threat*= t<=2 ? 1.f : .78f;
                value=std::max(value,threat);
            }
        }
        return value;
    }

    // Score navigation, body and blade sweeps, and opportunities along one candidate path.
    Plan assess(const Game& g, Action a, Vec d, const Path* existing = nullptr) const {
        const auto& c = g.cf;
        const Player& me = g.p[seat];
        Plan out;
        out.a = a;
        out.d = d;
        out.path = existing ? *existing : own_path(g,a,d);
        const Path& line=out.path;
        const int pickup=pickup_time(g,line);
        float nearestRisk = 0.0f, spillRisk = 0.0f, pitRisk = 0.0f;
        const bool locked = a.act == A_DASH || a.act == A_KICK || me.st == S_STUN || me.st == S_DASH || me.st == S_KICK || me.st == S_KICKED;
        const int immobile = a.act == A_KICK ? int(c.kick_pre+c.kick_post) :
                             a.act == A_DASH ? int(c.dash_pre+c.dash_t+c.dash_post) :
                             (me.st == S_STUN || me.st == S_KICKED || me.st == S_DASH ? int(me.timer) : 0);
        const i64 radius = c.body_r + c.knife_r;
        for (int t = 1; t <= 13; ++t) {
            const Frame& cur = line[t];
            if (cur.pit) {
                if (t <= 2 || (locked && t <= immobile)) {
                    out.fatal = true;
                    pitRisk = std::max(pitRisk, 51.0f);
                } else {
                    pitRisk = std::max(pitRisk, 6.5f / (1.0f + 0.6f*(t - 2)));
                }
            }
            if ((cur.invuln(c) && line[t-1].invuln(c)) || (t>pickup+1 && t<=pickup+c.amp_safe)) continue;
            for (int i = 0; i < threat.count[t]; ++i) {
                const auto& h = threat.knife[t][i];
                const Vec x = h.a - line[t-1].p;
                const Vec y = h.b - cur.p;
                const i64 bound = radius + i64(h.uncertainty) + 600;
                if ((x.x > bound && y.x > bound) || (x.x < -bound && y.x < -bound) ||
                    (x.y > bound && y.y > bound) || (x.y < -bound && y.y < -bound)) continue;
                const float dd = passing2(x,y);
                if (dd >= float(bound*bound)) continue;
                const float distance = std::sqrt(dd);
                const float reach = float(radius) + h.uncertainty;
                const float live = 1.0f - ramp(distance, reach-150,reach+210);
                const float ease = 1.0f - ramp(distance,reach+110,reach+560);
                const float early = (t <= immobile+1 ? 1.0f : t <= 2 ? 1.0f : 1.0f/(1.0f+0.48f*(t-2)));
                const float risk = early * (34.0f*live+1.7f*ease);
                nearestRisk = std::max(nearestRisk,risk);
                spillRisk += risk * 0.075f;
                if (t <= 2 && distance < radius - 52) out.fatal = true;
            }
        }
        float value = 0.0f;
        const Vec here = line[0].p;
        const Vec v = line[6].p - here;
        const Vec v2 = line[11].p - here;
        if (traveling) {
            const i64 before=(waypoint-here).len();
            if (routed && before<2200) {
                i64 first=before, future=before;
                for (int t=1;t<=9;++t) {
                    const i64 distance=(waypoint-line[t].p).len();
                    if (t<=4) first=std::min(first,distance);
                    future=std::min(future,distance);
                }
                const i64 atOne=(waypoint-line[1].p).len();
                value=(1.18f*float(before-first)+0.98f*float(before-future)+0.68f*float(before-atOne))/1000.f;
                const i64 routeBefore=nav.route_distance(here), routeAfter=nav.route_distance(line[4].p);
                if (routeBefore<BadDistance && routeAfter<BadDistance)
                    value+=0.17f*float(std::clamp<i64>(routeBefore-routeAfter,-1000,1000))/1000.f;
            } else {
                const i64 after=(waypoint-line[6].p).len(), later=(waypoint-line[10].p).len();
                value=(1.65f*float(before-after)+0.40f*float(before-later))/1000.f;
            }
        } else {
            value = 1.32f * float(dot(v,steering))/1e6f + 0.29f * float(dot(v2,steering))/1e6f;
        }
        if (ampGoal) {
            const float d0 = float((line[0].p - center).len());
            const float d1 = float((line[4].p - center).len());
            const float d2 = float((line[8].p - center).len());
            if (d0 < 2600.0f) {
                value += 1.08f * (ramp(d0, 1500.f, 100.f) - ramp(d1, 1500.f, 100.f)) * -1.0f;
                value += 1.1f * ramp(d2, float(c.amp_r+200), float(c.amp_r-220));
                if (d0 < c.amp_r) value += (0.7f+0.14f*me.hold)*ramp(d2,float(c.amp_r+150),float(c.amp_r-110));
            }
        }
        if (pickup<=11) value+=1.90f/(1.f+0.18f*float(pickup-1));
        value -= 0.72f * nav.exposure(line[4].p);
        value -= 0.29f * nav.exposure(line[8].p);
        if (d.sq() && lastMove.sq()) value += 0.10f*float(dot(d,lastMove))/1e6f;
        if (g.n>2 && alive>1) {
            value -= 0.82f*ffa_field(g,line[6].p,6)+0.46f*ffa_field(g,line[11].p,11)+0.84f*crossfire_lane(g,line[6].p,6);
            if (ampGoal && me.hold>2) value+=0.24f*me.hold*ramp(float((line[6].p-center).len()),float(c.amp_r+170),float(c.amp_r-90));
        }
        const float kick = future_kick(g,line,int(a.act));
        const int commitment = a.act == A_THROW ? int(c.throw_pre+2) : immobile;
        const float sudden = sweep_risk(g,line,commitment);
        const float scale = me.wcd == 0 && a.act == A_NONE ? 8.7f : 12.5f;
        out.danger = std::max(nearestRisk, pitRisk) + spillRisk + kick + scale*sudden + expected_throw_risk(g,line,int(a.act)) + blade_space(g,line);
        out.value = value - out.danger;
        if (me.st==S_THROW && focus>=0 && me.timer>0 && me.timer<Horizon && out.danger<10.f) {
            const int release=int(me.timer);
            const Vec p=line[release].p;
            if (!circle_hits_wall(g.M(),c.body_r,p.x,p.y))
                out.value+=2.65f*shot_quality(g,line,aim(me),focus,release);
        }
        if (out.danger<10.f) out.value += active_returns(g,out);
        return out;
    }

    // Release occurs after the body has moved. The blade starts its sweep on the following turn.
    float shot_quality(const Game& g, const Path& path, Vec axis, int target, int pre) const {
        const auto& c = g.cf;
        const Vec origin = path[pre].p;
        const Vec finish = origin + axis.ratio(c.range,UNIT);
        i64 hx, hy;
        const bool clipped = seg_wall(g.M(),origin.x,origin.y,finish.x,finish.y,hx,hy);
        const Vec end = clipped ? Vec{hx,hy} : finish;
        const i64 limit = clipped ? std::min(c.range,(end-origin).len()) : c.range;
        if (limit < 90) return 0;
        const i64 radius = c.body_r+c.knife_r;
        float quality[MAXP][Models]{};
        Vec at = origin;
        i64 left = limit;
        bool stopped = false;
        for (int t = pre+1; t <= Horizon && left > 0 && !stopped; ++t) {
            const i64 step = std::min(c.knife_v,left);
            Vec b = step == left ? end : at + axis.ratio(step,UNIT);
            if (c.clash) for (int i = 0; i < threat.count[t]; ++i) {
                const auto& h = threat.knife[t][i];
                const Vec start = at-h.a, delta = (b-h.b)-start;
                if (start.sq() <= 4*c.knife_r*c.knife_r || delta.sq() <= 0) continue;
                const i64 den = delta.sq();
                const i64 num = std::clamp<i64>(-dot(start,delta),0,den);
                const Vec gap = start + delta.ratio(num,den);
                if (gap.sq() > 4*c.knife_r*c.knife_r) continue;
                b = at + (b-at).ratio(num,den);
                stopped = true;
            }
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
                if (k != target && (enemy[k][0][t].p-at).sq() > 4800*4800) continue;
                for (int m = 0; m < Models; ++m) {
                    const Frame& e = enemy[k][m][t];
                    const Frame& e0 = enemy[k][m][t-1];
                    if (e.pit || e.invuln(c) || e0.invuln(c)) continue;
                    const Vec x = at - e0.p;
                    const Vec y = b - e.p;
                    const i64 bound = radius + 370;
                    if ((x.x > bound && y.x > bound) || (x.x < -bound && y.x < -bound) ||
                        (x.y > bound && y.y > bound) || (x.y < -bound && y.y < -bound)) continue;
                    const float dist = std::sqrt(passing2(x,y));
                    if (dist >= float(bound)) continue;
                    float hit = 1.0f-ramp(dist,float(radius-260),float(radius+310));
                    hit *= 1.0f - 0.011f*float(t-pre-1);
                    if (g.p[k].wcd <= t && g.p[k].wcd >= 0 && g.p[k].hn > 0 && t > pre+2)
                        hit *= e.state == S_STUN ? 0.77f : 0.90f;
                    quality[k][m] = std::max(quality[k][m],hit);
                }
            }
            at = b;
            left -= step;
        }
        float total = 0;
        for (int k = 0; k < g.n; ++k) {
            if (k == seat) continue;
            float sum = 0;
            for (int m = 0; m < Models; ++m) sum += quality[k][m]*weights[k][m];
            if (stunBy[k] == seat && g.p[k].st == S_STUN) sum *= 1.32f;
            total += sum;
        }
        return total;
    }

    void try_throw(const Game& g, const std::vector<Plan>& walks, Plan& best) const {
        const auto& c = g.cf;
        const Player& me = g.p[seat];
        if (me.st != S_FREE || me.hand <= 0 || me.tcd > 0 || me.safe > 0 || c.throw_pre >= Horizon) return;
        const bool close = pressured || g.n > 2;
        const int movementChoices=rebuildingNav && routed ? 2 : close ? 4 : 3;
        const int pre = int(c.throw_pre);
        for (int i = 0; i < int(walks.size()) && i < movementChoices; ++i) {
            const Vec d = walks[i].d;
            if (i > 0 && (d-walks[0].d).sq() < 190*190) continue;
            Action shot = control(d,A_THROW);
            Plan option = assess(g,shot,d);
            if (walks[i].turn<=Horizon && option.danger>0.70f) {
                const Path split=change_direction(g,option.path,walks[i].follow,walks[i].turn);
                Plan alternative=assess(g,shot,d,&split);
                if (alternative.value>option.value-0.10f && alternative.danger+0.22f<option.danger) {
                    alternative.follow=walks[i].follow; alternative.turn=walks[i].turn;
                    option=alternative;
                }
            }
            if (option.fatal || option.danger > best.danger + 5.0f) continue;
            const Vec origin = option.path[pre].p;
            if (circle_hits_wall(g.M(),c.body_r,origin.x,origin.y)) continue;
            std::array<Vec, 64> axes{};
            int count = 0;
            auto add = [&](Vec a) {
                if (!a.sq()) return;
                a = a.scaled(UNIT);
                if (count == int(axes.size())) return;
                for (int j = 0; j < count; ++j) if ((axes[j]-a).sq() < 24*24) return;
                axes[count++] = a;
            };
            int target = -1;
            for (int k = 0; k < g.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown) continue;
                const i64 dist = (pos(g.p[k])-origin).len();
                if (dist > c.range + 1300) continue;
                if (target < 0 || k == focus) target = k;
                for (int m = 0; m < Models; ++m) {
                    int t = std::clamp(pre+int((dist+c.knife_v/2)/c.knife_v),pre+1,Horizon);
                    for (int correction=0; correction<3; ++correction) {
                        const i64 l = (enemy[k][m][t].p-origin).len();
                        t = std::clamp(pre+int((l+c.knife_v/2)/c.knife_v),pre+1,Horizon);
                    }
                    const Vec dir = enemy[k][m][t].p-origin;
                    add(dir);
                    if (m == 0 && i < 2) {
                        add(dir + dir.perp().scaled(280));
                        add(dir - dir.perp().scaled(280));
                    }
                }
            }
            if (count == 0) continue;
            float top = 0;
            Vec direction;
            for (int j = 0; j < count; ++j) {
                const float quality = shot_quality(g,option.path,axes[j],target,pre);
                if (quality > top) { top = quality; direction = axes[j]; }
            }
            const float stock = me.hand <= 1 ? (me.rcd > 18 && me.wcd > 26 ? 0.45f : 0.22f) : me.hand == 2 ? 0.15f : 0.0f;
            const float minimum = 0.38f + 0.15f*stock - 0.075f*urge - 0.085f*chasePressure - (me.amp > 0 ? 0.065f : 0.0f);
            if (top < minimum) continue;
            option.quality = top;
            option.value += 4.0f*(top-minimum) + 0.34f - stock;
            if (g.n>2 && alive>1 && target>=0) {
                const Player& e=g.p[target];
                if (e.st==S_STUN || (e.st==S_THROW && likelyOpponent[target]!=seat)) option.value+=0.60f;
            }
            if (focus >= 0 && g.p[focus].st == S_KICKED && (pos(g.p[focus])-origin).sq() < 2800*2800) option.value += 0.30f;
            if (option.value <= best.value) continue;
            option.a.ax = direction.x;
            option.a.ay = direction.y;
            best = option;
        }
    }

    std::pair<float, float> kick_geometry(const Game& g, Vec origin, Vec receiver, const Player& victim) const {
        const Config& c = g.cf;
        const Vec away = (receiver - origin).scaled(c.kick_v);
        Vec p = receiver, v = away;
        bool daze = false;
        for (int t = 0; t < c.kick_stun; ++t) {
            const Vec before = v;
            p = moved(g.M(),c,p,v);
            if (c.wall_daze > 0 && (before-v).sq() >= c.daze_v*c.daze_v) { daze = true; break; }
            v = v.ratio(c.kick_keep,1000);
        }
        const bool fall = cell_of_point(c,g.M(),p.x,p.y,g.t+c.kick_stun) == C_PIT;
        if (fall) return {victim.wcd <= c.kick_stun ? 1.0f : 4.1f, 1.0f};
        if (daze) return {g.p[seat].hand > 0 ? 3.2f : 1.7f, 0.0f};
        if (victim.st == S_THROW || victim.st == S_KICK || victim.st == S_DASH) return {2.0f, 0.0f};
        return {1.15f, 0.0f};
    }

    void try_kick(const Game& g, Plan& best, Vec drive) const {
        const auto& c = g.cf;
        const Player& me = g.p[seat];
        if (!able_kick(me,c) || c.kick_pre > Horizon) return;
        const int t = int(c.kick_pre);
        Action a = control(drive,A_KICK);
        Plan option = assess(g,a,drive);
        if (option.fatal || option.danger > best.danger + 5.0f) return;
        const Vec here = option.path[t].p;
        Vec axis;
        float value = 0, certainty = 0;
        int target=-1;
        for (int k = 0; k < g.n; ++k) {
            const Player& p = g.p[k];
            if (k == seat || !p.alive || p.unknown) continue;
            const Frame& base = enemy[k][0][t];
            if (!vulnerable(p,c) && base.invuln(c)) continue;
            if ((base.p-here).sq() > (c.kick_reach+680)*(c.kick_reach+680)) continue;
            float chance = 0;
            Vec weighted;
            for (int m = 0; m < Models; ++m) {
                const Frame& e = enemy[k][m][t];
                const i64 d = (e.p-here).len();
                if (e.invuln(c) || e.unkick || d > c.kick_reach + 150 || wall(g.M(),here,e.p)) continue;
                chance += weights[k][m]*(1.0f-ramp(float(d),float(c.kick_reach-210),float(c.kick_reach+130)));
                weighted = weighted + (e.p-here).ratio(i64(1000*weights[k][m]),1000);
            }
            if (chance < 0.26f) continue;
            auto [benefit, fall] = kick_geometry(g,here,base.p,p);
            if (p.st == S_KICK && p.timer <= c.kick_pre && vulnerable(me,c)) benefit += 0.42f;
            if (p.hand == 0 && me.hand == 0 && benefit < 1.8f) benefit -= 0.4f;
            if (me.amp > 0 && !vulnerable(me,c)) benefit += 0.55f;
            if (ampGoal && (base.p-center).sq() < (c.amp_r+550)*(c.amp_r+550)) benefit += 1.3f;
            if (dash_moving(me,c)) {
                benefit+=0.40f;
                if (comboTarget==k && comboUntil>=g.t-1 && comboUntil<=g.t+1) benefit+=1.05f;
            }
            const float candidate = chance*benefit - 0.36f*(1.0f-chance);
            if (candidate > value) {
                value = candidate;
                certainty = chance;
                target=k;
                axis = weighted.sq() ? weighted : base.p-here;
            }
        }
        if (certainty < 0.36f) return;
        option.value += value + 0.15f + certainty*kick_followup(g,drive,axis,target);
        if (option.value > best.value) {
            option.a.ax = axis.x;
            option.a.ay = axis.y;
            option.quality = certainty;
            best = option;
        }
    }

    void try_dash(const Game& g, const std::vector<Plan>& walks, Plan& best) const {
        const Player& me = g.p[seat];
        const auto& c = g.cf;
        if (me.st != S_FREE || me.cd > 0) return;
        if (vulnerable(me,c) && best.danger < 9.5f) {
            for (int k=0;k<g.n;++k) {
                if (k==seat || !g.p[k].alive) continue;
                const Track& tr = track[k];
                if (g.p[k].unknown && tr.known && g.t-tr.seen < 25 &&
                    (tr.predicted-pos(me)).sq() < 6900*6900) return;
            }
        }
        if (focus >= 0 && vulnerable(me,c) && best.danger < 9.5f) {
            const Player& e = g.p[focus];
            const i64 near = (pos(e)-pos(me)).len();
            if (near < 7800 && (e.hand > 0 || e.st == S_THROW || e.wcd <= 8)) return;
        }
        const int stop = int(c.dash_pre + c.dash_t);
        if (stop >= Horizon) return;
        const i64 len = c.dash_t*c.dash_v;
        std::array<Vec, Directions+5> options{};
        int count = 0;
        options[count++] = steering.scaled(UNIT);
        options[count++] = walks[0].d.scaled(UNIT);
        if (focus >= 0) options[count++] = (enemy[focus][0][stop].p-pos(me)).scaled(UNIT);
        if (routed || traveling || best.danger > 1.2f || (focus >= 0 && (pos(g.p[focus])-pos(me)).sq() < 6600*6600))
            for (Vec d : dirs) options[count++] = d;
        const Vec here = pos(me);
        for (int i=0; i<count; ++i) {
            const Vec dir = options[i];
            if (!dir.sq()) continue;
            bool duplicate = false;
            for (int j=0; j<i; ++j) if ((dir-options[j]).sq() < 100*100) { duplicate = true; break; }
            if (duplicate) continue;
            if (!routed && traveling && best.danger < 1.0f && dot(dir,steering)<200000) continue;
            if (ampGoal && (center-here).sq() < 1700*1700 && best.danger < 1.5f) continue;
            Plan q = assess(g,control(walks[0].d,A_DASH,dir),walks[0].d);
            if (q.fatal || (q.path[stop].p-here).sq() < len*len/5) continue;
            q.value -= traveling ? 1.06f : 2.80f;
            if (routed) {
                const i64 now=nav.route_distance(here), finish=nav.route_distance(q.path[stop].p);
                if (now<BadDistance && finish<BadDistance) {
                    const i64 progress=now-finish;
                    bool overPit=false;
                    for (int t=0;t<stop;++t) {
                        const Vec p=q.path[t].p;
                        if (cell_of_point(c,g.M(),p.x,p.y,g.t+t)==C_PIT) {overPit=true;break;}
                    }
                    if (overPit && progress>2150) q.value+=std::min(5.3f,float(progress)/950.f);
                }
            }
            if (focus >= 0 && me.safe <= c.dash_pre) {
                const Player& e = g.p[focus];
                const int when = std::min(Horizon, stop+1);
                const Vec opponent = enemy[focus][0][when].p;
                const Vec finish = q.path[stop].p;
                const i64 begin = (pos(e)-here).len(), close = (opponent-finish).len();
                if (close < 2600 && begin > 2200 && begin < 6700 && !wall(g.M(),finish,opponent)) {
                    const float benefit = kick_geometry(g,finish,opponent,e).first;
                    q.value += (me.amp > 0 || !e.hand || e.st == S_THROWN ? 1.6f : 0.70f) *
                               (1.0f-ramp(float(close),float(c.kick_reach-300),2600.0f));
                    if (benefit > 2.6f) q.value += 0.5f;
                }
                if (begin < 5800 && e.hand && e.tcd < c.dash_pre+c.dash_t && e.st == S_FREE && close < 2100 && vulnerable(me,c))
                    q.value -= 1.2f;
            }
            if (q.value > best.value) best = q;
        }
    }


    struct ReturnValue {
        float enemy = 0.0f;
        float supply = 0.0f;
        float points() const { return enemy + supply; }
    };

    ReturnValue return_value(const Game& g, const Path& line, int slot, bool cast) const {
        const auto& c = g.cf;
        const Knife& knife = g.kn[seat][slot];
        const int start = knife.st == KN_BACK ? 1 : cast ? int(c.recall_delay+1) : int(knife.prime);
        if (start < 1 || start > Horizon) return {};
        Vec at = advance_knife(g,knife,start-1);
        if ((at - line[start].p).sq() > 16000LL*16000LL) return {};
        ReturnValue gain;
        float hits[MAXP][Models]{};
        const i64 radius = c.body_r+c.knife_r;
        const int lastTick = std::min(Horizon,start+12);
        const bool loaded = g.p[seat].hand >= 2;
        for (int t=start; t<=lastTick; ++t) {
            const Vec v = line[t].p-at;
            const i64 speed = line[t].state==S_REWIND ? std::max(c.rewind_kv,c.recall_v) : c.recall_v;
            const i64 distance = v.len();
            Vec b = distance <= speed ? line[t].p : at+v.ratio(speed,distance);
            i64 x,y;
            const bool blocks = seg_wall(g.M(),at.x,at.y,b.x,b.y,x,y);
            if (blocks) b={x,y};
            bool clash = false;
            if (c.clash) {
                for (int i=0;i<threat.count[t];++i) {
                    const auto& h = threat.knife[t][i];
                    if (h.uncertainty > 260.f) continue;
                    const Vec s = at-h.a;
                    if (s.sq() <= 4*c.knife_r*c.knife_r || s.sq()>3000*3000) continue;
                    const Vec delta = (b-h.b)-s;
                    const i64 dd = delta.sq();
                    if (!dd) continue;
                    const i64 proj = std::clamp<i64>(-dot(s,delta),0,dd);
                    if ((s+delta.ratio(proj,dd)).sq() > 4*c.knife_r*c.knife_r) continue;
                    b=at+(b-at).ratio(proj,dd);
                    clash=true;
                    break;
                }
            }
            for (int k=0;k<g.n;++k) {
                if (k==seat || !g.p[k].alive || g.p[k].unknown) continue;
                if ((enemy[k][0][t].p-at).sq()>4300*4300) continue;
                for (int m=0;m<Models;++m) {
                    const auto& e=enemy[k][m];
                    if (e[t].invuln(c) && e[t-1].invuln(c)) continue;
                    const Vec r0=at-e[t-1].p;
                    const Vec r1=b-e[t].p;
                    if (r0.sq()>2300*2300 && r1.sq()>2300*2300) continue;
                    const float gap=std::sqrt(passing2(r0,r1));
                    const float certainty=1.f-ramp(gap,float(radius-220),float(radius+500));
                    float scale = t <= 5 ? 3.1f : 2.65f / (1.f+0.044f*(t-5));
                    if (e[t].state==S_STUN && stunBy[k]==seat) scale*=1.45f;
                    if (e[t].state!=S_STUN && g.p[k].wcd <= t && t>3) scale*=0.85f;
                    hits[k][m]=std::max(hits[k][m],scale*certainty);
                }
            }
            if (blocks || clash) {
                if (blocks && !loaded && distance < 3900) {
                    int ids[4];
                    const int n=objects_at(g.M(),b.x,b.y,ids,4);
                    for (int i=0;i<n;++i) if (g.whp[ids[i]]==1) gain.supply=0.34f;
                }
                break;
            }
            if (distance <= speed || passing2(at-line[t-1].p,b-line[t].p) <= float(c.catch_r*c.catch_r)) {
                gain.supply = loaded ? 0.50f : 0.78f;
                break;
            }
            if (t==lastTick && !wall(g.M(),b,line[t].p)) gain.supply=loaded ? 0.33f : 0.55f;
            at=b;
        }
        for (int k=0;k<g.n;++k)
            for (int m=0;m<Models;++m) gain.enemy += hits[k][m]*weights[k][m];
        return gain;
    }

    float active_returns(const Game& g, const Plan& p) const {
        float value=0.0f, supply=0.0f;
        for (int j=0;j<g.cf.knives;++j) {
            const Knife& knife=g.kn[seat][j];
            if (knife.st!=KN_BACK && knife.prime < 1) continue;
            const ReturnValue r=return_value(g,p.path,j,false);
            value=std::max(value,r.enemy);
            supply+=r.supply;
        }
        return value*0.93f + supply*0.70f;
    }

    void choose_recall(const Game& g, const std::vector<Plan>& walks, Plan& best) const {
        const Player& me = g.p[seat];
        const auto& c = g.cf;
        if (me.rcd || me.st!=S_FREE || c.recall_delay>=Horizon || best.a.skill!=SK_NONE) return;
        const float minimum = me.hand==0 ? 0.22f : 0.43f;
        float score=best.value;
        Plan option=best;
        for (int m=-1; m<4 && m<int(walks.size()); ++m) {
            if (m>=0 && (best.a.act!=A_NONE || walks[m].value < best.value-1.55f)) continue;
            const Plan& p=m<0 ? best : walks[m];
            for (int j=0;j<c.knives;++j) {
                const Knife& knife=g.kn[seat][j];
                if (knife.prime>0 || (knife.st!=KN_GROUND && knife.st!=KN_OUT)) continue;
                const ReturnValue r=return_value(g,p.path,j,true);
                if (r.points() < minimum) continue;
                const float cand=p.value+1.22f*r.enemy+r.supply;
                if (cand <= score) continue;
                score=cand;
                option=p;
                option.a.skill=SK_RECALL;
                option.a.arg=j;
            }
        }
        best=option;
    }


    struct WarpOutcome {
        float score = 0.0f, caught = 0.0f, survival = 0.0f;
        bool earlyKill = false, alive = false;
    };

    WarpOutcome warp_model(const Game& root, Vec movement, int model, bool cast) const {
        const auto& c=root.cf;
        const Player& me=root.p[seat];
        Game state=root;
        Action a[MAXP]{};
        WarpOutcome result;
        const int limit = int(std::min<i64>(26,std::max<i64>(Horizon,c.rewind_dur+c.rewind_safe+3)));
        if (!reserve_engine(limit)) return result;
        for (int t=0;t<limit;++t) {
            a[seat]=control(movement);
            if (t==0 && cast) a[seat].skill=SK_REWIND;
            for (int k=0;k<root.n;++k) {
                if (k==seat || root.p[k].unknown || !root.p[k].alive) continue;
                a[k]=control(want_enemy(root,k,model,frame(state.p[k]),t+1));
            }
            state.over=false;
            state.step(a);
            if (t<=4 && state.p[seat].score>me.score) result.earlyKill=true;
            if (!state.p[seat].alive) break;
        }
        const Player& after=state.p[seat];
        result.alive=after.alive;
        result.survival=after.alive ? 1.0f : 0.0f;
        result.caught=float(after.hand-me.hand);
        result.score=float(after.score-me.score);
        return result;
    }

    // Check the landing and score the outgoing rewind against several opponent continuations.
    void try_rewind(const Game& root, const Obs& o, Plan& best) const {
        const auto& c = root.cf;
        const Player& me = root.p[seat];
        if (me.wcd || me.rw_on || me.st == S_REWIND || me.hn < 1 || c.rewind_back <= 0) return;
        const Vec anchor{me.hx[0],me.hy[0]};
        if (cell_of_point(c,root.M(),anchor.x,anchor.y,root.t+c.rewind_dur) == C_PIT) return;
        const bool panic = best.fatal || urgent_sweep(root,best.path) > 0.70f || best.danger > (me.st == S_STUN ? 7.2f : 16.0f);
        const bool refill = me.hand == 0 && me.rcd > 30 && !ampGoal;
        bool stressed = false;
        if (me.st == S_STUN && me.timer >= 7 && focus >= 0) {
            const Player& e = root.p[focus];
            stressed = e.hand > 0 && e.tcd+c.throw_pre <= me.timer+2 &&
                       !wall(root.M(),pos(e),best.path[std::min(Horizon,int(me.timer-1))].p);
        }
        bool onOffense = false;
        int outside = 0;
        for (int j=0;j<c.knives;++j) {
            const Knife& d=root.kn[seat][j];
            if (d.st==KN_HAND) continue;
            ++outside;
            if (d.st!=KN_OUT && d.st!=KN_GROUND) continue;
            for (int k=0;k<root.n;++k) {
                if (k==seat || root.p[k].unknown || !root.p[k].alive) continue;
                const Vec enemyNow=pos(root.p[k]);
                if ((pos(d)-enemyNow).sq() > 13000LL*13000LL) continue;
                for (int s : {2,5,8}) {
                    if (s>c.rewind_dur) continue;
                    const Vec step=rewind_position(root,me,seat,0,s);
                    if (passing2(pos(d)-enemyNow,step-enemyNow) < 2850.0f*2850.0f) {
                        onOffense=true;
                        break;
                    }
                }
            }
        }
        if (!panic && !stressed && (!outside || (!refill && !onOffense))) return;
        if (o.t+c.rewind_dur>=c.steps && !panic) return;
        Vec drift=best.d;
        if ((anchor-pos(me)).sq()>3800*3800 || drift.sq()==0) drift=(center-anchor).scaled(UNIT);
        const WarpOutcome main=warp_model(root,drift,0,true);
        if (panic && main.alive) { best.a=control({}); best.a.skill=SK_REWIND; return; }
        if (stressed && main.alive && (!ampGoal || me.hold<c.amp_hold/2)) {
            best.a=control({}); best.a.skill=SK_REWIND; return;
        }
        if (!main.alive && main.score<=0 && !panic) return;
        float expected=0, safe=0, gathered=0;
        if (onOffense) {
            const int target=focus>=0 ? focus : (seat+1)%root.n;
            for (int m=0;m<Models;++m) {
                const WarpOutcome r=m==0 ? main : warp_model(root,drift,m,true);
                const float weight=weights[target][m];
                expected += r.score*weight*(r.earlyKill ? 1.16f : 0.93f);
                safe += r.survival*weight;
                gathered += r.caught*weight;
            }
        } else {
            gathered=main.caught;
            safe=main.survival;
        }
        float needed=me.hand==0 ? 1.10f : 1.55f;
        if (me.st==S_STUN || !main.alive) needed+=0.15f;
        if (me.st==S_KICKED && main.score>=c.score_kill+c.score_kickback) needed-=0.50f;
        if (me.amp>0) needed-=0.20f;
        if (best.a.act==A_THROW) needed+=1.80f*std::max(0.f,best.quality-0.45f);
        if (ampGoal && me.hold>c.amp_hold/3) needed+=1.25f;
        if (onOffense && expected>=needed && safe>=0.67f) {
            const WarpOutcome passive=warp_model(root,best.d,0,false);
            if (expected >= passive.score*0.7f+0.45f) {
                best.a=control({}); best.a.skill=SK_REWIND; return;
            }
        }
        if (refill && gathered>=1.65f && safe>0.75f &&
            (focus<0 || (anchor-pos(root.p[focus])).sq()<=12200LL*12200LL) &&
            (c.steps-o.t>c.rewind_dur+c.throw_pre+10)) {
            best.a=control({}); best.a.skill=SK_REWIND;
        }
    }


    struct TacticResult {
        float reward = 0.f;
        float loss = 0.f;
        bool dead = false;
        bool enemyLost = false;
    };

    TacticResult local_game(const Game& g, const Plan& plan, int model, int ticks) const {
        const Config& c=g.cf;
        Game state=g;
        Action a[MAXP]{};
        const Player& before=g.p[seat];
        float penalty=0;
        bool kicked=before.st==S_STUN;
        int threatKick=-1;
        for (int t=0;t<ticks;++t) {
            a[seat]=t==0 ? plan.a : control(t>=plan.turn ? plan.follow : plan.d);
            for (int k=0;k<g.n;++k) {
                if (k==seat || !state.p[k].alive || state.p[k].unknown) continue;
                const Player& p=state.p[k];
                a[k]=control(want_enemy(g,k,model,frame(p),t+1));
                if (model!=2 || t>3 || threatKick==k || !able_kick(p,c)) continue;
                const Vec in=plan.path[std::min(Horizon,t+int(c.kick_pre))].p-pos(p);
                const i64 limit=c.kick_reach+(dash_moving(p,c)?c.dash_v:130);
                if (in.sq()>limit*limit || wall(g.M(),pos(p),pos(state.p[seat]))) continue;
                if (!vulnerable(state.p[seat],c)) continue;
                a[k].act=A_KICK;
                a[k].ax=in.x; a[k].ay=in.y;
                threatKick=k;
            }
            state.over=false;
            state.step(a);
            const Player& self=state.p[seat];
            if (!self.alive) {
                penalty=std::max(penalty,25.f/(1.f+0.23f*t));
                break;
            }
            if (self.st==S_STUN && !kicked) {
                kicked=true;
                const i64 attacker=self.kicked_by;
                const bool hostile=attacker>=0 && attacker<g.n && state.p[attacker].hand>0;
                const float edge=nav.exposure(pos(self)+vel(self).scaled(1740));
                penalty+=((hostile?2.55f:1.2f)+2.7f*edge)/(1.f+0.24f*t);
            }
        }
        const Player& p=state.p[seat];
        const float rewards=1.45f*float(p.score-before.score)+0.34f*float(p.kick_hits-before.kick_hits);
        return {rewards,penalty,!p.alive,p.score>before.score};
    }

    void choose_tactic(const Game& g, const std::vector<Plan>& walks, Plan& best) const {
        const Player& me=g.p[seat];
        bool hot=best.danger>2.9f || best.fatal;
        if (!hot && focus>=0) {
            const Player& e=g.p[focus];
            const i64 near=(pos(e)-pos(me)).len();
            hot=near<g.cf.kick_reach+850 && (me.st==S_FREE || dash_moving(me,g.cf));
        }
        if (!hot) return;
        int frames=7;
        if (me.st==S_STUN) frames=std::clamp<int>(int(me.timer)+1,7,13);
        Plan winner=best;
        float high=-1e9f;
        bool outcomeDead=false;
        const int n=me.st==S_STUN ? 1 : std::min<int>(6,walks.size());
        for (int i=-1;i<n;++i) {
            const Plan& p=i<0 ? best : walks[i];
            if (i>=0 && best.a.act==A_NONE && best.a.skill==SK_NONE && (p.d-best.d).sq()<100*100) continue;
            if (i>=0 && p.danger>best.danger+5.5f && !best.fatal) continue;
            const int keep=g.p[seat].wcd==0 ? 120 : 0;
            if (!reserve_engine(2*frames,keep)) break;
            const TacticResult coast=local_game(g,p,0,frames);
            const TacticResult hostile=local_game(g,p,2,frames);
            const float futureReward=0.56f*coast.reward+0.32f*hostile.reward;
            const float futureLoss=0.90f*coast.loss+0.42f*hostile.loss;
            const float current=p.value+0.16f*std::min(8.5f,p.danger)+futureReward-futureLoss;
            if (current<=high) continue;
            winner=p;
            high=current;
            outcomeDead=coast.dead && hostile.dead;
        }
        if (outcomeDead) winner.danger=std::max(winner.danger,17.0f);
        best=winner;
    }

    float kick_followup(const Game& g, Vec motion, Vec axis, int target) const {
        const auto& c=g.cf;
        const Player& me=g.p[seat];
        if (target<0 || (me.hand==0 && me.wcd>c.kick_pre+1) || !reserve_engine(int(c.kick_pre),125)) return 0.f;
        Game state=g;
        Action a[MAXP]{};
        a[seat]=control(motion,A_KICK,axis);
        for (int t=0;t<c.kick_pre;++t) {
            for (int k=0;k<g.n;++k) {
                if (k==seat || state.p[k].unknown || !state.p[k].alive) continue;
                a[k]=control(want_enemy(g,k,0,frame(state.p[k]),t+1));
            }
            state.over=false;
            state.step(a);
            a[seat]=control(motion);
        }
        if (!state.p[seat].alive) return -4.0f;
        const Player& e=state.p[target];
        if (!e.alive) return e.killer==seat ? 1.4f : 0.f;
        if (e.st!=S_STUN || e.kicked_by!=seat) return -0.35f;
        float bonus=0.f;
        const Player& now=state.p[seat];
        if (now.wcd==0 && now.hn>0 && now.hand<c.knives &&
            cell_of_point(c,g.M(),now.hx[0],now.hy[0],g.t+c.rewind_dur)!=C_PIT) {
            const WarpOutcome w=warp_model(state,motion,0,true);
            if (w.score>=c.score_kill+c.score_kickback && w.alive)
                bonus=e.wcd>2 ? 3.4f : 1.9f;
            else if (w.score>=c.score_kill && w.alive) bonus=1.10f;
        }
        if (me.hand>0 && now.st==S_KICKED && e.wcd>2) {
            Frame f=frame(e);
            for (int t=0;t<now.timer+tmin_throw_impact(g,now,e) && t<16;++t) {
                move_one(f,{},e,g.M(),c,g.t+t);
            }
            const i64 gap=(f.p-pos(now)).len();
            if (f.state==S_STUN && gap<=6500 && !wall(g.M(),pos(now),f.p))
                bonus=std::max(bonus,1.45f-ramp(float(gap),1700.f,6500.f));
        }
        return bonus;
    }

    int tmin_throw_impact(const Game& g, const Player& self, const Player& enemy) const {
        const i64 gap=(pos(self)-pos(enemy)).len();
        return int(g.cf.throw_pre+std::max<i64>(1,(gap+850-g.cf.body_r-g.cf.knife_r)/g.cf.knife_v));
    }


    struct DashAttack {
        Action first;
        Vec drive;
        Vec axis;
        Path path;
        int target=-1;
        int kickAt=0;
        int recall=-1;
        float quality=0.f;
        float prelim=-1e9f;
    };
    i64 comboUntil=-1;
    int comboTarget=-1;

    int recall_for_combo(const Game& g, const DashAttack& attack) const {
        const Player& me=g.p[seat];
        if (me.rcd>0) return -1;
        const auto& c=g.cf;
        const int when=std::min(Horizon,int(c.recall_delay+1));
        const Vec victim=enemy[attack.target][0][std::min(Horizon,attack.kickAt+int(c.kick_pre))].p;
        const Vec our=attack.path[when].p;
        float best=1500.f*1500.f;
        int slot=-1;
        for (int j=0;j<c.knives;++j) {
            const Knife& d=g.kn[seat][j];
            if (d.prime>0 || (d.st!=KN_OUT && d.st!=KN_GROUND)) continue;
            const Vec tip=advance_knife(g,d,int(c.recall_delay));
            const Vec kicked=victim+(victim-our).scaled(1500);
            if ((tip-victim).sq()>9400*9400) continue;
            const float dist=std::min(passing2(tip-kicked,our-kicked),passing2(tip-victim,our-victim));
            if (dist>=best || wall(g.M(),tip,victim)) continue;
            slot=j;
            best=dist;
        }
        return slot;
    }

    float dash_combo_game(const Game& root, const DashAttack& p, int model, bool useRecall) const {
        Game g=root;
        const auto& c=g.cf;
        const Player& me=root.p[seat];
        const int target=p.target;
        const int last=std::min(Horizon,p.kickAt+int(c.kick_pre+c.kick_post+c.throw_pre+5));
        if (!reserve_engine(last,me.wcd==0 ? 133 : 55)) return -20.f;
        Action a[MAXP]{};
        bool hit=false, daze=false, ourStun=false, triedCounter=false;
        for (int t=0;t<last;++t) {
            a[seat]=t==0 ? p.first : control(p.drive);
            if (t==0 && useRecall && p.recall>=0) {
                a[seat].skill=SK_RECALL;
                a[seat].arg=p.recall;
            }
            if (t==p.kickAt) {
                const Vec v=pos(g.p[target])-pos(g.p[seat]);
                a[seat]=control(p.drive,A_KICK,v.sq() ? v : p.axis);
            }
            if (t>p.kickAt && g.p[seat].st==S_FREE && !g.p[seat].safe && g.p[seat].tcd==0 && g.p[seat].hand>0 &&
                g.p[target].st==S_STUN && g.p[target].kicked_by==seat) {
                const Player& e=g.p[target];
                Frame predict=frame(e);
                const Vec origin=pos(g.p[seat]);
                const int aimAt=int(c.throw_pre)+std::min(9,int((pos(e)-origin).len()/c.knife_v)+1);
                for (int j=0;j<aimAt;++j) move_one(predict,{},e,g.M(),c,g.t+j);
                if (!wall(g.M(),origin,predict.p)) a[seat]=control(p.drive,A_THROW,predict.p-origin);
            }
            for (int k=0;k<g.n;++k) {
                if (k==seat || !g.p[k].alive || g.p[k].unknown) continue;
                const Player& e=g.p[k];
                a[k]=control(want_enemy(root,k,model,frame(e),t+1));
                if (model!=2 || k!=target) continue;
                if (e.st==S_STUN && e.kicked_by==seat && e.wcd==0 && (e.rwx || e.rwy) &&
                    cell_of_point(c,g.M(),e.rwx,e.rwy,g.t+c.rewind_dur)!=C_PIT) {
                    a[k].skill=SK_REWIND;
                    continue;
                }
                if (!triedCounter && able_kick(e,c) && vulnerable(g.p[seat],c)) {
                    const int next=std::min(Horizon,t+int(c.kick_pre));
                    const Vec v=p.path[next].p-pos(e);
                    if (v.sq()<(c.kick_reach+170)*(c.kick_reach+170) && !wall(g.M(),pos(e),p.path[next].p)) {
                        a[k].act=A_KICK; a[k].ax=v.x; a[k].ay=v.y;
                        triedCounter=true;
                    }
                }
            }
            g.over=false;
            g.step(a);
            const Player& self=g.p[seat];
            const Player& e=g.p[target];
            hit=hit || self.kick_hits>me.kick_hits;
            daze=daze || (e.st==S_STUN && e.kicked_by==seat && e.timer>c.kick_stun);
            ourStun=ourStun || self.st==S_STUN;
            if (!self.alive) return -10.5f+0.8f*float(self.score-me.score);
            if (!e.alive) {
                if (e.killer==seat) return 3.4f+0.78f*float(self.score-me.score);
                if (self.score>me.score) return 1.5f+0.62f*float(self.score-me.score);
                return 0.35f;
            }
        }
        return (hit ? 1.65f : -1.7f)+(daze?1.25f:0.f)-(ourStun?1.9f:0.f);
    }

    void plan_dash_kick(const Game& g, const std::vector<Plan>& walks, Plan& best) {
        const Config& c=g.cf;
        const Player& me=g.p[seat];
        if (focus<0 || !c.dash_kick || me.st!=S_FREE || me.cd>0 || me.safe>c.dash_pre || best.danger>5.6f) return;
        const int total=int(c.dash_pre+c.dash_t+c.dash_post);
        if (total>Horizon-4) return;
        const Player& e=g.p[focus];
        const Vec here=pos(me);
        const i64 dist=(pos(e)-here).len();
        if (dist<c.kick_reach+70 || dist>6500) return;
        const int invincible=me.amp>c.amp_dur-c.amp_safe ? int(me.amp-c.amp_dur+c.amp_safe) : 0;
        if (invincible<5 && e.st==S_FREE && e.hand>0 && e.tcd<4 &&
            (me.wcd>0 || dist<2900)) return;
        if (e.st==S_REWIND || (!vulnerable(e,c) && e.amp>c.amp_dur-c.amp_safe+8)) return;
        const Vec forward=(enemy[focus][0][std::min(Horizon,int(c.dash_pre+c.dash_t))].p-here).scaled(UNIT);
        std::array<Vec, Directions+3> axis{};
        int n=0;
        axis[n++]=forward;
        axis[n++]=(pos(e)-here).scaled(UNIT);
        for (Vec d:dirs) if (dot(d,forward)>425000) axis[n++]=d;

        std::vector<DashAttack> top;
        top.reserve(5);
        for (int i=0;i<n;++i) {
            if (!axis[i].sq()) continue;
            bool repeated=false;
            for (int j=0;j<i;++j) if ((axis[j]-axis[i]).sq()<140*140) { repeated=true; break; }
            if (repeated) continue;
            const Vec drive=walks[0].d;
            const Action base=control(drive,A_DASH,axis[i]);
            const Path full=own_path(g,base,drive);
            for (int start=int(c.dash_pre)+1;start<c.dash_pre+c.dash_t;++start) {
                const int contact=start+int(c.kick_pre);
                if (full[start].pit || full[start].state!=S_DASH) continue;
                Frame stop=full[start];
                stop.state=S_KICK; stop.timer=int(c.kick_pre);
                for (int j=start;j<contact;++j) move_one(stop,drive,me,g.M(),c,g.t+j);
                const Vec victim=enemy[focus][0][contact].p;
                if ((victim-stop.p).sq()>(c.kick_reach+430)*(c.kick_reach+430) || wall(g.M(),victim,stop.p) || stop.pit) continue;
                float chance=0;
                for (int m=0;m<Models;++m) {
                    const Frame& f=enemy[focus][m][contact];
                    const i64 d=(f.p-stop.p).len();
                    if (f.invuln(c) || f.unkick || d>c.kick_reach+180 || wall(g.M(),stop.p,f.p)) continue;
                    chance+=weights[focus][m]*(1.f-ramp(float(d),float(c.kick_reach-210),float(c.kick_reach+140)));
                }
                if (chance<0.42f) continue;
                const float benefit=kick_geometry(g,stop.p,victim,e).first;
                if (weaker_dash(invincible,contact,benefit,me,e)) continue;
                Path split=full;
                Frame f=full[start];
                f.state=S_KICK; f.timer=int(c.kick_pre);
                for (int t=start+1;t<=Horizon;++t) {
                    move_one(f,drive,me,g.M(),c,g.t+t-1);
                    split[t]=f;
                }
                const float hazard=std::max(9.5f*sweep_risk(g,split,contact+int(c.kick_post)),
                                            expected_throw_risk(g,split,A_DASH));
                if (hazard>5.4f) continue;
                DashAttack q{base,drive,victim-stop.p,split,focus,start,-1,chance,
                             chance*(benefit+0.7f) + (invincible>contact ? 1.2f : 0.f) - 0.15f*start - hazard};
                q.recall=recall_for_combo(g,q);
                if (q.recall>=0) q.prelim+=0.48f;
                auto iter=std::find_if(top.begin(),top.end(),[&](const DashAttack& item){return q.prelim>item.prelim;});
                if (iter==top.end() && top.size()>=4) continue;
                top.insert(iter,q);
                if (top.size()>4) top.pop_back();
            }
        }
        for (const DashAttack& q:top) {
            Plan plan=assess(g,q.first,q.drive,&q.path);
            if (plan.fatal || plan.danger>walks[0].danger+3.8f || plan.danger>6.5f) continue;
            const bool prime=q.recall>=0;
            const float normal=dash_combo_game(g,q,0,prime);
            if (normal<-1.f) continue;
            const float risk=dash_combo_game(g,q,2,prime);
            const float expected=0.63f*normal+0.37f*risk;
            plan.value+=q.quality*expected-2.35f+(invincible>q.kickAt+2 ? 0.92f : 0.f);
            if (plan.value<=best.value) continue;
            if (prime) { plan.a.skill=SK_RECALL; plan.a.arg=q.recall; }
            comboUntil=g.t+q.kickAt;
            comboTarget=q.target;
            best=plan;
        }
    }

    bool weaker_dash(int protection, int contact, float reward, const Player& me, const Player& enemy) const {
        if (protection>contact) return false;
        if (reward>2.4f) return false;
        return me.wcd>0 || enemy.hand>0;
    }


    Path change_direction(const Game& g, const Path& initial, Vec second, int when) const {
        Path result=initial;
        Frame f=result[when];
        const Player& me=g.p[seat];
        for (int t=when+1;t<=Horizon;++t) {
            move_one(f,second,me,g.M(),g.cf,g.t+t-1);
            result[t]=f;
        }
        return result;
    }

    // A second movement direction avoids judging a dodge by one fixed heading for the entire horizon.
    void refine_walks(const Game& g, std::vector<Plan>& plans) const {
        const Player& me=g.p[seat];
        if (me.st!=S_FREE && me.st!=S_THROW && me.st!=S_THROWN) return;
        if (plans.empty()) return;
        const Plan& top=plans.front();
        float concern=top.danger;
        if (me.wcd==0) concern=std::max(concern,2.7f*urgent_sweep(g,top.path));
        if (concern<1.55f) return;
        std::array<Vec,12> after{};
        int count=0;
        after[count++]=steering;
        after[count++]=top.d;
        after[count++]={};
        for (int i=0;i<Directions;i+=3) after[count++]=dirs[i];
        const int width=std::min<int>(rebuildingNav && routed && g.n>2 ? 3 : routed && g.n>2 ? 4 : 5,plans.size());
        for (int i=0;i<width;++i) {
            const Plan initial=plans[i];
            if (initial.danger>top.danger+6.5f && !top.fatal) continue;
            Plan& best=plans[i];
            const int pivot=(initial.danger>4.4f || me.st==S_THROW) ? 2 : 3;
            for (int j=0;j<count;++j) {
                if ((initial.d-after[j]).sq()<220*220) continue;
                const Path path=change_direction(g,initial.path,after[j],pivot);
                Plan p=assess(g,initial.a,initial.d,&path);
                p.value-=0.13f;
                if (p.value>best.value) {
                    p.follow=after[j];
                    p.turn=pivot;
                    best=p;
                }
            }
        }
        std::stable_sort(plans.begin(),plans.end(),[](const Plan& a,const Plan& b){return a.value>b.value;});
    }

    Action decide(const Obs& o) {
        if (!o.me().alive) return {};
        rebuildingNav=nav.map!=info().map;
        const bool large=info().M().nx*info().M().ny>2600;
        engineRemaining=large ? (rebuildingNav ? 224 : 270) : 367;
        nav.update(info());
        update_tracks(o);
        Game g=aligned(o);
        assign_opponents(g);
        forecast_enemies(g);
        forecast_crowd(g);
        forecast_threats(g);
        forecast_world_threats(g);
        forecast_sweeps(g,o);
        strategy(g,o);
        forecast_unseen_throws(g,o);

        const Player& me = o.me();
        std::vector<Plan> walks;
        walks.reserve(Directions+3);
        auto add = [&](Vec d) {
            for (const Plan& p : walks) if ((p.d-d).sq() < 110*110) return;
            walks.push_back(assess(g,control(d),d));
        };
        add(steering);
        add(lastMove);
        if (me.st == S_FREE || me.st == S_THROW || me.st == S_THROWN || (me.st == S_DASH && me.timer <= 4) || me.st == S_KICKED) {
            add({});
            for (Vec d : dirs) add(d);
        }
        std::stable_sort(walks.begin(),walks.end(),[](const Plan& a,const Plan& b){return a.value > b.value;});
        refine_walks(g,walks);
        Plan best = walks[0];
        if (focus >= 0) {
            try_throw(g,walks,best);
            try_kick(g,best,walks[0].d);
        }
        try_dash(g,walks,best);
        if (g.n>2 || (chasePressure>0.70f && g.p[seat].wcd==0)) plan_dash_kick(g,walks,best);
        if (best.a.act!=A_DASH || comboUntil<g.t || best.danger>3.25f) choose_tactic(g,walks,best);
        choose_recall(g,walks,best);
        try_rewind(g,o,best);
        if (best.a.act == A_KICK && best.a.skill != SK_REWIND) {
            kickTime = o.t;
            for (int k = 0; k < o.n; ++k) {
                if (k == seat || !g.p[k].alive || g.p[k].unknown) { kickPredicted[k] = false; continue; }
                const int t = int(std::min<i64>(Horizon,g.cf.kick_pre));
                lastKickPos[k] = enemy[k][0][t].p;
                kickPredicted[k] = (lastKickPos[k]-best.path[t].p).sq() <= (g.cf.kick_reach+300)*(g.cf.kick_reach+300);
            }
        }
        if (best.a.act==A_THROW || best.a.act==A_KICK || best.a.skill==SK_REWIND) lastAttack=o.t;
        lastMove = {best.a.mx,best.a.my};
        remember(o,best.a);
        return best.a;
    }
};

}  // namespace

NINJA_MAIN(Bot)
