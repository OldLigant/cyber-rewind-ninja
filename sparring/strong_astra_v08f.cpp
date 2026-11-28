#include "ninja.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

using namespace ninja;

struct V {
    double x = 0, y = 0;
    V operator+(V b) const { return {x + b.x, y + b.y}; }
    V operator-(V b) const { return {x - b.x, y - b.y}; }
    V operator*(double k) const { return {x * k, y * k}; }
    V operator/(double k) const { return {x / k, y / k}; }
    double dot(V b) const { return x * b.x + y * b.y; }
    double norm2() const { return dot(*this); }
    double len() const { return std::sqrt(norm2()); }
    V unit() const { double d = len(); return d > 0.001 ? *this / d : V{}; }
};

// Candidate paths share one forecast. Index 1 is the step being decided now.
struct ThreatField {
    static constexpr int horizon = 14;
    static constexpr int rowSize = MAXP * (6 * MAXK + 6);
    struct Segment {
        V a, b;
        double weight, margin, edge;
    };
    struct Fan { int tick; V origin, dir; };
    Segment segments[horizon + 1][rowSize];
    int used[horizon + 1]{};
    Fan fans[MAXP];
    int nfan = 0;
    V lastPos[MAXP]{}, lastVel[MAXP]{};
    int lastSeen[MAXP]{};
    i64 lastWcd[MAXP]{};
    V lastAnchor[MAXP]{};
    V observedAt[MAXP][MAXH]{}, lastReturnV[MAXP][MAXK]{};
    int observedStamp[MAXP][MAXH]{};
    bool seen[MAXP]{};
    bool active = false;

    static V pos(i64 x, i64 y) { return {double(x), double(y)}; }

    bool pastPosition(int k,int tick,V& p) const {
        if(tick<0) return false;
        auto available=[&](int t) { return t>=0 && observedStamp[k][t%MAXH]==t+1; };
        if(available(tick)) { p=observedAt[k][tick%MAXH];return true; }
        int left=tick-1,right=tick+1;
        while(left>=0 && tick-left<=4 && !available(left)) --left;
        while(right-tick<=4 && !available(right)) ++right;
        if(!available(left) || !available(right)) return false;
        p=(observedAt[k][left%MAXH]*(right-tick)+observedAt[k][right%MAXH]*(tick-left))/(right-left);
        return true;
    }

    void record(int tick, V a, V b, double weight, double margin, double edge) {
        if (tick < 1 || tick > horizon || used[tick] == rowSize) return;
        segments[tick][used[tick]++] = {a,b,weight,margin,edge};
        active = true;
    }

    static V rewindPos(const Player& p, int remaining, int duration) {
        // During continuous observation the protocol helper retains the actual route.
        if (p.hn > 1 && p.hx[0] == p.rwx && p.hy[0] == p.rwy) {
            const int index = int((p.hn-1)*remaining);
            const int lo = index/duration, hi = std::min<int>(lo+1,int(p.hn)-1);
            const double f = (index % duration) / double(duration);
            return pos(p.hx[lo],p.hy[lo])*(1-f) + pos(p.hx[hi],p.hy[hi])*f;
        }
        const double f = remaining / double(std::max<i64>(1,p.timer));
        return pos(p.x,p.y)*f + pos(p.rwx,p.rwy)*(1-f);
    }

    void build(const Obs& o) {
        std::fill(used,used+horizon+1,0);
        active = false;
        nfan = 0;
        const Config& c = info().cfg;
        const Map& map = info().M();
        const int delay = int(imin(o.t,c.delay));
        const int steps = horizon+delay;
        const V self = pos(o.me().x,o.me().y);
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat) continue;
            const Player& p = o.p[k];
            const int snapshot=int(o.t)-delay;
            if(p.vis) {
                observedAt[k][snapshot%MAXH]=pos(p.x,p.y);
                observedStamp[k][snapshot%MAXH]=snapshot+1;
            }
            if (p.vis || !seen[k]) {
                lastPos[k] = p.vis ? pos(p.x,p.y) : pos(info().spx[k],info().spy[k]);
                lastVel[k] = p.vis ? pos(p.vx,p.vy) : V{};
                lastSeen[k] = int(o.t);
                lastWcd[k] = p.vis ? p.wcd : c.rewind_start;
                lastAnchor[k] = p.vis ? pos(p.rwx,p.rwy) : lastPos[k];
                seen[k] = true;
            }
            bool hasKnife = false;
            for (int i = 0; i < c.knives; ++i)
                hasKnife |= o.kn[k][i].st == KN_OUT || o.kn[k][i].st == KN_BACK ||
                            o.kn[k][i].st == KN_GROUND;
            if (!p.alive && !hasKnife) continue;
            // Project each owner once. The owner moves before a returning knife steers.
            V owner[MAX_DELAY+horizon+1];
            V v = lastVel[k];
            const int unseen = int(o.t)-lastSeen[k];
            V start = lastPos[k];
            if (!p.vis) {
                start = start + v*std::min(unseen,3);
                if (unseen > 3) v = {};
            }
            owner[0] = start;
            for (int s = 1; s <= steps; ++s) {
                if (!p.alive) { owner[s] = owner[s-1]; continue; }
                const i64 rem = p.timer-s+1;
                if (p.vis && p.st == S_REWIND) {
                    owner[s] = rem > 0 ? rewindPos(p,int(rem-1),int(c.rewind_dur))
                                       : pos(p.rwx,p.rwy);
                    const int elapsed=int(c.rewind_dur-p.timer);
                    const int sample=snapshot-elapsed-int(rdiv((elapsed+s)*c.rewind_back,c.rewind_dur));
                    if(rem>1) pastPosition(k,sample,owner[s]);
                    continue;
                }
                if (p.vis && p.st == S_DASH) {
                    const bool moving = rem > c.dash_post && rem <= c.dash_post+c.dash_t;
                    v = moving ? pos(p.ax,p.ay)*(double(c.dash_v)/UNIT) : V{};
                } else if (p.vis && p.st == S_STUN && s > 1) {
                    v = rem > 0 ? v*(double(c.kick_keep)/1000.0) : V{};
                } else if ((p.vis && (p.st == S_KICK || p.st == S_KICKED)) || s > delay+6) {
                    v = {};
                }
                i64 x = i64(owner[s-1].x), y = i64(owner[s-1].y);
                i64 vx = std::llround(v.x), vy = std::llround(v.y);
                if (vx || vy) move_body(map,c.body_r,x,y,vx,vy);
                if ((!p.vis || (p.st != S_STUN && p.st != S_DASH)) &&
                    cell_of_point(c,map,x,y,o.t+s-delay) == C_PIT) {
                    owner[s] = owner[s-1];
                    v = {};
                } else {
                    owner[s] = pos(x,y);
                    v = pos(vx,vy);
                }
            }

            if (p.vis && p.alive && p.st == S_KICK && p.timer > delay && p.timer <= steps) {
                fans[nfan++] = {int(p.timer)-delay, owner[p.timer], pos(p.ax,p.ay)/UNIT};
                active = true;
            }
            auto track = [&](Knife d, int release, V aim, V releasePoint, double confidence, int sweepAt,
                             bool fixedOwner=false) {
                V here = pos(d.x,d.y);
                const int last = sweepAt ? std::min(steps,sweepAt+5) : steps;
                for (int s = 1; s <= last; ++s) {
                    if (release > 0 && s <= release) {
                        if (s == release) {
                            here = releasePoint; d.st = KN_OUT; d.left = c.range;
                            d.vx = std::llround(aim.x*UNIT); d.vy = std::llround(aim.y*UNIT);
                        }
                        continue;
                    }
                    if (s == sweepAt) { d.st = KN_BACK; d.prime = 0; }
                    if (d.prime > 0 && --d.prime == 0 && p.alive) d.st = KN_BACK;
                    if (d.st == KN_GROUND) {
                        if (d.prime == 0 && s >= sweepAt) break;
                        // A primed knife hits from its launch point, even if it clips cover
                        // immediately. Keeping a little clearance before launch preserves options.
                        if(!sweepAt && !fixedOwner && d.prime>0 && d.prime<=4)
                            record(s-delay,here,here,0.22/(0.6+d.prime*0.28),180.0,4000.0);
                        continue;
                    }
                    if (!knife_flying(d.st)) break;
                    const V old = here;
                    bool caught = false;
                    if (d.st == KN_OUT) {
                        const i64 step = imin(c.knife_v,d.left);
                        here = here + pos(rdiv(d.vx*step,UNIT),rdiv(d.vy*step,UNIT));
                        d.left -= step;
                    } else {
                        V dest = fixedOwner ? owner[delay] : owner[s];
                        const bool sweeping = sweepAt && s >= sweepAt;
                        if (sweeping) {
                            const int rem = std::max(0,int(c.rewind_dur)-(s-sweepAt+1));
                            const double f = rem/double(c.rewind_dur);
                            if (p.vis && p.hn > 1 && p.hx[0] == p.rwx && p.hy[0] == p.rwy)
                                dest = rewindPos(p,rem,int(c.rewind_dur)) + (owner[sweepAt-1]-owner[0])*f;
                            else if (lastAnchor[k].norm2() > 0)
                                dest = owner[sweepAt-1]*f + lastAnchor[k]*(1-f);
                            const int tick=snapshot+sweepAt-1;
                            pastPosition(k,tick-int(rdiv((s-sweepAt+1)*c.rewind_back,c.rewind_dur)),dest);
                        }
                        const bool fast = sweeping || (p.vis && p.st == S_REWIND && p.timer > s);
                        const double speed = double(fast ? imax(c.rewind_kv,c.recall_v) : c.recall_v);
                        // A returning knife behind cover still publishes its last displacement.
                        if (!p.vis && unseen > 4 && !sweeping && (d.vx || d.vy)) {
                            here = here + pos(d.vx,d.vy);
                        } else {
                            const V toward = dest-here;
                            const double distance = toward.len();
                            caught = distance <= speed+c.catch_r;
                            here = distance <= speed ? dest : here+toward*(speed/distance);
                        }
                    }
                    i64 hx,hy;
                    const bool wall = seg_wall(map,i64(old.x),i64(old.y),std::llround(here.x),std::llround(here.y),hx,hy);
                    if (wall) here = pos(hx,hy);
                    const double margin = d.st == KN_BACK ? 315.0 : release > 0 ? 325.0 : 135.0;
                    const double edge = d.st == KN_BACK ? 9000.0 : release > 0 ? 12000.0 : 4800.0;
                    if (!sweepAt || s >= sweepAt) record(s-delay,old,here,confidence,margin,edge);
                    if (wall || (d.st == KN_OUT && d.left == 0)) {
                        d.st = KN_GROUND;
                        if (!d.prime && s >= sweepAt) break;
                    }
                    if (caught && !wall) break;
                }
            };
            for (int i = 0; i < c.knives; ++i) {
                const Knife& d = o.kn[k][i];
                if (knife_flying(d.st) || d.prime)
                    track(d,0,{},{}, (!p.vis && d.st == KN_BACK) ? 0.70 : 1.0, 0);
                // A close kick can reverse the carrier's motion before their recall launches.
                if(p.vis && (d.prime || d.st==KN_BACK) && (owner[delay]-self).norm2()<3500.*3500. &&
                   p.st!=S_REWIND && (owner[std::min(steps,delay+4)]-owner[delay]).norm2()>120.*120.)
                    track(d,0,{},{},0.55,0,true);
                const V nowV=pos(d.vx,d.vy), prevV=lastReturnV[k][i];
                lastReturnV[k][i]=d.st==KN_BACK ? nowV : V{};
                if(d.st==KN_BACK && (!p.vis || p.st==S_REWIND) && prevV.norm2()>1 && nowV.norm2()>1) {
                    // Enemy position can disappear while its knife still publishes velocity.
                    // Preserve the measured turn for a few ticks along a second trajectory.
                    double turn=std::clamp(std::atan2(prevV.x*nowV.y-prevV.y*nowV.x,prevV.dot(nowV)),-0.24,0.24);
                    if(std::abs(turn)>0.008) {
                        V at=pos(d.x,d.y), heading=nowV;
                        for(int s=1;s<=std::min(steps,delay+5);++s) {
                            const double cs=std::cos(turn),sn=std::sin(turn);
                            heading={heading.x*cs-heading.y*sn,heading.x*sn+heading.y*cs};
                            V next=at+heading; i64 hx,hy;
                            const bool wall=seg_wall(map,i64(at.x),i64(at.y),i64(next.x),i64(next.y),hx,hy);
                            if(wall) next=pos(hx,hy);
                            record(s-delay,at,next,0.84,330.,11500.);
                            if(wall) break;
                            at=next;turn*=0.81;
                        }
                    }
                }
                // The opponent can choose the release tick. A knife near us may still be
                // on the ground now even though a return two ticks earlier would have passed.
                const i64 knownWcd = std::max<i64>(0,lastWcd[k]-unseen);
                if (p.alive && (p.vis || unseen <= 8) && p.st != S_REWIND &&
                    knownWcd <= delay+3 && d.st != KN_HAND && d.st != KN_GONE) {
                    const double distance = (pos(d.x,d.y)-self).len();
                    if (distance > 7600.0) continue;
                    // A committed dash can reach a blade that is currently several metres away.
                    const double near = std::clamp((5800.0-distance)/4200.0,0.0,1.0);
                    double confidence = 0.23+0.32*near;
                    if (!p.vis) confidence *= 0.63;
                    for (int s = int(knownWcd)+1; s <= delay+4; ++s)
                        track(d,0,{},{},confidence*(s > delay+1 ? 0.76 : 1.0),s);
                }
            }
            if (!p.vis || !p.alive || p.hand <= 0) continue;
            if (p.st == S_THROW) {
                const int rel = int(p.timer);
                if (rel < 1 || rel > steps) continue;
                const V aim = pos(p.ax,p.ay)/UNIT;
                track(Knife{},rel,aim,owner[rel],0.96,0);
                // Aim locks at windup, but the release point can shift sideways each tick.
                // Trace both legal strafes, including wall contact at potential origins.
                const V perp{-aim.y,aim.x};
                const double run = c.run_v*(p.amp > 0 ? c.amp_speed/100.0 : 1.0);
                for (int sign : {-1,1}) {
                    const V desired = perp*(sign*run*c.throw_move/100.0);
                    i64 x=p.x, y=p.y, vx=p.vx, vy=p.vy;
                    for (int h=0; h<rel; ++h) {
                        i64 dx=std::llround(desired.x)-vx, dy=std::llround(desired.y)-vy;
                        cap_len(dx,dy,c.acc); vx+=dx; vy+=dy;
                        move_body(map,c.body_r,x,y,vx,vy);
                    }
                    const V releasePoint=pos(x,y);
                    if ((releasePoint-owner[rel]).norm2() >= 70.0*70.0)
                        track(Knife{},rel,aim,releasePoint,0.58,0);
                }
                if ((owner[rel]-owner[0]).norm2() >= 140.0*140.0)
                    track(Knife{},rel,aim,owner[0],0.68,0);
            } else if (p.st == S_FREE && p.safe <= delay && p.tcd <= delay &&
                       (owner[0]-self).norm2() < 7900.0*7900.0) {
                // One weak counterfactual keeps an approach from running straight at an unseen release.
                const V lead = self + pos(o.me().vx,o.me().vy) * 2.4;
                const V dir = (lead-owner[0]).unit();
                const int rel = int(std::max(p.safe,p.tcd)+c.throw_pre);
                if (rel <= steps) track(Knife{},rel,dir,owner[rel],0.047,0);
            }
        }
    }

    double danger(const V* path, int count, const Obs& o) const {
        if (!active) return 0;
        const Config& c = info().cfg;
        const Player& me = o.me();
        const double radius = double(c.knife_r+c.body_r);
        const int protectedSteps = int(imax(me.safe,me.amp-(c.amp_dur-c.amp_safe)));
        double worst = 0;
        for (int h = std::max(1,protectedSteps+1); h <= std::min(count,horizon); ++h) {
            const double discount = 1.0/(1+0.19*(h-1));
            for (int j = 0; j < used[h]; ++j) {
                const Segment& ray = segments[h][j];
                const V a = ray.a-path[h-1], b = ray.b-path[h];
                const double bound = radius+ray.margin;
                if ((a.x > bound && b.x > bound) || (a.x < -bound && b.x < -bound) ||
                    (a.y > bound && b.y > bound) || (a.y < -bound && b.y < -bound)) continue;
                const V v = b-a;
                const double u = std::clamp(-a.dot(v)/std::max(0.001,v.norm2()),0.0,1.0);
                const double d2 = (a+v*u).norm2();
                if (d2 >= bound*bound) continue;
                const double dist = std::sqrt(d2);
                const double weight = ray.weight*discount*discount;
                const double score = dist <= radius ?
                    weight*(34000.0+5000.0*(1.0-dist/radius)) :
                    weight*ray.edge*(bound-dist)/ray.margin;
                worst = std::max(worst,score);
            }
        }
        for (int j = 0; j < nfan; ++j) {
            const Fan& f = fans[j];
            if (f.tick <= protectedSteps || f.tick > count ||
                (me.st == S_STUN && f.tick <= me.timer+1)) continue;
            const V dv = path[f.tick]-f.origin;
            const double d = dv.len();
            if (d > c.kick_reach || (d > c.body_r && dv.dot(f.dir)*UNIT < d*c.kick_cos)) continue;
            if (!wall_between(info().M(),i64(f.origin.x),i64(f.origin.y),i64(path[f.tick].x),i64(path[f.tick].y)))
                worst = std::max(worst,2300.0/(1+f.tick*0.15));
        }
        return worst;
    }
};

struct Combat {
    static constexpr int H = 24;
    static constexpr int modes = 4;
    struct Track {
        Player last;
        int time = -1000, shots = 0;
        V mean{}, prev{};
        double curve = 0, dodge = 0, keep = 0;
        V shot_axis{}, shot_source{};
        double lead[2] = {.36, .53};
        int shot_kind = 0;
        int shot_time = -1000;
        double shot_side = 0;
    } tr[MAXP];
    struct Forecast {
        V p[modes][H + 1]{};
        double w[modes]{}, confidence = 0;
        int safe = 0, stun = 0, kick_guard = 0;
        bool valid = false;
    };
    static V pos(const Player& p) { return {double(p.x), double(p.y)}; }
    static V vel(const Player& p) { return {double(p.vx), double(p.vy)}; }
    static V xy(i64 x, i64 y) { return {double(x), double(y)}; }
    static V side(V p) { return {-p.y, p.x}; }
    static double limit(double z, double low, double high) {
        return std::max(low, std::min(high, z));
    }
    static double dist_seg(V a, V b) {
        V d = b - a;
        return (a + d * limit(-a.dot(d) / std::max(1., d.norm2()), 0., 1.)).len();
    }
    static bool blocked(V a, V b) {
        return wall_between(info().M(), std::lround(a.x), std::lround(a.y),
                            std::lround(b.x), std::lround(b.y));
    }
    static bool pit(V p, i64 t) {
        return cell_of_point(info().cfg, info().M(), std::lround(p.x), std::lround(p.y), t) == C_PIT;
    }
    static V cap(V v, double maxlen) {
        double len = v.len();
        return len > maxlen && len > 0 ? v * (maxlen / len) : v;
    }
    // Short body forecasts share the engine's wall projection and preserve dash / stun inertia.
    static V advance(V at, V& speed) {
        i64 x = std::lround(at.x), y = std::lround(at.y);
        i64 vx = std::lround(speed.x), vy = std::lround(speed.y);
        move_body(info().M(), info().cfg.body_r, x, y, vx, vy);
        speed = xy(vx, vy);
        return xy(x, y);
    }
    void update(const Obs& o) {
        const auto& cf = info().cfg;
        const int ts = int(std::max<i64>(0, o.t - cf.delay));
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || !o.p[k].vis) continue;
            const Player& p = o.p[k];
            Track& e = tr[k];
            if (e.time == ts) continue;
            V v = vel(p);
            if (e.time == ts - 1) {
                if (p.st == S_FREE && e.last.st == S_FREE && e.prev.len() > cf.run_v * .55 && v.len() > cf.run_v * .55) {
                    double theta = std::atan2(side(e.prev).dot(v), e.prev.dot(v));
                    e.curve = std::abs(theta) < .30 ? .66 * e.curve + .34 * theta : 0;
                } else e.curve *= .7;
                if (p.st == S_FREE && v.len() > cf.run_v * .3)
                    e.mean = e.mean * .56 + v * .44;
            } else { e.curve = 0; e.mean = v; }
            if (o.me().st == S_THROW && o.me().timer == cf.throw_pre - 1) {
                V axis = xy(o.me().ax, o.me().ay).unit();
                V delta = pos(p) - pos(o.me());
                if (delta.dot(axis) > 0 && std::abs(delta.dot(side(axis))) < cf.run_v * 12) {
                    ++e.shots;
                    e.shot_time = int(o.t) - 1;
                    e.shot_axis = axis;
                    e.shot_side = v.dot(side(axis)) / cf.run_v;
                    e.shot_source = pos(p);
                    e.shot_kind = p.st == S_THROW || p.st == S_THROWN;
                }
            }
            if (ts == e.shot_time + cf.throw_pre + 3 && p.st != S_REWIND) {
                double s = limit(v.dot(side(e.shot_axis)) / cf.run_v, -1., 1.);
                e.dodge = .56 * e.dodge + .44 * s;
                if (std::abs(e.shot_side) > .32) {
                    e.keep = .55 * e.keep + .45 * (e.shot_side > 0 ? s : -s);
                    // Long straight-line extrapolation misses runners who change
                    // sides when they see the windup. Learn their actual lead.
                    const double span = cf.throw_pre + 2 + cf.delay;
                    double observed = (pos(p)-e.shot_source).dot(side(e.shot_axis)) /
                                      (span * e.shot_side * cf.run_v);
                    double& lead = e.lead[e.shot_kind];
                    lead = .58 * lead + .42 * limit(observed, -.40, 1.25);
                }
            }
            e.time = ts; e.last = p; e.prev = v;
        }
    }
    Forecast forecast(const Obs& o, int id, V me) const {
        Forecast f;
        const auto& cf = info().cfg;
        const Track& e = tr[id];
        int age = int(o.t) - e.time;
        if (age > cf.delay + 7 || !o.p[id].alive) return f;
        const auto& p = e.last;
        double speed = cf.run_v * (p.amp > age ? cf.amp_speed / 100. : 1.);
        int inv = int(std::max(p.safe, p.amp - (cf.amp_dur - cf.amp_safe)));
        if (p.st == S_REWIND) inv = int(p.timer + cf.rewind_safe);
        f.safe = std::max(0, inv - age);
        f.stun = p.st == S_STUN ? std::max(0, int(p.timer) - age) : 0;
        f.kick_guard = f.stun > 0 ? f.stun + 1 : 0;
        if (p.st == S_FREE) f.kick_guard = std::max(0, int(p.timer) - age);
        f.confidence = o.p[id].vis ? 1. : .78 / (1. + .13 * (age - cf.delay));
        f.valid = true;
        V initial = vel(p), base = initial;
        bool throwing = p.st == S_THROW || p.st == S_THROWN;
        if (p.st == S_STUN) base = (pos(p) - me).unit() * (.25 * speed);
        else if (p.st != S_FREE && !throwing) base = e.mean;
        V radial = (pos(p) - me).unit(), lateral = side(radial);
        double lat = lateral.dot(base) / speed;
        double bias = std::abs(lat) > .35 ? (lat > 0 ? 1. : -1.) : (e.dodge >= 0 ? 1. : -1.);
        if (e.keep < -.24 && std::abs(lat) > .35) bias = -bias;
        if (std::abs(e.dodge) > .64) bias = e.dodge > 0 ? 1. : -1.;
        f.w[0] = .48; f.w[1] = .20; f.w[2] = .08; f.w[3] = .24;
        if (e.shots > 1 && (std::abs(e.dodge) > .42 || e.keep < -.24)) {
            f.w[0] = .45; f.w[1] = .13; f.w[2] = .22; f.w[3] = .20;
        }
        const double turn = limit(e.curve, -.15, .15);
        const double cs = std::cos(turn), sn = std::sin(turn);
        for (int m = 0; m < modes; ++m) {
            V at = pos(p), v = initial, wish = base;
            int stun = p.st == S_STUN ? int(p.timer) : 0;
            for (int s = 0; s <= H + age; ++s) {
                if (s >= age) f.p[m][s - age] = at;
                if (s == H + age) break;
                int rem = int(p.timer) - s;
                if (p.st == S_REWIND && rem > 0) {
                    at = at + (xy(p.rwx, p.rwy) - at) / rem;
                    v = {};
                    continue;
                }
                if (stun > 0) {
                    V old = v;
                    at = advance(at, v);
                    if ((old - v).len() >= cf.daze_v) { v = {}; stun = int(cf.wall_daze) + 1; }
                    v = v * (cf.kick_keep / 1000.);
                    --stun; continue;
                }
                if (p.st == S_DASH && rem > 0) {
                    v = rem > cf.dash_post && rem <= cf.dash_post + cf.dash_t
                        ? xy(p.ax, p.ay) * (cf.dash_v / 1000.) : V{};
                    at = advance(at, v);
                    if (rem == cf.dash_post + 1) v = v * (speed / cf.dash_v);
                    continue;
                }
                if (m == 0 && s >= age) {
                    double lead = e.lead[throwing ? 1 : 0];
                    // Apply the learned lead to lateral travel only. An enemy
                    // rushing us still closes at full speed along the radius.
                    wish = radial * base.dot(radial) + lateral * (base.dot(lateral) * lead);
                }
                if (m == 1 && s < age + 14) wish = wish * cs + side(wish) * sn;
                if (m == 2 && s >= age + cf.delay) wish = lateral * (bias * speed);
                if (m == 3) wish = base * (s < age ? .52 : 0.);
                double pct = 1.;
                if ((p.st == S_KICK || p.st == S_KICKED) && rem > 0) pct = 0;
                if ((p.st == S_THROW || p.st == S_THROWN) && rem > 0) pct = cf.throw_move / 100.;
                if (p.st == S_THROW && rem <= 0 && rem > -cf.throw_post) pct = cf.throw_move / 100.;
                V intended = cap(wish, speed * pct);
                v = v + cap(intended - v, cf.acc * (speed / cf.run_v));
                V next = advance(at, v);
                if (pit(next, o.t + s - age)) {
                    V vx{v.x, 0}, vy{0, v.y};
                    V xonly = at + vx, yonly = at + vy;
                    if (std::abs(v.x) > 1 && !pit(xonly, o.t + s - age)) { next = xonly; v = vx; }
                    else if (std::abs(v.y) > 1 && !pit(yonly, o.t + s - age)) { next = yonly; v = vy; }
                    else { next = at; v = {}; }
                }
                at = next;
            }
        }
        return f;
    }
    struct Aim { V dir{}; double value = 0; };
    Aim aim(const Forecast& f, V origin, const Obs& o) const {
        const auto& cf = info().cfg;
        const double hit = cf.body_r + cf.knife_r;
        const int pre = int(cf.throw_pre), end = std::min(H, pre + int((cf.range + cf.knife_v - 1) / cf.knife_v));
        V aims[modes + 2]{};
        for (int m = 0; m < modes; ++m) {
            for (int h = pre + 1; h <= end; ++h) {
                V d = f.p[m][h] - origin;
                if (d.len() <= (h - pre) * cf.knife_v + .18 * hit || h == end) {
                    aims[m] = d.unit(); break;
                }
            }
            aims[modes] = aims[modes] + aims[m] * f.w[m];
        }
        aims[modes] = aims[modes].unit();
        aims[modes + 1] = (aims[0] + aims[3]).unit();
        Aim best;
        for (V dir : aims) {
            if (dir.norm2() < .5) continue;
            V far = origin + dir * double(cf.range);
            i64 wx, wy;
            double reach = cf.range;
            if (seg_wall(info().M(), i64(origin.x), i64(origin.y), i64(far.x), i64(far.y), wx, wy))
                reach = (xy(wx, wy) - origin).len();
            double sum = 0;
            for (int m = 0; m < modes; ++m) {
                double top = 0;
                for (int h = pre + 1; h <= end; ++h) {
                    double begin = (h - pre - 1) * cf.knife_v;
                    if (begin >= reach) break;
                    if (h <= f.safe) continue;
                    V a = origin + dir * begin - f.p[m][h - 1];
                    V b = origin + dir * std::min(reach, begin + cf.knife_v) - f.p[m][h];
                    double miss = dist_seg(a, b);
                    double contact = limit((1.42 * hit - miss) / (1.12 * hit), 0., 1.);
                    if (h <= f.stun) contact *= 1.34;
                    top = std::max(top, contact / (1. + .036 * (h - pre)));
                }
                sum += f.w[m] * top;
            }
            if (sum > best.value) best = {dir, sum};
        }
        best.value *= f.confidence;
        (void)o;
        return best;
    }
    static V rewind_point(const Player& p, int step) {
        auto dur = info().cfg.rewind_dur;
        if (p.hn <= 1 || step >= dur) return xy(p.rwx, p.rwy);
        int num = int((p.hn - 1) * (dur - step));
        int j = int(num / dur);
        V a = xy(p.hx[j], p.hy[j]);
        if (num % dur == 0) return a;
        return a + (xy(p.hx[j + 1], p.hy[j + 1]) - a) * (double(num % dur) / dur);
    }
    struct Return { double hit = 0, quick = 0; bool catchable = false; };
    Return returning(const Obs& o, const Forecast* fs, const Knife& knife, bool rewind, V move) const {
        const auto& cf = info().cfg;
        const auto& me = o.me();
        V q = xy(knife.x, knife.y), me0 = pos(me);
        int start = rewind ? 0 : int(cf.recall_delay);
        if (start > 0 && knife.st == KN_OUT) {
            V q1 = q + xy(knife.vx, knife.vy) * (std::min<i64>(knife.left, cf.knife_v * start) / 1000.);
            i64 wx, wy;
            q = seg_wall(info().M(), i64(q.x), i64(q.y), i64(q1.x), i64(q1.y), wx, wy) ? xy(wx, wy) : q1;
        }
        double top[MAXP][modes]{}, quick[MAXP][modes]{};
        Return out;
        for (int h = start + 1; h <= H; ++h) {
            V owner = rewind ? rewind_point(me, h) : me0 + move * std::min(6, h);
            double speed = rewind && h < cf.rewind_dur ? std::max(cf.rewind_kv, cf.recall_v) : cf.recall_v;
            V next = q + cap(owner - q, speed);
            i64 wx, wy;
            bool wall = seg_wall(info().M(), i64(q.x), i64(q.y), i64(next.x), i64(next.y), wx, wy);
            if (wall) next = xy(wx, wy);
            for (int k = 0; k < o.n; ++k) {
                const Forecast& f = fs[k];
                if (!f.valid || h <= f.safe) continue;
                for (int m = 0; m < modes; ++m) {
                    double d = dist_seg(q - f.p[m][h - 1], next - f.p[m][h]);
                    double hit = limit((1.40 - d / (cf.body_r + cf.knife_r)) / 1.08, 0., 1.);
                    if (h <= f.stun) hit *= 1.25;
                    top[k][m] = std::max(top[k][m], hit / (1. + .036 * (h - 1)));
                    if (rewind && h <= 5) {
                        double uncertainty = cf.run_v * (.50 + .34 * h);
                        double p = limit(.5 + (cf.body_r + cf.knife_r - d) / (2 * uncertainty), 0., 1.);
                        quick[k][m] = std::max(quick[k][m], p / (1. + .072 * (h - 1)));
                    }
                }
            }
            if (wall) break;
            if ((owner - next).len() <= cf.catch_r) { out.catchable = true; break; }
            q = next;
        }
        for (int k = 0; k < o.n; ++k)
            for (int m = 0; m < modes; ++m) {
                out.hit += top[k][m] * fs[k].w[m] * fs[k].confidence;
                out.quick += quick[k][m] * fs[k].w[m] * fs[k].confidence;
            }
        return out;
    }
    Action choose(const Obs& o, Action motion) const {
        const Config& cf = info().cfg;
        const Player& me = o.me();
        if (motion.skill == SK_REWIND || me.st == S_REWIND) return motion;
        const bool free = me.st == S_FREE;
        bool kickable = !me.safe && (free || (me.st == S_DASH && cf.dash_kick &&
                       me.timer > cf.dash_post && me.timer <= cf.dash_post + cf.dash_t));
        bool throwable = free && !me.safe && me.hand && !me.tcd;
        bool can_recall = free && !me.rcd && me.hand < cf.knives;
        bool can_rewind = !me.wcd && me.hand < cf.knives && cf.rewind_knives;
        if (!kickable && !throwable && !can_rewind && !can_recall) return motion;
        V here = pos(me);
        V movement = cap(xy(motion.mx, motion.my), 1000.) * (cf.run_v / 1000.);
        V origin = here + movement * (cf.throw_pre * cf.throw_move / 100. * .78) + vel(me) * .22;
        if (blocked(here, origin)) origin = here;
        Forecast fs[MAXP];
        double nearest = 1.e9;
        Aim shot, kick;
        for (int k = 0; k < o.n; ++k) {
            if (k == o.seat || !o.p[k].alive || int(o.t) - tr[k].time > cf.delay + 7) continue;
            double distance = (pos(tr[k].last) - here).len();
            if (distance > cf.range + cf.run_v * 10 && !can_rewind) continue;
            if (!throwable && !can_rewind && !can_recall && distance > cf.kick_reach + cf.dash_v * 4) continue;
            fs[k] = forecast(o, k, here);
            auto& f = fs[k];
            if (!f.valid) continue;
            nearest = std::min(nearest, distance);
            if (throwable && distance <= cf.range + cf.run_v * 6) {
                Aim possible = aim(f, origin, o);
                if (tr[k].last.st == S_THROW && distance < .57 * cf.range) possible.value *= 1.07;
                if (possible.value > shot.value) shot = possible;
            }
            if (!kickable || f.safe >= cf.kick_pre || f.kick_guard >= cf.kick_pre) continue;
            V kickpos = here, stop = vel(me);
            for (int h=0; h<cf.kick_pre; ++h) {
                stop = cap(stop, std::max(0., stop.len() - cf.acc * (me.amp ? cf.amp_speed / 100. : 1.)));
                kickpos = advance(kickpos, stop);
            }
            V direction{};
            double probability = 0;
            for (int m = 0; m < modes; ++m) {
                V d = f.p[m][std::min(H, int(cf.kick_pre))] - kickpos;
                double weight = f.w[m] * limit((cf.kick_reach + cf.run_v * .23 - d.len()) / (cf.run_v * .75), 0., 1.);
                if (weight > 0 && !blocked(kickpos, kickpos + d)) {
                    probability += weight;
                    direction = direction + d.unit() * weight;
                }
            }
            double value = probability * f.confidence;
            if (value > kick.value) kick = {direction.unit(), value};
        }
        if (kick.value > .56) {
            motion.act = A_KICK; motion.ax = std::lround(1000 * kick.dir.x); motion.ay = std::lround(1000 * kick.dir.y);
        } else if (shot.value > (me.hand == 1 && me.wcd > 20 && me.rcd > 8 ? .40 : .25)) {
            motion.act = A_THROW; motion.ax = std::lround(1000 * shot.dir.x); motion.ay = std::lround(1000 * shot.dir.y);
        }
        double recall_best = -1, sweep = 0, quick = 0;
        int slot = -1, recovered = 0, inbound = 0;
        for (int i = 0; i < cf.knives; ++i) {
            const Knife& q = o.kn[o.seat][i];
            // An already returning knife also accelerates immediately during
            // rewind. Its normal trajectory can cross a much later position.
            if (q.st != KN_OUT && q.st != KN_GROUND && q.st != KN_BACK) continue;
            if (q.st == KN_BACK || q.prime) ++inbound;
            if (can_recall && q.st != KN_BACK && !q.prime) {
                Return r = returning(o, fs, q, false, movement);
                double value = r.hit + (r.catchable ? .30 : 0) - .000007 * (here - xy(q.x,q.y)).len();
                double threshold = me.hand <= 1 ? .01 : .13;
                if (value > threshold && value > recall_best) { recall_best = value; slot = i; }
            }
            if (can_rewind) {
                Return r = returning(o, fs, q, true, {});
                sweep = std::max(sweep, r.hit) + .10 * std::min(sweep, r.hit);
                quick = std::max(quick, r.quick) + .14 * std::min(quick, r.quick);
                recovered += r.catchable;
            }
        }
        if (slot >= 0 && motion.skill == SK_NONE) { motion.skill = SK_RECALL; motion.arg = slot; }
        if (can_rewind && !pit(xy(me.rwx, me.rwy), o.t + cf.rewind_dur) &&
            (quick > (me.st == S_STUN ? .38 : .48) || sweep > .85 ||
             (me.hand == 0 && !inbound && recovered >= 2 && me.rcd > cf.recall_delay * 2 &&
              nearest > cf.kick_reach * 2.5 && kick.value < .5))) {
            motion.skill = SK_REWIND; motion.arg = 0; motion.act = A_NONE;
        }
        return motion;
    }
};

struct TrapPlanner {
    Action refine(const Obs& o, const Combat& combat, Action candidate) const {
        const auto& me=o.me();
        const auto& cf=info().cfg;
        if (candidate.act!=A_THROW || candidate.skill==SK_REWIND || me.st!=S_FREE ||
            !cf.rewind_knives || me.wcd>cf.throw_pre+8 || me.hn<2) return candidate;
        const int pre=int(cf.throw_pre);
        if (pre<1 || pre+12>=Combat::H || cf.rewind_dur<3) return candidate;
        const V here=Combat::pos(me), original=Combat::xy(candidate.ax,candidate.ay).unit();
        if (original.norm2()<.5) return candidate;
        int id=-1; double nearest=cf.kick_reach+cf.dash_v*3.5;
        for (int k=0;k<o.n;++k) {
            const auto& p=o.p[k];
            if (k==o.seat || !p.alive || !p.vis || p.st==S_REWIND) continue;
            const V delta=Combat::pos(p)-here;
            const double distance=delta.len();
            if (distance<nearest && delta.dot(original)>.78*distance) {
                nearest=distance; id=k;
            }
        }
        if (id<0 || o.p[id].st==S_STUN) return candidate;
        const auto f=combat.forecast(o,id,here);
        if (!f.valid || f.safe>pre+4) return candidate;

        // Follow the selected movement during the windup. A future rewind reads
        // this projected trail for the near end and the actual history behind it.
        V future[Combat::H+1]{};
        future[0]=here;
        V v=Combat::vel(me);
        const V input=Combat::cap(Combat::xy(candidate.mx,candidate.my),UNIT)/UNIT;
        const int horizon=pre+10;
        for (int h=1;h<=horizon;++h) {
            double boost=me.amp>=h ? cf.amp_speed/100. : 1.;
            double speed=cf.run_v*boost*(h<=pre+cf.throw_post ? cf.throw_move/100. : 1.);
            v=v+Combat::cap(input*speed-v,cf.acc*boost);
            future[h]=Combat::advance(future[h-1],v);
        }
        auto owner=[&](int start,int step) {
            // start is the number of completed ticks before the rewind input.
            int history=int(me.hn)-1;
            double depth=std::min<double>(cf.rewind_back,history+start);
            double offset=start-depth*step/cf.rewind_dur;
            int a=int(std::floor(offset)), b=int(std::ceil(offset));
            auto point=[&](int i) {
                if (i>=0) return future[i];
                int j=std::max(0,history+i);
                return Combat::xy(me.hx[j],me.hy[j]);
            };
            return point(a)+(point(b)-point(a))*(offset-a);
        };
        const auto& map=info().M();
        const double radius=cf.knife_r+cf.body_r;
        auto contact=[&](V a,V b,V oldTarget,V target) {
            double d=Combat::dist_seg(a-oldTarget,b-target);
            return Combat::limit((1.34*radius-d)/(.81*radius),0.,1.);
        };
        struct Value { double direct=0, both=0, sweep=0; };
        auto rate=[&](V dir) {
            Value value;
            const V release=future[pre], far=release+dir*double(cf.range);
            i64 wx,wy;
            double range=cf.range;
            if (seg_wall(map,std::lround(release.x),std::lround(release.y),
                         std::lround(far.x),std::lround(far.y),wx,wy))
                range=(Combat::xy(wx,wy)-release).len();
            V knife[Combat::H+1]{};
            double direct[Combat::H+1][Combat::modes]{};
            knife[pre]=release;
            for (int h=pre+1;h<=horizon;++h) {
                const double traveled=(h-pre-1)*cf.knife_v;
                knife[h]=release+dir*std::min(range,traveled+cf.knife_v);
                for (int m=0;m<Combat::modes;++m) {
                    direct[h][m]=direct[h-1][m];
                    if (traveled>=range || h<=f.safe) continue;
                    double hit=contact(knife[h-1],knife[h],f.p[m][h-1],f.p[m][h]);
                    direct[h][m]=std::max(direct[h][m],hit);
                }
            }
            for (int m=0;m<Combat::modes;++m) value.direct+=f.w[m]*direct[horizon][m];
            value.both=value.direct;
            for (int flight : {3,5,7,9}) {
                int start=pre+flight;
                if (me.wcd>start) continue;
                double back[Combat::modes]{};
                V q=knife[start];
                for (int j=1;j<=3;++j) {
                    int h=start+j;
                    V p=owner(start,j);
                    V dest=q+Combat::cap(p-q,double(std::max(cf.recall_v,cf.rewind_kv)));
                    bool wall=seg_wall(map,std::lround(q.x),std::lround(q.y),
                                       std::lround(dest.x),std::lround(dest.y),wx,wy);
                    if (wall) dest=Combat::xy(wx,wy);
                    if (h>f.safe) for (int m=0;m<Combat::modes;++m) {
                        double hit=contact(q,dest,f.p[m][h-1],f.p[m][h]);
                        back[m]=std::max(back[m],hit*(1.04-.055*j));
                    }
                    q=dest;
                    if (wall || (q-p).len()<=cf.catch_r) break;
                }
                double both=0,sweep=0;
                for (int m=0;m<Combat::modes;++m) {
                    both+=f.w[m]*std::max(direct[start][m],.90*back[m]);
                    sweep+=f.w[m]*back[m];
                }
                if (both>value.both) { value.both=both; value.sweep=sweep; }
            }
            return value;
        };
        Value baseline=rate(original);
        if (baseline.direct>=.78) return candidate;
        int encounter=std::min(horizon,pre+int(std::max(2.,std::ceil(nearest/cf.knife_v))));
        V middle{};
        for (int m=0;m<Combat::modes;++m) middle=middle+f.p[m][encounter]*f.w[m];
        V cross=Combat::side((middle-future[pre]).unit());
        double best=baseline.both+.045;
        for (double offset : {-1.7,-1.1,1.1,1.7}) {
            V dir=(middle+cross*(offset*radius)-future[pre]).unit();
            Value v2=rate(dir);
            if (v2.sweep<.50 || v2.both<=best || v2.direct+.42<baseline.direct) continue;
            best=v2.both;
            candidate.ax=std::lround(dir.x*UNIT); candidate.ay=std::lround(dir.y*UNIT);
        }
        return candidate;
    }
};

// A lattice of body-clear points. Nodes on grid lines let a 0.8 m body
// find the centre of a 1 m passage. Rebuild only when an obstacle disappears.
struct Navigator {
    int width = 0, height = 0, goal = -1, lastPlan = -100;
    std::vector<unsigned char> valid, edges;
    std::vector<int> cost;
    std::vector<int> opened;
    const int dx[8] = {1,0,-1,0,1,-1,-1,1};
    const int dy[8] = {0,1,0,-1,1,1,-1,-1};
    int id(int x, int y) const { return y * width + x; }
    V node(int i) const { return {double((i % width) * CELL), double((i / width) * CELL)}; }
    bool clear(V p, int margin, i64 t) const {
        const auto& g = info();
        const i64 x = std::llround(p.x), y = std::llround(p.y);
        if (!standable(g,x,y,t) || circle_hits_wall(g.M(),g.cfg.body_r,x,y)) return false;
        if (margin == 0) return true;
        return standable(g,x-margin,y-margin,t) && standable(g,x+margin,y-margin,t) &&
               standable(g,x-margin,y+margin,t) && standable(g,x+margin,y+margin,t);
    }
    void sync(const Obs& o) {
        bool changed = !width;
        if (opened.empty()) opened.resize(o.nobj,0);
        for (int j=0;j<o.nobj;++j) {
            int broken = o.whp[j]==0;
            if (broken != opened[j]) { changed=true; opened[j]=broken; }
        }
        if (!changed) return;
        const auto& m=info().M();
        width=m.nx+1; height=m.ny+1;
        valid.assign(width*height,0); edges.assign(width*height,0);
        for (int y=1;y<height-1;++y) for (int x=1;x<width-1;++x) {
            const int i=id(x,y); valid[i]=clear(node(i),55,o.t);
        }
        for (int y=1;y<height-1;++y) for (int x=1;x<width-1;++x) {
            int i=id(x,y);
            if (!valid[i]) continue;
            for (int j=0;j<8;++j) {
                const int a=x+dx[j], b=y+dy[j], k=id(a,b);
                if (!valid[k] || k<=i || !clear((node(i)+node(k))*0.5,42,o.t)) continue;
                edges[i] |= 1u<<j;
                int rev=(j<4)?(j+2)%4:4+(j-4+2)%4;
                edges[k] |= 1u<<rev;
            }
        }
        goal=-1; lastPlan=-100; cost.assign(width*height,10000000);
    }
    int nearest(V p, bool reachable=false) const {
        const int cx=int(std::round(p.x/CELL)), cy=int(std::round(p.y/CELL));
        int best=-1; double bd=1e100;
        for (int r : {2,5,12}) {
            for (int y=std::max(1,cy-r);y<=std::min(height-2,cy+r);++y)
            for (int x=std::max(1,cx-r);x<=std::min(width-2,cx+r);++x) {
                const int k=id(x,y);
                if (!valid[k] || (reachable && cost[k]>=10000000)) continue;
                double d=(p-node(k)).norm2();
                if (d<bd) { bd=d; best=k; }
            }
            if (best>=0) break;
        }
        return best;
    }
    bool walkLine(V a, V b, i64 t, int margin=55) const {
        V delta=b-a;
        int count=std::max(1,int(std::ceil(delta.len()/(CELL*0.43))));
        for(int q=1;q<=count;++q) if(!clear(a+delta*(double(q)/count),margin,t)) return false;
        return true;
    }
    void distanceField(int target) {
        using Pair=std::pair<int,int>;
        std::priority_queue<Pair,std::vector<Pair>,std::greater<Pair>> heap;
        cost.assign(width*height,10000000);
        cost[target]=0; heap.emplace(0,target);
        while (!heap.empty()) {
            const auto [d,i]=heap.top(); heap.pop();
            if (cost[i]!=d) continue;
            for(int j=0;j<8;++j) if(edges[i]&(1u<<j)) {
                const int k=i+dx[j]+width*dy[j], nd=d+(j<4?10:14);
                if (cost[k]>nd) { cost[k]=nd; heap.emplace(nd,k); }
            }
        }
    }
    V waypoint(V start, V target, const Obs& o) {
        if (walkLine(start,target,o.t)) return target;
        int dest=nearest(target);
        if (dest<0) return target;
        if (goal<0 || (dest!=goal && (o.t-lastPlan>=7 || (node(dest)-node(goal)).len()>3*CELL))) {
            goal=dest; lastPlan=int(o.t); distanceField(dest);
        }
        int k=nearest(start,true);
        if(k<0 || (node(k)-start).len()>4*CELL) return target;
        V result=node(k);
        for(int it=0;it<10 && cost[k]>0;++it) {
            int next=-1, best=10000001;
            for(int j=0;j<8;++j) if(edges[k]&(1u<<j)) {
                int m=k+dx[j]+width*dy[j], d=cost[m]+(j<4?10:14);
                if (cost[m]<cost[k] && d<best) {next=m;best=d;}
            }
            if(next<0 || !walkLine(start,node(next),o.t,35)) break;
            k=next; result=node(k);
        }
        return result;
    }
};

struct Astra {
    static constexpr int Steps=12;
    Navigator nav;
    Combat combat;
    ThreatField threats;
    TrapPlanner traps;
    V seen[MAXP]{}, drift[MAXP]{}, guess[MAXP]{};
    V body[MAXP][Steps+1]{};
    bool solid[MAXP][Steps+1]{};
    int sight[MAXP]{}, clue[MAXP]{};
    std::vector<int> visited;
    V previousDir{}, firingMove{}, here{}, goal{}, target{}, via{};
    int orbit=1;
    bool armed=false, kickReady=false;
    V unmovedAt{};
    int still=0;
    int victim=-1, aliveEnemy=0;
    bool holding=false, scouting=false;
    void init(const GameInfo& gi) {
        for(int k=0;k<gi.n;++k) {
            seen[k]={double(gi.spx[k]),double(gi.spy[k])};
            sight[k]=clue[k]=0;
        }
        visited.assign((gi.M().nx+1)*(gi.M().ny+1),-1000);
    }
    void observe(const Obs& o) {
        const auto& cf=info().cfg;
        here={double(o.me().x),double(o.me().y)};
        if((here-unmovedAt).len()>440) {unmovedAt=here;still=0;}
        else ++still;
        aliveEnemy=0;
        for(int k=0;k<o.n;++k) {
            if(k==o.seat || !o.p[k].alive) continue;
            ++aliveEnemy;
            const Player& p=o.p[k];
            if(p.vis) {
                V now{double(p.x),double(p.y)};
                if (o.t>2 && sight[k]==o.t-1) drift[k]=now-seen[k];
                else drift[k]={double(p.vx),double(p.vy)};
                if (drift[k].len()>cf.dash_v*1.1) drift[k]={};
                seen[k]=now; sight[k]=clue[k]=int(o.t);
            } else {
                for(int i=0;i<cf.knives;++i) {
                    const Knife& knife=o.kn[k][i];
                    if(knife.st!=KN_OUT || knife.age!=0 || o.t-clue[k]<2) continue;
                    seen[k]={double(knife.x),double(knife.y)};
                    drift[k]={}; clue[k]=int(o.t);
                }
            }
            V v=drift[k];
            if (p.vis && p.st==S_STUN) v=v*0.60;
            int dt=int(std::min<i64>(o.t,cf.delay)+std::min<i64>(6,o.t-clue[k]));
            V ahead=seen[k]+v*dt;
            guess[k]=nav.walkLine(seen[k],ahead,o.t,0)?ahead:seen[k];
        }
        int local=nav.nearest(here);
        if(local>=0) {
            const int a=local%nav.width, b=local/nav.width;
            for(int y=std::max(0,b-3);y<=std::min(nav.height-1,b+3);++y)
            for(int x=std::max(0,a-3);x<=std::min(nav.width-1,a+3);++x)
                visited[nav.id(x,y)]=int(o.t);
        }
    }
    void selectGoal(const Obs& o) {
        const auto& gi=info(); const auto& cf=gi.cfg;
        V centre{gi.M().width()*0.5,gi.M().height()*0.5};
        int prevVictim=victim; double best=1e100; victim=-1;
        for(int k=0;k<o.n;++k) if(k!=o.seat && o.p[k].alive) {
            const auto& p=o.p[k];
            double score=(guess[k]-here).len()+std::min<i64>(45,o.t-clue[k])*55;
            if(p.vis) {
                if(p.st==S_STUN) score-=2400;
                if(!p.hand) score-=400;
                if(p.safe>0 || p.amp>cf.amp_dur-cf.amp_safe) score+=2900;
                if(p.st==S_REWIND) score+=3000;
            }
            if(k==prevVictim) score-=480;
            if(score<best){best=score;victim=k;}
        }
        target=victim>=0?guess[victim]:centre;
        goal=target; holding=false; scouting=false; armed=false; kickReady=false;
        double dist=(here-target).len();
        if(victim>=0 && o.p[victim].vis) {
            const Player& enemy=o.p[victim];
            armed=enemy.hand>0 && enemy.tcd<=cf.delay+2 && enemy.safe<=cf.delay+2 &&
                (enemy.st==S_FREE || (enemy.st!=S_STUN && enemy.st!=S_REWIND && enemy.timer<=cf.delay+1));
            kickReady=enemy.safe<=cf.delay+2 && enemy.st!=S_REWIND &&
                (enemy.st==S_FREE || (enemy.st==S_DASH && enemy.timer>cf.dash_post)
                 || (enemy.st!=S_THROW && enemy.timer<=cf.delay+2)
                 || (enemy.st==S_THROW && enemy.timer+cf.throw_post<=cf.delay+2));
        }
        if(victim>=0 && o.p[victim].vis && dist>3*cf.kick_reach) {
            V lead=drift[victim]*3;
            if(lead.len()>900) lead=lead.unit()*900;
            if(nav.walkLine(target,target+lead,o.t,0)) goal=target+lead;
        }
        bool ampSoon=o.amp_on || (o.amp_next>=o.t && o.amp_next-o.t<27);
        if(ampSoon && ((here-centre).len() < cf.amp_r*1.2 ||
           (here-centre).len() < dist*0.9+1800 || victim<0 || !o.p[victim].vis)) {
            goal=centre; holding=true;
        } else if(victim>=0 && !o.p[victim].vis && o.t-clue[victim]>10 &&
                  (dist<2800 || o.t-clue[victim]>75)) {
            // Check ground we have not swept lately, starting around the last contact.
            double value=-1e100; int where=-1;
            for(int y=2;y<nav.height-1;y+=3) for(int x=2;x<nav.width-1;x+=3) {
                int i=nav.id(x,y);
                if(!nav.valid[i]) continue;
                V candidate=nav.node(i);
                double freshness=std::min<i64>(100,o.t-visited[i]);
                double s=32*freshness - 0.38*(candidate-target).len()
                         - 0.38*(candidate-centre).len()-0.30*(candidate-here).len();
                if(s>value) {value=s;where=i;}
            }
            if(where>=0) {goal=nav.node(where);scouting=true;}
        }
        via=nav.waypoint(here,goal,o);
        if(victim>=0 && o.p[victim].vis && !holding && dist<cf.range*1.08 &&
           (via-goal).len()<CELL*1.2 && o.me().amp<=cf.amp_dur-cf.amp_safe &&
           o.p[victim].st!=S_STUN && o.p[victim].st!=S_REWIND) {
            V inward=(target-here).unit(), tangent{-inward.y,inward.x};
            // Show an advancing flank while a fresh knife could commit us to
            // a losing head-on exchange. Dive once the enemy starts throwing.
            double wanted=o.me().hand ? 4300. : 2650.;
            if(armed) wanted+=550.;
            if(o.me().wcd==0 || o.t>650) wanted-=500;
            double forward=std::clamp((dist-wanted)/2000.,-1.3,1.15);
            double bestSide=-1e90;
            for(int sign : {orbit,-orbit}) {
                V dir=(inward*forward+tangent*(sign*.87)).unit();
                V waypoint=here+dir*2600;
                double clearDist=0;
                for(int h=1;h<=5;++h) {
                    if(!nav.clear(here+dir*(h*450.),85,o.t)) break;
                    clearDist+=450;
                }
                double s=clearDist+(.08*((here-centre).len()-(waypoint-centre).len()))+(sign==orbit?610:0);
                if(s>bestSide) {bestSide=s;via=waypoint;orbit=sign;}
            }
        }
    }
    void predictBodies(const Obs& o) {
        const auto& cf=info().cfg; const auto& m=info().M();
        int delay=int(imin(o.t,cf.delay));
        for(int k=0;k<o.n;++k) {
            const auto& e=o.p[k];
            if(k==o.seat || !e.alive || !e.vis) continue;
            i64 x=e.x,y=e.y,vx=e.vx,vy=e.vy;
            for(int s=1-delay;s<=Steps;++s) {
                int elapsed=s+delay, rem=int(e.timer)-elapsed+1;
                bool ghost=false;
                if(e.st==S_REWIND) {
                    V p=rem>0?ThreatField::rewindPos(e,rem-1,int(cf.rewind_dur)):
                              V{double(e.rwx),double(e.rwy)};
                    x=std::llround(p.x);y=std::llround(p.y);ghost=rem>0;
                } else {
                    if(e.st==S_DASH && rem>0) {
                        bool moving=rem>cf.dash_post && rem<=cf.dash_post+cf.dash_t;
                        vx=moving?rdiv(e.ax*cf.dash_v,UNIT):0;vy=moving?rdiv(e.ay*cf.dash_v,UNIT):0;
                        ghost=moving && rem>cf.dash_post+1;
                    } else if(e.st==S_STUN && rem<=0) vx=vy=0;
                    else if((e.st==S_KICK || e.st==S_KICKED) && rem>0) vx=vy=0;
                    else if(elapsed>6 && e.st!=S_STUN) {vx=vx*3/4;vy=vy*3/4;}
                    i64 ox=x,oy=y;
                    if(vx || vy) move_body(m,cf.body_r,x,y,vx,vy);
                    if(e.st==S_STUN && rem>0) {vx=rdiv(vx*cf.kick_keep,1000);vy=rdiv(vy*cf.kick_keep,1000);}
                    else if(!ghost && !standable(info(),x,y,o.t+s-1)) {x=ox;y=oy;vx=vy=0;}
                }
                if(s>=0) {body[k][s]={double(x),double(y)};solid[k][s]=!ghost;}
            }
            if(!delay) {body[k][0]=V{double(e.x),double(e.y)};solid[k][0]=e.st!=S_REWIND;}
        }
    }
    struct Route {
        V p[Steps+1]{};
        int firstFall=0;
        bool forcedFall=false;
        double edge=0;
    };
    void simulate(const Obs& o, const Action& a, Route& r) const {
        const auto& cf=info().cfg; const auto& m=info().M();
        const Player& me=o.me(); i64 x=me.x,y=me.y,vx=me.vx,vy=me.vy;
        i64 st=me.st,timer=me.timer, ax=me.ax,ay=me.ay;
        if(a.act==A_THROW && st==S_FREE) {st=S_THROW;timer=cf.throw_pre;}
        if(a.act==A_KICK && (st==S_FREE || st==S_DASH)) {st=S_KICK;timer=cf.kick_pre;}
        if(a.act==A_DASH && st==S_FREE) {
            st=S_DASH;timer=cf.dash_t+cf.dash_pre+cf.dash_post;
            scale_to(a.ax,a.ay,UNIT,ax,ay);
        }
        r.p[0]=here;
        V pushed[MAXP]{};
        for(int h=1;h<=Steps;++h) {
            const bool movingDash=st==S_DASH && timer>cf.dash_post && timer<=cf.dash_t+cf.dash_post;
            bool floorCheck=true;
            if(movingDash) {
                vx=rdiv(ax*cf.dash_v,UNIT); vy=rdiv(ay*cf.dash_v,UNIT);
                move_body(m,cf.body_r,x,y,vx,vy);
                if(timer==cf.dash_post+1) {
                    vx=rdiv(vx*cf.run_v,cf.dash_v);vy=rdiv(vy*cf.run_v,cf.dash_v);
                } else floorCheck=false;
            } else if(st==S_STUN) {
                i64 ox=vx,oy=vy;
                move_body(m,cf.body_r,x,y,vx,vy);
                if(cf.wall_daze>0 && ilen(ox-vx,oy-vy)>=cf.daze_v) {
                    vx=vy=0;timer=imax(timer,cf.wall_daze+1);
                } else {
                    vx=rdiv(vx*cf.kick_keep,1000); vy=rdiv(vy*cf.kick_keep,1000);
                }
                floorCheck=timer<=1;
            } else {
                i64 pct=st==S_FREE?100:(st==S_THROW || st==S_THROWN)?cf.throw_move:0;
                i64 boost=me.amp>=h?cf.amp_speed:100;
                i64 speed=rdiv(cf.run_v*boost*pct,10000);
                i64 tx=0,ty=0;
                if(speed && (a.mx || a.my)) {
                    i64 mag=imin(1000,ilen(a.mx,a.my));
                    scale_to(a.mx,a.my,rdiv(speed*mag,1000),tx,ty);
                }
                i64 ux=tx-vx,uy=ty-vy;
                cap_len(ux,uy,rdiv(cf.acc*boost,100));
                vx+=ux;vy+=uy;move_body(m,cf.body_r,x,y,vx,vy);
            }
            if(floorCheck || st==S_STUN) {
                V push{};
                for(int k=0;k<o.n;++k) {
                    if(k==o.seat || !o.p[k].alive || !o.p[k].vis || !solid[k][h]) continue;
                    V diff=V{double(x),double(y)}-(body[k][h]+pushed[k]);
                    if(std::abs(diff.x)>=2*cf.body_r || std::abs(diff.y)>=2*cf.body_r) continue;
                    double len=diff.len();
                    if(len>=2*cf.body_r) continue;
                    V dir=len>1?diff/len:(here-body[k][0]).unit();
                    V displacement=dir*((2*cf.body_r-len)*.5);
                    push=push+displacement;pushed[k]=pushed[k]-displacement;
                }
                if(push.norm2()>0.25) {
                    i64 px=std::llround(push.x),py=std::llround(push.y);
                    move_body(m,cf.body_r,x,y,px,py);
                }
            }
            r.p[h]={double(x),double(y)};
            if(floorCheck && cell_of_point(cf,m,x,y,o.t+h-1)==C_PIT && !r.firstFall) {
                r.firstFall=h;
                r.forcedFall=h<=2 || (st==S_STUN || st==S_DASH);
            }
            if(floorCheck && h<=5 && (h&1)) {
                int margin=140;
                if(!standable(info(),x-margin,y,o.t) || !standable(info(),x+margin,y,o.t) ||
                   !standable(info(),x,y-margin,o.t) || !standable(info(),x,y+margin,o.t))
                    r.edge+=(victim>=0 && o.p[victim].vis && (body[victim][h]-r.p[h]).len()<1250 ? 1050. : 110.)/h;
            }
            if(st!=S_FREE && --timer<=0) {
                if(st==S_THROW) {st=S_THROWN;timer=cf.throw_post;}
                else if(st==S_KICK) {st=S_KICKED;timer=cf.kick_post;}
                else st=S_FREE;
            }
        }
    }
    double positionScore(const Route& r, const Obs& o, const Action& a) const {
        const auto& cf=info().cfg;
        auto toward=[&](int h){
            return (via-here).len()-(via-r.p[h]).len();
        };
        double sc=0.41*toward(4)+0.29*toward(8)+0.30*toward(Steps)-r.edge;
        if((goal-via).norm2()>CELL*CELL && (via-here).len()<3300) {
            // We replan at the next turn. Do not prefer standing still because
            // a full twelve steps in the first corridor would overshoot it.
            double progress=0;
            for(int h=1;h<=Steps;++h) progress=std::max(progress,toward(h));
            sc=1.7*toward(1)+0.9*toward(2)+progress-r.edge*0.4;
        }
        if (holding && o.amp_on && (here-goal).len()<cf.amp_r) {
            if((r.p[4]-goal).len()<cf.amp_r-60) sc+=650;
            if((r.p[9]-goal).len()<cf.amp_r-60) sc+=430;
        }
        if(victim>=0 && o.p[victim].vis) {
            const auto& p=o.p[victim];
            // The opponent can kick without a cooldown. Penalize bringing a
            // locked body into their reach, including the recovery of a dash.
            if(kickReady && o.me().safe==0 && o.me().amp<=cf.amp_dur-cf.amp_safe &&
               (a.act==A_DASH || a.act==A_THROW)) {
                double closest=1e40;
                int lock=a.act==A_DASH?int(cf.dash_pre+cf.dash_t+cf.dash_post):int(cf.throw_pre+cf.throw_post);
                for(int h=1;h<=std::min(lock,Steps);++h) {
                    V enemy=target+drift[victim]*std::min(h,4);
                    closest=std::min(closest,(r.p[h]-enemy).len());
                }
                const double band=std::clamp((cf.kick_reach+420.-closest)/700.,0.,1.6);
                sc-=band*(a.act==A_DASH?5500.:3050.)*(o.me().wcd>0?1.:.78);
            }
            // A kick launches along the line of centres. Stay on the inside of
            // a pit fight, particularly when the opponent can kick immediately.
            V delta=r.p[3]-target;
            if((p.st==S_FREE || p.st==S_KICK || p.st==S_DASH) && delta.len()<cf.kick_reach+750) {
                V landing=r.p[3]+delta.unit()*(cf.kick_v*4.60);
                if(!standable(info(),i64(landing.x),i64(landing.y),o.t) &&
                   !wall_between(info().M(),i64(r.p[3].x),i64(r.p[3].y),i64(landing.x),i64(landing.y)))
                    sc-= a.act==A_KICK?150:(o.me().wcd?1200:570);
            }
        }
        if(r.firstFall) {
            if(r.forcedFall) sc-=350000./(r.firstFall*0.5+0.5);
            else sc-=std::max(100.0,3500.0/r.firstFall-90);
        }
        if(a.mx || a.my) sc+=45.0*previousDir.dot(V{double(a.mx),double(a.my)}.unit());
        return sc;
    }
    double steerRecall(const Route& r, const Obs& o) const {
        const auto& cf=info().cfg;
        double best=0;
        for(int i=0;i<cf.knives;++i) {
            const Knife& d=o.my_knives()[i];
            if(d.st!=KN_BACK && !d.prime) continue;
            V knife{double(d.x),double(d.y)};
            if(victim<0 || !o.p[victim].vis || (knife-target).len()>(Steps+2)*cf.recall_v) continue;
            int start=d.st==KN_BACK?1:int(d.prime);
            if(start>Steps) continue;
            if(d.st==KN_OUT && start>1) {
                V projected=knife+V{double(d.vx),double(d.vy)}*(imin(d.left,(start-1)*cf.knife_v)/double(UNIT));
                i64 hx,hy;
                if(seg_wall(info().M(),d.x,d.y,i64(projected.x),i64(projected.y),hx,hy))
                    projected={double(hx),double(hy)};
                knife=projected;
            }
            for(int h=start;h<=Steps;++h) {
                V delta=r.p[h]-knife;
                double dist=delta.len();
                V next=dist<=cf.recall_v?r.p[h]:knife+delta*(cf.recall_v/dist);
                i64 hx,hy;
                bool wall=seg_wall(info().M(),i64(knife.x),i64(knife.y),i64(next.x),i64(next.y),hx,hy);
                if(wall) next={double(hx),double(hy)};
                for(int k=0;k<o.n;++k) {
                    const auto& p=o.p[k];
                    if(k==o.seat || !p.alive || !p.vis || !solid[k][h] ||
                       p.safe>h+cf.delay || p.amp>cf.amp_dur-cf.amp_safe+h+cf.delay) continue;
                    V a=knife-body[k][h-1], b=next-body[k][h];
                    double miss=Combat::dist_seg(a,b);
                    double gain=std::clamp((1050.-miss)/750.,0.,1.)*(p.st==S_STUN?2650.:1700.);
                    best=std::max(best,gain/(1.+.1*h));
                }
                if(wall || (r.p[h]-next).len()<=cf.catch_r) break;
                knife=next;
            }
        }
        return best;
    }
    Action decide(const Obs& o) {
        if(!o.me().alive) return {};
        nav.sync(o); observe(o); combat.update(o); threats.build(o);
        if(o.me().st==S_REWIND) return {};
        selectGoal(o);predictBodies(o);
        V direct=(via-here).unit();
        Action motion; motion.mx=std::llround(direct.x*1000); motion.my=std::llround(direct.y*1000);
        if(holding && (goal-here).len()<info().cfg.amp_r*0.55) motion.mx=motion.my=0;
        Action attack=combat.choose(o,motion);
        const auto& me=o.me();const auto& cf=info().cfg;
        if(attack.act==A_NONE && !me.safe && me.st==S_FREE && me.tcd==0 &&
           (me.hand>=2 || (me.hand && !me.wcd)) && victim>=0 && !o.p[victim].vis &&
           (still>=11 || o.t-clue[victim]>35)) {
            // A static cabinet can indefinitely split the last two players.
            // A shot that opens the line also leaves a blade at the new doorway.
            V lane=target-here; i64 hx=0,hy=0;
            bool wall=seg_wall(info().M(),me.x,me.y,i64(target.x),i64(target.y),hx,hy);
            if(wall && (V{double(hx),double(hy)}-here).len()<cf.range-300) {
                attack.act=A_THROW;attack.ax=std::llround(lane.unit().x*1000);
                attack.ay=std::llround(lane.unit().y*1000);
            }
        }
        bool canRewind=me.wcd==0 && standable(info(),me.rwx,me.rwy,o.t);
        if(attack.skill==SK_REWIND && canRewind) return attack;
        if(attack.skill==SK_REWIND) attack.skill=SK_NONE;
        Action best; double bestValue=-1e100, bestDanger=1e100;
        Route bestRoute;
        auto test=[&](Action a,double bonus) {
            Route route; simulate(o,a,route);
            double danger=threats.danger(route.p,Steps,o);
            double s=positionScore(route,o,a)+steerRecall(route,o)+bonus-danger;
            if(s>bestValue){bestValue=s;best=a;bestRoute=route;bestDanger=danger;}
        };
        const double dist=(target-here).len();
        double attackBonus=attack.act==A_KICK?3850:(attack.act==A_THROW?1850:0);
        if(attack.act==A_THROW && victim>=0 && o.p[victim].vis && o.p[victim].st==S_STUN) attackBonus+=850;
        auto walk=[&](V d) {
            Action a=attack;
            a.mx=std::llround(d.x*1000); a.my=std::llround(d.y*1000);
            test(a,attackBonus);
            if(a.act==A_THROW || a.act==A_KICK) {
                a.act=A_NONE; a.ax=a.ay=0; test(a,0);
            }
        };
        static const std::array<V,16> compass=[] {
            std::array<V,16> a{};
            for(int i=0;i<16;++i) a[i]={std::cos(i*0.39269908169872415),std::sin(i*0.39269908169872415)};
            return a;
        }();
        walk(direct);walk({});
        if((via-here).len()<cf.run_v*Steps) {
            const double fraction=std::clamp((via-here).len()/(7.0*cf.run_v),0.10,0.85);
            walk(direct*fraction);
        }
        if(me.st!=S_STUN && me.st!=S_KICK && me.st!=S_KICKED) {
            for(V d:compass) walk(d);
            if(me.st==S_THROW) walk(firingMove);
        }
        if(me.st==S_FREE && !me.cd) {
            auto dash=[&](V d){
                if(d.norm2()<0.5) return;
                Action a=attack;a.act=A_DASH;
                a.ax=std::llround(d.x*1000);a.ay=std::llround(d.y*1000);
                a.mx=motion.mx;a.my=motion.my;
                double bonus=-850;
                if(!holding && !scouting && dist>cf.kick_reach+cf.run_v && dist<cf.dash_v*cf.dash_t+cf.kick_reach+cf.run_v) bonus+=750;
                if(dist<cf.range+cf.dash_v && me.amp<=cf.amp_dur-cf.amp_safe)
                    bonus-=victim>=0 && o.p[victim].vis ? 6600 : 1650;
                // Dash when it buys a jump, an engagement or a credible dodge.
                test(a,bonus);
            };
            dash(direct); for(V d:compass) dash(d);
        }
        if(canRewind && (bestRoute.forcedFall ||
            (bestDanger>8500 && threats.danger(bestRoute.p,4,o)>8500))) {
            Action rewind;rewind.skill=SK_REWIND;return rewind;
        }
        previousDir=V{double(best.mx),double(best.my)}.unit();
        if(best.act==A_THROW) {
            firingMove=previousDir;
            if(firingMove.dot(direct)<0.88) {
                Action aimMotion;aimMotion.mx=best.mx;aimMotion.my=best.my;
                auto corrected=combat.choose(o,aimMotion);
                if(corrected.act==A_THROW) {best.ax=corrected.ax;best.ay=corrected.ay;}
            }
            best=traps.refine(o,combat,best);
        }
        return best;
    }
};

NINJA_MAIN(Astra)
