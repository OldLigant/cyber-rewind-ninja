// Ninja Arena, C++17. The controller uses only the observation stream.
// Distances in millimetres, velocities per game tick. FFA switches to the
// duel evaluator when the observations contain exactly one living opponent.
#include "ninja.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <queue>
#include <limits>
using namespace ninja;
using std::vector;
namespace {
struct V {
    double x=0,y=0;
    V operator+(V b)const{return {x+b.x,y+b.y};}
    V operator-(V b)const{return {x-b.x,y-b.y};}
    V operator*(double v)const{return {x*v,y*v};}
    double dot(V b)const{return x*b.x+y*b.y;}
    double norm2()const{return dot(*this);}
    double len()const{return std::sqrt(norm2());}
    V unit(double n=1)const{double l=len();return l>0.01?(*this)*(n/l):V{};}
    V side()const{return {-y,x};}
};
using std::min;using std::max;
double clamp(double n,double a,double b){return max(a,min(b,n));}
double swept(V a,V b){V v=b-a;return (a+v*clamp(-a.dot(v)/(v.norm2()+1e-9),0,1)).len();}
V pos(const Player& p){return {double(p.x),double(p.y)};}
V vel(const Player& p){return {double(p.vx),double(p.vy)};}
V pos(const Knife& k){return {double(k.x),double(k.y)};}
V aim(const Player& p){return {p.ax/1000.,p.ay/1000.};}
int rnd(double x){return int(std::round(x));}
constexpr int H=18, TRACK=32, MODELS=9;
struct Body {
    V p,v,dir;
    int st=0,left=0,safe=0,amp=0;
    bool falling=false;
};
struct Opp {
    int id=-1,age=10000;
    Player seen;
    V last,priorDir;
    Body past[TRACK], future[TRACK],model[MODELS][TRACK];
    V predStore[12][MODELS];double weight[MODELS]={},error[MODELS]={};
    bool visible=false, active=false,wasRewinding=false;
    V route[MAXH],directPos;int stamp[MAXH],lastDirect=-1,lastLand=0;
};
struct Segment {V a,b; double uncertainty,weight; int owner;};
struct Aim {V dir; double value=0; int id=-1;};
struct Bot {
    Config c; const Map* map=nullptr;bool faceOff=false;int lastOpponent=-1;
    Opp enemy[MAXP];
    std::array<vector<Segment>,H+1> threats;
    std::array<V,24> compass;
    double kickTravel=0;
    V center,planned,navPoint; int target=-1, t=0, seat=0, n=0;
    int gx=0,gy=0,goalCell=-1,lastField=-1000;
    vector<int> edges,visits;
    vector<double> field;
    vector<char> valid,nearWall;
    vector<i64> oldHp;
    int dirs[8][2]={{1,0},{0,1},{-1,0},{0,-1},{1,1},{-1,1},{-1,-1},{1,-1}};
    void init(const GameInfo& g) {
        c=g.cfg; n=g.n; seat=g.seat; map=&g.M(); gx=map->nx;gy=map->ny;
        center={map->width()*.5,map->height()*.5};
        double keep=c.kick_keep/1000.;
        kickTravel=keep==1.?c.kick_v*c.kick_stun:c.kick_v*(1.-std::pow(keep,double(c.kick_stun)))/(1.-keep);
        for(int i=0;i<24;i++){double a=i*6.283185307179586/24;compass[i]={std::cos(a),std::sin(a)};}
        visits.assign(gx*gy,-10000); grid();
        for(int k=0;k<n;k++){enemy[k].id=k;std::fill(enemy[k].stamp,enemy[k].stamp+MAXH,-1);enemy[k].last={double(g.spx[k]),double(g.spy[k])};}
    }
    bool pit(V p)const{return cell_of_point(c,*map,rnd(p.x),rnd(p.y),t)==C_PIT;}
    bool wall(V a,V b)const{return wall_between(*map,rnd(a.x),rnd(a.y),rnd(b.x),rnd(b.y));}
    int cell(V p)const{return int(clamp(std::floor(p.y/CELL),0,gy-1))*gx+int(clamp(std::floor(p.x/CELL),0,gx-1));}
    V middle(int i)const{return {(i%gx+.5)*CELL,(i/gx+.5)*CELL};}
    // Coarse routes respect body clearance. Destroying a wall invalidates both graphs.
    void grid() {
        valid.assign(gx*gy,0);edges.assign(gx*gy,0);nearWall.assign(gx*gy,0);
        for(int j=0;j<gy;j++)for(int i=0;i<gx;i++){
            int id=j*gx+i;V p=middle(id);
            valid[id]=map->at(i,j)!=C_PIT&&!circle_hits_wall(*map,c.body_r,rnd(p.x),rnd(p.y));
            for(int y=j-2;y<=j+2;y++)for(int x=i-2;x<=i+2;x++)if(map->at(x,y)==C_WALL)nearWall[id]=1;
        }
        for(int id=0;id<gx*gy;id++)if(valid[id]){
            int x=id%gx,y=id/gx;
            for(int k=0;k<8;k++){
                int xx=x+dirs[k][0],yy=y+dirs[k][1]; if(!map->inside(xx,yy)||!valid[yy*gx+xx])continue;
                if(k>=4&&(!valid[y*gx+xx]||!valid[yy*gx+x]))continue;
                edges[id]|=1<<k;
            }
        }
        goalCell=-1;fineOpen.clear();routeGoal=-1;finePath.clear();
    }
    struct RouteEdge {int node;bool dash;};
    vector<char> fineOpen;vector<int> parent;vector<double> routeCost;vector<RouteEdge> finePath;
    using RouteEntry=std::pair<double,int>;
    std::priority_queue<RouteEntry,vector<RouteEntry>,std::greater<RouteEntry>> frontier;
    int fx=0,fy=0,routeGoal=-1,routeStart=-1,pathIndex=0,attempt=-1000;
    V gapDir,stallPos;int blockedTicks=0;
    static constexpr double gridStep=CELL*.5;
    V finePoint(int id)const{return {(1+id%fx)*gridStep,(1+id/fx)*gridStep};}
    int fineIndex(V p)const{
        int x=int(clamp(std::round(p.x/gridStep)-1,0,fx-1)),y=int(clamp(std::round(p.y/gridStep)-1,0,fy-1));return y*fx+x;
    }
    bool reliableFloor(V p)const {
        for(V off:{V{},V{45,0},V{-45,0},V{0,45},V{0,-45}})if(pit(p+off))return false;
        return !circle_hits_wall(*map,c.body_r,rnd(p.x),rnd(p.y));
    }
    void buildFine(){
        fx=2*map->nx-1;fy=2*map->ny-1;fineOpen.resize(fx*fy);
        for(int j=0;j<fx*fy;j++)fineOpen[j]=reliableFloor(finePoint(j));
        routeGoal=-1;finePath.clear();frontier={};
    }
    int closestFine(V p)const{
        int z=fineIndex(p),best=-1;double dd=1e30;
        for(int ring=0;ring<9&&best<0;ring++)for(int dy=-ring;dy<=ring;dy++)for(int dx=-ring;dx<=ring;dx++){
            int x=z%fx+dx,y=z/fx+dy;if(x<0||x>=fx||y<0||y>=fy||!fineOpen[y*fx+x])continue;
            double d=(p-finePoint(y*fx+x)).norm2();if(d<dd){best=y*fx+x;dd=d;}
        }
        return best;
    }
    // Resume the half-cell A* between ticks. Edges marked dash require a simulated safe landing.
    void narrowRoute(const Obs& o,V dest){
        if(fineOpen.empty())buildFine();
        V me=pos(o.me());int goal=closestFine(dest);if(goal<0)return;
        bool changed=routeGoal<0||((finePoint(goal)-finePoint(routeGoal)).len()>1500&&(frontier.empty()||t-attempt>18));
        if(changed||(frontier.empty()&&finePath.empty()&&t-attempt>38)){
            routeStart=closestFine(me);if(routeStart<0)return;
            routeGoal=goal;attempt=t;finePath.clear();pathIndex=0;frontier={};
            routeCost.assign(fx*fy,1e20);parent.assign(fx*fy,-1);routeCost[routeStart]=0;
            frontier.push({(finePoint(routeStart)-finePoint(goal)).len(),routeStart});
        }
        V goalPos=finePoint(routeGoal);
        for(int work=0;work<260&&!frontier.empty()&&finePath.empty();work++){
            auto [f,id]=frontier.top();frontier.pop();V here=finePoint(id);
            if(f>routeCost[id]+(here-goalPos).len()+1)continue;
            if(id==routeGoal){
                for(int z=id;z!=routeStart;){
                    int enc=parent[z];if(enc<0)break;
                    finePath.push_back({z,enc%2!=0});z=enc/2;
                }
                std::reverse(finePath.begin(),finePath.end());break;
            }
            auto extend=[&](int z,double cost,bool jump){
                double next=routeCost[id]+cost;if(next>=routeCost[z])return;
                routeCost[z]=next;parent[z]=2*id+int(jump);frontier.push({next+(finePoint(z)-goalPos).len(),z});
            };
            for(int k=0;k<8;k++){
                int xx=id%fx+dirs[k][0],yy=id/fx+dirs[k][1];
                if(xx<0||yy<0||xx>=fx||yy>=fy)continue;
                if(fineOpen[yy*fx+xx]&&(k<4||(fineOpen[id/fx*fx+xx]&&fineOpen[yy*fx+id%fx])))extend(yy*fx+xx,gridStep*(k<4?1:1.4142136),false);
                V u=V{double(dirs[k][0]),double(dirs[k][1])}.unit(),end=here+u*(c.dash_v*c.dash_t);
                if(end.x<=0||end.x>=map->width()||end.y<=0||end.y>=map->height())continue;
                if(!pit(here+u*(gridStep*2))&&!pit(here+u*(gridStep*3)))continue;
                int z=fineIndex(end);if(!fineOpen[z]||!reliableFloor(end)||wall(here,end))continue;
                bool clear=true;
                for(int j=1;j<=10;j++){V q=here+(end-here)*(j/10.);if(circle_hits_wall(*map,c.body_r,rnd(q.x),rnd(q.y))){clear=false;break;}}
                if(clear)extend(z,(end-here).len()+1500,true);
            }
        }
        if(finePath.empty())return;
        while(pathIndex<int(finePath.size())&&(finePoint(finePath[pathIndex].node)-me).len()<210)++pathIndex;
        if(pathIndex>=int(finePath.size())){finePath.clear();return;}
        // A strafe or a diagonal can pass a waypoint without touching its centre.
        int closest=pathIndex;double distance=(finePoint(finePath[closest].node)-me).len();
        for(int j=pathIndex+1;j<min(int(finePath.size()),pathIndex+14);j++){
            if(finePath[j].dash&&distance<2200)break;
            double d=(finePoint(finePath[j].node)-me).len();
            if(d<distance&&d<520){distance=d;closest=j;}
        }
        pathIndex=closest;
        if(distance>4100){routeGoal=-1;return;}
        const auto& next=finePath[pathIndex];
        if(next.dash){
            V launch=finePoint(pathIndex?finePath[pathIndex-1].node:routeStart);
            navPoint=launch;
            if((me-launch).len()<260){gapDir=(finePoint(next.node)-me).unit();navPoint=finePoint(next.node);}
        }else{
            navPoint=finePoint(next.node);
            for(int j=pathIndex+1;j<min(int(finePath.size()),pathIndex+8)&&!finePath[j].dash;j++){
                V q=finePoint(finePath[j].node);bool clear=true;
                for(double f:{.25,.5,.75,1.})if(!reliableFloor(me+(q-me)*f)){clear=false;break;}
                if(!clear)break;navPoint=q;
            }
        }
    }

    int nearest(V p)const {
        int id=cell(p);if(valid[id])return id;
        int best=id;double d=1e30;
        for(int i=0;i<gx*gy;i++)if(valid[i]&&(middle(i)-p).norm2()<d){d=(middle(i)-p).norm2();best=i;}
        return best;
    }
    void navigate(V dest,V me) {
        int dst=nearest(dest);
        if(goalCell!=dst&&(t-lastField>=7||goalCell<0)){
            field.assign(gx*gy,1e8);
            using Entry=std::pair<double,int>;
            std::priority_queue<Entry,vector<Entry>,std::greater<Entry>> queue;
            field[dst]=0;queue.push({0,dst});
            while(!queue.empty()){
                auto [d,id]=queue.top();queue.pop();if(d>field[id])continue;
                for(int k=0;k<8;k++)if(edges[id]&(1<<k)){
                    int next=id+dirs[k][1]*gx+dirs[k][0];double dd=d+(k<4?CELL:CELL*1.41421356);
                    if(dd<field[next]){field[next]=dd;queue.push({dd,next});}
                }
            }
            lastField=t;goalCell=dst;
        }
        navPoint=dest;
        int id=nearest(me);
        if(field[id]>=1e7)return;
        for(int j=0;j<5;j++){
            int next=id;
            for(int k=0;k<8;k++)if(edges[id]&(1<<k)){
                int z=id+dirs[k][1]*gx+dirs[k][0];
                if(field[z]<field[next]-1)next=z;
            }
            if(next==id)break;
            V q=middle(next);bool ok=true;
            for(double f=.2;f<=1.01;f+=.2){V p=me+(q-me)*f;
                if(pit(p)||circle_hits_wall(*map,c.body_r,rnd(p.x),rnd(p.y))){ok=false;break;}}
            if(!ok&&j)break;
            navPoint=q;id=next;
        }
    }
    Body body(const Player& p)const{return {pos(p),vel(p),aim(p),int(p.st),int(p.timer),int(p.safe),int(p.amp),false};}
    void advance(Body& b,V move,const Player* hist=nullptr)const {
        int state=b.st;bool dash=state==S_DASH&&b.left>c.dash_post&&b.left<=c.dash_post+c.dash_t;
        double boost=b.amp>0?c.amp_speed/100.:1.;
        if(state==S_REWIND){
            V q=b.p;
            if(hist){
                int hn=int(hist->hn);
                if(hn>1&&hist->rwx==hist->hx[0]&&hist->rwy==hist->hy[0]){
                    double u=(hn-1)*double(b.left-1)/c.rewind_dur;int j=int(clamp(std::floor(u),0,hn-1)),jj=min(hn-1,j+1);
                    q={hist->hx[j]+(u-j)*(hist->hx[jj]-hist->hx[j]),hist->hy[j]+(u-j)*(hist->hy[jj]-hist->hy[j])};
                }else if(hist->rwx||hist->rwy){V end={double(hist->rwx),double(hist->rwy)};q=b.p+(end-b.p)*(1./max(1,b.left));}
            }
            b.v=q-b.p;b.p=q;
        }else{
            if(dash)b.v=b.dir*c.dash_v;
            else if(state!=S_STUN){
                double pct=state==S_FREE?1:(state==S_THROW||state==S_THROWN)?c.throw_move/100.:0;
                V desired=move*(c.run_v*boost*pct),dv=desired-b.v;
                if(dv.norm2()>c.acc*c.acc*boost*boost)dv=dv.unit(c.acc*boost);
                b.v=b.v+dv;
            }
            V before=b.v;
            if(nearWall[cell(b.p)]||nearWall[cell(b.p+b.v)]){
                i64 x=rnd(b.p.x),y=rnd(b.p.y),vx=rnd(b.v.x),vy=rnd(b.v.y);
                move_body(*map,c.body_r,x,y,vx,vy);b.p={double(x),double(y)};b.v={double(vx),double(vy)};
            }else {b.p=b.p+b.v;}
            if(state==S_STUN){
                if((before-b.v).norm2()>=c.daze_v*c.daze_v){b.left=max(b.left,int(c.wall_daze+1));b.v={};}
                else b.v=b.v*(c.kick_keep/1000.);
            }
            if(dash&&b.left==c.dash_post+1)b.v=b.v*(double(c.run_v)/c.dash_v);
        }
        bool immunePit=(dash&&b.left>c.dash_post+1)||(state==S_STUN&&b.left>1)||(state==S_REWIND&&b.left>1);
        if(!immunePit&&pit(b.p))b.falling=true;
        if(state!=S_FREE&&--b.left<=0){
            b.st=S_FREE;b.left=0;
            if(state==S_THROW){b.st=S_THROWN;b.left=int(c.throw_post);}
            if(state==S_KICK){b.st=S_KICKED;b.left=int(c.kick_post);}
            if(state==S_REWIND){b.safe=int(c.rewind_safe+1);b.v={};}
        }
        if(b.amp>0)--b.amp;if(b.safe>0)--b.safe;
    }
    // Reweight nine motion hypotheses using predictions made before the current observation.
    void forecast(const Obs& o,int k) {
        Opp& e=enemy[k];const Player& p=e.seen;
        if(!e.active||e.age>12)return;
        int delay=int(imin(t,c.delay)),idx=t%12;
        V me=pos(o.me()),velocity=vel(p);double speed=c.run_v*(p.amp?c.amp_speed/100.:1);
        if(p.st==S_THROW||p.st==S_THROWN)speed*=c.throw_move/100.;
        V current=velocity.unit(min(1.,velocity.len()/speed));
        V chase=(me-pos(p)).unit(),smooth=current;
        if(p.hn>=5){int j=int(p.hn)-5;smooth=(pos(p)-V{double(p.hx[j]),double(p.hy[j])}).unit();}
        double mass=0,raw[MODELS]={.21,.12,.16,.065,.10,.10,.09,.08,.075};
        for(int m=0;m<MODELS;m++){
            if(e.visible&&t>6){
                V old=e.predStore[(idx+12-4)%12][m];
                if(old.norm2()>1){double err=min(2.8,(old-pos(p)).len()/(speed*2.5));
                    e.error[m]=.88*e.error[m]+.12*err;}
            }
            Body b=body(p);V drive=current;int elapsed=min(e.age,5)+delay;
            for(int h=0;h<TRACK+elapsed;h++){
                if(h>=elapsed)e.model[m][h-elapsed]=b;
                if(h==4)e.predStore[idx][m]=b.p;
                V radial=(me-b.p).unit();
                switch(m){
                    case 0:drive=current;break;
                    case 1:drive={};break;
                    case 2:drive=radial;break;
                    case 3:drive=radial*-1;break;
                    case 4:drive=radial.side();break;
                    case 5:drive=radial.side()*-1;break;
                    case 6:drive=smooth;break;
                    case 7:drive=(current*.70+current.side()*.71);break;
                    case 8:drive=(current*.70-current.side()*.71);break;
                }
                if(p.st==S_STUN&&h<=p.timer)drive={};
                Body old=b;advance(b,drive,&p);
                if(b.falling){b.p=old.p;b.v={};b.falling=false;}
            }
            V v=e.model[m][2].p-e.model[m][0].p;
            double persistence=(v.norm2()>1&&current.norm2()>.3)?clamp((1+v.unit().dot(current))*.5,0,1):.55;
            e.weight[m]=raw[m]*(.65+.55*persistence)*std::exp(-2.5*e.error[m]);
            mass+=e.weight[m];
        }
        for(double& w:e.weight)w/=mass;
    }
    // Fill missing rewind history conservatively. Returning knives constrain an unseen owner's location.
    void rememberEnemy(const Obs& o,int k){
        Opp& e=enemy[k];Player& p=e.seen;
        int now=max(0,t-int(c.delay));int wrap=MAXH;
        if(e.visible){
            V current=pos(p);
            if(e.lastDirect>=0&&now>e.lastDirect+1){
                int lo=max(e.lastDirect+1,now-wrap+1);
                for(int j=lo;j<now;j++){
                    double f=double(j-e.lastDirect)/(now-e.lastDirect);
                    e.route[j%wrap]=e.directPos+(current-e.directPos)*f;e.stamp[j%wrap]=j;
                }
            }
            e.route[now%wrap]=current;e.stamp[now%wrap]=now;e.lastDirect=now;e.directPos=current;
            if(e.wasRewinding&&p.st!=S_REWIND)e.lastLand=now;
            e.wasRewinding=p.st==S_REWIND;
            if(p.st!=S_REWIND&&p.wcd==c.rewind_cd)e.lastLand=now;
            if(p.st!=S_REWIND&&p.hn>=c.rewind_back+1&&p.rwx==p.hx[0]&&p.rwy==p.hy[0])return;
            int end=now-(p.st==S_REWIND?int(c.rewind_dur-p.timer):0);
            end=max(0,end);int start=min(end,max(e.lastLand,end-int(c.rewind_back)));
            V oldest={double(p.rwx),double(p.rwy)};
            if(oldest.norm2()<1)oldest=e.stamp[start%wrap]==start?e.route[start%wrap]:e.directPos;
            V last=oldest;p.hn=0;
            for(int j=start;j<=end&&p.hn<MAXH;j++){
                if(e.stamp[j%wrap]==j)last=e.route[j%wrap];
                if(j==start)last=oldest;
                p.hx[p.hn]=rnd(last.x);p.hy[p.hn]=rnd(last.y);++p.hn;
            }
            p.rwx=p.hx[0];p.rwy=p.hy[0];
        }else{
            V estimate=e.last;
            if(e.age<8)estimate=estimate+vel(p)*min(3,e.age);
            double accxx=.09,accxy=0,accyy=.09,rx=.09*estimate.x,ry=.09*estimate.y;
            int count=0;
            for(int i=0;i<c.knives;i++){
                const Knife& z=o.kn[k][i];if(z.st!=KN_BACK)continue;
                V v={double(z.vx),double(z.vy)};if(v.len()<100)continue;
                V normal=v.unit().side();double d=normal.dot(pos(z));
                accxx+=normal.x*normal.x;accxy+=normal.x*normal.y;accyy+=normal.y*normal.y;
                rx+=normal.x*d;ry+=normal.y*d;++count;
            }
            if(count){
                double det=accxx*accyy-accxy*accxy;
                V cross={(rx*accyy-ry*accxy)/det,(ry*accxx-rx*accxy)/det};
                if((cross-estimate).len()<min(12000.,1800.+e.age*450)&&cross.x>=0&&cross.x<=map->width()&&cross.y>=0&&cross.y<=map->height()){
                    estimate=cross;
                    if((e.age>3&&count>=2)||e.age>12){
                        e.last=estimate;e.age=min(e.age,count>=2?4:12);p.x=rnd(estimate.x);p.y=rnd(estimate.y);p.vx=p.vy=0;p.st=S_FREE;p.timer=0;
                    }
                }
            }
            if(e.stamp[now%wrap]!=now){e.route[now%wrap]=estimate;e.stamp[now%wrap]=now;}
        }
    }
    void predict(const Obs& o) {
        int delay=int(imin(o.t,c.delay));
        for(int k=0;k<n;k++)if(k!=seat){
            Opp& e=enemy[k];const Player& p=o.p[k];e.visible=p.vis&&p.alive;e.active=p.alive;
            if(!e.active)continue;
            if(e.visible){
                if(e.age<=1)e.priorDir=(pos(p)-e.last).unit();
                e.seen=p;e.last=pos(p);e.age=0;
            }else ++e.age;
            if(!e.visible){
                for(int i=0;i<c.knives;i++){
                    const Knife& z=o.kn[k][i];
                    if(z.st==KN_OUT&&z.age<=1){e.last=pos(z)-V{z.vx/1000.,z.vy/1000.}*(z.age*c.knife_v);e.age=int(z.age)+1;
                        e.seen.x=rnd(e.last.x);e.seen.y=rnd(e.last.y);e.seen.vx=e.seen.vy=0;e.seen.st=S_THROWN;e.seen.timer=1;}
                }
            }
            rememberEnemy(o,k);
            Body b=body(e.seen);
            if(!e.visible&&e.age>18){b.p=e.last;b.v={};b.st=S_FREE;b.left=0;}
            V move=b.v.unit(); if(b.st==S_DASH)move=b.dir;
            if(b.st==S_STUN||b.st==S_REWIND||b.st==S_KICK||b.st==S_KICKED)move={};
            for(int j=0;j<min(e.age,5);j++)advance(b,move,&e.seen);
            for(int h=0;h<TRACK;h++){
                e.past[h]=b;Body old=b;
                advance(b,move,&e.seen);
                if(b.falling){b.p=old.p;b.v={};b.falling=false;move={};}
            }
            for(int h=0;h<TRACK;h++)e.future[h]=e.past[min(h+delay,TRACK-1)];
            forecast(o,k);
        }
    }
    void addThreat(int h,V a,V b,double unc,double w,int k){
        if(h>=1&&h<=H)threats[h].push_back({a,b,unc,w,k});
    }
    void trace(int k,V p,V dir,int state,double left,int prime,int start,int delay,const Opp& e,double uncertainty,int mode=-1) {
        for(int j=start;j<=H+delay;j++){
            if(prime>0&&--prime==0)state=KN_BACK;
            if(state!=KN_OUT&&state!=KN_BACK){if(prime>0)continue;break;}
            V v;bool done=false;
            if(state==KN_OUT){
                double step=min(left,double(c.knife_v));v=dir*step;left-=step;done=left<1;
            }else{
                const Body& owner=mode>=0&&j>=delay?e.model[mode][min(j-delay,TRACK-1)]:e.past[min(j,TRACK-1)];
                V toward=owner.p-p;
                double sp=owner.st==S_REWIND?max(c.rewind_kv,c.recall_v):c.recall_v;
                if(!e.visible&&e.age>6&&dir.norm2()>.1){toward=dir.unit(10000);}
                v=toward.unit(min(toward.len(),sp));done=(toward-v).len()<=c.catch_r;
            }
            V end=p+v;i64 hx=0,hy=0;bool blocked=seg_wall(*map,rnd(p.x),rnd(p.y),rnd(end.x),rnd(end.y),hx,hy);
            if(blocked)end={double(hx),double(hy)};
            double u=uncertainty+(state==KN_BACK?min(360.,(j-start)*36.):0);
            addThreat(j-delay,p,end,u,mode<0?1.:.64,k);
            p=end;
            if(done||blocked){state=KN_GROUND;if(prime<=0)break;}
        }
    }
    void possibleSweep(const Obs& o,int k,int offset) {
        const Opp& e=enemy[k]; const Player& p=e.seen;
        int delay=int(imin(o.t,c.delay)), begin=max(0,offset+delay);
        if(!e.active||e.age>8||p.wcd>begin||p.st==S_REWIND)return;
        V anchor={double(p.rwx),double(p.rwy)},owner[12];int hn=int(p.hn);
        for(int j=0;j<=10;j++){
            double u=clamp((hn-1+begin)*(1.-j/10.),0.,max(0.,double(hn-1)));
            int at=int(u),nx=min(at+1,max(hn-1,0));
            V q={p.hx[at]+(p.hx[nx]-p.hx[at])*(u-at),p.hy[at]+(p.hy[nx]-p.hy[at])*(u-at)};
            if(hn<9)q=e.past[begin].p+(anchor-e.past[begin].p)*(anchor.norm2()>1?j/10.:0);
            owner[j]=q;
        }
        for(int i=0;i<c.knives;i++){
            const Knife& z=o.kn[k][i];if(z.st==KN_HAND||z.st==KN_GONE)continue;
            V q=pos(z);
            if(z.st==KN_OUT){
                V to=q+V{z.vx/1000.,z.vy/1000.}*min<double>(z.left,begin*c.knife_v);
                i64 hx,hy;if(seg_wall(*map,rnd(q.x),rnd(q.y),rnd(to.x),rnd(to.y),hx,hy))q={double(hx),double(hy)};else q=to;
            }else if(z.st==KN_BACK){V v=e.past[begin].p-q;q=q+v.unit(min(v.len(),double(begin*c.recall_v)));}
            for(int j=1;j<=10;j++){
                V to=owner[j]-q;double speed=j<c.rewind_dur?c.rewind_kv:c.recall_v;
                V next=q+to.unit(min(speed,to.len()));i64 hx,hy;
                bool blocked=seg_wall(*map,rnd(q.x),rnd(q.y),rnd(next.x),rnd(next.y),hx,hy);
                if(blocked)next={double(hx),double(hy)};
                addThreat(begin-delay+j,q,next,130+j*30,offset<=0?.37:offset<=3?.25:.14,k);
                q=next;if(blocked||(q-owner[j]).len()<=c.catch_r)break;
            }
        }
    }
    struct MovementSample {V p,v;int t=-1,st=0;};
    MovementSample mySamples[128];
    struct Style {
        double aimLoss[5]={.55,.55,.55,.65,.85};
        double fire=1,canFire=7,kicks=1,canKick=7;
        int previous=-5;bool fireOpportunity=false,kickOpportunity=false;
        int nShots=0;
        double tendency()const{return clamp(fire/canFire,.03,.95);}
        int favorite()const{return int(std::min_element(aimLoss,aimLoss+5)-aimLoss);}
    } styles[MAXP];
    static double lead(int m){constexpr double values[]={0,2.5,5.,8.,11.};return values[m];}
    void learn(const Obs& o){
        mySamples[t%128]={pos(o.me()),vel(o.me()),t,int(o.me().st)};
        int raw=max(0,t-int(c.delay));
        for(int k=0;k<n;k++)if(k!=seat&&o.p[k].alive){
            Style& style=styles[k];const auto& p=o.p[k];
            if(p.vis&&raw!=style.previous){
                if(style.previous==raw-1&&style.fireOpportunity){
                    style.canFire=style.canFire*.985+1;
                    style.fire=style.fire*.985+(p.st==S_THROW);
                }
                if(style.previous==raw-1&&style.kickOpportunity){
                    style.canKick=style.canKick*.985+1;
                    style.kicks=style.kicks*.985+(p.st==S_KICK);
                }
                double d=(pos(p)-mySamples[raw%128].p).len();
                style.previous=raw;style.fireOpportunity=p.st==S_FREE&&p.hand&&p.tcd==0&&!p.safe&&d<c.range-100;
                style.kickOpportunity=p.st==S_FREE&&!p.safe&&d<c.kick_reach+520;
            }
            for(int i=0;i<c.knives;i++){
                const auto& z=o.kn[k][i];if(z.st!=KN_OUT||z.age!=0)continue;
                int read=raw-int(c.throw_pre+c.delay);
                if(read<0)continue;
                const auto& s=mySamples[read%128];if(s.t!=read||s.v.len()<90)continue;
                V launch=pos(z),u={z.vx/1000.,z.vy/1000.},side=u.side();
                if((s.p-launch).dot(u)<100||std::abs(s.v.dot(side))<65)continue;
                double err[5];for(int j=0;j<5;j++)err[j]=std::abs((s.p+s.v*lead(j)-launch).dot(side));
                if(*std::min_element(err,err+5)>1800)continue;
                for(int j=0;j<5;j++)style.aimLoss[j]=.72*style.aimLoss[j]+.28*min(2.7,err[j]/700.);
                ++style.nShots;
            }
        }
    }
    void possibleThrow(const Obs& o,int k) {
        const auto& e=enemy[k];const Player& q=e.seen;
        if(!e.active||e.age>6||q.tcd>9||q.safe>4||q.hand==0)return;
        if(q.st!=S_FREE&&!(q.st==S_THROWN||q.st==S_KICKED||q.st==S_STUN)||q.timer>7)return;
        if((e.future[0].p-pos(o.me())).len()>c.range+1500)return;
        const auto& style=styles[k];int delay=int(min<i64>(t,c.delay));
        int first=max({-delay,int(q.tcd)-delay,int(q.safe)-delay,q.st==S_FREE?-delay:int(q.timer)-delay});
        for(int offset:{first,first+3}){
            int view=t+offset-delay;V seen=pos(o.me()),v=vel(o.me());
            if(view>=0&&view<=t&&mySamples[view%128].t==view){seen=mySamples[view%128].p;v=mySamples[view%128].v;}
            V start=e.past[int(clamp(delay+offset,0,TRACK-1))].p;
            int model[3]={0,2,style.favorite()};
            for(int z=0;z<3;z++){
                if(z==2&&(model[z]==0||model[z]==2||style.nShots<1))continue;
                V dir=(seen+v*lead(model[z])-start).unit(),a=start;
                double weight=(z==2?.19:.12)*(offset==first?1:.65)*clamp(.63+1.5*style.tendency(),.70,1.45);
                if(style.nShots>1&&model[z]==style.favorite())weight*=1.40;
                int launch=offset+int(c.throw_pre)+1;
                for(int h=launch;h<=min(H,launch+int(c.range/c.knife_v)-1);h++){
                    V b=a+dir*c.knife_v;i64 hx,hy;bool stop=seg_wall(*map,rnd(a.x),rnd(a.y),rnd(b.x),rnd(b.y),hx,hy);
                    if(stop)b={double(hx),double(hy)};addThreat(h,a,b,230,weight,k);a=b;if(stop)break;
                }
            }
        }
    }
    // Predicted blade segments are indexed by impact tick and retain their owner's identity.
    void makeThreats(const Obs& o) {
        for(auto& row:threats)row.clear();
        int delay=int(imin(o.t,c.delay));
        for(int k=0;k<n;k++)if(k!=seat){
            const Opp& e=enemy[k];
            for(int i=0;i<c.knives;i++){
                const Knife& z=o.kn[k][i];
                if(knife_flying(z.st)||z.prime){
                    V dir={z.vx/1000.,z.vy/1000.};
                    trace(k,pos(z),dir,int(z.st),z.left,int(z.prime),1,delay,e,5);
                    if((z.st==KN_BACK||z.prime)&&e.active&&e.age<10){
                        for(int m:{1,2,4,5})trace(k,pos(z),dir,int(z.st),z.left,int(z.prime),1,delay,e,60,m);
                    }
                }
            }
            for(int off:{-2,0,3,7})possibleSweep(o,k,off);
            possibleThrow(o,k);
            if(e.active&&e.age<=2&&e.seen.st==S_THROW&&e.seen.timer>e.age){
                int release=int(e.seen.timer-e.age);
                trace(k,e.past[release].p,aim(e.seen),KN_OUT,c.range,0,release+1,delay,e,100+release*95);
                trace(k,e.past[0].p,aim(e.seen),KN_OUT,c.range,0,release+1,delay,e,70+release*65);
            }
        }
    }
    struct KickWindow {V origin,axis;int victim,impact;double chance;};
    vector<KickWindow> kicksAhead;
    // The enemy's kick direction depends on what they could see before the two-tick windup.
    void predictKicks(const Obs& o){
        kicksAhead.clear();const auto& me=o.me();int delay=int(min<i64>(o.t,c.delay));
        for(int k=0;k<n;k++)if(k!=seat&&enemy[k].active&&enemy[k].age<=3){
            const Opp& e=enemy[k];const auto& p=e.seen;
            if((e.future[0].p-pos(me)).norm2()>5200.*5200.)continue;
            double habit=clamp(styles[k].kicks/styles[k].canKick,.10,.85);
            for(int impact=1;impact<=6;impact++){
                int command=impact-int(c.kick_pre),raw=command+delay;
                const auto& start=e.past[max(0,raw)];
                if((start.st!=S_FREE&&start.st!=S_DASH)||start.safe>0)continue;
                V guess=start.p,observe=pos(me),velocity=vel(me);
                int seen=t+command-delay;
                if(seen>=0&&seen<=t&&mySamples[seen%128].t==seen){
                    observe=mySamples[seen%128].p;velocity=mySamples[seen%128].v;
                }else observe=observe+velocity*max(0,seen-t);
                V axis=(observe+velocity*2.-guess).unit();
                double assumed=(observe+velocity*2.-guess).len();
                double likely=clamp((c.kick_reach+850.-assumed)/1050.,.04,1.);
                if(command>=0&&start.st==S_FREE&&start.left>0)likely*=.7;
                kicksAhead.push_back({guess,axis,k,impact,likely*(.62+.54*habit)});
            }
        }
    }
    double kickExposure(const Body& b,int h,int act,const Obs& o)const{
        if(b.safe||b.st==S_STUN||b.st==S_REWIND||b.amp>c.amp_dur-c.amp_safe)return 0;
        double worst=0;
        for(const auto& z:kicksAhead)if(z.impact==h){
            V delta=b.p-z.origin;double distance=delta.len();
            if(distance>c.kick_reach+300||distance<1||delta.dot(z.axis)<distance*(c.kick_cos/1000.-.16))continue;
            if(wall(z.origin,b.p))continue;
            V u=delta*(1./distance);double odds=clamp((c.kick_reach+260.-distance)/480.,0.,1.);
            double severity=36+86*pushOutcome(b.p,u);
            const Player& foe=enemy[z.victim].seen;
            if(foe.hand&&foe.tcd<h+c.kick_pre+c.kick_post+2)severity+=16;
            if(o.me().wcd<=h+1)severity*=.57;
            if(act==A_KICK&&h>=c.kick_pre&&h<=c.kick_pre+1)severity*=.44;
            worst=max(worst,z.chance*odds*severity/(1.+.15*h));
        }
        return worst;
    }
    V distanceRisk(const Body& b,V prev,int h)const {
        if(b.st==S_REWIND||b.safe>0||b.amp>c.amp_dur-c.amp_safe)return {};
        V risk;
        for(const auto& s:threats[h]){
            V a=s.a-prev,end=s.b-b.p;
            if(std::min(a.x,end.x)>2000||std::max(a.x,end.x)<-2000||
               std::min(a.y,end.y)>2000||std::max(a.y,end.y)<-2000)continue;
            double d=swept(a,end)-c.body_r-c.knife_r;
            double v=d<0?1800+min(600.,-d):d<s.uncertainty?1150*(1-d/max(1.,s.uncertainty))+160:160*clamp(1-(d-s.uncertainty)/500.,0.,1.);
            double& group=s.weight>=.5?risk.x:risk.y;
            group=max(group,v*s.weight/(1+.10*h+.024*h*h));
        }
        return risk;
    }
    V objective(const Obs& o) {
        V me=pos(o.me());double best=-1e20;target=-1;
        for(int k=0;k<n;k++)if(k!=seat&&enemy[k].active){
            const Opp& e=enemy[k]; V p=e.future[0].p;double d=(p-me).len();
            double val=-d+(e.visible?6500:0)-min(6500,e.age*60);
            if(e.future[0].st==S_STUN)val+=1700;
            if(val>best){best=val;target=k;}
        }
        bool ifAmp=o.amp_on||(o.amp_next>=0&&o.amp_next-o.t<min(70.,(me-center).len()/c.run_v+12));
        if(ifAmp&&(target<0||!enemy[target].visible||(me-center).len()<3500||(enemy[target].future[0].p-me).len()>4500))return center;
        if(target<0)return center;
        auto& e=enemy[target];
        if(!e.visible&&e.age>40&&(me-e.last).len()<2500){
            // Visit unsearched ground around the last contact, then expand the search.
            double score=-1e20;V goal=center;
            for(int id=0;id<gx*gy;id+=3)if(valid[id]){
                V q=middle(id);double s=min(1700,t-visits[id])*5-(q-e.last).len()*.34-(q-me).len()*.27;
                if(s>score){score=s;goal=q;}
            }
            return goal;
        }
        return e.future[2].p;
    }
    Aim openPassage(const Obs& o,V from,V goal,bool disconnected)const{
        V delta=goal-from,u=delta.unit();double dist=delta.len();
        if(dist<1250||o.me().st!=S_FREE||o.me().safe||!o.me().hand||o.me().tcd)return {};
        if(target>=0&&enemy[target].visible&&(enemy[target].future[0].p-from).len()<5200)return {};
        i64 hx,hy;
        if(!seg_wall(*map,rnd(from.x),rnd(from.y),rnd(goal.x),rnd(goal.y),hx,hy))return {};
        V impact={double(hx),double(hy)};double range=(impact-from).len();
        if(range>c.range-650)return {};
        V into=impact+u*16;int id=cell(into),obj=map->object(id%gx,id/gx);
        if(obj<0||!o.whp[obj]||o.whp[obj]>9)return {};
        double detour=field[nearest(from)]-dist;
        if(!disconnected&&detour<1200+o.whp[obj]*680&&blockedTicks<15)return {};
        return {u,35.+(o.whp[obj]<=2?14:0),-1};
    }
    Aim shot(V origin,const Obs& o,int pre,V fixed={})const {
        Aim best;
        bool tracking=fixed.norm2()>.1;
        const double radius=c.body_r+c.knife_r;
        for(int k=0;k<n;k++)if(k!=seat&&enemy[k].active&&enemy[k].age<=6){
            const auto& e=enemy[k];const Body& b=e.future[0];double dist=(b.p-origin).len();
            if(dist>c.range+1800)continue;
            std::array<V,MODELS> points,desired;
            std::array<double,MODELS> weight;
            double total=0,freeTravel=0;
            for(int m=0;m<MODELS;m++){
                int hit=int(clamp(pre+dist/c.knife_v,pre+1,TRACK-2));
                for(int j=0;j<2;j++)hit=int(clamp(pre+(e.model[m][hit].p-origin).len()/c.knife_v+.5,pre+1,TRACK-2));
                const auto& p=e.model[m][hit];
                points[m]=p.p-origin;desired[m]=points[m].unit();
                weight[m]=(p.safe||p.st==S_REWIND||p.amp>c.amp_dur-c.amp_safe||points[m].len()>c.range+radius)?0:e.weight[m];
                total+=weight[m];freeTravel+=weight[m]*max(0,hit-max(0,b.left));
            }
            if(total<.03)continue;
            V avg;for(int m=0;m<MODELS;m++)avg=avg+desired[m]*weight[m];
            V rays[MODELS+4];
            for(int m=0;m<MODELS;m++)rays[m]=desired[m];
            rays[MODELS]=avg.unit();
            rays[MODELS+1]=(avg+desired[0]*total).unit();
            rays[MODELS+2]=(avg+desired[2]*total).unit();
            rays[MODELS+3]=(b.p-origin).unit();
            if(tracking)rays[0]=fixed;
            double bestFit=0;V bestDir;
            for(int j=0;j<(tracking?1:MODELS+4);j++){
                V u=rays[j];double fit=0;
                for(int m=0;m<MODELS;m++){
                    double along=points[m].dot(u),err=std::abs(points[m].dot(u.side()));
                    if(along<=0||along>c.range+radius)continue;
                    double chance=clamp(1.-max(0.,err-radius*.42)/(radius*1.18),0.,1.);
                    fit+=weight[m]*chance;
                }
                if(fit<=bestFit)continue;
                if(wall(origin,origin+u*max(0.,min<double>(dist-250,c.range))))continue;
                bestFit=fit;bestDir=u;
            }
            if(bestFit<.01)continue;
            double score=bestFit*(65.-min(25.,freeTravel*1.9));
            if(b.st==S_STUN)score+=bestFit*38;
            else if(b.st==S_THROW||b.st==S_KICK||b.st==S_DASH||b.st==S_KICKED)score+=bestFit*10;
            if(!tracking){
                if(b.st==S_FREE&&dist<2800)score-=17;
                if(e.age>0)score-=4*e.age;
                score-=o.me().hand==1?14:6;
                if(o.me().rcd==0||o.me().wcd==0)score+=4;
            }
            if(score>best.value)best={bestDir,score,k};
        }
        return best;
    }
    // Expected consequences if a kick connects along u. Only the end of a slide can fall.
    double pushOutcome(V p,V u)const {
        double reach=kickTravel;
        V end=p+u*reach;
        bool mightWall=nearWall[cell(p)]||nearWall[cell(p+u*(reach*.45))]||nearWall[cell(end)];
        if(mightWall){
            for(double f:{.18,.42,.65,.82}){
                V q=p+u*(reach*f);
                if(circle_hits_wall(*map,c.body_r,rnd(q.x),rnd(q.y)))return .80;
            }
        }
        if(pit(end))return 1.;
        return 0.;
    }
    double comboPotential(V source,const Body& victim,V direction,const Obs& o,int foe,int later)const{
        Body b=victim;b.st=S_STUN;b.left=int(c.kick_stun);b.v=direction*c.kick_v;
        bool daze=false;int lock=int(c.kick_stun),hitWall=0;
        for(int z=1;z<=c.kick_stun;z++){
            advance(b,{});
            if(b.left>=c.wall_daze&&b.v.norm2()<1){daze=true;hitWall=z;lock=z+int(c.wall_daze);break;}
        }
        bool canUndo=enemy[foe].seen.wcd<=later+c.delay+c.kick_pre+lock;
        if(b.falling)return canUndo?.82:1.65;
        if(daze){
            double flight=(b.p-source).len()/c.knife_v;
            double arrive=max<double>(c.kick_post,o.me().tcd-later-c.kick_pre)+c.throw_pre+flight;
            bool finish=o.me().hand>0&&arrive<lock+.5&&!wall(source,b.p);
            return finish?(canUndo?1.08:1.53):(hitWall<5?.80:.65);
        }
        return .04;
    }
    double assessKick(const Body& me,const Obs& o,int future,V& dir,int* victim=nullptr)const {
        if(me.safe>0)return -1e4;
        Body b=me;b.st=S_KICK;b.left=int(c.kick_pre);
        for(int h=0;h<c.kick_pre;h++)advance(b,{});
        if(b.falling)return -1e4;
        double best=-1e4;
        for(int k=0;k<n;k++)if(k!=seat&&enemy[k].active&&enemy[k].age<6){
            const Opp& e=enemy[k];int h=min(TRACK-1,future+int(c.kick_pre));
            if((e.future[future].p-b.p).len()>c.kick_reach+1800)continue;
            double probability=0,terrain=0;V mean;
            for(int m=0;m<MODELS;m++){
                const Body& q=e.model[m][h],past=e.model[m][h-1];V delta=q.p-b.p;
                if(past.safe||past.amp>c.amp_dur-c.amp_safe||past.st==S_STUN||past.st==S_REWIND)continue;
                double d=delta.len();
                if(d>c.kick_reach+200||wall(b.p,q.p))continue;
                double pHit=e.weight[m]*clamp(.5+(c.kick_reach-d)/340.,0.,1.);
                V u=delta.unit();mean=mean+u*pHit;probability+=pHit;
                if(pHit>0)terrain+=pHit*(faceOff?comboPotential(b.p,q,u,o,k,future):pushOutcome(q.p,u));
            }
            if(probability<.18)continue;
            bool canPunish=e.seen.hand&&e.seen.tcd<=c.delay+2;
            for(int i=0;i<c.knives;i++)if(o.kn[k][i].st==KN_BACK||o.kn[k][i].prime)canPunish=true;
            double stationary=(pos(e.seen)-b.p).len();
            if(me.amp<=c.amp_dur-c.amp_safe&&e.seen.st==S_FREE&&stationary>c.kick_reach+60&&canPunish&&probability<.85)continue;
            double stun= e.future[future].st==S_THROW?20:0;
            double ammo=(o.me().hand&&o.me().tcd<=future+int(c.kick_pre+c.kick_post))?1.:.56;
            double value=probability*(70+stun)+terrain*(78*ammo)-(1-probability)*66;
            if(value>best){best=value;dir=mean.unit();if(victim)*victim=k;}
        }
        return best;
    }
    struct BladeScore {double value=0;bool caught=false;double recovery=0;};
    BladeScore returnScore(const Obs& o,int index,const V* owner,int prime,bool rewind)const{
        const Knife& z=o.my_knives()[index];
        V q=pos(z),dir={z.vx/1000.,z.vy/1000.};int state=rewind?KN_BACK:int(z.st);
        double left=z.left;double hits[MAXP][MODELS]={};bool caught=false;int catchAt=0;
        int horizon=rewind?min(H,15):H;
        for(int h=1;h<=horizon;h++){
            if(prime>0&&--prime==0)state=KN_BACK;
            if(state==KN_GROUND){if(!prime)break;continue;}
            V next;
            if(state==KN_OUT){double sp=min(left,double(c.knife_v));next=q+dir*sp;left-=sp;}
            else if(state==KN_BACK){
                V v=owner[h]-q;double sp=rewind&&h<c.rewind_dur?c.rewind_kv:c.recall_v;
                next=q+v.unit(min(sp,v.len()));
            }else break;
            i64 hx,hy;bool blocked=seg_wall(*map,rnd(q.x),rnd(q.y),rnd(next.x),rnd(next.y),hx,hy);
            if(blocked)next={double(hx),double(hy)};
            if(state==KN_BACK){
                double discount=rewind?1./(1.+.13*max(0,h-2)):1./(1.+.035*h);
                for(int k=0;k<n;k++)if(enemy[k].active&&enemy[k].age<5){
                    const auto& e=enemy[k];
                    for(int m=0;m<MODELS;m++){
                        const Body& b=e.model[m][h];if(b.safe||b.st==S_REWIND||b.amp>c.amp_dur-c.amp_safe)continue;
                        V aa=q-e.model[m][h-1].p,bb=next-b.p;
                        if(min(aa.x,bb.x)>1200||max(aa.x,bb.x)<-1200||min(aa.y,bb.y)>1200||max(aa.y,bb.y)<-1200)continue;
                        double d=swept(aa,bb),radius=c.body_r+c.knife_r;
                        double chance=clamp(1.-max(0.,d-radius*.53)/(radius*1.05),0,1);
                        hits[k][m]=max(hits[k][m],chance*discount);
                    }
                }
            }
            q=next;
            if(blocked||(state==KN_OUT&&left<=0)){state=KN_GROUND;if(!prime)break;}
            else if(state==KN_BACK&&(q-owner[h]).len()<=c.catch_r){caught=true;catchAt=h;break;}
        }
        double result=0;
        for(int k=0;k<n;k++)if(enemy[k].active&&enemy[k].age<5){
            double expected=0;for(int m=0;m<MODELS;m++)expected+=enemy[k].weight[m]*hits[k][m];
            if(enemy[k].future[0].st==S_STUN)expected*=1.18;
            result+=expected;
        }
        double recovery=0;
        if(caught)recovery=1./(1.+.037*catchAt);
        else if(n==2&&state==KN_BACK&&!wall(q,owner[horizon])){
            double eta=horizon+(owner[horizon]-q).len()/c.recall_v;
            recovery=.86/(1.+.037*eta);
        }
        return {result,caught,recovery};
    }
    // Each candidate movement gives the returning blades a different destination at every tick.
    double steerKnives(const Obs& o,const V* path,int& slot)const {
        const auto& me=o.me();double value=0,best=-1e20;slot=-1;
        for(int i=0;i<c.knives;i++){
            const Knife& z=o.my_knives()[i];
            if(z.st==KN_HAND||z.st==KN_GONE)continue;
            if(z.st==KN_BACK||z.prime){
                BladeScore r=returnScore(o,i,path,int(z.prime),false);value+=r.value*73+(r.caught?2:0)+(n==2?r.recovery*(me.hand==0?24:me.hand==1?13:4):0);continue;
            }
            if(me.st!=S_FREE||me.rcd)continue;
            BladeScore r=returnScore(o,i,path,int(c.recall_delay+1),false);
            double quality=r.value*63+(r.caught?6:0)+(n==2?r.recovery*(me.hand==0?33:me.hand==1?21:6):0);
            if(me.hand==0)quality+=n==2?3.+10.*r.recovery:13.;
            if(z.st==KN_OUT&&me.wcd<15&&me.hand>0)quality-=17;
            if(quality>best){best=quality;slot=i;}
        }
        if(best<2){slot=-1;}
        else value+=best;
        return value;
    }
    double sweepValue(const Obs& o)const {
        const Player& p=o.me();if(p.wcd||p.rw_on||pit({double(p.rwx),double(p.rwy)}))return -1000;
        V path[H+1];Body b=body(p);b.st=S_REWIND;b.left=int(c.rewind_dur);path[0]=b.p;
        for(int h=1;h<=H;h++){advance(b,{},&p);path[h]=b.p;}
        double sum=0,largest=0;
        for(int i=0;i<c.knives;i++){
            if(o.my_knives()[i].st==KN_HAND||o.my_knives()[i].st==KN_GONE)continue;
            double score=returnScore(o,i,path,0,true).value;
            sum+=score;largest=max(largest,score);
        }
        return 100*(.78*largest+.22*sum);
    }
    struct Candidate {Action action;V move;double prior,risk;V follow{};int turn=30;int lethal=0;};
    struct PathCost {double hard=0,soft=0,total=0,pit=0;};
    void addCost(PathCost& cost,const Body& b,V previous,int h)const{
        if(b.falling){cost.pit=max(cost.pit,4000./(1.+.06*h+.012*h*h));return;}
        V r=distanceRisk(b,previous,h);
        cost.hard=max(cost.hard,r.x);cost.soft=max(cost.soft,r.y);cost.total+=.055*r.x+.035*r.y;
    }
    double pathCost(const PathCost& r)const{return r.pit+r.hard+.76*r.soft+r.total;}
    void escapePlans(const Obs& o,vector<Candidate>& pool)const {
        if(o.me().st==S_REWIND||pool.empty())return;
        V me=pos(o.me());bool near=false;
        for(int h=1;h<=12&&!near;h++)for(const auto& s:threats[h])if((s.a-me).norm2()<std::pow(1850.+h*c.run_v,2)){near=true;break;}
        if(!near)return;
        vector<int> order;
        for(int i=0;i<int(pool.size());i++)if(pool[i].risk>43)order.push_back(i);
        std::sort(order.begin(),order.end(),[&](int x,int y){
            return pool[x].prior+.80*pool[x].risk>pool[y].prior+.80*pool[y].risk;
        });
        int count[4]={};int tried=0;vector<Candidate> examined;
        for(int index:order){
            Candidate cdr=pool[index];int act=int(cdr.action.act);
            if(count[act]>=(act==A_NONE?6:act==A_THROW?4:1))continue;
            bool close=false;for(const auto& q:examined)if(q.action.act==act&&(q.move-cdr.move).norm2()<.22)close=true;
            if(close)continue;
            examined.push_back(cdr);++count[act];if(++tried>12)break;
            Body b=body(o.me());
            if(act==A_KICK){b.st=S_KICK;b.left=int(c.kick_pre);}
            if(act==A_THROW){b.st=S_THROW;b.left=int(c.throw_pre);}
            if(act==A_DASH){b.st=S_DASH;b.left=int(c.dash_pre+c.dash_t+c.dash_post);b.dir=cdr.move;}
            int turn=3;PathCost prefix;
            for(int h=1;h<=turn;h++){V prev=b.p;advance(b,cdr.move,&o.me());addCost(prefix,b,prev,h);}
            if(b.falling||pathCost(prefix)>cdr.risk-35)continue;
            double best=cdr.risk;V follow=cdr.move;
            for(int j=-1;j<24;j+=3){
                V d=j<0?V{}:compass[j%24];
                Body next=b;PathCost cost=prefix;
                for(int h=turn+1;h<=H;h++){
                    V prev=next.p;advance(next,d,&o.me());addCost(cost,next,prev,h);
                    if(next.falling||pathCost(cost)>=best)break;
                }
                double v=pathCost(cost)+6+5*(1.-d.dot(cdr.move));
                if(v<best){best=v;follow=d;}
            }
            if(best+30<cdr.risk){
                cdr.prior+=.89*(cdr.risk-best)-8;cdr.risk=best;cdr.follow=follow;cdr.turn=turn;pool.push_back(cdr);
            }
        }
    }

    Player ownHistory[4]; Knife knifeHistory[4][MAXK]; Action actionHistory[4];
    int historyTick[4]={-10,-10,-10,-10};
    Action save(const Obs& o,Action a){
        int idx=int(o.t%4);ownHistory[idx]=o.me();historyTick[idx]=int(o.t);
        std::copy(o.my_knives(),o.my_knives()+MAXK,knifeHistory[idx]);actionHistory[idx]=a;return a;
    }
    V safeMove(const Game& g,V p,V v)const{
        if(v.norm2()<.01)return {};
        V test=p+v*(c.run_v*2);
        if(!pit(test)&&!circle_hits_wall(g.M(),c.body_r,rnd(test.x),rnd(test.y)))return v;
        for(V u:{v.side(),v.side()*-1.,v*-1.}){
            test=p+u*(c.run_v*2);
            if(!pit(test)&&!circle_hits_wall(g.M(),c.body_r,rnd(test.x),rnd(test.y)))return u;
        }
        return {};
    }
    V evadeSim(const Game& g,int id,V course,double& hazard)const{
        const auto& p=g.p[id];V me=pos(p);double soon=8;
        V start,ray;hazard=0;
        auto consider=[&](V q,V v,int delay,double range){
            V posAt=me+course*(c.run_v*delay);V r=q-posAt,relative=v-course*c.run_v;
            double flight=-r.dot(relative)/(relative.norm2()+1),when=flight+delay;
            if(flight<-.25||when>soon||flight*v.len()>range+450)return;
            double miss=(r+relative*flight).len();
            double locked=swept(q-me,q+v*min(7.,max(0.,range/(v.len()+1)))-me);
            if(locked<c.body_r+c.knife_r+200&&when<=6)hazard=max(hazard,(7.-when)/6.);
            if(miss>c.body_r+c.knife_r+430)return;
            start=q;ray=v;soon=max(.1,when);
        };
        for(int k=0;k<n;k++)if(k!=id){
            const Player& owner=g.p[k];
            if(owner.st==S_THROW&&owner.timer<=c.throw_pre-c.delay&&owner.alive&&!owner.unknown){
                V launch=pos(owner)+vel(owner)*min<i64>(2,owner.timer);
                consider(launch,aim(owner)*c.knife_v,int(owner.timer),c.range);
            }
            for(int i=0;i<c.knives;i++){
                const Knife& z=g.kn[k][i];if(!knife_flying(z.st))continue;
                V q=pos(z);
                V v=z.st==KN_OUT?V{z.vx/1000.,z.vy/1000.}*c.knife_v:(pos(owner)-q).unit(owner.rw_on?c.rewind_kv:c.recall_v);
                consider(q,v,0,z.st==KN_OUT?double(z.left):(pos(owner)-q).len());
            }
        }
        if(soon>=8)return safeMove(g,me,course);
        V perp=ray.unit().side();V best=course;double high=-1e20;
        for(V v:{perp,perp*-1.,course}){
            V desired=safeMove(g,me,v),first=p.st==S_FREE?desired*c.run_v:vel(p);
            V end=me+first+desired*(c.run_v*max(0.,soon-1.));
            double score=std::abs((end-start).dot(perp))+95*desired.dot(course);
            if(pit(end))score-=580;if(wall(me,end))score-=450;
            if(score>high){high=score;best=desired;}
        }
        return best;
    }
    struct Frame {Body agent[MAXP];};
    void recordFrame(Frame& f,const Game& g)const{
        for(int k=0;k<n;k++)f.agent[k]=body(g.p[k]);
    }
    Body delayedActor(const Game& g,int victim,int mode,const Frame* frame)const{
        Body q=body(g.p[victim]);
        if(!faceOff||mode==1)return q;
        if(frame)q=frame->agent[victim];
        else{
            int seen=int(g.t-c.delay);
            if(victim==seat&&seen>=0&&seen<=t&&mySamples[seen%128].t==seen){
                const auto& v=mySamples[seen%128];q.p=v.p;q.v=v.v;q.st=v.st;
            }else if(victim!=seat&&g.t<=t){
                const auto& v=enemy[victim];q.p=v.past[int(clamp(g.t-t+int(c.delay),0,TRACK-1))].p;
            }else q.p=q.p-q.v*c.delay;
        }
        if(q.st==S_FREE||q.st==S_THROW||q.st==S_THROWN){
            V predict=q.p+q.v*(mode==0?2.:mode==3?1.:0.);
            if(!wall(q.p,predict)&&!pit(predict))q.p=predict;
        }
        return q;
    }
    bool simSweep(const Game& g,int k,int victim,int mode)const{
        const Player& p=g.p[k];const Player& q=g.p[victim];
        if(p.wcd||p.rw_on||p.hn<1||q.rw_on||q.safe>2||q.amp>c.amp_dur-c.amp_safe+2)return false;
        if(pit({double(p.hx[0]),double(p.hy[0])}))return false;
        V anchor[6];int length=min<int>(5,c.rewind_dur);
        for(int h=1;h<=length;h++){
            double index=(p.hn-1)*(1.-double(h)/c.rewind_dur);int j=int(index),b=min<int>(j+1,p.hn-1);
            anchor[h]={p.hx[j]+(p.hx[b]-p.hx[j])*(index-j),p.hy[j]+(p.hy[b]-p.hy[j])*(index-j)};
        }
        for(int i=0;i<c.knives;i++){
            const Knife& z=g.kn[k][i];if(z.st==KN_HAND||z.st==KN_GONE)continue;
            V blade=pos(z);if((blade-pos(q)).norm2()>8800.*8800.)continue;
            V foe=pos(q),v=vel(q);
            for(int h=1;h<=length;h++){
                V delta=anchor[h]-blade;V next=blade+delta.unit(min<double>(delta.len(),c.rewind_kv));
                V end=foe+v;
                if(swept(blade-foe,next-end)<c.body_r+c.knife_r-(mode==3?100:215)&&!wall(blade,next))return true;
                if((next-anchor[h]).len()<c.catch_r||wall(blade,next))break;
                foe=end;blade=next;if(q.st==S_STUN)v=v*(c.kick_keep/1000.);
            }
        }
        return false;
    }
    Action policy(const Game& g,int k,int mode,int h,V preferred,bool hero,const Frame* frame=nullptr)const{
        const auto& p=g.p[k];Action a;if(!p.alive||p.unknown)return a;
        int victim=-1;double near=1e30;
        for(int z=0;z<n;z++)if(z!=k&&g.p[z].alive&&!g.p[z].unknown){
            double dd=(pos(g.p[z])-pos(p)).norm2();
            if(dd<near){near=dd;victim=z;}
        }
        if(victim<0)return a;
        if(faceOff&&(!hero&&mode==3||hero&&mode==1&&h>3)&&(h<=5||h%3==0)&&simSweep(g,k,victim,mode)){
            a.skill=SK_REWIND;return a;
        }
        const auto& e=g.p[victim];Body assumed=delayedActor(g,victim,mode,frame);V dr=assumed.p-pos(p);double d=dr.len();V u=dr.unit(),drive=preferred;
        if(!hero){
            V observed=vel(enemy[k].seen).unit();
            if(mode==0)drive=observed;
            else{
                drive=(d>2450?u:(u*.4+u.side()*(observed.dot(u.side())<0?-.9:.9))).unit();
                if(e.st==S_STUN&&d<3000)drive=u;
                if(h<2&&p.st!=S_STUN)drive=observed;
                if(mode==2){drive=p.st==S_THROW?V{}:observed;}
                if(mode==3){V strafe=u.side()*(observed.dot(u.side())>=0?1.:-1.);drive=(u*clamp((d-3100)/2000.,-.8,.9)+strafe*.8).unit();}
            }
        }
        double hazard=0;
        if(h>=2&&p.amp<=c.amp_dur-c.amp_safe&&p.safe==0)drive=evadeSim(g,k,drive,hazard);
        else drive=safeMove(g,pos(p),drive);
        a.mx=rnd(drive.x*1000);a.my=rnd(drive.y*1000);
        if(faceOff&&!hero&&h>=0&&mode==2&&!p.wcd&&p.st==S_STUN&&p.timer>5&&p.hn>0&&!pit({double(p.hx[0]),double(p.hy[0])})){
            if((p.vx==0&&p.vy==0&&e.hand&&e.tcd<5)||(vel(p).len()>140&&pushOutcome(pos(p),vel(p).unit())>=.95)){a.skill=SK_REWIND;return a;}
        }
        if((p.st!=S_FREE&&!g.dash_moving(p))||p.safe)return a;
        if(!hero&&h<0&&(mode==0||(mode==3&&h<-1)))return a;
        V ep=assumed.p+assumed.v*(assumed.st==S_FREE?1.5:.7);
        V kickAt=pos(p);if(g.dash_moving(p))kickAt=kickAt+vel(p)*1.;
        if(e.st==S_FREE&&e.timer>0&&h<=0)ep=pos(e);
        bool canKick=e.st!=S_STUN&&!e.safe&&!e.rw_on&&e.amp<=c.amp_dur-c.amp_safe;
        if(canKick&&(hazard<.5||hero||mode==1)&&(ep-kickAt).len()<c.kick_reach-45&&!wall(kickAt,ep)){
            a.act=A_KICK;u=(ep-kickAt).unit();
        }else if((hazard<.75||mode==1)&&p.st==S_FREE&&p.hand&&!p.tcd&&d<c.range+100&&(!hero||e.st==S_STUN||e.st==S_THROW||e.st==S_KICKED)){
            double flight=d/c.knife_v+c.throw_pre;V lead=vel(e)*min(flight,mode==2?0.:mode?5.:2.);
            if(e.st==S_STUN&&!faceOff)lead=vel(e)*min(4.7,double(e.timer)*.7);
            if(e.st==S_STUN&&faceOff){
                Body prey=body(e);int ticks=int(clamp(flight,1,15));
                for(int j=0;j<ticks;j++)advance(prey,{});
                lead=prey.p-pos(e);
            }
            if(e.st==S_KICKED||e.st==S_KICK)lead={};
            V predicted=assumed.p+lead;
            if(!hero&&victim==seat&&mode!=1){
                int view=int(g.t-c.delay);V observed=pos(e)-vel(e)*c.delay,velocity=vel(e);
                if(frame){observed=frame->agent[victim].p;velocity=frame->agent[victim].v;}
                else if(view>=0&&view<=t&&mySamples[view%128].t==view){observed=mySamples[view%128].p;velocity=mySamples[view%128].v;}
                if(e.st==S_STUN)predicted=pos(e)+lead;
                else if(mode==2)predicted=observed;
                else predicted=observed+velocity*Bot::lead(styles[k].favorite());
            }
            if(!wall(pos(p),predicted)){a.act=A_THROW;u=(predicted-pos(p)-drive*(c.run_v*(mode==2?.3:1.6))).unit();}
        }
        a.ax=rnd(u.x*1000);a.ay=rnd(u.y*1000);
        if(!hero&&p.st==S_FREE&&p.rcd==0)
            for(int i=0;i<c.knives;i++)if(g.kn[k][i].st==KN_GROUND){a.skill=SK_RECALL;a.arg=i;break;}
        return a;
    }
    double evidence[4]={};
    double stateError(const Game& g,const Player& actual,const Knife* blades)const{
        const Player& model=g.p[seat];
        double mismatch=(model.alive!=actual.alive?80.:0.)+(model.st!=actual.st?16.:0.);
        mismatch+=min(20.,(pos(model)-pos(actual)).len()/55.);
        for(int i=0;i<c.knives;i++){
            const Knife& predicted=g.kn[seat][i];
            if(predicted.st!=blades[i].st)mismatch+=9.;
            else if(knife_flying(predicted.st))mismatch+=min(8.,(pos(predicted)-pos(blades[i])).len()/75.);
        }
        if(faceOff&&!g.p[lastOpponent].alive)mismatch+=70.;
        return mismatch;
    }
    // Replay known inputs across the observation delay, then restore our exact present state.
    Game belief(const Obs& o,int mode,bool retry=true){
        evidence[mode]=0;
        Game g(info(),o);int delay=int(min<i64>(min<i64>(o.t,c.delay),3));
        int idx=(t-delay)%4;bool known=historyTick[idx]==t-delay;
        if(!known)delay=0;
        if(delay){
            g.t-=delay;g.p[seat]=ownHistory[idx];g.p[seat].team=info().team[seat];
            std::copy(knifeHistory[idx],knifeHistory[idx]+MAXK,g.kn[seat]);
        }
        for(int k=0;k<n;k++)if(k!=seat&&g.p[k].unknown&&enemy[k].active&&enemy[k].age<=7){
            auto& p=g.p[k];const auto& e=enemy[k];auto team=p.team;p=e.seen;p.team=team;
            const Body& est=e.past[0];p.x=rnd(est.p.x);p.y=rnd(est.p.y);p.st=est.st;p.timer=est.left;
            p.vx=rnd(est.v.x);p.vy=rnd(est.v.y);p.unknown=0;p.vis=1;
        }
        for(int k=0;k<n;k++)if(k!=seat&&!g.p[k].unknown&&enemy[k].visible){
            const auto& p=enemy[k].seen;auto& q=g.p[k];q.hn=p.hn;
            for(int j=0;j<p.hn;j++){q.hx[j]=p.hx[j];q.hy[j]=p.hy[j];}
            q.rwx=p.rwx;q.rwy=p.rwy;
        }
        for(int i=0;i<delay;i++){
            Action acts[MAXP];acts[seat]=actionHistory[(idx+i)%4];
            for(int k=0;k<n;k++)if(k!=seat)acts[k]=policy(g,k,mode,i-delay,{},false);
            g.over=false;g.step(acts);
            int next=(idx+i+1)%4;bool last=i+1==delay;
            const Player& actual=last?o.me():ownHistory[next];
            if(faceOff)evidence[mode]+=stateError(g,actual,last?o.my_knives():knifeHistory[next]);
        }
        if(!faceOff&&retry&&mode!=0&&(!g.p[seat].alive||(g.p[seat].st==S_STUN&&o.me().st!=S_STUN)))return belief(o,mode==3?0:3,mode!=3);
        for(int i=0;i<o.nobj;i++)g.whp[i]=o.whp[i];++g.wver;
        g.p[seat]=o.me();g.p[seat].team=info().team[seat];
        std::copy(o.my_knives(),o.my_knives()+MAXK,g.kn[seat]);
        if(n==2){int foe=1-seat;if(g.p[foe].st==S_STUN)g.p[foe].kicked_by=seat;}
        g.t=o.t;g.over=false;g.amp_on=o.amp_on;g.amp_next=o.amp_next;
        (void)g.LM(); // Share the current immutable wall layout between candidate simulations.
        return g;
    }
    double rollout(Game g,const Obs& o,const Candidate& cand,int mode,int& fatal)const {
        fatal=0;
        double loss=0,reward=0;bool gotHit=false,landed=false,acquired=false;
        int steps=faceOff?16:11;Frame history[3];
        for(int h=0;h<steps;h++){
            const Frame* delayed=nullptr;
            if(faceOff){recordFrame(history[h%3],g);if(h>=2)delayed=&history[(h+1)%3];}
            Action acts[MAXP];
            for(int k=0;k<n;k++)acts[k]=k==seat&&h==0?cand.action:policy(g,k,mode,h,h>=cand.turn?cand.follow:cand.move,k==seat,delayed);
            g.over=false;g.step(acts);
            const auto& p=g.p[seat];
            if(!p.alive){
                fatal=h<=2?2:h<=5?1:0;
                reward+=p.score*(h<=5?28:17);
                double dis=1./(1.+.055*h);
                loss+=dis*(h<=5?225:135)*(o.me().wcd<=h&&o.me().wcd>=0?.70:1.);
                if(p.cause==K_FALL&&p.killer<0)loss+=100;
                break;
            }
            if(faceOff&&h<9&&(p.st==S_STUN||landed))steps=25;
            if(p.st==S_STUN&&o.me().st!=S_STUN&&!gotHit){
                loss+=(p.timer>=c.wall_daze||pushOutcome(pos(p),vel(p).unit())>.5?100:65)/(1.+h*.06);gotHit=true;
            }
            for(int k=0;k<n;k++)if(k!=seat&&g.p[k].kicked_by==seat&&!landed){
                const Player& q=g.p[k];double bad=pushOutcome(pos(q),vel(q).unit());
                reward+=(45+bad*43)/(1.+h*.06);landed=true;
            }
            if(p.amp>0&&o.me().amp==0&&!acquired){reward+=85;acquired=true;}
            if(h==steps-1&&o.amp_on)reward+=1.8*(p.hold-o.me().hold);
            if(g.p[seat].score>0){reward+=g.p[seat].score*(h<=5?32:20);break;}
        }
        return reward-loss;
    }
    V leadFromRollout(Game g,const Candidate& cand,int variant)const{
        const Player& me=g.p[seat];V original={cand.action.ax/1000.,cand.action.ay/1000.};
        int foe=-1;double lowest=1e20;
        for(int k=0;k<n;k++)if(k!=seat&&g.p[k].alive&&!g.p[k].unknown){
            V dr=pos(g.p[k])-pos(me);double d=dr.len();if(d>c.range+1500)continue;
            double v=std::abs(dr.dot(original.side()))+.05*d+(dr.dot(original)<0?8000:0);
            if(v<lowest){lowest=v;foe=k;}
        }
        if(foe<0)return original;
        V launch=pos(me),result=original;double error=1e30;int release=-1;
        for(int h=0;h<18;h++){
            Action acts[MAXP];for(int k=0;k<n;k++)acts[k]=k==seat&&h==0?cand.action:policy(g,k,variant,h,cand.move,k==seat);
            int oldState=int(g.p[seat].st);g.over=false;g.step(acts);
            if(!g.p[seat].alive||!g.p[foe].alive)break;
            if(release<0&&oldState==S_THROW&&g.p[seat].st==S_THROWN){launch=pos(g.p[seat]);release=h;}
            if(release<0||h<=release)continue;
            V targetPos=pos(g.p[foe]),dr=targetPos-launch;
            double miss=std::abs(dr.len()-(h-release-.35)*c.knife_v);
            if(miss<error&&!wall(launch,targetPos)){error=miss;result=dr.unit();}
            if(miss>error+1500&&h>release+2)break;
        }
        return result;
    }
    // Shortlist distinct actions, simulate four opponent responses, and include the worst outcome.
    Candidate refine(const Obs& o,const vector<Candidate>& all,Candidate incumbent){
        if(all.size()<2||target<0||enemy[target].age>7||(enemy[target].future[0].p-pos(o.me())).len()>7200)return incumbent;
        vector<Candidate> ranked=all;
        std::stable_sort(ranked.begin(),ranked.end(),[](const Candidate&a,const Candidate&b){return a.prior>b.prior;});
        vector<Candidate> shortList;
        int used[4]={};
        for(const Candidate& e:ranked){
            int type=int(e.action.act);if(used[type]>=(type==A_NONE?5:type==A_THROW?4:2))continue;
            if(e.prior<ranked[0].prior-200)continue;
            bool similar=false;for(const auto& s:shortList)if(e.action.act==s.action.act&&(e.move-s.move).norm2()<.35&&(!faceOff||type!=A_THROW||std::abs(e.action.ax-s.action.ax)+std::abs(e.action.ay-s.action.ay)<140)){similar=true;break;}
            if(!similar){shortList.push_back(e);++used[type];}
        }
        if(shortList.size()<2)return incumbent;
        std::array<Game,4> roots={belief(o,0),belief(o,1),belief(o,2),belief(o,3)};
        int fit=int(std::min_element(evidence,evidence+4)-evidence);
        auto scenario=[&](int m)->const Game&{
            return roots[evidence[m]>evidence[fit]+9.?fit:m];
        };
        const Game &ga=scenario(0),&gb=scenario(1),&gc=scenario(2),&gd=scenario(3);
        int initial=int(shortList.size());bool corrected=false,paired=false;
        for(int i=0;i<initial;i++){
            Candidate e=shortList[i];int act=int(e.action.act);
            if(!faceOff&&act==A_THROW&&!corrected){
                corrected=true;
                V orig={e.action.ax/1000.,e.action.ay/1000.};
                V u=leadFromRollout(ga,e,0),v=leadFromRollout(gb,e,1),w=leadFromRollout(gd,e,3);
                for(V alternative:{u,(v+w).unit(),(orig+u+v+w).unit()}){
                    if(alternative.dot(orig)>.9995||alternative.dot(orig)<.68)continue;
                    Candidate shot=e;shot.action.ax=rnd(alternative.x*1000);shot.action.ay=rnd(alternative.y*1000);
                    shot.prior-=4+14*(1.-alternative.dot(orig));shortList.push_back(shot);
                }
            }
            if(!faceOff&&act==A_KICK&&!paired&&o.me().st==S_FREE&&!o.me().rcd){
                paired=true;
                for(int j=0;j<c.knives;j++){
                    const Knife& z=o.my_knives()[j];if(z.prime||(z.st!=KN_GROUND&&z.st!=KN_OUT)||(e.action.skill==SK_RECALL&&e.action.arg==j))continue;
                    Candidate pair=e;pair.action.skill=SK_RECALL;pair.action.arg=j;pair.prior-=3;shortList.push_back(pair);
                }
            }
        }
        double high=-1e30;
        for(const Candidate& e:shortList){
            int a,b,c,d;
            double va=rollout(ga,o,e,0,a),vb=rollout(gb,o,e,1,b);
            double vc=rollout(gc,o,e,2,c);
            double vd=rollout(gd,o,e,3,d);double rate=styles[target].tendency();
            double score=e.prior+.26*va+(.25-.10*rate)*vb+(.20+.10*rate)*vc+.21*vd+.40*min({va,vb,vc,vd});
            if(score>high){high=score;incumbent=e;incumbent.lethal=a+b+c+d;}
        }
        return incumbent;
    }
    int dodgeHeadings(const Body& me,V* out,int count)const{
        struct Lane {V ray;double score;};std::array<Lane,3> chosen{};
        for(int h=1;h<=10;h++)for(const Segment& blade:threats[h]){
            V travel=blade.b-blade.a;
            if(travel.norm2()<200.*200.)continue;
            V current=me.p+me.v*min(h-1,4),next=me.p+me.v*min(h,4);
            double miss=swept(blade.a-current,blade.b-next);
            if(miss>1250+blade.uncertainty)continue;
            double score=(1.5-min(1.35,miss/(1050.+blade.uncertainty)))*blade.weight/(1.+.24*h);
            if(score<.07)continue;
            V ray=travel.unit();int at=-1;
            for(int j=0;j<3;j++)if(chosen[j].score>0&&std::abs(ray.dot(chosen[j].ray))>.91){at=j;break;}
            if(at<0)at=int(std::min_element(chosen.begin(),chosen.end(),[](const Lane& a,const Lane& b){return a.score<b.score;})-chosen.begin());
            if(chosen[at].score<score)chosen[at]={ray,score};
        }
        for(const Lane& lane:chosen)if(lane.score>.07)for(double sign:{-1.,1.}){
            V v=lane.ray.side()*sign;bool repeat=false;
            for(int i=0;i<count;i++)if((out[i]-v).norm2()<.007)repeat=true;
            if(!repeat)out[count++]=v;
        }
        return count;
    }
    Action decide(const Obs& o) {
        Action out;t=int(o.t);map=&info().M();
        const Player& p=o.me();if(!p.alive)return save(o,out);
        if(oldHp.empty())oldHp.assign(o.whp,o.whp+o.nobj);
        else{
            bool broken=false;for(int i=0;i<o.nobj;i++){if(oldHp[i]&&!o.whp[i])broken=true;oldHp[i]=o.whp[i];}
            if(broken)grid();
        }
        int living=0;lastOpponent=-1;for(int k=0;k<n;k++)if(k!=seat&&o.p[k].alive){++living;lastOpponent=k;}
        faceOff=living==1;
        learn(o);predict(o);if(p.st==S_REWIND)return save(o,out);makeThreats(o);if(faceOff)predictKicks(o);
        Body me=body(p);V dest=objective(o);
        int id=cell(me.p);for(int dy=-3;dy<=3;dy++)for(int dx=-3;dx<=3;dx++){
            int x=id%gx+dx,y=id/gx+dy;if(map->inside(x,y))visits[y*gx+x]=t;
        }
        navigate(dest,me.p);gapDir={};
        if((me.p-stallPos).len()>720){stallPos=me.p;blockedTicks=0;}else ++blockedTicks;
        bool disconnected=field[nearest(me.p)]>=1e7;
        bool navigating=disconnected||((me.p-dest).len()>2100&&wall(me.p,dest));
        if(disconnected||(blockedTicks>16&&navigating))narrowRoute(o,dest);
        bool specialMap=disconnected||blockedTicks>55;
        bool followRoute=(faceOff||specialMap)&&navigating&&(navPoint-dest).len()>500;
        V nav=(navPoint-me.p).unit(), enemyDir=target>=0?(enemy[target].future[0].p-me.p).unit():nav;
        bool visible=target>=0&&enemy[target].age<20;
        bool ampGoal=(dest-center).norm2()<100&&o.amp_on;
        double dist=target>=0?(enemy[target].future[0].p-me.p).len():10000;
        double ideal=faceOff?1350:3400;
        if(n==2&&visible&&p.hand&&p.tcd<9){
            const auto& foe=enemy[target].seen;bool returning=false;
            for(int i=0;i<c.knives;i++)if(o.kn[target][i].st==KN_BACK||o.kn[target][i].prime)returning=true;
            if(!foe.hand&&!returning&&foe.wcd>12&&foe.rcd>6)ideal=3300;
        }
        if(p.amp>c.amp_dur-c.amp_safe)ideal=1100;
        if(visible&&enemy[target].future[0].st==S_STUN)ideal=2200;
        V directions[48];int nd=0;
        for(int i=0;i<24;i+=2)directions[nd++]=compass[i];
        directions[nd++]=nav;directions[nd++]=enemyDir;directions[nd++]=enemyDir.side();directions[nd++]=enemyDir.side()*-1;
        directions[nd++]=planned;directions[nd++]={};
        directions[nd++]=(enemyDir*.65+enemyDir.side()*.76);directions[nd++]=(enemyDir*.65-enemyDir.side()*.76);
        directions[nd++]=enemyDir.side()*.50;directions[nd++]=enemyDir.side()*-.50;
        // A full-speed 18-tick plan can overshoot the capture disk. When stalled just
        // outside it, also evaluate a slow approach that stays in range long enough.
        double toOrb=(center-me.p).len();
        if(ampGoal&&blockedTicks>14&&toOrb>c.amp_r&&toOrb<1.75*c.amp_r){
            double pace=clamp((toOrb-.45*c.amp_r)/(10.*c.run_v),.04,.65);
            directions[nd++]=(center-me.p).unit(pace);
        }
        if(!faceOff)nd=dodgeHeadings(me,directions,nd);
        bool flick=p.st==S_DASH&&p.timer>c.dash_post&&p.timer<=c.dash_post+c.dash_t;
        V kickDir; double kick=(p.st==S_FREE||flick)?assessKick(me,o,0,kickDir):-1e4;
        double best=-1e20,bestRisk=1e20;V bestDir=planned;Action selected;
        vector<Candidate> pool;pool.reserve(56);
        bool danger=false;for(int h=1;h<=H;h++)if(!threats[h].empty())danger=true;
        Aim breach=(faceOff||specialMap)?openPassage(o,me.p,dest,disconnected):Aim{};
        auto option=[&](int act,V move,double bonus,bool tempt=false){
            Body b=me;Action a;a.mx=rnd(move.x*1000);a.my=rnd(move.y*1000);
            a.act=act;V actionDir=act==A_KICK?kickDir:move;
            a.ax=rnd(actionDir.x*1000);a.ay=rnd(actionDir.y*1000);
            if(act==A_THROW){b.st=S_THROW;b.left=int(c.throw_pre);}
            if(act==A_KICK){b.st=S_KICK;b.left=int(c.kick_pre);}
            if(act==A_DASH){b.st=S_DASH;b.left=int(c.dash_pre+c.dash_t+c.dash_post);b.dir=move;}
            double risk=0,lockRisk=0,exposure=0,progress=0,actual=0,possible=0,integral=0;V release=b.p,path[H+1];std::fill(path,path+H+1,b.p);
            for(int h=1;h<=H;h++){
                V old=b.p;advance(b,move,&p);
                path[h]=b.p;
                if(h==(p.st==S_THROW?p.timer:c.throw_pre))release=b.p;
                if(b.falling){
                    if(h>3&&b.st==S_FREE&&act!=A_DASH){b.p=old;b.v={};b.falling=false;progress-=h<=8?9:2;}
                    else {risk=max(risk,3400./(1+.08*h+.018*h*h));std::fill(path+h,path+H+1,old);break;}
                }
                if(faceOff&&h<=6)exposure=max(exposure,kickExposure(b,h,act,o));
                if(danger){
                    V cost=distanceRisk(b,old,h);actual=max(actual,cost.x);possible=max(possible,cost.y);
                    integral+=cost.x*.055+cost.y*.035;
                }
                if(b.st!=S_FREE&&h<=7&&target>=0&&enemy[target].age<11&&act!=A_KICK&&b.st!=S_REWIND&&p.safe<=h){
                    const auto& e=enemy[target];const Body& foe=e.future[h];
                    if(foe.st==S_FREE||foe.st==S_KICK){
                        double dd=(foe.p-b.p).len();double proximity=clamp(1-(dd-c.kick_reach)/600.,0,1.6);
                        lockRisk=max(lockRisk,proximity*(b.st==S_FREE?34:72)/(1+.08*h));
                    }
                }
                if((h==3||h==7)&&target>=0&&enemy[target].age<8){
                    const auto& e=enemy[target];V delta=e.future[h].p-b.p;
                    double d=delta.len(),zone=clamp((5500-d)/3300.,0.,1.);
                    if(zone>.01&&act!=A_KICK&&b.safe==0&&b.amp<=c.amp_dur-c.amp_safe){
                        V u=delta.unit();double defensive=pushOutcome(b.p,u*-1),attacking=pushOutcome(e.future[h].p,u);
                        progress+=zone*((h==3?10:13)*attacking-(h==3?19:17)*defensive);
                    }
                }
                if(h==5||h==10||h==15){
                    double w=h==5?.42:h==10?.35:.23;
                    double go=(b.p-me.p).dot(nav);
                    if(followRoute){
                        double toward=(me.p-navPoint).len()-(b.p-navPoint).len();
                        go=1.75*toward+.22*go;
                    }else if(ampGoal)
                        go=((me.p-center).len()-(b.p-center).len())*2+( (b.p-center).len()<c.amp_r?900:0);
                    else if(visible&&dist<9000){
                        const Body& eb=enemy[target].future[h];
                        double after=(b.p-eb.p).len();
                        double improve=std::abs(dist-ideal)-std::abs(after-ideal);
                        double side=(b.p-me.p).dot(enemyDir.side());
                        double spin=(t/37+seat)%2?1:-1;
                        go=improve*1.30+std::abs(side)*.38+side*spin*.13;
                        if(after<2200&&eb.st!=S_STUN&&b.st==S_THROW&&p.safe<h)lockRisk=max(lockRisk,(2200-after)*.06);
                        if(eb.st!=S_STUN&&b.st!=S_FREE&&act!=A_KICK&&after<c.kick_reach+400&&h<=8&&p.safe<=h)
                            lockRisk=max(lockRisk,38*clamp(1-(after-c.kick_reach)/450.,0.,1.));
                    }
                    progress+=w*go*.011;
                }
            }
            if(followRoute){
                double d=(me.p-navPoint).len();
                for(int j:{1,3})progress+=.025*(d-(path[j]-navPoint).len());
            }
            if(act==A_THROW){
                Aim aimResult=shot(release,o,int(c.throw_pre));
                if(breach.value>aimResult.value)aimResult=breach;
                if(tempt&&target>=0){
                    const auto& e=enemy[target];V anchor=pos(e.seen)+vel(e.seen)*.6;
                    if((path[2]-anchor).len()<c.kick_reach+30||wall(release,anchor))return;
                    aimResult={(anchor-release).unit(),50.,target};
                }
                if(aimResult.value<=0)return;
                a.ax=rnd(aimResult.dir.x*1000);a.ay=rnd(aimResult.dir.y*1000);bonus+=aimResult.value*.82;
            }
            if(p.st==S_THROW)bonus+=shot(release,o,int(p.timer),aim(p)).value*1.6;
            int slot=-1;bonus+=steerKnives(o,path,slot);
            if(slot>=0){a.skill=SK_RECALL;a.arg=slot;}
            risk+=actual+.76*possible+integral;
            double score=bonus+progress-risk-max(lockRisk,exposure)-.20*min(lockRisk,exposure)+2.0*move.dot(planned);
            if(act==A_DASH)score-=15;
            pool.push_back({a,move,score,risk});
            if(score>best){best=score;bestRisk=risk;selected=a;bestDir=move;}
        };
        bool canShoot=p.st==S_FREE&&!p.safe&&p.hand&&p.tcd==0&&target>=0&&enemy[target].age<5&&dist<c.range+1800;
        canShoot=canShoot||breach.value>0;
        bool tempt=false;
        if(faceOff&&canShoot&&target>=0&&p.hn>4&&enemy[target].seen.st==S_FREE&&dist<3300){
            const auto& lag=mySamples[(t+128-int(c.delay))%128];
            V shadow=lag.p+lag.v*(c.delay+1.5);
            tempt=(shadow-enemy[target].future[0].p).len()<c.kick_reach+240;
        }
        for(int j=0;j<nd;j++){
            option(A_NONE,directions[j],0);
            if(canShoot)option(A_THROW,directions[j],0);
            if(tempt&&j%2==0)option(A_THROW,directions[j],0,true);
        }
        if(p.st==S_FREE&&!p.cd&&(dist>10500||(faceOff&&danger&&bestRisk>180)))for(int j=0;j<nd-1;j++)if(directions[j].norm2()>.8)option(A_DASH,directions[j],0);
        if(gapDir.norm2()>.8&&p.st==S_FREE&&p.cd==0){
            Body cross=me;cross.st=S_DASH;cross.left=int(c.dash_pre+c.dash_t+c.dash_post);cross.dir=gapDir;
            for(int h=0;h<c.dash_pre+c.dash_t;h++)advance(cross,gapDir);
            if(!cross.falling&&reliableFloor(cross.p))option(A_DASH,gapDir,108);
        }
        if(kick>-1000)option(A_KICK,nav,kick+4);
        if(faceOff)escapePlans(o,pool);
        Candidate top={selected,bestDir,best,bestRisk};
        for(const auto& v:pool)if(v.prior>top.prior)top=v;
        Candidate picked=refine(o,pool,top);
        selected=picked.action;bestDir=picked.move;bestRisk=picked.risk;
        // The present history and knife locations are exact even when the enemy history is incomplete.
        if(!p.wcd&&!p.rw_on){
            double sweep=sweepValue(o);
            if(sweep>=0&&(bestRisk>530||(faceOff&&picked.lethal>=5)||sweep>(p.hand==0?61:68))){
                out.skill=SK_REWIND;return save(o,out);
            }
        }
        planned=bestDir;

        return save(o,selected);
    }
};
}
NINJA_MAIN(Bot)
