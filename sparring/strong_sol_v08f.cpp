// Score-oriented sparring partner for the final ninja-v0.8 rules.
// The old anchor mode is retained for paired rules tests (REWIND_BACK=0).
#include "ninja.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
using namespace ninja;

namespace {
struct Point {
    i64 x = 0, y = 0;
    Point operator+(Point b) const { return {x + b.x, y + b.y}; }
    Point operator-(Point b) const { return {x - b.x, y - b.y}; }
    bool operator==(Point b) const { return x == b.x && y == b.y; }
    i64 norm() const { return ilen(x, y); }
    i64 dot(Point b) const { return x * b.x + y * b.y; }
    Point scale(i64 n, i64 d = UNIT) const { return {rdiv(x * n, d), rdiv(y * n, d)}; }
    Point unit(i64 n = UNIT) const {
        Point p;
        scale_to(x, y, n, p.x, p.y);
        return p;
    }
};

Point position(const Player& p) { return {p.x, p.y}; }
Point velocity(const Player& p) { return {p.vx, p.vy}; }

i64 overload_left(i64 amp, const Config& c) {
    return iclamp(amp - (c.amp_dur - c.amp_safe), 0, c.amp_safe);
}

i64 overload_speed(i64 base, i64 amp, const Config& c) {
    return amp > 0 ? rdiv(base * c.amp_speed, 100) : base;
}

i64 overload_cooldown(i64 ticks, bool affected, const Config& c) {
    return affected ? (ticks * c.amp_cd + 99) / 100 : ticks;
}

void slide(Point& p, Point& v) {
    move_body(info().M(), info().cfg.body_r, p.x, p.y, v.x, v.y);
}

bool floor_at(Point p, i64 t) { return standable(info(), p.x, p.y, t); }

bool pit_at(Point p, i64 t) {
    return cell_of_point(info().cfg, info().M(), p.x, p.y, t) == C_PIT;
}

bool wall_at(Point p, i64 margin = 0) {
    return circle_hits_wall(info().M(), info().cfg.body_r + margin, p.x, p.y);
}

bool wall_line(Point a, Point b) { return wall_between(info().M(), a.x, a.y, b.x, b.y); }

bool grass_at(Point p, i64 t) {
    return cell_of_point(info().cfg, info().M(), p.x, p.y, t) == C_GRASS;
}

bool near_pit(Point p, i64 t, i64 margin) {
    return pit_at({p.x - margin, p.y - margin}, t) || pit_at({p.x + margin, p.y - margin}, t) ||
           pit_at({p.x - margin, p.y + margin}, t) || pit_at({p.x + margin, p.y + margin}, t);
}

Point rotate(Point d, int angle) {
    static constexpr int cosines[] = {1000,924,707,383,0,-383,-707,-924,-1000,-924,-707,-383,0,383,707,924};
    static constexpr int sines[] = {0,383,707,924,1000,924,707,383,0,-383,-707,-924,-1000,-924,-707,-383};
    return {rdiv(d.x * cosines[angle] - d.y * sines[angle], UNIT),
            rdiv(d.y * cosines[angle] + d.x * sines[angle], UNIT)};
}

// Cable cover is asymmetric. Trace the same live cells used by collision.
bool concealed(i64 t, Point viewer, int viewer_seat, Point subject, int subject_seat, bool exposed) {
    const Map& map = info().M();
    const Config& cfg = info().cfg;
    const Point relative = subject - viewer;
    const i64 see_squared = cfg.see_r * cfg.see_r;
    const Point first = viewer_seat < subject_seat ? viewer : subject;
    const Point last = viewer_seat < subject_seat ? subject : viewer;
    const Point line = last - first;
    bool grass = !exposed && relative.dot(relative) > see_squared && grass_at(subject, t);
    if (cfg.los_wall || (cfg.los_grass && !exposed)) {
        const i64 samples = line.norm() / 100 + 1;
        for (i64 i = 1; i < samples; ++i) {
            const Point p = first + Point{line.x * i / samples, line.y * i / samples};
            const auto cell = cell_of_point(cfg, map, p.x, p.y, t);
            if (cfg.los_wall && cell == C_WALL) return true;
            if (cfg.los_grass && !exposed && cell == C_GRASS &&
                (p - viewer).dot(p - viewer) > see_squared) grass = true;
        }
    }
    return grass;
}

int free_in(const Player& p, const Config& c) {
    if (p.st == S_FREE) return 0;
    if (p.st == S_THROW) return int(p.timer + c.throw_post);
    if (p.st == S_KICK) return int(p.timer + c.kick_post);
    return int(p.timer);
}

bool rewind_allowed(const Player& p, const Config& c) {
    return c.rewind_back > 0 && p.wcd == 0 && !p.rw_on && p.st != S_REWIND &&
           (c.rewind_any || p.st == S_FREE);
}

bool shadow_known(const Player& p) {
    return p.rwx != 0 || p.rwy != 0;
}

constexpr int Look = 10;
using EnemyPath = std::array<Point, Look + 1>;

// The observed velocity is an input estimate. Fixed-length portions of actions
// and wall deflection are handled separately so they do not get extrapolated.
EnemyPath enemy_path(const Obs& o, int seat) {
    const Config& c = info().cfg;
    const Player& e = o.p[seat];
    const i64 delay = imin(o.t, c.delay);
    EnemyPath path{};
    Point p = position(e), v = velocity(e);
    const Point walk = v.unit(c.run_v);
    const Point boost = v.unit(rdiv(c.run_v * c.amp_speed, 100));
    path[0] = p;
    for (int j = 1; j <= delay + Look; ++j) {
        const i64 remaining = e.timer - (j - 1);
        const Point previous = p;
        const i64 rewind_start = e.st == S_REWIND ? 0 : e.rw_left + 1;
        const i64 rewind_end = e.st == S_REWIND ? e.timer : e.rw_left + c.rewind_dur;
        if (e.rw_on && j >= rewind_start && j <= rewind_end) {
            const i64 num = imax(0, e.hn - 1) * (rewind_end - j);
            const i64 at = num / c.rewind_dur;
            if (e.hn > 0 && (c.rewind_back == 0 || (e.hx[0] == e.rwx && e.hy[0] == e.rwy))) {
                p = {e.hx[at], e.hy[at]};
                if (at + 1 < e.hn)
                    p = p + (Point{e.hx[at + 1], e.hy[at + 1]} - p).scale(num % c.rewind_dur, c.rewind_dur);
            } else {
                const Point landing{e.rwx, e.rwy};
                p = landing + (position(e) - landing).scale(rewind_end - j, imax(1, rewind_end));
            }
            v = {};
        } else if (e.st == S_STUN && remaining > 0) {
            slide(p, v);
            v = v.scale(c.kick_keep);
        } else if (e.st == S_DASH && remaining > 0) {
            v = remaining <= c.dash_post + c.dash_t && remaining > c.dash_post
                ? Point{e.ax, e.ay}.scale(c.dash_v) : Point{};
            slide(p, v);
        } else if ((e.st == S_KICK || e.st == S_KICKED) && remaining > 0) {
            cap_len(v.x, v.y, imax(0, v.norm() - overload_speed(c.acc, e.amp - j + 1, c)));
            slide(p, v);
        } else {
            v = e.amp >= j ? boost : walk;
            if (e.st == S_THROW && remaining + c.throw_post > 0)
                v = v.scale(c.throw_move, 100);
            if (e.st == S_THROWN && remaining > 0)
                v = v.scale(c.throw_move, 100);
            slide(p, v);
            if (pit_at(p, o.t - delay + j - 1)) p = previous;
        }
        if (j >= delay) path[j - delay] = p;
    }
    return path;
}

class Navigator {
    static constexpr int Spacing = CELL / 2;
    std::shared_ptr<const Map> built;
    int width = 0, height = 0;
    std::vector<unsigned char> open;
    std::vector<int> dist, queue;
    Point root;
    i64 planned = -1000;

    int node(Point p) const {
        const int x = int(rdiv(p.x, Spacing)), y = int(rdiv(p.y, Spacing));
        return x >= 0 && x < width && y >= 0 && y < height ? y * width + x : -1;
    }

    Point point(int id) const { return {i64(id % width) * Spacing, i64(id / width) * Spacing}; }

    void rebuild(i64 t) {
        built = info().map;
        width = built->nx * 2 + 1;
        height = built->ny * 2 + 1;
        open.resize(width * height);
        dist.resize(open.size());
        queue.reserve(open.size());
        for (int id = 0; id < width * height; ++id) {
            const Point p = point(id);
            open[id] = floor_at(p, t) && !wall_at(p, 15) && !near_pit(p, t, 105);
        }
        planned = -1000;
    }

    int nearest(Point p) const {
        const int id = node(p);
        if (id >= 0 && open[id]) return id;
        i64 best = std::numeric_limits<i64>::max();
        int result = -1;
        for (i64 dy = -3; dy <= 3; ++dy) {
            for (i64 dx = -3; dx <= 3; ++dx) {
                const int q = node(p + Point{dx * Spacing, dy * Spacing});
                if (q < 0 || !open[q]) continue;
                const Point diff = point(q) - p;
                if (diff.dot(diff) < best) {
                    result = q;
                    best = diff.dot(diff);
                }
            }
        }
        return result;
    }

    static bool clear_walk(Point from, Point to, i64 t) {
        const Point d = to - from;
        const i64 steps = imax(1, (d.norm() + 199) / 200);
        for (i64 j = 1; j <= steps; ++j) {
            const Point p = from + d.scale(j, steps);
            if (!floor_at(p, t) || wall_at(p, 12) || near_pit(p, t, 105)) return false;
        }
        return true;
    }

    void flood(Point goal, i64 t) {
        std::fill(dist.begin(), dist.end(), -1);
        queue.clear();
        root = goal;
        planned = t;
        const int start = nearest(goal);
        if (start < 0) return;
        queue.push_back(start);
        dist[start] = 0;
        for (size_t i = 0; i < queue.size(); ++i) {
            const int q = queue[i], x = q % width, y = q / width;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if ((!dx && !dy) || x + dx < 0 || x + dx >= width || y + dy < 0 || y + dy >= height) continue;
                    const int next = q + dx + dy * width;
                    if (!open[next] || dist[next] >= 0) continue;
                    if (dx && dy && (!open[q + dx] || !open[q + dy * width])) continue;
                    dist[next] = dist[q] + 1;
                    queue.push_back(next);
                }
            }
        }
    }

public:
    void prepare(i64 t) {
        if (built != info().map || (info().M().nwave > 0 && t - planned > 20)) rebuild(t);
    }

    Point waypoint(Point from, Point goal, i64 t) {
        const Point d = goal - from;
        if (clear_walk(from, from + d.unit(imin(2600, d.norm())), t)) return goal;
        if (t - planned > 11 || (root - goal).norm() > 800) flood(goal, t);
        const int start = nearest(from);
        if (start < 0 || dist[start] < 0) return goal;
        Point next = point(start);
        i64 best = i64(dist[start]) * 10000;
        for (int dy = -9; dy <= 9; ++dy) {
            for (int dx = -9; dx <= 9; ++dx) {
                const int id = node(point(start) + Point{dx * Spacing, dy * Spacing});
                if (id < 0 || dist[id] < 0 || dist[id] > dist[start]) continue;
                const Point p = point(id);
                const i64 score = i64(dist[id]) * 10000 + (p - goal).norm();
                if (score >= best || !clear_walk(from, p, t)) continue;
                next = p;
                best = score;
            }
        }
        return next;
    }

    Point brush(Point from, Point enemy, Point center, i64 t, bool retreat) const {
        Point best{};
        i64 best_cost = std::numeric_limits<i64>::max();
        const Map& m = info().M();
        for (int y = 1; y + 1 < m.ny; ++y) {
            for (int x = 1; x + 1 < m.nx; ++x) {
                if (m.at(x, y) != C_GRASS) continue;
                const Point p{cell_center(x), cell_center(y)};
                const i64 d = (p - from).norm();
                if (d > 4500 || wall_at(p, 30) || near_pit(p, t, 400)) continue;
                const i64 enemy_dist = (p - enemy).norm();
                if (retreat && enemy_dist < info().cfg.see_r + 350) continue;
                const i64 cost = d + (p - center).norm() / 3 + (retreat ? imax(0, 3500 - enemy_dist) : 0);
                if (cost < best_cost) {
                    best_cost = cost;
                    best = p;
                }
            }
        }
        return best;
    }
};

struct Flight {
    Point from, to;
    i64 margin = 0;
    bool possible = false;
    bool snap = false;
};
using Threats = std::array<std::vector<Flight>, Look + 1>;

constexpr i64 NoRewind = 100000;

Point rewind_waypoint(const Player& p, const Point* continuation, i64 extra, i64 rem,
                      Point fallback, bool underway) {
    const Config& c = info().cfg;
    const Point anchor{p.rwx, p.rwy};
    const i64 skipped = c.rewind_back > 0 && !underway ? imax(0, p.hn + extra - c.rewind_back - 1) : 0;
    const auto get = [&](i64 i) {
        return i < p.hn ? Point{p.hx[i], p.hy[i]} : continuation[i - p.hn + 1];
    };
    const bool full = p.hn >= 2 && (c.rewind_back == 0 || get(0) == anchor);
    if (!full) {
        if (c.rewind_back > 0 && p.hn >= 2) {
            // Occlusion can hide the shadow while leaving the most recent
            // section of the path known. Follow that suffix before guessing.
            const i64 newest = p.hn + extra - 1;
            const i64 passed = c.rewind_back * (c.rewind_dur - rem);
            const i64 known = newest * c.rewind_dur;
            if (passed <= known) {
                const i64 index = known - passed;
                const i64 at = index / c.rewind_dur;
                const i64 fraction = index % c.rewind_dur;
                const Point from = get(at);
                return fraction == 0 ? from :
                    from + (get(at + 1) - from).scale(fraction, c.rewind_dur);
            }
            if (!shadow_known(p)) return get(0);
            const i64 unknown = c.rewind_back * c.rewind_dur - known;
            return get(0) + (anchor - get(0)).scale(passed - known, imax(1, unknown));
        }
        return anchor + (fallback - anchor).scale(rem, underway ? imax(1, p.timer) : c.rewind_dur);
    }
    const Point landing = get(skipped);
    if (rem <= 0) return landing;
    const i64 num = (p.hn + extra - skipped - 1) * rem;
    const i64 at = skipped + num / c.rewind_dur;
    const Point from = get(at);
    const i64 fraction = num % c.rewind_dur;
    return fraction == 0 ? from : from + (get(at + 1) - from).scale(fraction, c.rewind_dur);
}

void forecast_knives(const Obs& o, const std::array<EnemyPath, MAXP>& enemies,
                     const std::array<Point, MAXP>& belief, const std::array<i64, MAXP>& rewind_ready,
                     const std::array<i64, MAXP>& seen_at, Threats& threats) {
    const Config& c = info().cfg;
    const int delay = int(imin(o.t, c.delay));
    const int horizon = delay + Look;
    const Point me = position(o.me());
    const i64 max_speed = imax(velocity(o.me()).norm(), imax(c.dash_v, imax(c.kick_v, rdiv(c.run_v * c.amp_speed, 100))));
    for (auto& phase : threats) phase.clear();
    for (int k = 0; k < o.n; ++k) {
        if (k == o.seat || is_mate(info(), k)) continue;
        const Player& owner = o.p[k];
        std::array<Knife, MAXK + 1> knives;
        bool outside = false;
        for (int i = 0; i < c.knives; ++i) {
            knives[i] = o.kn[k][i];
            outside |= knives[i].st != KN_HAND && knives[i].st != KN_GONE;
        }
        // A fixed throw direction is known before the knife appears.
        int release = 0;
        if (owner.alive && owner.vis && owner.st == S_THROW && owner.timer > 0) {
            Point launch = position(owner), v = velocity(owner);
            for (i64 j = 0; j < owner.timer; ++j) slide(launch, v);
            Knife& fresh = knives[c.knives];
            fresh.st = KN_OUT;
            fresh.x = launch.x;
            fresh.y = launch.y;
            fresh.vx = owner.ax;
            fresh.vy = owner.ay;
            fresh.left = c.range;
            release = int(owner.timer);
        }
        if (release > 0 && (position(owner) - me).norm() < c.range + 2100) {
            const auto& shot = knives[c.knives];
            const Point aim{shot.vx, shot.vy};
            const Point side = rotate(aim, 4).unit(c.run_v * c.throw_move * release / 125);
            for (const Point offset : {side, side.scale(-1, 1)}) {
                Point p{shot.x + offset.x, shot.y + offset.y};
                if (!floor_at(p, o.t) || wall_at(p)) continue;
                for (int j = release + 1; j <= horizon; ++j) {
                    Point q = p + aim.scale(c.knife_v);
                    const bool wall = seg_wall(info().M(), p.x, p.y, q.x, q.y, q.x, q.y);
                    if (j > delay && (p - me).norm() <= c.dash_v * (j - delay) + 2200)
                        threats[j - delay].push_back({p, q, 170, true});
                    if (wall || (j - release) * c.knife_v >= c.range) break;
                    p = q;
                }
            }
        }
        if (!owner.vis && o.t - seen_at[k] <= 20) {
            const i64 d = (me - belief[k]).norm();
            int armed = 0;
            for (int i = 0; i < c.knives; ++i) armed += knives[i].st == KN_HAND;
            if (armed && d >= 1300 && d < 5000 && !wall_line(belief[k], me)) {
                // Hide approach, preserve a sideways escape when peeking.
                const Point aim = (me - belief[k]).unit();
                Point p = belief[k];
                for (int j = 1; j <= Look && j * c.knife_v <= d + 2200; ++j) {
                    Point q = p + aim.scale(c.knife_v);
                    const bool wall = seg_wall(info().M(), p.x, p.y, q.x, q.y, q.x, q.y);
                    threats[j].push_back({p, q, 250, true});
                    if (wall) break;
                    p = q;
                }
            }
        }
        if (!outside && !release) continue;

        std::array<Point, MAX_DELAY + Look + 1> ordinary{};
        const Point anchor{owner.rwx, owner.rwy};
        ordinary[0] = owner.vis ? position(owner) : belief[k];
        for (int j = 1; j <= horizon; ++j) {
            if (!owner.vis) ordinary[j] = ordinary[0];
            else if (j < delay) ordinary[j] = ordinary[0] + (enemies[k][0] - ordinary[0]).scale(j, delay);
            else ordinary[j] = enemies[k][j - delay];
        }
        const bool already = owner.alive && owner.st == S_REWIND;
        const i64 scheduled = !owner.alive || !owner.rw_on ? NoRewind : already ? 1 : owner.rw_left + 1;
        const auto trace = [&](i64 start, bool possible) {
            const i64 land = already ? owner.timer : start + c.rewind_dur - 1;
            auto path = ordinary;
            if (start <= horizon) {
                const i64 extra = already ? 0 : start - 1;
                const Point from = ordinary[extra];
                // Early-return alternatives precede the automatic route.
                for (int j = int(start); j <= horizon; ++j) {
                    if (!owner.vis) path[j] = ordinary[0] + (anchor - ordinary[0]).scale(
                        iclamp(j - start, 0, c.rewind_dur), c.rewind_dur);
                    else if (already && c.rewind_back > 0 && owner.hn < c.rewind_back + 1 &&
                             !(owner.hn > 0 && Point{owner.hx[0], owner.hy[0]} == anchor) && j <= 2 && j < land) {
                        const Point projection = position(owner) + velocity(owner).scale(j, 1);
                        const Point direct = rewind_waypoint(owner, ordinary.data(), extra, land - j, from, already);
                        path[j] = direct + (projection - direct).scale(650);
                    } else path[j] = rewind_waypoint(owner, ordinary.data(), extra, imax(0, land - j), from, already);
                }
            }
            for (int i = 0; i < c.knives + (release > 0 ? 1 : 0); ++i) {
                const bool fresh = i == c.knives;
                if (fresh && start <= release) continue;
                Knife knife = knives[i];
                if (knife.st == KN_HAND || knife.st == KN_GONE) continue;
                if (!knife_flying(knife.st) && knife.prime <= 0 && (!c.rewind_knives || start > horizon)) continue;
                if (possible && !c.rewind_knives && knife.st != KN_BACK && knife.prime <= 0) continue;
                Point p{knife.x, knife.y};
                for (int j = fresh ? release + 1 : 1; j <= horizon; ++j) {
                    const bool snap = c.rewind_knives && !already && j == start;
                    if (snap && knife.st != KN_BACK) {
                        knife.st = KN_BACK;
                        knife.prime = 0;
                    }
                    if (knife.prime > 0 && --knife.prime == 0 && owner.alive) knife.st = KN_BACK;
                    Point q;
                    bool caught = false;
                    if (knife.st == KN_OUT) {
                        const i64 step = imin(c.knife_v, knife.left);
                        q = p + Point{knife.vx, knife.vy}.scale(step);
                        knife.left -= step;
                    } else if (knife.st == KN_BACK) {
                        const i64 speed = j >= start && j < land ? imax(c.recall_v, c.rewind_kv) : c.recall_v;
                        const Point offset = path[j] - p;
                        q = p + offset.unit(imin(offset.norm(), speed));
                        if (!owner.vis && !possible && knife.age > 0 && (knife.vx || knife.vy) && j <= delay + 2) {
                            const Point direct = p + Point{knife.vx, knife.vy}.unit(speed);
                            q = direct + (q - direct).scale(j <= delay ? 170 : 330);
                        }
                        caught = offset.norm() <= speed ||
                            seg_near_origin(p.x - path[j - 1].x, p.y - path[j - 1].y,
                                            q.x - path[j].x, q.y - path[j].y, c.catch_r);
                    } else {
                        if (knife.prime <= 0 && (!c.rewind_knives || j >= start || start > horizon)) break;
                        continue;
                    }
                    const bool wall = seg_wall(info().M(), p.x, p.y, q.x, q.y, q.x, q.y);
                    if (j > delay && (!possible || j >= start)) {
                        const bool returning = knife.st == KN_BACK;
                        const i64 late = imin(500, 85 * imax(0, j - land));
                        const i64 margin = returning ? 220 + (j - delay) * 22 + (owner.vis ? 0 : 270) + late :
                                                       fresh ? 230 : 65;
                        const i64 reach = max_speed * (j - delay) + c.body_r + c.knife_r + margin + 105;
                        if (me.x + reach >= imin(p.x, q.x) && me.x - reach <= imax(p.x, q.x) &&
                            me.y + reach >= imin(p.y, q.y) && me.y - reach <= imax(p.y, q.y)) {
                            threats[j - delay].push_back({p, q, margin,
                                possible || (!owner.vis && returning && j > delay + 2),
                                possible && start <= horizon && returning});
                        }
                    }
                    if (knife.st == KN_BACK && caught && !wall) break;
                    if (wall || (knife.st == KN_OUT && knife.left <= 0)) knife.st = KN_GROUND;
                    p = q;
                }
            }
        };
        trace(scheduled, false);
        if (c.rewind_back > 0) {
            if (!owner.alive || !outside || already) continue;
            if (owner.vis && (shadow_known(owner) || owner.hn > c.rewind_back / c.rewind_dur + 2)) {
                const i64 ready = imax(1, imax(owner.wcd + 1, c.rewind_any ? 1 : free_in(owner, c) + 1));
                const i64 later = imax(ready, delay + 1);
                trace(ready, true);
                if (later > ready && later <= horizon) trace(later, true);
                if (later + 2 <= horizon) trace(later + 2, true);
            } else if (rewind_ready[k] <= o.t + 5) {
                // The exact shadow is unknown. Test the plausible first
                // legs through the recent route and its concealed continuation.
                std::array<Point, 3> ends{ordinary[delay], ordinary[delay], ordinary[delay]};
                if (owner.vis && owner.hn > 2) {
                    ends[1] = {owner.hx[imax(0, owner.hn - 9)], owner.hy[imax(0, owner.hn - 9)]};
                    ends[2] = {owner.hx[imax(0, owner.hn - 22)], owner.hy[imax(0, owner.hn - 22)]};
                } else {
                    ends[1] = ordinary[delay] + rotate((ordinary[delay] - me).unit(1300), 2);
                    ends[2] = ordinary[delay] + rotate((ordinary[delay] - me).unit(1300), 14);
                }
                for (int i = 0; i < c.knives; ++i) {
                    const Knife& knife = knives[i];
                    if (knife.st == KN_HAND || knife.st == KN_GONE || !c.rewind_knives) continue;
                    const Point source{knife.x, knife.y};
                    if ((source - me).norm() > 6300) continue;
                    const int first = int(imax(1, rewind_ready[k] - o.t + 1));
                    for (Point end : ends) {
                        Point p = source;
                        for (int j = first; j < first + 5 && j <= Look; ++j) {
                            Point q = p + (end - p).unit(imin((end - p).norm(), imax(c.recall_v, c.rewind_kv)));
                            const bool wall = seg_wall(info().M(), p.x, p.y, q.x, q.y, q.x, q.y);
                            threats[j].push_back({p, q, 360, true, true});
                            if (wall || q == end) break;
                            p = q;
                        }
                    }
                }
            }
            continue;
        }
        if (c.rewind_min <= 0 || scheduled == NoRewind || already || !outside) continue;

        i64 free_at = 1;
        if (owner.vis && owner.st != S_FREE) {
            free_at += owner.timer;
            if (owner.st == S_THROW) free_at += c.throw_post;
            if (owner.st == S_KICK) free_at += c.kick_post;
        }
        const i64 earliest = imax(free_at, scheduled - (c.rewind_t - c.rewind_min));
        i64 previous = -1;
        for (const i64 offset : {-3, 1, 4}) {
            const i64 start = imax(earliest, delay + offset);
            if (start == previous || start >= scheduled || start > horizon) continue;
            trace(start, true);
            previous = start;
        }
    }
}

// An action is evaluated at the true move speed, including its locked phases.
struct Motion {
    Point p, v, dash;
    i64 state, timer, safe, amp, dash_cd, throw_cd, hold;
    explicit Motion(const Player& me) : p(position(me)), v(velocity(me)), dash{me.ax, me.ay},
                                      state(me.st), timer(me.timer), safe(me.safe), amp(me.amp),
                                      dash_cd(me.cd), throw_cd(me.tcd), hold(me.hold) {}
};

constexpr i64 Impossible = -10000000;

struct Choice {
    Point move;
    Point aim;
    i64 act = A_NONE;
    i64 danger = 0;
    i64 score = Impossible;
    bool falls = false;
};

enum Technique { Straight, Recall, Sweep, KickPit, KickShot, KickBack };

i64 bonus_points(const Config& c, Technique method) {
    const i64 bonus[] = {0, c.score_recall, c.score_sweep, c.score_pit, c.score_kick, c.score_kickback};
    return bonus[method];
}

double elimination_value(const Obs& o, Technique method) {
    const Config& c = info().cfg;
    if (o.n == 2) return c.score_kill + bonus_points(c, method) + c.score_win;
    int alive = 0;
    for (int k = 0; k < o.n; ++k) alive += o.p[k].alive;
    const i64 ranks[] = {c.score_r1, c.score_r2, c.score_r3, 0};
    const i64 next_rank = alive >= 2 && alive <= 4 ? ranks[alive - 2] - ranks[alive - 1] : 0;
    const bool resolved_at_deadline = alive == 2 && c.steps - o.t <= c.throw_cd;
    const double rank_credit = resolved_at_deadline ? 1.0 - c.score_time / 100.0 : 0.55;
    return c.score_kill + bonus_points(c, method) + rank_credit * next_rank;
}

double style_weight(const Obs& o, Technique method) {
    return std::clamp(elimination_value(o, method) / std::max(1.0, elimination_value(o, Straight)), 0.05, 3.0);
}

struct SolAttack {
    static constexpr int variants = 3;
    static constexpr int horizon = 40;

    struct Point {
        i64 x = 0, y = 0;
        bool immune = false;
        bool locked = false;
    };

    struct Track {
        i64 t = -1000;
        i64 vx = 0, vy = 0;
        double turn = 0;
    };

    Track track[MAXP];
    Point enemy[MAXP][variants][horizon + 1];
    bool tracked[MAXP] = {};
    std::array<bool, MAXP> concealed_from{};
    std::array<bool, MAXP> own_stun{};
    std::array<double, 6> method_weight{};

    Technique technique(const Obs& o, int k, int observed_tick, Technique ordinary) const {
        const Player& target = o.p[k];
        if (!own_stun[k] || target.st != S_STUN) return ordinary;
        if (observed_tick >= target.timer) return ordinary;
        const Config& c = info().cfg;
        const Technique kick = ordinary == Straight ? KickShot : KickBack;
        return bonus_points(c, kick) >= bonus_points(c, ordinary) ? kick : ordinary;
    }

    static void rotate(i64& x, i64& y, double radians) {
        const double c = std::cos(radians), s = std::sin(radians);
        const i64 nx = i64(std::lround(x * c - y * s));
        y = i64(std::lround(x * s + y * c));
        x = nx;
    }

    static double clearance(i64 x0, i64 y0, i64 x1, i64 y1) {
        const double dx = x1 - x0, dy = y1 - y0;
        const double dd = dx * dx + dy * dy;
        const double t = dd > 0 ? std::clamp(-(x0 * dx + y0 * dy) / dd, 0.0, 1.0) : 0;
        const double x = x0 + t * dx, y = y0 + t * dy;
        return x * x + y * y;
    }

    static bool floor_for(i64 x, i64 y, i64 t) {
        const auto& gi = info();
        return cell_of_point(gi.cfg, gi.M(), x, y, t) != C_PIT;
    }

    static void run(i64& x, i64& y, i64& vx, i64& vy, i64 tvx, i64 tvy, i64 acc) {
        i64 dvx = tvx - vx, dvy = tvy - vy;
        cap_len(dvx, dvy, acc);
        vx += dvx;
        vy += dvy;
        move_body(info().M(), info().cfg.body_r, x, y, vx, vy);
    }

    static Point rewind_point(const Point* path, int step, const Player& p, i64 remaining) {
        const auto& cf = info().cfg;
        const i64 i = cf.rewind_dur - remaining + 1;
        if (p.hn > 1) {
            const i64 continued = p.st == S_REWIND ? 0 : imax(0, p.rw_left);
            const i64 skipped = cf.rewind_back > 0 ? imax(0, p.hn + continued - cf.rewind_back - 1) : 0;
            const i64 num = (p.hn + continued - skipped - 1) * (cf.rewind_dur - i);
            const i64 j = skipped + num / cf.rewind_dur, r = num % cf.rewind_dur;
            const auto at = [&](i64 k) -> Point {
                return k < p.hn ? Point{p.hx[k], p.hy[k]} : path[k - p.hn + 1];
            };
            Point a = at(j);
            if (r) {
                const Point b = at(j + 1);
                a.x += rdiv((b.x - a.x) * r, cf.rewind_dur);
                a.y += rdiv((b.y - a.y) * r, cf.rewind_dur);
            }
            return a;
        }
        const Point& from = path[step - 1];
        return {from.x + rdiv(p.rwx - from.x, remaining),
                from.y + rdiv(p.rwy - from.y, remaining)};
    }

    static void forecast(const Obs& o, const Player& p, const Track& tr, int variant, Point* path, int age) {
        const auto& gi = info();
        const auto& cf = gi.cfg;
        const auto& map = gi.M();
        i64 x = p.x, y = p.y, vx = p.vx, vy = p.vy, st = p.st, timer = p.timer;
        i64 safe = p.safe, anchor = p.rw_on ? p.rw_left : -1;
        const i64 guard = overload_left(p.amp, cf);
        i64 ux = tr.vx, uy = tr.vy;
        const i64 speed = ilen(ux, uy);
        const bool hold = p.hold > 0 && speed < cf.run_v / 2;
        if (!scale_to(ux, uy, UNIT, ux, uy)) ux = uy = 0;
        const double turn = variant == 1 ? std::clamp(tr.turn, -0.14, 0.14) : 0;
        path[0] = {x, y, st == S_REWIND || safe > 0 || guard > 0, st != S_FREE || hold};
        for (int t = 1; t <= horizon; ++t) {
            if (anchor == 0 && st != S_REWIND) {
                st = S_REWIND;
                timer = cf.rewind_dur;
            }
            const bool immune = st == S_REWIND || safe > 0 || t <= guard;
            const bool locked = st == S_STUN || st == S_KICK || st == S_KICKED || st == S_DASH || st == S_REWIND || hold;
            if (st == S_REWIND) {
                const Point next = rewind_point(path, t, p, timer);
                x = next.x;
                y = next.y;
                vx = vy = 0;
            } else if (st == S_STUN) {
                const i64 ovx = vx, ovy = vy;
                move_body(map, cf.body_r, x, y, vx, vy);
                if (cf.wall_daze > 0 && ilen(ovx - vx, ovy - vy) >= cf.daze_v) {
                    vx = vy = 0;
                    timer = imax(timer, cf.wall_daze + 1);
                } else {
                    vx = rdiv(vx * cf.kick_keep, UNIT);
                    vy = rdiv(vy * cf.kick_keep, UNIT);
                }
            } else if (st == S_DASH && timer > cf.dash_post && timer <= cf.dash_post + cf.dash_t) {
                vx = rdiv(p.ax * cf.dash_v, UNIT);
                vy = rdiv(p.ay * cf.dash_v, UNIT);
                move_body(map, cf.body_r, x, y, vx, vy);
                if (timer == cf.dash_post + 1) {
                    vx = rdiv(vx * cf.run_v, cf.dash_v);
                    vy = rdiv(vy * cf.run_v, cf.dash_v);
                }
            } else {
                const i64 run_speed = p.amp >= t ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
                const i64 acc = p.amp >= t ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;
                const i64 pct = st == S_FREE ? 100 : st == S_THROW || st == S_THROWN ? cf.throw_move : 0;
                if (turn != 0 && t <= 15 && st == S_FREE) rotate(ux, uy, turn);
                i64 stride = run_speed * pct / 100;
                if (hold || speed < cf.run_v / 2) stride = imin(stride, speed);
                if (variant == 2 && t > age / 2 && (st == S_FREE || st == S_THROWN)) stride = stride * 55 / 100;
                i64 tx = rdiv(ux * stride, UNIT), ty = rdiv(uy * stride, UNIT);
                if (stride > 0 && (tx || ty)) {
                    // An opponent near an edge normally turns rather than following a tangent into a pit.
                    const i64 look = 3;
                    const i64 now = o.t - age + t;
                    if (!floor_for(x + tx * look, y + ty * look, now) ||
                        circle_hits_wall(map, cf.body_r, x + tx * look, y + ty * look)) {
                        static constexpr double offsets[] = {0.785398, -0.785398, 1.570796, -1.570796, 3.141593};
                        for (int j = 0; j < 5; ++j) {
                            const double side = variant == 2 ? -1 : 1;
                            i64 nx = tx, ny = ty;
                            rotate(nx, ny, side * offsets[j]);
                            if (!floor_for(x + nx * look, y + ny * look, now) ||
                                circle_hits_wall(map, cf.body_r, x + nx * look, y + ny * look)) continue;
                            tx = nx;
                            ty = ny;
                            scale_to(tx, ty, UNIT, ux, uy);
                            break;
                        }
                    }
                }
                run(x, y, vx, vy, tx, ty, acc);
            }
            if (st != S_FREE && --timer <= 0) {
                if (st == S_REWIND) {
                    x = p.rwx;
                    y = p.rwy;
                    safe = cf.rewind_safe + 1;
                    anchor = -1;
                }
                if (st == S_THROW && cf.throw_post > 0) {
                    st = S_THROWN;
                    timer = cf.throw_post;
                } else if (st == S_KICK && cf.kick_post > 0) {
                    st = S_KICKED;
                    timer = cf.kick_post;
                } else {
                    st = S_FREE;
                }
            }
            if (safe > 0) --safe;
            if (anchor > 0 && st != S_REWIND) --anchor;
            path[t] = {x, y, immune, locked};
        }
    }

    void update(const Obs& o) {
        const auto& cf = info().cfg;
        const int age = int(imin(o.t, cf.delay));
        const auto& me = o.me();
        for (int m = Straight; m <= KickBack; ++m) {
            const double weight = style_weight(o, Technique(m));
            const bool regular_return = m == Recall || m == Sweep;
            // In a duel the higher payout is useful only if we still
            // convert the sole kill. Keep the general return thresholds
            // close to the survival policy, and use full bonus for a setup.
            method_weight[m] = o.n == 2 && regular_return ? 1.0 + (weight - 1.0) * 0.40 : weight;
        }
        const bool legacy_return = me.rw_on &&
            (me.rw_left <= 15 || (cf.rewind_min > 0 && cf.rewind_t - me.rw_left >= cf.rewind_min));
        const bool plan_return = (cf.rewind_back > 0 ? rewind_allowed(me, cf) : legacy_return) &&
                                 (cf.rewind_knives || cf.rewind_kv > cf.recall_v) && me.hand < cf.knives;
        const bool need = (me.st == S_FREE && ((me.hand < cf.knives && me.rcd == 0) ||
                          (me.hand > 0 && me.tcd == 0 && me.safe == 0))) || plan_return;
        for (int k = 0; k < o.n; ++k) {
            const auto& p = o.p[k];
            tracked[k] = false;
            if (k == o.seat || is_mate(info(), k) || !p.alive || !p.vis) continue;
            Track& tr = track[k];
            if (p.st == S_FREE || o.t - tr.t > 8) {
                if (o.t - tr.t == 1 && ilen(tr.vx, tr.vy) > 100 && ilen(p.vx, p.vy) > 100) {
                    const double cross = tr.vx * p.vy - tr.vy * p.vx;
                    const double dot = tr.vx * p.vx + tr.vy * p.vy;
                    const double turn = std::clamp(std::atan2(cross, dot), -0.22, 0.22);
                    tr.turn = 0.60 * tr.turn + 0.40 * turn;
                } else if (o.t - tr.t > 1) {
                    tr.turn = 0;
                }
                tr.t = o.t;
                tr.vx = p.vx;
                tr.vy = p.vy;
            }
            if (!need) continue;
            if (ilen(p.x - me.x, p.y - me.y) > cf.range + 4200) continue;
            tracked[k] = true;
            for (int h = 0; h < variants; ++h) forecast(o, p, tr, h, enemy[k][h], age);
        }
    }

    static void owner_path(const Obs& o, const Action& a, bool throwing, Point* path, int steps,
                           int planned_wait = -1) {
        const auto& cf = info().cfg;
        const auto& map = info().M();
        Player me = o.me();
        if (planned_wait >= 0) {
            me.rw_left = planned_wait;
            if (cf.rewind_back > 0) me.rw_on = 1;
        }
        i64 x = me.x, y = me.y, vx = me.vx, vy = me.vy;
        i64 ax = a.ax, ay = a.ay;
        scale_to(ax, ay, UNIT, ax, ay);
        const ::Point move{a.mx, a.my};
        const i64 pace = imin(UNIT, move.norm());
        path[0] = {x, y};
        for (int t = 1; t <= steps; ++t) {
            const i64 dash_t = t - cf.dash_pre;
            if (me.rw_on && t > me.rw_left && t <= me.rw_left + cf.rewind_dur) {
                const Point next = rewind_point(path, t, me, me.rw_left + cf.rewind_dur + 1 - t);
                x = next.x;
                y = next.y;
                vx = vy = 0;
            } else if (a.act == A_DASH && dash_t > 0 && dash_t <= cf.dash_t) {
                vx = rdiv(ax * cf.dash_v, UNIT);
                vy = rdiv(ay * cf.dash_v, UNIT);
                move_body(map, cf.body_r, x, y, vx, vy);
                if (dash_t == cf.dash_t) {
                    vx = rdiv(vx * cf.run_v, cf.dash_v);
                    vy = rdiv(vy * cf.run_v, cf.dash_v);
                }
            } else {
                i64 pct = 100;
                if (throwing && t <= cf.throw_pre + cf.throw_post) pct = cf.throw_move;
                if (a.act == A_KICK && t <= cf.kick_pre + cf.kick_post) pct = 0;
                if (a.act == A_DASH && dash_t <= cf.dash_t + cf.dash_post) pct = 0;
                const i64 speed = me.amp >= t ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
                const i64 acc = me.amp >= t ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;
                const i64 stride = rdiv(speed * pct * pace, 100 * UNIT);
                const i64 prevx = x, prevy = y;
                const ::Point desired = move.unit(stride);
                run(x, y, vx, vy, desired.x, desired.y, acc);
                if (!floor_for(x, y, o.t + t)) {
                    x = prevx;
                    y = prevy;
                    vx = vy = 0;
                }
            }
            path[t] = {x, y};
        }
    }

    static double likelihood(double miss, double radius, bool locked) {
        if (miss >= radius * radius) return 0;
        return 1 - (locked ? 0.14 : 0.58) * miss / (radius * radius);
    }

    struct Aim {
        i64 x = 0, y = 0;
        double score = 0;
        bool intercept = false;
    };

    double score_shot(const Obs& o, int k, Point from, i64 ax, i64 ay, int age) const {
        const auto& cf = info().cfg;
        const auto& map = info().M();
        const double radius = cf.knife_r + cf.body_r;
        const i64 x0 = from.x, y0 = from.y;
        double best[variants] = {};
        for (int tick = 1; age + cf.throw_pre + tick <= horizon; ++tick) {
            const i64 moved = (tick - 1) * cf.knife_v;
            if (moved >= cf.range) break;
            const i64 step = imin(cf.range - moved, cf.knife_v);
            i64 nx = from.x + rdiv(ax * step, UNIT), ny = from.y + rdiv(ay * step, UNIT);
            const bool blocked = seg_wall(map, from.x, from.y, nx, ny, nx, ny);
            const int t = age + int(cf.throw_pre) + tick;
            for (int h = 0; h < variants; ++h) {
                const Point& b = enemy[k][h][t];
                if (b.immune) continue;
                const Point& a = enemy[k][h][t - 1];
                const double miss = clearance(from.x - a.x, from.y - a.y, nx - b.x, ny - b.y);
                const double reaction = b.locked ? 1.05 : 1.0 - 0.075 * imax(0, tick - cf.delay - 1);
                const double path_confidence = b.locked ? 1.0 : 1.0 - 0.015 * imax(0, t - 9);
                const auto method = technique(o, k, t, Straight);
                best[h] = std::max(best[h], likelihood(miss, radius, b.locked) * reaction * path_confidence *
                    method_weight[method]);
            }
            if (blocked) break;
            from.x = nx;
            from.y = ny;
            // A strong close intercept already dominates any later pass on this ray.
            if (best[0] > 0.99 && best[1] > 0.99 && best[2] > 0.99) break;
            if (tick > 1 && from.x == x0 && from.y == y0) break;
        }
        return 0.50 * best[0] + 0.35 * best[1] + 0.15 * best[2];
    }


    // Follow a knife through the outbound leg and the owner's rewind. A
    // staged throw and an existing knife use the same collision model.
    double rewind_sweep(const Obs& o, Knife knife, const Point* own, int age, int wait, int release = 0) const {
        const Config& c = info().cfg;
        const Map& map = info().M();
        if ((!c.rewind_knives && knife.st != KN_BACK && knife.prime == 0) || knife.st == KN_GONE) return 0;
        const int end = int(imin(horizon - age, wait + c.rewind_dur + 5));
        double hit[MAXP][variants] = {};
        for (int j = release + 1; j <= end; ++j) {
            if (j == wait + 1 && c.rewind_knives) {
                knife.st = KN_BACK;
                knife.prime = 0;
            }
            if (knife.prime > 0 && --knife.prime == 0) knife.st = KN_BACK;
            if (!knife_flying(knife.st)) continue;
            const i64 x = knife.x, y = knife.y;
            i64 nx, ny;
            bool catches = false;
            if (knife.st == KN_BACK) {
                const i64 speed = j > wait && j < wait + c.rewind_dur ? imax(c.recall_v, c.rewind_kv) : c.recall_v;
                i64 dx = own[j].x - x, dy = own[j].y - y;
                const i64 dist = ilen(dx, dy);
                if (dist > speed) scale_to(dx, dy, speed, dx, dy);
                nx = x + dx;
                ny = y + dy;
                catches = dist <= speed || seg_near_origin(x - own[j - 1].x, y - own[j - 1].y,
                                                          nx - own[j].x, ny - own[j].y, c.catch_r);
            } else {
                const i64 advance = imin(c.knife_v, knife.left);
                nx = x + rdiv(knife.vx * advance, UNIT);
                ny = y + rdiv(knife.vy * advance, UNIT);
                knife.left -= advance;
            }
            const bool wall = seg_wall(map, x, y, nx, ny, nx, ny);
            if (j > wait && knife.st == KN_BACK) {
                const double radius = c.body_r + c.knife_r;
                const double speed_discount = 1.0 - 0.056 * imax(0, j - wait - c.delay);
                const double time_discount = 1.0 - 0.017 * imax(0, j - 5);
                for (int k = 0; k < o.n; ++k) {
                    if (!tracked[k]) continue;
                    for (int h = 0; h < variants; ++h) {
                        const Point& p = enemy[k][h][age + j - 1];
                        const Point& q = enemy[k][h][age + j];
                        if (q.immune) continue;
                        const double miss = clearance(x - p.x, y - p.y, nx - q.x, ny - q.y);
                        const auto method = technique(o, k, age + j, Sweep);
                        const double gain = likelihood(miss, radius, q.locked) * speed_discount *
                                            (q.locked ? 1.0 : time_discount) * method_weight[method];
                        hit[k][h] = std::max(hit[k][h], gain);
                    }
                }
            }
            if (catches && !wall) break;
            if (wall || (knife.st == KN_OUT && knife.left <= 0)) knife.st = KN_GROUND;
            knife.x = nx;
            knife.y = ny;
        }
        double best = 0;
        for (int k = 0; k < o.n; ++k)
            best = std::max(best, 0.50 * hit[k][0] + 0.35 * hit[k][1] + 0.15 * hit[k][2]);
        return best;
    }

    double rewind_attack(const Obs& o, const Action& a, int wait) const {
        const Config& c = info().cfg;
        if (wait < 0 || wait > 15 || (!c.rewind_knives && c.rewind_kv <= c.recall_v)) return 0;
        const int age = int(imin(o.t, c.delay));
        Point own[horizon + 1];
        owner_path(o, a, a.act == A_THROW, own, int(imin(horizon - age, wait + c.rewind_dur + 5)), wait);
        double best = 0, second = 0;
        for (int i = 0; i < c.knives; ++i) {
            const Knife& knife = o.my_knives()[i];
            if (knife.st == KN_HAND || knife.st == KN_GONE) continue;
            const double score = rewind_sweep(o, knife, own, age, wait);
            if (score > best) {
                second = best;
                best = score;
            } else {
                second = std::max(second, score);
            }
        }
        return best + 0.22 * second;
    }

    Aim stage_shot(const Obs& o, const Action& a, int age) const {
        const Config& c = info().cfg;
        const Player& me = o.me();
        if (!c.rewind_knives || (c.rewind_back > 0 ? !rewind_allowed(me, c) : !me.rw_on)) return {};
        i64 wait = c.rewind_back > 0 ? c.throw_pre + c.throw_post + 3 : me.rw_left;
        if (c.rewind_back == 0 && c.rewind_min > 0) {
            const i64 until_eligible = c.rewind_min - (c.rewind_t - me.rw_left);
            wait = imin(wait, imax(c.throw_pre + c.throw_post + 5, until_eligible));
        }
        if (wait <= c.throw_pre + 3 || wait > 22 || age + wait + 3 > horizon) return {};
        Point own[horizon + 1];
        owner_path(o, a, true, own, int(imin(horizon - age, wait + c.rewind_dur + 5)), int(wait));
        const Point& release = own[c.throw_pre];
        Aim staged;
        for (int k = 0; k < o.n; ++k) {
            if (!tracked[k]) continue;
            for (int h = 0; h < variants; ++h) {
                const Point& target = enemy[k][h][age + wait + 2];
                const Point& return_to = own[wait + 2];
                i64 x = target.x - return_to.x, y = target.y - return_to.y;
                if (!scale_to(x, y, 2100, x, y)) continue;
                x += target.x - release.x;
                y += target.y - release.y;
                if (ilen(x, y) > c.range + 900 || !scale_to(x, y, UNIT, x, y)) continue;
                for (const double offset : {0.0, -0.11, 0.11}) {
                    i64 ax = x, ay = y;
                    if (offset != 0.0) rotate(ax, ay, offset);
                    Knife knife;
                    knife.st = KN_OUT;
                    knife.x = release.x;
                    knife.y = release.y;
                    knife.vx = ax;
                    knife.vy = ay;
                    knife.left = c.range;
                    const double score = rewind_sweep(o, knife, own, age, int(wait), int(c.throw_pre));
                    if (score > staged.score) staged = {ax, ay, score};
                }
            }
        }
        const double minimum = c.rewind_back > 0 ? 0.69 : wait < me.rw_left ? 0.66 : me.hand > 1 ? 0.46 : 0.57;
        if (staged.score < minimum) return {};
        return staged;
    }

    Aim shoot(const Obs& o, const Action& a, int age) const {
        const auto& cf = info().cfg;
        const auto& map = info().M();
        const auto& me = o.me();
        if (cf.throw_pre >= horizon - age - 1) return {};
        Point own[horizon + 1];
        owner_path(o, a, true, own, int(cf.throw_pre));
        const Point from = own[cf.throw_pre];
        Aim answer, cover;
        for (int k = 0; k < o.n; ++k) {
            if (!tracked[k]) continue;
            const auto& now = enemy[k][0][age];
            const i64 d = ilen(now.x - from.x, now.y - from.y);
            if (d > cf.range + 1400) continue;
            i64 ax[variants], ay[variants];
            for (int h = 0; h < variants; ++h) {
                int tick = std::min(horizon, age + int(cf.throw_pre + d / cf.knife_v));
                for (int j = 0; j < 3; ++j) {
                    const Point& aim = enemy[k][h][tick];
                    const i64 d1 = ilen(aim.x - from.x, aim.y - from.y);
                    tick = int(imin(horizon, age + cf.throw_pre + imax(1, rdiv(d1, cf.knife_v))));
                }
                // Waiting for protection to run out makes the landing point actionable.
                while (tick < horizon && enemy[k][h][tick].immune) ++tick;
                ax[h] = enemy[k][h][tick].x - from.x;
                ay[h] = enemy[k][h][tick].y - from.y;
                scale_to(ax[h], ay[h], UNIT, ax[h], ay[h]);
            }
            const i64 blendx = (ax[0] * 2 + ax[1] * 2 + ax[2]) / 5;
            const i64 blendy = (ay[0] * 2 + ay[1] * 2 + ay[2]) / 5;
            for (int h = 0; h < 6; ++h) {
                i64 dx = h < variants ? ax[h] : blendx;
                i64 dy = h < variants ? ay[h] : blendy;
                if (h == 4 || h == 5) rotate(dx, dy, h == 4 ? 0.08 : -0.08);
                if (!scale_to(dx, dy, UNIT, dx, dy)) continue;
                const double score = score_shot(o, k, from, dx, dy, age);
                const double ambush = concealed_from[k] && score > 0.45 ? 0.08 : 0;
                if (score + ambush > answer.score) answer = {dx, dy, score + ambush, true};
            }
            if (cf.wall_hp <= 0 || me.hand < 2 || d > 6900) continue;
            const int intercept = int(imin(horizon, age + cf.throw_pre + rdiv(d, cf.knife_v)));
            const Point& aim = enemy[k][0][intercept];
            i64 wx, wy;
            if (!seg_wall(map, from.x, from.y, aim.x, aim.y, wx, wy)) continue;
            const i64 travel = ilen(wx - from.x, wy - from.y);
            if (travel + 375 > cf.range || travel < 650 || d - travel > 3100) continue;
            int ids[4];
            const int count = objects_at(map, wx, wy, ids, 4);
            for (int j = 0; j < count; ++j) {
                const i64 hp = o.whp[ids[j]];
                if (hp <= 0 || (me.hand <= 2 && hp > 1)) continue;
                const double score = 0.46 / hp + 0.09 * (me.hand - 2) - 0.000024 * (d - travel);
                if (score > cover.score) cover = {aim.x - from.x, aim.y - from.y, score};
            }
        }
        const double threshold = me.hand == cf.knives ? 0.60 :
            me.hand == 1 && me.rcd > cf.recall_delay + 2 ? 0.76 : 0.68;
        if (answer.score >= threshold) return answer;
        const Aim staged = stage_shot(o, a, age);
        if (staged.score > 0) return staged;
        if (cover.score >= 0.27 && (me.rcd < 14 || cover.score > 0.40)) return cover;
        return {};
    }

    int recall(const Obs& o, const Action& a, int age) const {
        const auto& cf = info().cfg;
        const auto& map = info().M();
        const auto& me = o.me();
        const bool launching = a.act == A_THROW;
        const int start = int(cf.recall_delay) + 1;
        if (start + age > horizon) return -1;
        Point own[horizon + 1];
        owner_path(o, a, launching, own, horizon - age);
        int pick = -1;
        double best = 0;
        for (int i = 0; i < cf.knives; ++i) {
            const Knife& d = o.my_knives()[i];
            if ((d.st != KN_GROUND && d.st != KN_OUT) || d.prime > 0) continue;
            i64 x = d.x, y = d.y;
            if (d.st == KN_OUT) {
                const i64 adv = imin(d.left, cf.knife_v * cf.recall_delay);
                i64 nx = x + rdiv(d.vx * adv, UNIT), ny = y + rdiv(d.vy * adv, UNIT);
                seg_wall(map, x, y, nx, ny, nx, ny);
                x = nx;
                y = ny;
            }
            bool caught = false, blocked = false;
            double hit[MAXP][variants] = {};
            int blocked_hp = 0;
            int catch_tick = horizon;
            i64 wall_x = x, wall_y = y;
            for (int t = start; t + age <= horizon; ++t) {
                const Point& owner = own[t];
                i64 dx = owner.x - x, dy = owner.y - y;
                const i64 dist = ilen(dx, dy);
                const bool fast = me.rw_on && t > me.rw_left && t < me.rw_left + cf.rewind_dur;
                const i64 speed = fast ? imax(cf.recall_v, cf.rewind_kv) : cf.recall_v;
                if (dist > speed) scale_to(dx, dy, speed, dx, dy);
                i64 nx = x + dx, ny = y + dy;
                blocked = seg_wall(map, x, y, nx, ny, nx, ny);
                const double radius = cf.knife_r + cf.body_r;
                for (int k = 0; k < o.n; ++k) {
                    if (!tracked[k]) continue;
                    for (int h = 0; h < variants; ++h) {
                        const Point& p0 = enemy[k][h][age + t - 1];
                        const Point& p1 = enemy[k][h][age + t];
                        if (p1.immune) continue;
                        const double miss = clearance(x - p0.x, y - p0.y, nx - p1.x, ny - p1.y);
                        const double uncertainty = p1.locked ? 1 : 0.75 - 0.009 * (t - start);
                        const auto method = technique(o, k, age + t, Recall);
                        hit[k][h] = std::max(hit[k][h], likelihood(miss, radius, p1.locked) * uncertainty *
                            method_weight[method]);
                    }
                }
                if (blocked) {
                    int ids[4];
                    const int count = objects_at(map, nx, ny, ids, 4);
                    for (int j = 0; j < count; ++j) blocked_hp = int(imax(blocked_hp, o.whp[ids[j]]));
                    wall_x = nx;
                    wall_y = ny;
                    break;
                }
                if (dist <= speed || seg_near_origin(x - own[t - 1].x, y - own[t - 1].y, nx - owner.x, ny - owner.y, cf.catch_r)) {
                    caught = true;
                    catch_tick = t;
                    break;
                }
                x = nx;
                y = ny;
            }
            double attack = 0;
            for (int k = 0; k < o.n; ++k)
                if (tracked[k]) attack = std::max(attack, 0.50 * hit[k][0] + 0.35 * hit[k][1] + 0.15 * hit[k][2]);
            const bool stationary_catch = !wall_between(map, d.x, d.y, me.x, me.y);
            const double stock = me.hand - int(launching) == 0 ? 0.92 : me.hand - int(launching) == 1 ? 0.65 : 0.45;
            double score = 1.50 * attack;
            if (caught) score += stock - 0.009 * (catch_tick - start);
            else if (!blocked && stationary_catch) score += stock * 0.60;
            // A recall spent cracking a barrier is useful if the recovered knife will have a line next time.
            if (blocked_hp > 0 && cf.wall_hp > 0 && (blocked_hp == 1 || me.hand == 0) &&
                ilen(wall_x - d.x, wall_y - d.y) < 3500)
                score += (blocked_hp == 1 ? 0.44 : 0.23) + 0.10 * (me.hand == 0);
            if (me.rw_on && me.rw_left >= cf.recall_delay - 5 && me.rw_left <= cf.recall_delay + 6 && attack > 0.15)
                score += 0.22;
            if (blocked && blocked_hp == 0 && !caught) score -= 0.18;
            if (!caught && attack < 0.15 && (me.hand > 0 || blocked_hp == 0)) score -= 0.14;
            if (score <= best) continue;
            best = score;
            pick = i;
        }
        if (best < (me.hand == 0 ? 0.25 : 0.35)) return -1;
        return pick;
    }

    void choose(const Obs& o, Action& a, bool allowThrow, bool allowRecall) const {
        const auto& cf = info().cfg;
        const auto& me = o.me();
        if (me.st != S_FREE || (me.rw_on && me.rw_left <= 0)) return;
        const int age = int(imin(o.t, cf.delay));
        if (allowThrow && a.act == A_NONE && me.hand > 0 && me.tcd == 0 && me.safe == 0 &&
            (!me.rw_on || me.rw_left >= cf.throw_pre)) {
            const Aim aim = shoot(o, a, age);
            if (aim.score > 0) {
                a.act = A_THROW;
                a.ax = aim.x;
                a.ay = aim.y;
            }
        }
        if (!allowRecall || a.skill != SK_NONE || me.rcd > 0 || me.hand >= cf.knives) return;
        if (cf.rewind_knives && me.rw_on && me.rw_left <= cf.recall_delay + 5) return;
        const int knife = recall(o, a, age);
        if (knife >= 0) {
            a.skill = SK_RECALL;
            a.arg = knife;
        }
    }
};

struct StrongSolFinal {
    struct KickPlan {
        i64 score = 0, ax = 0, ay = 0;
        int target = -1, recall = -1;
        double finish_value = 0;
        int predicted_hits = 0;
    };

    struct KickImpact {
        i64 x, y, finish;
        bool dazed, falls;
    };

    // The cone selects the victim. Knockback itself points away from the
    // kicker's center, so every positioning hypothesis needs its own slide.
    static KickImpact kick_impact(i64 sx, i64 sy, i64 ex, i64 ey, i64 swing) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        i64 vx, vy;
        scale_to(ex - sx, ey - sy, cf.kick_v, vx, vy);
        i64 finish = swing + cf.kick_stun;
        bool dazed = false;
        for (i64 i = 1; i <= cf.kick_stun && (vx || vy); ++i) {
            const i64 old_vx = vx, old_vy = vy;
            move_body(gi.M(), cf.body_r, ex, ey, vx, vy);
            if (cf.wall_daze && ilen(old_vx - vx, old_vy - vy) >= cf.daze_v) {
                dazed = true;
                finish = imax(finish, swing + i + cf.wall_daze);
                break;
            }
            vx = rdiv(vx * cf.kick_keep, UNIT);
            vy = rdiv(vy * cf.kick_keep, UNIT);
        }
        return {ex, ey, finish, dazed, cell_of_point(cf, gi.M(), ex, ey, finish) == C_PIT};
    }

    // A cheap hint for positioning the melee approach. A clear line is needed
    // now because pushing against cover on our side cannot stun the opponent.
    static i64 kick_backdrop(const Obs& o, int target) {
        if (target < 0) return 0;
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Player& me = o.me();
        const Player& enemy = o.p[target];
        const i64 dist = ilen(enemy.x - me.x, enemy.y - me.y);
        if (overload_left(enemy.amp, cf) >= imin(o.t, cf.delay) + cf.kick_pre) return 0;
        if (dist < cf.body_r || dist > cf.kick_reach + 2500 || enemy.st == S_REWIND ||
            enemy.st == S_STUN || wall_between(gi.M(), me.x, me.y, enemy.x, enemy.y)) return 0;
        const KickImpact impact = kick_impact(me.x, me.y, enemy.x, enemy.y, o.t + cf.kick_pre - 1);
        if (enemy.rw_on && enemy.rw_left <= impact.finish - o.t + cf.delay) return 0;
        if (impact.falls) return 2;
        return impact.dazed && me.hand && me.tcd <= cf.kick_post + 10 ? 1 : 0;
    }

    struct KickForecast {
        i64 x, y;
        bool hittable;
    };

    static KickForecast kick_forecast(const Player& enemy, i64 steps, int turn) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        i64 x = enemy.x, y = enemy.y, vx = enemy.vx, vy = enemy.vy;
        i64 timer = enemy.timer, state = enemy.st;
        bool protected_step = false;
        const i64 guard = overload_left(enemy.amp, cf);
        for (i64 i = 0; i < steps; ++i) {
            if (state != S_REWIND && enemy.rw_on && enemy.rw_left == i) {
                state = S_REWIND;
                timer = cf.rewind_dur;
            }
            protected_step = state == S_STUN || state == S_REWIND ||
                             (state == S_FREE && timer > 0) || enemy.safe > i || guard > i;
            if (state == S_REWIND) {
                if (--timer > 0) continue;
                return {enemy.rwx, enemy.rwy, false};
            }
            const bool dash_moving = state == S_DASH && timer > cf.dash_post && timer <= cf.dash_t + cf.dash_post;
            if (dash_moving) {
                vx = rdiv(enemy.ax * cf.dash_v, UNIT);
                vy = rdiv(enemy.ay * cf.dash_v, UNIT);
            } else if (state == S_DASH || state == S_KICK || state == S_KICKED) {
                i64 ax = -vx, ay = -vy;
                cap_len(ax, ay, overload_speed(cf.acc, enemy.amp - i, cf));
                vx += ax;
                vy += ay;
            } else if (state == S_FREE && turn && i == steps / 2) {
                const i64 old_vx = vx;
                vx = rdiv(vx * 707 - vy * (turn * 707), UNIT);
                vy = rdiv(old_vx * (turn * 707) + vy * 707, UNIT);
            }
            const i64 old_vx = vx, old_vy = vy;
            move_body(gi.M(), cf.body_r, x, y, vx, vy);
            if (dash_moving && timer == cf.dash_post + 1) {
                vx = rdiv(vx * cf.run_v, imax(1, cf.dash_v));
                vy = rdiv(vy * cf.run_v, imax(1, cf.dash_v));
            }
            if (state == S_STUN) {
                if (cf.wall_daze && ilen(old_vx - vx, old_vy - vy) >= cf.daze_v) {
                    timer = imax(timer, cf.wall_daze + 1);
                    vx = vy = 0;
                }
                vx = rdiv(vx * cf.kick_keep, UNIT);
                vy = rdiv(vy * cf.kick_keep, UNIT);
            }
            if (timer > 0 && --timer == 0 && state != S_FREE) {
                if (state == S_THROW && cf.throw_post > 0) {
                    state = S_THROWN;
                    timer = cf.throw_post;
                } else if (state == S_KICK && cf.kick_post > 0) {
                    state = S_KICKED;
                    timer = cf.kick_post;
                } else {
                    timer = state == S_STUN ? 1 : 0;
                    state = S_FREE;
                }
            }
        }
        return {x, y, !protected_step};
    }

    // First post-impact frame is one tick after the actual kick. The
    // stun expires before knife collision on its final tick.
    struct KickRoute {
        std::array<Point, SolAttack::horizon + 1> position{};
        int last = 0;
    };

    static KickRoute kick_route(Point kicker, Point foe, i64 ticks_left) {
        const auto& c = info().cfg;
        KickRoute route;
        if (c.kick_pre >= SolAttack::horizon) return route;
        Point v = (foe - kicker).unit(c.kick_v);
        i64 remaining = c.kick_stun;
        route.position[c.kick_pre] = foe;
        route.last = int(c.kick_pre);
        for (int j = int(c.kick_pre) + 1; j <= imin(SolAttack::horizon, ticks_left); ++j) {
            const Point prev_v = v;
            slide(foe, v);
            if (c.wall_daze && (prev_v - v).norm() >= c.daze_v) {
                remaining = imax(remaining, c.wall_daze + 1);
                v = {};
            } else {
                v = v.scale(c.kick_keep);
            }
            if (--remaining <= 0) break;
            route.position[j] = foe;
            route.last = j;
        }
        return route;
    }

    static double kickback(const KickRoute& route, Point kicker, Knife knife,
                           bool prime, int rewind_wait, const SolAttack::Point* rewind_path) {
        const auto& c = info().cfg;
        const auto& m = info().M();
        if (knife.st == KN_HAND || knife.st == KN_GONE) return 0;
        if (prime) knife.prime = c.recall_delay + 1;
        Point p{knife.x, knife.y};
        const auto r = c.body_r + c.knife_r;
        for (int j = 1; j <= route.last; ++j) {
            if (rewind_wait >= 0 && j == rewind_wait + 1 && c.rewind_knives && knife.st != KN_BACK) {
                knife.st = KN_BACK;
                knife.prime = 0;
            }
            if (knife.prime > 0 && --knife.prime == 0) knife.st = KN_BACK;
            Point q;
            const Point owner = rewind_wait >= 0 ? Point{rewind_path[j].x, rewind_path[j].y} : kicker;
            bool caught = false;
            if (knife.st == KN_OUT) {
                const i64 speed = imin(c.knife_v, knife.left);
                q = p + Point{knife.vx, knife.vy}.scale(speed);
                knife.left -= speed;
            } else if (knife.st == KN_BACK) {
                const i64 speed = rewind_wait >= 0 && j > rewind_wait && j < rewind_wait + c.rewind_dur
                    ? imax(c.recall_v, c.rewind_kv) : c.recall_v;
                const Point offset = owner - p;
                const i64 d = offset.norm();
                q = p + offset.unit(imin(d, speed));
                const Point before = rewind_wait >= 0 ? Point{rewind_path[j - 1].x, rewind_path[j - 1].y} : kicker;
                caught = d <= speed || seg_near_origin(p.x - before.x, p.y - before.y,
                                                       q.x - owner.x, q.y - owner.y, c.catch_r);
            } else {
                if (knife.prime == 0 && (rewind_wait < 0 || j > rewind_wait)) return 0;
                continue;
            }
            const bool wall = seg_wall(m, p.x, p.y, q.x, q.y, q.x, q.y);
            if (j == c.kick_pre) {
                const Point a = p - route.position[j];
                const Point b = q - route.position[j];
                if (seg_near_origin(a.x, a.y, b.x, b.y, r / 2)) return 0;
            }
            if (knife.st == KN_BACK && j > c.kick_pre) {
                const Point a = p - route.position[j - 1];
                const Point b = q - route.position[j];
                if (seg_near_origin(a.x, a.y, b.x, b.y, r))
                    return (seg_near_origin(a.x, a.y, b.x, b.y, r * 3 / 4) ? 0.94 : 0.77)
                           - 0.016 * imax(0, j - c.kick_pre - 1);
            }
            if (caught && !wall) return 0;
            if (wall || (knife.st == KN_OUT && knife.left <= 0)) knife.st = KN_GROUND;
            p = q;
        }
        return 0;
    }

    static KickPlan plan_kick(const Obs& o) {
        const GameInfo& gi = info();
        const Config& cf = gi.cfg;
        const Map& map = gi.M();
        const Player& me = o.me();
        const bool dash_cancel = cf.dash_kick && me.st == S_DASH &&
            me.timer > cf.dash_post && me.timer <= cf.dash_t + cf.dash_post;
        if (me.safe || (me.st != S_FREE && !dash_cancel) ||
            (me.rw_on && me.rw_left < cf.kick_pre)) return {};

        const i64 pre = cf.kick_pre;
        const i64 delay = imin(o.t, cf.delay);
        const i64 steps = delay + pre;
        const i64 swing = o.t + pre - 1;
        const i64 own_acc = me.amp ? rdiv(cf.acc * cf.amp_speed, 100) : cf.acc;
        i64 x = me.x, y = me.y, vx = me.vx, vy = me.vy;
        for (i64 j = 0; j < pre; ++j) {
            i64 ax = -vx, ay = -vy;
            cap_len(ax, ay, own_acc);
            vx += ax;
            vy += ay;
            move_body(map, cf.body_r, x, y, vx, vy);
            if (!standable(gi, x, y, o.t + j)) return {};
        }

        const i64 amp_x = map.width() / 2, amp_y = map.height() / 2;
        const i64 throw_ready = imax(me.tcd, cf.kick_pre + cf.kick_post);
        const int sweep_wait = int(imax(cf.kick_pre + delay, cf.rewind_any ? 0 : cf.kick_pre + cf.kick_post));
        const bool can_sweep = cf.rewind_knives && cf.rewind_back > 0 && me.hand < cf.knives &&
            me.wcd <= sweep_wait && sweep_wait < SolAttack::horizon && me.hn > 0 &&
            floor_at({me.rwx, me.rwy}, o.t + sweep_wait + cf.rewind_dur);
        const double pit_points = style_weight(o, KickPit);
        const double shot_points = std::max(style_weight(o, Straight), style_weight(o, KickShot));
        const double back_points = std::max({style_weight(o, Recall), style_weight(o, Sweep), style_weight(o, KickBack)});
        SolAttack::Point sweep_path[SolAttack::horizon + 1];
        KickPlan best;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || !o.p[k].vis || is_mate(gi, k)) continue;
            const Player& enemy = o.p[k];
            const i64 enemy_run = enemy.amp ? rdiv(cf.run_v * cf.amp_speed, 100) : cf.run_v;
            const i64 search_r = cf.kick_reach + steps * imax(enemy_run, ilen(enemy.vx, enemy.vy)) + 300;
            if (ilen(enemy.x - x, enemy.y - y) > search_r) continue;
            const KickForecast center = kick_forecast(enemy, steps, 0);
            if (!center.hittable) continue;
            i64 aim_x, aim_y;
            if (!scale_to(center.x - x, center.y - y, UNIT, aim_x, aim_y) &&
                !scale_to(enemy.x - me.x, enemy.y - me.y, UNIT, aim_x, aim_y)) continue;

            Action kick_action;
            kick_action.act = A_KICK;
            if (can_sweep) SolAttack::owner_path(o, kick_action, false, sweep_path, SolAttack::horizon, sweep_wait);
            i64 score = 0;
            int hits = 0;
            double best_finish = 0;
            double prime_finish[MAXK]{};
            double finish_sum = 0;
            for (int turn : {0, -1, 1}) {
                const KickForecast foe = turn == 0 ? center : kick_forecast(enemy, steps, turn);
                const i64 dx = foe.x - x, dy = foe.y - y;
                const i64 dist = ilen(dx, dy);
                if (!foe.hittable || dist > cf.kick_reach ||
                    (dist > cf.body_r && (aim_x * dx + aim_y * dy) < cf.kick_cos * dist) ||
                    wall_between(map, x, y, foe.x, foe.y)) continue;

                const KickImpact impact = kick_impact(x, y, foe.x, foe.y, swing);
                const i64 rewind_at = enemy.rw_on ? o.t - delay + enemy.rw_left : impact.finish + 1;
                const i64 vulnerable_until = imin(impact.finish, rewind_at - 1);
                const i64 shot_dist = ilen(impact.x - x, impact.y - y);
                const i64 next_hit = o.t + throw_ready + cf.throw_pre - 1 +
                    imax(1, (shot_dist - cf.body_r - cf.knife_r + cf.knife_v - 1) / cf.knife_v);
                i64 gain = 8 + (cf.kick_reach - dist) / 200;
                double finish = 0;
                const double weight = turn == 0 ? 0.5 : 0.25;
                const bool escape = cf.rewind_back > 0 && cf.rewind_any &&
                    enemy.wcd <= steps + cf.kick_stun / 2;
                if (impact.falls && impact.finish < rewind_at) {
                    finish = pit_points * (escape ? 0.27 : 0.96);
                } else if (me.hand > 0 && next_hit < vulnerable_until && shot_dist <= cf.range &&
                    !wall_between(map, x, y, impact.x, impact.y)) {
                    finish = shot_points * (escape ? 0.22 : impact.dazed ? 0.90 : 0.62);
                } else if (impact.dazed && swing + 5 < rewind_at) {
                    gain += o.n > 2 ? 34 : 15;
                }
                if (o.amp_on && ilen(foe.x - amp_x, foe.y - amp_y) <= cf.amp_r + 200 &&
                    ilen(impact.x - amp_x, impact.y - amp_y) > cf.amp_r) {
                    gain += ilen(x - amp_x, y - amp_y) <= cf.amp_r ? 55 : 29;
                    gain += enemy.hold / 2;
                }
                if (enemy.st == S_THROW && enemy.timer > steps) gain += 22;
                if (escape && enemy.hand < cf.knives) {
                    for (int i = 0; i < cf.knives; ++i) {
                        const Knife& knife = o.kn[k][i];
                        if (knife.st == KN_HAND || knife.st == KN_GONE) continue;
                        const ::Point blade{knife.x, knife.y}, kick_origin{x, y};
                        if ((blade - kick_origin).norm() > cf.rewind_kv * (cf.kick_post + 1) + 700) continue;
                        const ::Point landing = shadow_known(enemy) ? ::Point{enemy.rwx, enemy.rwy} : position(enemy);
                        const auto radius = cf.body_r + cf.knife_r + 300;
                        const ::Point a = blade - kick_origin, b = landing - kick_origin;
                        const ::Point c = position(enemy) - kick_origin;
                        if ((!wall_line(blade, kick_origin)) &&
                            (seg_near_origin(a.x, a.y, b.x, b.y, radius) ||
                             seg_near_origin(a.x, a.y, c.x, c.y, radius))) gain -= 47;
                    }
                }
                if (!me.hand && enemy.hand && enemy.tcd <= delay + pre) gain += 8;
                if (me.hand < cf.knives && cf.kick_pre < SolAttack::horizon && back_points > 0.15) {
                    const Point kicker{x, y};
                    const auto route = kick_route(kicker, {foe.x, foe.y}, cf.steps - o.t);
                    for (int i = 0; i < cf.knives; ++i) {
                        const Knife& blade = o.my_knives()[i];
                        if (blade.st == KN_HAND || blade.st == KN_GONE) continue;
                        if ((Point{blade.x, blade.y} - kicker).norm() >
                            cf.range + (cf.kick_stun + cf.wall_daze) * cf.recall_v) continue;
                        const double trap_value = back_points * (escape ? 0.60 : 1.0);
                        finish = std::max(finish, trap_value * kickback(route, kicker, blade, false, -1, nullptr));
                        if (can_sweep && sweep_wait < route.last)
                            finish = std::max(finish, 0.80 * trap_value *
                                kickback(route, kicker, blade, false, sweep_wait, sweep_path));
                    }
                    for (int i = 0; me.st == S_FREE && me.rcd == 0 && i < cf.knives; ++i) {
                        const Knife& blade = o.my_knives()[i];
                        if ((blade.st != KN_OUT && blade.st != KN_GROUND) || blade.prime ||
                            cf.recall_delay >= route.last) continue;
                        const double value = (escape ? 0.52 : 0.93) * back_points *
                            kickback(route, kicker, blade, true, -1, nullptr);
                        prime_finish[i] += weight * std::max(0.0, value - finish);
                    }
                }
                score += i64(std::lround(weight * gain * 100));
                finish_sum += weight * finish;
                hits += turn == 0 ? 4 : 2;
            }
            int prime = -1;
            for (int i = 0; i < cf.knives; ++i) {
                if (prime_finish[i] > best_finish + 0.09) {
                    prime = i;
                    best_finish = prime_finish[i];
                }
            }
            score = score / 100 + i64(std::lround(100 * (finish_sum + best_finish)));
            if (hits >= 4 && score > best.score)
                best = {score, aim_x, aim_y, k, prime, finish_sum + best_finish, hits};
        }
        return best;
    }
    Navigator navigator;
    Threats threats;
    std::array<EnemyPath, MAXP> enemies{};
    std::array<bool, Look + 1> amp_contested{};
    std::array<Point, MAXP> last_seen{};
    std::array<i64, MAXP> seen_at{}, rewind_ready{};
    std::array<i64, MAXP> stun_started{};
    i64 kick_tick = -1000;
    int kick_target = -1;
    Point kick_direction{}, kick_origin{};
    std::array<Point, MAXP> last_velocity{}, belief{};
    std::array<bool, MAXP * (MAXH + MAX_DELAY + 1)> concealed_history{};
    i64 last_landing = 0;
    i64 two_left_since = -1;
    i64 contested_since = -1;
    bool was_rewinding = false;
    Point previous_move;
    int strafe = 1;
    SolAttack attack;

    void init(const GameInfo& gi) {
        seen_at.fill(-1000);
        stun_started.fill(-1000);
        rewind_ready.fill(gi.cfg.rewind_start);
        for (int k = 0; k < MAXP; ++k) last_seen[k] = belief[k] = {gi.spx[k], gi.spy[k]};
        for (auto& phase : threats) phase.reserve(MAXP * MAXK);
    }

    Point estimate_hidden(const Obs& o, int k) const {
        const Config& c = info().cfg;
        Point guess = last_seen[k];
        const i64 age = imin(o.t, c.delay);
        Point v = last_velocity[k];
        for (i64 j = 0; j < imin(14, o.t - seen_at[k] + age) && v.dot(v) > 0; ++j) {
            Point p = guess;
            slide(p, v);
            if (!floor_at(p, o.t)) break;
            guess = p;
        }
        return guess;
    }

    bool stun_falls(const Obs& o) const {
        const Config& c = info().cfg;
        if (o.me().st != S_STUN) return false;
        Point p = position(o.me()), v = velocity(o.me());
        for (i64 j = 0; j < o.me().timer; ++j) {
            const Point incoming = v;
            slide(p, v);
            if (c.wall_daze && (incoming - v).norm() >= c.daze_v) break;
            v = v.scale(c.kick_keep);
        }
        return pit_at(p, o.t + o.me().timer);
    }

    Action rewind_action(i64 reason) {
        Action a;
        a.skill = SK_REWIND;
        a.msg = imin(reason, info().cfg.msg_max);
        previous_move = {};
        return a;
    }

    Point cover_flank(const Obs& o, int target, Point here) const {
        const Point enemy = enemies[target][2];
        const Point direction = (enemy - here).unit();
        const i64 initial = (enemy - here).norm();
        Point best{};
        i64 best_score = 0;
        for (const int angle : {0, 1, 15, 2, 14, 3, 13}) {
            const Point d = rotate(direction, angle);
            const Point cover = here + d.unit(imin(1900, initial / 2));
            if (!floor_at(cover, o.t) || wall_at(cover, 50) || near_pit(cover, o.t, 350) ||
                wall_line(here, cover)) continue;
            if (!concealed(o.t, enemy, target, cover, o.seat, false)) continue;
            if (concealed(o.t, cover, o.seat, enemy, target, o.p[target].expose > 0)) continue;
            if (wall_line(cover, enemy)) continue;
            const i64 score = initial - (enemy - cover).norm() - iabs(angle <= 8 ? angle : 16 - angle) * 45;
            if (score > best_score) {
                best = cover;
                best_score = score;
            }
        }
        return best;
    }

    void search_shot(const Obs& o, int ghost, Action& a) const {
        const Config& c = info().cfg;
        const Player& me = o.me();
        if (ghost < 0 || a.act != A_NONE || me.st != S_FREE || me.safe > 0 || me.tcd > 0 ||
            me.hand < 2 || o.t - seen_at[ghost] > 14) return;
        const Point here = position(me);
        const Point target = belief[ghost];
        const Point d = target - here;
        if (d.norm() > c.range || d.norm() < 1500) return;
        Point hit;
        if (seg_wall(info().M(), here.x, here.y, target.x, target.y, hit.x, hit.y)) {
            int ids[4];
            const int n = objects_at(info().M(), hit.x, hit.y, ids, 4);
            for (int i = 0; i < n; ++i) {
                if (o.whp[ids[i]] != 1 || (target - hit).norm() > 3000 || (hit - here).norm() < 650) continue;
                a.act = A_THROW;
                a.ax = d.x;
                a.ay = d.y;
                a.msg = imin(10, c.msg_max);
                return;
            }
        } else if (o.t - seen_at[ghost] <= 3 && d.norm() <= imin(c.range, 3800) &&
                   !concealed(o.t, target, ghost, here, o.seat, me.expose > 0)) {
            // A just-disappeared target near a cable edge can still be on
            // the line. Keep at least one knife for its reappearance.
            const Point lead = target + last_velocity[ghost].scale(c.throw_pre + d.norm() / c.knife_v, 1);
            if (!floor_at(lead, o.t) || wall_line(here, lead)) return;
            a.act = A_THROW;
            a.ax = lead.x - here.x;
            a.ay = lead.y - here.y;
            a.msg = imin(11, c.msg_max);
        }
    }

    Choice evaluate(const Obs& o, const Choice& option, Point goal, Point waypoint,
                    Point intent, Point center, int target, bool hold, bool hide, bool chase) const {
        const Config& c = info().cfg;
        const Player& me = o.me();
        Motion m(me);
        if (option.act == A_DASH) {
            m.state = S_DASH;
            m.timer = c.dash_pre + c.dash_t + c.dash_post;
            m.dash = option.aim.unit();
            // A cabinet that would stop this dash may be smashed while
            // we are committed. Require the unobstructed landing to be safe.
            const Point open_landing = m.p + m.dash.scale(c.dash_v).scale(c.dash_t, 1);
            if (pit_at(open_landing, o.t + c.dash_pre + c.dash_t - 1))
                return {option.move, option.aim, option.act, 0, Impossible, true};
            m.dash_cd = overload_cooldown(c.dash_cd, m.amp > 0 && c.amp_dash, c);
        } else if (option.act == A_THROW) {
            m.state = S_THROW;
            m.timer = c.throw_pre;
            m.throw_cd = overload_cooldown(c.throw_cd, m.amp > 0 && c.amp_throw, c);
        } else if (option.act == A_KICK) {
            m.state = S_KICK;
            m.timer = c.kick_pre;
        }
        const Point start = m.p;
        const i64 pace = imin(UNIT, option.move.norm());
        i64 risk = 0, edge = 0, amp_steps = 0, solo_steps = 0;
        bool captured = false;
        const i64 age = imin(o.t, c.delay);
        const i64 rival_guard = target < 0 ? 0 : overload_left(o.p[target].amp, c) - age;
        int horizon = 8;
        if (m.state == S_DASH) horizon = int(iclamp(m.timer + 1, 8, Look));

        struct ReturningBlade { Point p; i64 warmup; bool active; };
        std::array<ReturningBlade, MAXK> returning{};
        int blade_count = 0;
        i64 return_line = 0;
        const i64 hit_r = c.body_r + c.knife_r;
        if (target >= 0 && !hold && o.p[target].st != S_REWIND && option.act != A_KICK &&
            !hide && (enemies[target][0] - start).norm() < c.range) {
            for (int i = 0; i < c.knives; ++i) {
                const Knife& knife = o.my_knives()[i];
                const bool live = knife.st == KN_BACK;
                if (!live && (knife.st != KN_GROUND || knife.prime <= 0 || knife.prime > 4)) continue;
                const Point p{knife.x, knife.y};
                const i64 reach = horizon * (c.recall_v + c.run_v) + hit_r;
                if ((p - enemies[target][0]).dot(p - enemies[target][0]) > reach * reach) continue;
                returning[blade_count++] = {p, live ? 0 : knife.prime - 1, true};
            }
        }
        for (int j = 1; j <= horizon; ++j) {
            if (me.rw_on && j > me.rw_left) break;
            const Point old = m.p;
            const bool dash_move = m.state == S_DASH && m.timer > c.dash_post && m.timer <= c.dash_post + c.dash_t;
            const bool immune_to_fall = (dash_move && m.timer > c.dash_post + 1) || (m.state == S_STUN && m.timer > 1);
            if (dash_move) {
                m.v = m.dash.scale(c.dash_v);
                slide(m.p, m.v);
                if (m.timer == c.dash_post + 1) m.v = m.v.scale(c.run_v, c.dash_v);
            } else if (m.state == S_STUN) {
                slide(m.p, m.v);
                m.v = m.v.scale(c.kick_keep);
            } else {
                const i64 pct = m.state == S_FREE ? 100 : (m.state == S_THROW || m.state == S_THROWN ? c.throw_move : 0);
                const i64 speed = rdiv(overload_speed(c.run_v, m.amp, c) * pct * pace, UNIT * 100);
                Point desired = option.move.unit(speed);
                if (hold && m.state != S_DASH && (m.p - goal).norm() < 260) {
                    cap_len(desired.x, desired.y, (m.p - goal).norm());
                    if (desired.dot(goal - m.p) < 0) desired = {};
                }
                Point change = desired - m.v;
                cap_len(change.x, change.y, overload_speed(c.acc, m.amp, c));
                m.v = m.v + change;
                slide(m.p, m.v);
            }
            const i64 next_tick = o.t + j - 1;
            if (!immune_to_fall && pit_at(m.p, next_tick))
                return {option.move, option.aim, option.act, 0, Impossible + j, true};
            if (!immune_to_fall && near_pit(m.p, next_tick, c.body_r * 3 / 2)) {
                edge += 145;
                for (int k = 0; k < o.n; ++k) {
                    if (k == o.seat || !o.p[k].alive || !o.p[k].vis || o.p[k].st == S_REWIND) continue;
                    const Point gap = m.p - enemies[k][j];
                    const i64 uncertainty = c.run_v * 2;
                    const i64 separation = gap.norm();
                    if (separation >= 2 * c.body_r + uncertainty) continue;
                    const bool dash_landing = dash_move && m.timer == c.dash_post + 1;
                    const i64 push = iclamp(c.body_r - (separation - uncertainty) / 2, 0, c.body_r);
                    const bool pushed_over = pit_at(m.p + gap.unit(push), next_tick);
                    if (pushed_over && (j == 1 || dash_landing))
                        return {option.move, option.aim, option.act, 0, Impossible + j, true};
                    // A committed dash cannot correct its landing when the
                    // other player shifts during the remaining dash ticks.
                    if (dash_landing && near_pit(m.p, next_tick, c.body_r))
                        return {option.move, option.aim, option.act, 0, Impossible + j, true};
                    edge += pushed_over ? 4200 : 850;
                }
            }
            const Point offset = m.p - center;
            const bool in_range = hold && offset.dot(offset) <= c.amp_r * c.amp_r;
            if (in_range) ++amp_steps;

            if (m.safe <= 0 && overload_left(m.amp, c) == 0) {
                for (const Flight& f : threats[j]) {
                    const Point from = f.from - old, to = f.to - m.p;
                    const i64 radius = c.body_r + c.knife_r;
                    if (seg_near_origin(from.x, from.y, to.x, to.y, radius)) {
                        const bool committing = option.act == A_DASH || option.act == A_KICK || option.act == A_THROW;
                        const i64 snap_risk = committing ? 10500 : 8700;
                        risk = imax(risk, f.possible ? (f.snap ? snap_risk : 5400) - 420 * j : 26000 - 1100 * j);
                    } else if (seg_near_origin(from.x, from.y, to.x, to.y, radius + f.margin + 105)) {
                        risk = imax(risk, f.possible ? (f.snap ? 2800 : 1650) - 100 * j : 4300 - 240 * j);
                    }
                }
                // If the target has a kick available, leave room for a late
                // turn unless our intended action is itself a kick.
                if (target >= 0 && !hold && option.act != A_KICK && j <= 5) {
                    const Player& e = o.p[target];
                    if (e.st != S_STUN && e.st != S_REWIND && e.safe < age + j) {
                        const Point ep = enemies[target][j];
                        if ((m.p - ep).norm() < c.kick_reach + 100 && !wall_line(ep, m.p)) {
                            const Point push = (m.p - ep).unit(2550);
                            edge += pit_at(m.p + push, o.t + j + c.kick_stun) ? 1600 : 165;
                        }
                    }
                }
            }
            for (int blade = 0; blade < blade_count; ++blade) {
                auto& d = returning[blade];
                if (!d.active || j <= d.warmup) continue;
                const Point path = m.p - d.p;
                const i64 len = path.norm();
                Point next = d.p + path.unit(imin(len, c.recall_v));
                const bool block = seg_wall(info().M(), d.p.x, d.p.y, next.x, next.y, next.x, next.y);
                const Point foe_from = d.p - enemies[target][j - 1], foe_to = next - enemies[target][j];
                const bool can_hit = j + age > o.p[target].safe && j > rival_guard;
                if (can_hit && seg_near_origin(foe_from.x, foe_from.y, foe_to.x, foe_to.y, hit_r)) {
                    return_line = imax(return_line, 1650 - j * 65);
                    d.active = false;
                } else if (can_hit && seg_near_origin(foe_from.x, foe_from.y, foe_to.x, foe_to.y, hit_r + 220)) {
                    return_line = imax(return_line, 390 - j * 25);
                }
                if (block || len <= c.recall_v ||
                    seg_near_origin(d.p.x - old.x, d.p.y - old.y, next.x - m.p.x, next.y - m.p.y, c.catch_r))
                    d.active = false;
                d.p = next;
            }
            if (m.safe > 0) --m.safe;
            if (m.state != S_FREE && --m.timer <= 0) {
                if (m.state == S_THROW) {
                    m.state = S_THROWN;
                    m.timer = c.throw_post;
                } else if (m.state == S_KICK) {
                    m.state = S_KICKED;
                    m.timer = c.kick_post;
                } else {
                    m.state = S_FREE;
                }
            }
            if (m.amp > 0) --m.amp;
            if (m.dash_cd > 0) --m.dash_cd;
            if (m.throw_cd > 0) --m.throw_cd;
            if (!captured && o.amp_on && hold) {
                if (!in_range) {
                    m.hold = 0;
                } else if (!amp_contested[j] && m.state != S_STUN) {
                    ++solo_steps;
                    if (++m.hold >= c.amp_hold) {
                        captured = true;
                        m.amp = c.amp_dur;
                        m.dash_cd = overload_cooldown(m.dash_cd, c.amp_dash, c);
                        m.throw_cd = overload_cooldown(m.throw_cd, c.amp_throw, c);
                    }
                }
            }
        }
        i64 score = -2 * risk - edge;
        if (return_line > 0) score += i64(return_line * attack.method_weight[Recall]);
        const Point travel = m.p - start;
        if (hold) {
            const Point station = (waypoint == goal || (m.p - center).norm() <= c.amp_r) ? goal : waypoint;
            score += ((start - station).norm() - (m.p - station).norm()) * 2 +
                     amp_steps * 340 + solo_steps * 95;
            if (captured) score += 1300 - 18 * m.throw_cd - 8 * m.dash_cd;
        } else if ((waypoint - goal).norm() > 250) {
            score += ((start - waypoint).norm() - (m.p - waypoint).norm()) * 3;
        } else {
            score += travel.dot(intent.unit()) * 2 / UNIT;
            score += ((start - goal).norm() - (m.p - goal).norm()) / 3;
            if (chase && target >= 0 && !wall_line(m.p, enemies[target][horizon])) score += 220;
        }
        if (hide && grass_at(m.p, o.t + horizon) && (target < 0 || (m.p - enemies[target][horizon]).norm() > c.see_r))
            score += 500;
        score += option.move.dot(previous_move) / 6500;
        if (option.act == A_DASH) score -= 700;
        if (!hold && rival_guard >= 3 && wall_line(m.p, enemies[target][horizon])) score += 900;
        if (!hold && chase && m.amp > 0) score -= 15 * m.throw_cd + 6 * m.dash_cd;
        return {option.move, option.aim, option.act, risk, score};
    }

    Choice movement(const Obs& o, Point goal, Point waypoint, Point intent, Point center,
                    int target, bool hold, bool hide, bool chase, i64 force_act = A_NONE, Point force_aim = {}) const {
        const Player& me = o.me();
        Choice best;
        auto try_option = [&](Point move, i64 act, Point aim) {
            const Choice result = evaluate(o, {move, aim, act}, goal, waypoint, intent, center, target, hold, hide, chase);
            if (result.score > best.score) best = result;
        };
        Point heading = intent.unit();
        if (heading.norm() == 0) heading = {UNIT, 0};
        if (force_act == A_KICK) {
            try_option(heading, A_KICK, force_aim);
            try_option({}, A_KICK, force_aim);
            return best;
        }
        try_option({}, force_act, force_aim);
        const Point delta = goal - position(me);
        if (hold || hide) try_option(delta.unit(imin(UNIT, delta.norm() * 3)), force_act, force_aim);
        // A close waypoint can sit just beyond a wall corner. Score an
        // approach that stops there within the movement horizon.
        const Point next = waypoint - position(me);
        const i64 waypoint_distance = next.norm();
        if (!(waypoint == goal) && waypoint_distance > 0 && waypoint_distance < 1800) {
            const i64 pace = iclamp(rdiv(waypoint_distance * UNIT, 8 * info().cfg.run_v), 70, UNIT);
            try_option(next.unit(pace), force_act, force_aim);
        }
        for (int angle = 0; angle < 16; ++angle)
            try_option(rotate(heading, angle), force_act, force_aim);

        if (force_act == A_NONE && me.st == S_FREE && me.cd == 0 && (!hold || delta.norm() > 2200 || best.danger > 0)) {
            const bool use_dash = best.danger > 1000 ||
                (chase && target >= 0 && o.p[target].tcd > info().cfg.delay + 10 &&
                 (info().cfg.rewind_back == 0 || o.p[target].wcd > info().cfg.delay + 8 ||
                  o.p[target].hand == info().cfg.knives) &&
                 (enemies[target][0] - position(me)).norm() > 2700 &&
                 (enemies[target][0] - position(me)).norm() < 4800 && delta.norm() > 2650);
            if (use_dash) {
                for (int angle = 0; angle < 16; angle += 2) {
                    const Point d = rotate(heading, angle);
                    try_option(d, A_DASH, d);
                }
            }
        }
        return best;
    }

    Action decide(const Obs& o) {
        const Config& c = info().cfg;
        // Keep the landing tick for the shadow's visibility history.
        const bool now_rewinding = o.me().st == S_REWIND;
        if (was_rewinding && !now_rewinding) last_landing = o.t;
        was_rewinding = now_rewinding;
        const i64 age = imin(o.t, c.delay);
        const i64 since_capture = o.t - (o.amp_next - c.amp_dur - c.amp_respawn);
        // The device disappears in the current map data before the winner's
        // delayed player record shows AMP. Infer only an unambiguous capture.
        if (!o.amp_on && o.amp_next >= 0 && o.me().amp == 0 && since_capture >= 0 && since_capture < age) {
            int winner = -1;
            for (int k = 0; k < o.n; ++k) {
                const Player& p = o.p[k];
                if (k == o.seat || !p.alive || !p.vis || p.hold <= 0 ||
                    p.hold < c.amp_hold - (age - since_capture)) continue;
                if (winner >= 0) return fight(o);
                winner = k;
            }
            if (winner >= 0) {
                Obs inferred = o;
                Player& p = inferred.p[winner];
                p.amp = c.amp_dur;
                p.cd = overload_cooldown(p.cd, c.amp_dash, c);
                p.tcd = overload_cooldown(p.tcd, c.amp_throw, c);
                return fight(inferred);
            }
        }
        return fight(o);
    }

    Action fight(const Obs& o) {
        const GameInfo& gi = info();
        const Config& c = gi.cfg;
        const Player& me = o.me();
        if (!me.alive || me.st == S_REWIND || (me.rw_on && me.rw_left == 0)) return {};
        const Point landing{me.rwx, me.rwy};
        const bool can_return = rewind_allowed(me, c) && me.hn > 0 &&
            floor_at(landing, o.t + c.rewind_dur) && !wall_at(landing, 0);
        if (can_return && stun_falls(o)) return rewind_action(3);
        const Point here = position(me), center{gi.M().width() / 2, gi.M().height() / 2};
        const i64 age = imin(o.t, c.delay);
        const i64 guard = overload_left(me.amp, c);
        amp_contested.fill(false);
        int target = -1, ghost = -1, alive_enemies = 0;
        bool exposed = me.expose > 0;
        for (int i = 0; i < c.knives; ++i) exposed |= knife_flying(o.my_knives()[i].st);
        i64 ghost_cost = std::numeric_limits<i64>::max();
        i64 target_cost = std::numeric_limits<i64>::max();
        for (int k = 0; k < o.n; ++k) {
            const Player& e = o.p[k];
            if (k == o.seat || !e.alive || is_mate(gi, k)) continue;
            ++alive_enemies;
            if (!e.vis) {
                attack.own_stun[k] = false;
                belief[k] = estimate_hidden(o, k);
                const i64 cost = (belief[k] - here).norm() + imin(80, o.t - seen_at[k]) * 95;
                if (cost < ghost_cost) {
                    ghost = k;
                    ghost_cost = cost;
                }
                continue;
            }
            const i64 observed_tick = o.t - age;
            if (e.st != S_STUN) attack.own_stun[k] = false;
            else if (observed_tick >= kick_tick + c.kick_pre &&
                     observed_tick <= kick_tick + c.kick_pre + 1 && k == kick_target &&
                     (position(e) - kick_origin).norm() <= c.kick_reach + c.kick_v &&
                     (velocity(e).dot(kick_direction) > 0 || e.timer >= c.wall_daze - 1)) {
                attack.own_stun[k] = true;
                stun_started[k] = observed_tick;
            } else if (observed_tick - stun_started[k] > c.kick_stun + c.wall_daze) {
                attack.own_stun[k] = false;
            }
            last_seen[k] = position(e);
            last_velocity[k] = velocity(e);
            seen_at[k] = o.t;
            rewind_ready[k] = o.t + imax(0, e.wcd - age);
            enemies[k] = enemy_path(o, k);
            belief[k] = enemies[k][0];
            attack.concealed_from[k] =
                concealed(o.t, belief[k], k, here, o.seat, exposed);
            if (o.amp_on) {
                for (int j = 1; j <= Look; ++j) {
                    const bool rewinding = e.st == S_REWIND ? e.timer > age + j :
                        e.rw_on && e.rw_left < age + j && e.rw_left + c.rewind_dur > age + j;
                    const Point offset = enemies[k][j] - center;
                    if (!rewinding && offset.dot(offset) <= c.amp_r * c.amp_r) amp_contested[j] = true;
                }
            }
            const Point p = enemies[k][0];
            i64 cost = (here - p).norm();
            if (wall_line(here, p)) cost += 1250;
            if (e.st == S_STUN && e.timer > c.delay + 3)
                cost -= attack.own_stun[k] ? i64(800 * style_weight(o, KickShot)) : 650;
            if (o.n > 2 && e.hand == 0 && e.wcd > age + c.kick_pre) cost -= 450;
            if (e.hold > 0) cost -= e.hold * 35;
            if (e.st == S_REWIND) cost += 900;
            if (overload_left(e.amp, c) > age + 4) cost += 1550;
            if (cost < target_cost) {
                target = k;
                target_cost = cost;
            }
        }
        // Remember whether the current landing point lay in cover from the
        // enemies we could track. Unknown opponents do not supply certainty.
        bool shadow_hidden = false;
        const int memory = MAXH + MAX_DELAY + 1;
        const int now = int(o.t % memory);
        for (int k = 0; k < o.n; ++k) {
            const bool foe = k != o.seat && o.p[k].alive && !is_mate(gi, k);
            if (foe && k == target) {
                const i64 past = imax(last_landing, o.t - c.rewind_back);
                shadow_hidden = past > 0 && concealed_history[k * memory + int(past % memory)];
            }
            concealed_history[k * memory + now] = foe && o.p[k].vis && attack.concealed_from[k];
        }
        if (alive_enemies == 1) {
            if (two_left_since < 0) two_left_since = o.t;
        } else {
            two_left_since = -1;
        }
        const i64 chase_age = two_left_since >= 0 ? o.t - two_left_since : 0;
        const bool resolve = two_left_since >= 0 &&
            (chase_age >= c.rewind_cd + c.recall_cd || c.steps - o.t < 2 * c.rewind_cd);
        forecast_knives(o, enemies, belief, rewind_ready, seen_at, threats);
        navigator.prepare(o.t);
        attack.update(o);

        Point goal = center, drift{};
        bool chase = false, hide = false;
        const i64 till_amp = o.amp_next < 0 ? 99999 : o.amp_next - o.t;
        const i64 approach = iclamp((center - here).norm() / c.run_v + c.amp_hold / 2,
                                    c.amp_hold, c.amp_hold * 5 / 2);
        bool hold = me.amp == 0 && (o.amp_on || till_amp <= approach) && floor_at(center, o.t);
        if (target >= 0 && hold && !o.amp_on && (enemies[target][0] - here).norm() < 2500 && me.hand > 0)
            hold = false;
        const bool contest = hold && o.amp_on && alive_enemies == 1 &&
            (center - here).norm() <= c.amp_r + c.run_v && amp_contested[1];
        if (!contest) contested_since = -1;
        else {
            if (contested_since < 0) contested_since = o.t;
            if (o.t - contested_since > c.amp_hold && target >= 0 &&
                overload_left(o.p[target].amp, c) <= age && me.hand > 0) hold = false;
        }

        if (!hold && target >= 0) {
            const Player& e = o.p[target];
            const Point ep = enemies[target][0];
            const Point future = enemies[target][7];
            const Point delta = ep - here;
            const i64 range = delta.norm();
            const bool blocked = wall_line(here, ep);
            const bool ambush = c.rewind_back > 0 && !exposed && me.hand > 0 && me.tcd <= 9 &&
                range >= 2700 && range <= 7800;
            const i64 rival_guard = overload_left(e.amp, c) - age;
            const bool burst = guard > c.throw_pre + 2 && guard >= rival_guard &&
                               me.hand > 0 && me.tcd < guard - c.throw_pre;
            const bool retreat = rival_guard > guard + 3 && range < 9500;
            const bool vulnerable = burst || e.tcd > age + 5 || e.hand == 0 ||
                                    (e.st == S_STUN && e.timer > age);
            const Point behind = ep + delta.unit(2150);
            const bool kick_terrain = range < 4100 &&
                (kick_backdrop(o, target) > 0 || pit_at(behind, o.t) || wall_line(ep, behind));
            chase = me.hand > 0 && me.safe <= 4;
            if (!chase && kick_terrain && range < 3200) chase = true;
            if (alive_enemies >= 2 && !chase && range < 5700) {
                const Point bush = navigator.brush(here, ep, center, o.t, true);
                if (bush.norm() > 0) {
                    hide = true;
                    goal = bush;
                }
            }
            if (retreat && !hide) {
                const Point away = (here - ep).unit();
                const Point flank = rotate(away, strafe > 0 ? 4 : 12);
                goal = here + (away + flank.scale(blocked ? 340 : 500)).unit(2900);
                chase = false;
            } else if (!hide) {
                const bool enemy_snap = c.rewind_back > 0 && e.wcd <= age + 4 && e.hand < c.knives;
                const bool press = (vulnerable || attack.concealed_from[target]) && !enemy_snap &&
                    me.hand > 0 && me.tcd <= 3 && range < 5000;
                const bool setup = o.n > 2 && !enemy_snap && !blocked && range < 4600 &&
                    rival_guard <= 0 && (vulnerable || (can_return && e.wcd > age + 12)) &&
                    ((kick_terrain && style_weight(o, KickShot) > 1.08) ||
                     (me.hand < c.knives && style_weight(o, KickBack) > 1.10));
                const bool finish = resolve && (me.hand > 0 || (e.hand == 0 && !enemy_snap));
                const i64 wanted = kick_terrain && !enemy_snap && (vulnerable || me.hand == 0) ? 1300 :
                    setup ? 1550 : burst ? 2600 : press ? 3200 :
                    finish ? (enemy_snap ? 4050 : c.kick_reach + c.body_r) :
                    chase ? (enemy_snap ? 4800 : 4000) : 5100;
                if (blocked || range > wanted + 850) {
                    const Point lead = (future - ep).scale(setup || press ? 650 : 200);
                    if (blocked || range > 9700) {
                        goal = ep + lead;
                    } else {
                        const Point side = rotate(delta.unit(), strafe > 0 ? 4 : 12);
                        goal = here + (delta.unit() + side.scale(setup ? 200 : finish ? 255 : press ? 300 : 660)).unit(3000);
                    }
                } else {
                    const Point radial = delta.unit();
                    const Point side = rotate(delta.unit(), strafe > 0 ? 4 : 12);
                    const i64 push = range < wanted - 750 ? -2400 : setup ? 1450 : finish ? 1050 : press ? 1000 : 0;
                    const Point dir = radial.scale(push) + side.scale(vulnerable ? 580 : 1000);
                    goal = here + dir.unit(2050);
                }
                if (ambush && !blocked && !press && !finish) {
                    const Point flank = cover_flank(o, target, here);
                    if (flank.dot(flank) > 0) goal = flank;
                }
                if (alive_enemies > 1 && (here - center).norm() > 5300 && !blocked)
                    drift = drift + (center - here).unit(210);
            }
        } else if (!hold) {
            if (ghost >= 0 && (o.t - seen_at[ghost] <= 33 || (o.t < c.rewind_start && seen_at[ghost] < 0)))
                goal = belief[ghost];
            if ((goal - here).norm() < 1400 || (goal == center && o.t > 70)) {
                const int turn = int((o.t / 32 + o.seat * 3) % 8);
                const Point search = ghost >= 0 && o.t - seen_at[ghost] < 38 ? belief[ghost] : center;
                goal = search + rotate({resolve ? 4250 : 2900, 0}, turn * 2);
            }
        }

        if (!floor_at(goal, o.t) || wall_at(goal, 25)) {
            for (int i = 0; i < 8; ++i) {
                const Point alternative = goal + rotate({620, 0}, i * 2);
                if (floor_at(alternative, o.t) && !wall_at(alternative, 20)) {
                    goal = alternative;
                    break;
                }
            }
        }
        const Point step = navigator.waypoint(here, goal, o.t);
        Point intent = (step - here).unit() + (step == goal ? drift : Point{});
        if (hold || hide) intent = (step - here).unit(imin(UNIT, (step - here).norm() * 3));
        Choice best = movement(o, goal, step, intent, center, target, hold, hide, chase);
        Action a;
        a.mx = best.move.x;
        a.my = best.move.y;
        a.act = best.act;
        a.ax = best.aim.x;
        a.ay = best.aim.y;
        const i64 enemy_range = target >= 0 ? (enemies[target][0] - here).norm() : 30000;
        if (can_return && (best.falls || best.danger >= 16000)) return rewind_action(1);
        if (can_return && (!hold || contest) && me.hand < c.knives) {
            const double now = attack.rewind_attack(o, a, 0);
            const double threshold = o.n == 2 ? (shadow_hidden ? 0.64 : 0.75) : (shadow_hidden ? 0.61 : 0.74);
            if (now >= threshold) {
                Action rewind = rewind_action(2);
                if (kick_target >= 0 && attack.own_stun[kick_target] && o.p[kick_target].st == S_STUN &&
                    style_weight(o, KickBack) > style_weight(o, Sweep))
                    rewind.msg = imin(160 + kick_target, c.msg_max);
                return rewind;
            }
            const bool locked = me.st == S_KICK || me.st == S_KICKED || me.st == S_DASH;
            if (best.danger >= 6000 && locked && enemy_range <= 4700) return rewind_action(1);
        }
        const bool anchor_floor = c.rewind_back == 0 && me.rw_on &&
            floor_at({me.rwx, me.rwy}, o.t + c.rewind_dur);
        if (me.st == S_FREE && anchor_floor && c.rewind_min > 0 &&
            c.rewind_t - me.rw_left >= c.rewind_min) {
            const double now = attack.rewind_attack(o, a, 0);
            const double later = now >= 0.61 ?
                attack.rewind_attack(o, a, int(imin(me.rw_left, 5))) : 0;
            if (best.falls || best.danger >= 5000 || (!hold && now >= 0.68 && (now >= 0.89 || now - later > 0.12))) {
                Action rewind;
                rewind.skill = SK_REWIND;
                previous_move = {};
                return rewind;
            }
        }

        // Before automatic return, look for a safe last turn that puts an
        // opponent between a parked knife and the first rewind waypoints.
        if (c.rewind_knives && anchor_floor && me.hand < c.knives && target >= 0 && enemy_range < 8500 &&
            me.st == S_FREE && me.rw_left >= 2 && me.rw_left <= 9 && !hold && best.danger < 5000) {
            double best_value = best.score + 7400 * attack.rewind_attack(o, a, int(me.rw_left));
            const Point heading = best.move.norm() ? best.move.unit() : intent.unit();
            for (const int angle : {2, 14, 4, 12}) {
                const Point d = rotate(heading, angle);
                const Choice candidate = evaluate(o, {d, {}, A_NONE}, goal, step, intent, center, target, hold, hide, chase);
                if (candidate.falls || candidate.score <= Impossible || candidate.danger > imax(1000, best.danger)) continue;
                Action direction;
                direction.mx = d.x;
                direction.my = d.y;
                const double score = candidate.score + 7400 * attack.rewind_attack(o, direction, int(me.rw_left));
                if (score > best_value) {
                    best_value = score;
                    best = candidate;
                    a = direction;
                }
            }
        }

        const bool anchor = c.rewind_back == 0 && me.st == S_FREE && !me.rw_on && me.wcd == 0 && !hold && !hide &&
                            enemy_range > 2500 && enemy_range < 6900 && !near_pit(here, o.t, 500) &&
                            floor_at(here, o.t + c.rewind_t + c.rewind_dur);
        if (anchor && (me.hand > 0 || enemy_range < 4700)) a.skill = SK_REWIND;

        const KickPlan kick = plan_kick(o);
        auto accept_kick = [&] {
            if (kick.predicted_hits < 8 && guard <= 0 &&
                (!c.rewind_any || me.wcd > c.kick_stun || !floor_at(landing, o.t + c.rewind_dur))) {
                const i64 end = imin(Look, c.kick_pre + c.kick_post);
                for (i64 j = c.kick_pre; j <= end; j += 2) {
                    const Point foe = enemies[kick.target][j];
                    if ((foe - here).norm() > c.kick_reach + c.run_v || wall_line(foe, here)) continue;
                    if (kick_impact(foe.x, foe.y, here.x, here.y, o.t + j).falls) return false;
                }
            }
            const Choice option = movement(o, goal, step, intent, center, target, hold, hide, chase,
                                           A_KICK, {kick.ax, kick.ay});
            if (option.falls || option.score <= Impossible || option.danger > imax(2600, best.danger)) return false;
            a.mx = option.move.x;
            a.my = option.move.y;
            a.act = A_KICK;
            a.ax = kick.ax;
            a.ay = kick.ay;
            kick_tick = o.t;
            kick_target = kick.target;
            kick_origin = here;
            kick_direction = {kick.ax, kick.ay};
            if (kick.finish_value >= 0.30)
                a.msg = imin((kick.recall >= 0 ? 140 : 100) + kick.target, c.msg_max);
            if (kick.recall >= 0 && a.skill == SK_NONE) {
                a.skill = SK_RECALL;
                a.arg = kick.recall;
            }
            return true;
        };

        // Keep a safe immediate intercept when a kick is also available.
        // Credit the combo only when that direct finish is less reliable.
        if (kick.score >= 55 && me.hand > 0 && me.tcd == 0 && me.st == S_FREE && me.safe == 0) {
            const auto direct = attack.shoot(o, a, int(age));
            const double minimum = kick.finish_value >= 0.38 ? 0.73 : 0.91;
            if (direct.intercept && direct.score >= minimum) {
                const auto shot_move = evaluate(o, {{a.mx, a.my}, {direct.x, direct.y}, A_THROW},
                    goal, step, intent, center, target, hold, hide, chase);
                if (!shot_move.falls && shot_move.danger <= imax(1000, best.danger)) {
                    a.act = A_THROW;
                    a.ax = direct.x;
                    a.ay = direct.y;
                }
            }
        }
        if (a.act != A_THROW && !(kick.score >= 55 && accept_kick())) {
            if (a.act == A_DASH && enemy_range < 4400 && me.tcd == 0 && me.hand > 0 && best.danger == 0) {
                const Choice walk = evaluate(o, {{a.mx, a.my}, {}, A_NONE}, goal, step, intent, center,
                                             target, hold, hide, chase);
                if (!walk.falls && walk.danger <= 1000) a.act = A_NONE;
            }
            const Action previous = a;
            attack.choose(o, a, true, false);
            if (a.act == A_THROW) {
                const Choice safe_throw = evaluate(o, {{a.mx, a.my}, {a.ax, a.ay}, A_THROW}, goal, step, intent,
                                                   center, target, hold, hide, chase);
                if (safe_throw.falls || safe_throw.score <= Impossible || safe_throw.danger > imax(1000, best.danger)) {
                    const Choice alternate = movement(o, goal, step, intent, center, target, hold, hide, chase, A_THROW);
                    a = previous;
                    if (!alternate.falls && alternate.score > Impossible && alternate.danger <= imax(1000, best.danger)) {
                        a.mx = alternate.move.x;
                        a.my = alternate.move.y;
                        attack.choose(o, a, true, false);
                    }
                    if (a.act != A_THROW) a = previous;
                }
            }
            if (a.act == A_NONE && kick.score >= 26) accept_kick();
        }
        if (target < 0 && !best.falls && best.danger <= 1000) {
            const Action before = a;
            search_shot(o, ghost, a);
            if (a.act == A_THROW) {
                const Choice candidate = evaluate(o, {{a.mx, a.my}, {a.ax, a.ay}, A_THROW}, goal,
                    step, intent, center, target, hold, hide, chase);
                if (candidate.falls || candidate.danger > 1000) a = before;
            }
        }
        attack.choose(o, a, false, true);
        if (can_return && c.rewind_knives && !hold && me.hand == 0 &&
            me.rcd > c.recall_delay && a.skill == SK_NONE && (landing - here).norm() < 4200) {
            int recoverable = 0;
            bool approaching = false;
            for (int i = 0; i < c.knives; ++i) {
                const Knife& knife = o.my_knives()[i];
                const Point p{knife.x, knife.y};
                const i64 soon = c.rewind_dur + c.rewind_safe;
                if (knife.st == KN_BACK || knife.prime > 0) {
                    const i64 reach = c.catch_r + imax(0, soon - knife.prime) * imax(1, c.recall_v - c.run_v);
                    if ((here - p).norm() <= reach && !wall_line(p, here)) approaching = true;
                }
                if (knife.st != KN_GROUND && knife.st != KN_OUT) continue;
                if (!wall_line(p, landing) &&
                    (landing - p).norm() <= imax(c.recall_v, c.rewind_kv) * c.rewind_dur) ++recoverable;
            }
            if (!approaching && recoverable >= 2) return rewind_action(4);
        }

        if (!hold && (o.t % 13 == 0) && o.t > 12 && target >= 0 &&
            previous_move.dot(best.move) < -200000 && (wall_at(here, 180) || near_pit(here, o.t, 500)))
            strafe = -strafe;
        previous_move = {a.mx, a.my};
        return a;
    }
};
}  // namespace

NINJA_MAIN(StrongSolFinal)


