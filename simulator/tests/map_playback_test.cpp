#include "../../src/map_playback.h"
#include <array>
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
constexpr uint32_t base=track_format::min_utc;
static sampling::Point p(unsigned i,unsigned utc,uint16_t source=1,sampling::Kind kind=sampling::Kind::Track){
    sampling::Point out{};sampling::make(out,35.+i*.0001,-80.+i*.0001,utc,source,kind);return out;
}
struct Record{unsigned name;sampling::Point point;};
int main(){
    const sampling::Point a[]={p(0,base+1),p(1,0),p(2,base+5),p(3,base+7)};
    const sampling::Point b[]={p(4,base+2,2),p(5,base+5,2)};
    const Record wp[]={{42,p(6,base+5,0,sampling::Kind::Waypoint)},{43,p(7,0,0,sampling::Kind::Waypoint)}};
    const Record cars[]={{1,p(8,base+3,0,sampling::Kind::CarHistory)}};
    playback::Timeline small;
    CHECK(small.add_points(a,4)&&small.add_points(b,2));
    bool ok=small.add_records<Record,&Record::point>(wp,2,sampling::Kind::Waypoint)&&small.add_records<Record,&Record::point>(cars,1,sampling::Kind::CarHistory);
    CHECK(ok&&small.build()&&small.count()==7&&small.bounds.count==7);
    const sampling::Point expected[]={a[0],b[0],cars[0].point,a[2],b[1],wp[0].point,a[3]};
    for(unsigned i=0;i<7;++i){sampling::Point q;CHECK(small.point(i,q)&&q.x==expected[i].x&&q.y==expected[i].y&&q.utc==expected[i].utc&&q.kind()==expected[i].kind());}
    sampling::Point q;CHECK(!small.point(7,q));CHECK(a[0].flags==0&&a[3].flags==0);
    playback::Timeline undated;CHECK(undated.add_points(a+1,1)&&!undated.build());CHECK(!undated.add_points(a,6000));
    static std::array<sampling::Point,sampling::map_budget> track;
    static std::array<Record,512> events;
    for(unsigned i=0;i<track.size();++i){track[i]=p(i,base+i*10);if(i>=2048)track[i]=p(2048,base+i*10);track[i].y+=i>=2048?(i-2048)*1024:0;}
    for(unsigned i=0;i<events.size();++i)events[i]={i,p(i,base+i*30,0,sampling::Kind::Waypoint)};
    playback::Timeline large;CHECK(large.add_points(track.data(),track.size()));
    ok=large.add_records<Record,&Record::point>(events.data(),events.size(),sampling::Kind::Waypoint);CHECK(ok&&large.build()&&large.count()<=sampling::playback_target&&large.count()>2);
    bool first=false,last=false,event=false;unsigned track_count=0;uint32_t prev=0;
    for(unsigned i=0;i<large.count();++i){CHECK(large.point(i,q)&&q.utc>=prev);prev=q.utc;if(q.kind()==sampling::Kind::Track){++track_count;first|=q.utc==base;last|=q.utc==base+(track.size()-1)*10;}else event=true;}
    CHECK(first&&last&&event&&track_count>=100&&track.front().flags==0&&track.back().flags==0);
    playback::Timeline turns;CHECK(turns.add_points(track.data(),track.size())&&turns.build());
    bool turn=false;for(unsigned i=0;i<turns.count();++i){CHECK(turns.point(i,q));turn|=q.utc==base+2048*10||q.utc==base+2047*10;}CHECK(turn);
    // A densely recorded half-hour trip is a short overview, not a
    // nearly full-size run merely because the recorder used 5s cadence.
    static std::array<sampling::Point,361> short_trip;
    for(unsigned i=0;i<short_trip.size();++i)short_trip[i]=p(i,base+i*5);
    playback::Timeline glance;CHECK(glance.add_points(short_trip.data(),short_trip.size())&&glance.build());
    CHECK(glance.count()<=64&&glance.count()>2&&glance.point(0,q)&&q.utc==base);
    CHECK(glance.point(glance.count()-1,q)&&q.utc==base+1800&&playback::duration_ms(glance.count())<7000);
    CHECK(playback::duration_ms(0)==0&&playback::duration_ms(1)==2000&&playback::duration_ms(64)<7000);
    CHECK(playback::duration_ms(400)==30000&&playback::duration_ms(512)==30000);
    CHECK(playback::span_budget(1800)==64&&playback::span_budget(36000)==400&&playback::span_budget(UINT32_MAX)==512);
    // The current recording part is borrowed for one pass only. A clock
    // correction, duplicate timestamp or missing UTC must not reorder it.
    static std::array<RoutePoint,8000> live{};
    static std::array<TrackProjected,8000> projected{};
    static std::array<uint32_t,8000> utc{};
    for(unsigned i=0;i<live.size();++i){
        live[i]={350000000+int32_t(i*100),-800000000,i==0};
        const auto origin=p(0,base);
        const unsigned turn_at=4000;
        projected[i]={origin.x+std::min(i,turn_at)*2048u,(origin.y+(i>turn_at?(i-turn_at)*1024u:0u))|(i==0?0x80000000u:0)};
        utc[i]=base+uint32_t(live.size()-i); // descending UTC, ascending record order
    }
    playback::LiveSnapshot snapshot;
    CHECK(snapshot.build(live.data(),projected.data(),utc.data(),live.size()));
    CHECK(snapshot.count()<=sampling::playback_target&&snapshot.count()>100&&snapshot.bounds.count==live.size());
    const unsigned fixed_count=snapshot.count();
    CHECK(snapshot.point(0,q)&&q.x==projected.front().x&&q.utc==utc.front());
    CHECK(snapshot.point(fixed_count-1,q)&&q.x==projected.back().x&&q.utc==utc.back());
    uint32_t prior_utc=UINT32_MAX;bool retained_turn=false;
    for(unsigned i=0;i<fixed_count;++i){CHECK(snapshot.point(i,q)&&q.utc<prior_utc);prior_utc=q.utc;retained_turn|=q.utc==utc[4000];}
    CHECK(retained_turn);
    const auto first_x=projected.front().x;
    projected.fill({});utc.fill(0);live.fill({}); // simulate recorder rotation/reuse
    CHECK(snapshot.point(0,q)&&q.x==first_x&&q.utc==base+8000&&snapshot.count()==fixed_count);
    CHECK(snapshot.elapsed_ms(fixed_count)==playback::duration_ms(fixed_count));
    playback::Clock live_clock;live_clock.start(fixed_count,0,snapshot.interval_ms(0),snapshot.min_interval_ms());
    CHECK(live_clock.seek(fixed_count-1,100,snapshot.elapsed_ms(fixed_count-1),snapshot.interval_ms(fixed_count-1),false));
    CHECK(live_clock.index()==fixed_count-1&&live_clock.state()==playback::State::Paused);
    RoutePoint short_live[]={{350000000,-800000000,true},{350000100,-800000000,false},{350000200,-800000000,false}};
    CHECK(snapshot.build(short_live,nullptr,nullptr,3)&&snapshot.count()==3);
    sampling::Point middle{};CHECK(sampling::make(middle,35.00001,-80,0,0,sampling::Kind::Track));
    CHECK(snapshot.point(1,q)&&!q.dated()&&q.x==middle.x&&q.y==middle.y);
    // Poll at the existing UI timer's cadence, rounded to 20ms as in
    // the simulator. Normal scheduler quantization must not accumulate.
    for(unsigned n:{1u,7u,64u,144u,400u,512u})for(unsigned speed:{0u,1u,2u}){
        playback::Clock clock;clock.start(n,0);
        if(speed==0){clock.change_speed(0);clock.change_speed(0);}else if(speed==2)clock.change_speed(0);
        unsigned elapsed=0,updates=0;
        const unsigned normal=playback::duration_ms(n),target=speed==0?normal*2:speed==2?normal/2:normal;
        while(clock.state()==playback::State::Playing&&elapsed<target+1000){
            elapsed+=((clock.poll_ms()+19)/20)*20;const auto before=clock.index();
            if(clock.tick(elapsed)){++updates;CHECK(clock.index()==before+1);}
        }
        CHECK(clock.state()==playback::State::Finished&&updates==n-1&&elapsed>=target&&elapsed<=target+60);
    }
    playback::Clock clock;const uint32_t start=UINT32_MAX-100,first_slot=playback::duration_ms(3)/3;
    clock.start(3,start);CHECK(clock.state()==playback::State::Playing&&!clock.tick(start+first_slot-1));
    CHECK(clock.tick(start+first_slot)&&clock.index()==1);
    clock.toggle(start+first_slot+1);CHECK(clock.state()==playback::State::Paused&&!clock.tick(9000));
    clock.toggle(9000);clock.change_speed(9000);const unsigned fast=playback::duration_ms(3)/2;
    const unsigned second=fast*2/3-fast/3,last_slot=fast-fast*2/3;
    CHECK(clock.speed()==2&&!clock.tick(9000+second-1)&&clock.tick(9000+second)&&clock.index()==2);
    CHECK(!clock.tick(9000+second+last_slot)&&clock.state()==playback::State::Finished);
    // Within one file, 30 minutes of a one-hour trip should get almost
    // exactly half the animation. A receiver segment break is not a pause.
    sampling::Point gaps[]={p(0,base),p(1,base+900),p(2,base+2700),p(3,base+3600)};
    gaps[2].flags|=sampling::Start;playback::Timeline natural;CHECK(natural.add_points(gaps,4)&&natural.build()&&natural.effective_seconds()==3600);
    CHECK(natural.interval_ms(1)>natural.interval_ms(0)*19/10&&natural.interval_ms(1)<natural.interval_ms(0)*21/10);
    // The exact same coordinates/timestamps with a known manual pause lose
    // only the recorded pause duration, not the whole adjacent point gap.
    PauseRange pause{base+900,base+2700};TrackTiming timing{base,base+3600,&pause,1,1,false};
    playback::Timeline manual;CHECK(manual.add_points(gaps,4,&timing)&&manual.build()&&manual.effective_seconds()==1800);
    CHECK(manual.interval_ms(1)==40&&std::abs(int(manual.interval_ms(0))-int(manual.interval_ms(2)))<=2);
    pause={base+1200,base+2400};
    CHECK(manual.build()&&manual.effective_seconds()==2400&&manual.interval_ms(1)<manual.interval_ms(0));
    // Seven half-hour trips spread across a week: no overnight waits.
    static sampling::Point week[7][11];playback::Timeline weekly;
    for(unsigned day=0;day<7;++day){for(unsigned i=0;i<11;++i)week[day][i]=p(i,base+day*86400+i*180,uint16_t(day+1));CHECK(weekly.add_points(week[day],11));}
    CHECK(weekly.build()&&weekly.effective_seconds()==12600&&weekly.count()==77);
    unsigned week_total=0,transitions=0;
    for(unsigned i=0;i<weekly.count();++i){week_total+=weekly.interval_ms(i);if(i%11==10&&i+1<weekly.count()){CHECK(weekly.interval_ms(i)==200);++transitions;}}
    CHECK(transitions==6&&week_total==playback::duration_ms(weekly.count()));
    // Overlapping files count real UTC once, including when a second
    // recording covers the first file's manual pause. Outside-file events
    // don't extend effective trip time, and sort chronologically.
    const sampling::Point overlap[]={p(0,base+1200,2),p(1,base+2400,2)};
    pause={base+900,base+2700};playback::Timeline merged;
    const Record outside[]={{0,p(0,base+90000,0,sampling::Kind::Waypoint)}};
    CHECK(merged.add_points(gaps,4,&timing)&&merged.add_points(overlap,2));
    CHECK((merged.add_records<Record,&Record::point>(outside,1,sampling::Kind::Waypoint))&&merged.build());
    CHECK(merged.effective_seconds()==3000&&merged.point(merged.count()-1,q)&&q.utc==base+90000);
    CHECK(merged.interval_ms(merged.count()-2)==200);
    // Pause ranges may overlap or reach beyond the real first/last point.
    PauseRange ranges[]={{base+3000,base+4000},{base+100,base+500},{base+400,base+700},{base-100,base+50}};
    TrackTiming normalized{base,base+3600,ranges,4,4,false};normalized.normalize();
    CHECK(normalized.count==3&&ranges[0].begin==base&&ranges[1].end==base+700&&ranges[2].end==base+3600);
    playback::Timeline clipped;CHECK(clipped.add_points(gaps,4,&normalized)&&clipped.build()&&clipped.effective_seconds()==2350);
    // A metadata-limited source flags its degraded timing, without losing
    // valid geometry; undated discrete locations do not enter playback.
    normalized.limited=true;CHECK(clipped.build()&&clipped.timing_limited());
    playback::Timeline discrete;CHECK((discrete.add_records<Record,&Record::point>(wp,2,sampling::Kind::Waypoint))&&discrete.build()&&discrete.count()==1&&discrete.interval_ms(0)==2000);
    // Verify every scheduled marker and the entire duration at each speed,
    // with dense mixtures, gaps, equal timestamps and week-long selections.
    for(auto* t:{&small,&large,&weekly,&merged,&clipped,&manual,&natural,&discrete}){
        unsigned sum=0;for(unsigned i=0;i<t->count();++i){CHECK(t->interval_ms(i)>=40);sum+=t->interval_ms(i);}
        CHECK(sum==playback::duration_ms(t->count()));
        for(unsigned speed:{0u,1u,2u}){
            clock.start(t->count(),0,t->interval_ms(0),t->min_interval_ms());
            if(speed==0){clock.change_speed(0);clock.change_speed(0);}else if(speed==2)clock.change_speed(0);
            unsigned elapsed=0,updates=0,target=speed==0?sum*2:speed==2?sum/2:sum;
            while(clock.state()==playback::State::Playing&&elapsed<target+1000){
                elapsed+=((clock.poll_ms()+19)/20)*20;if(clock.tick(elapsed,t->interval_ms(clock.index()+1)))++updates;
            }
            CHECK(clock.state()==playback::State::Finished&&updates==t->count()-1&&elapsed>=target&&elapsed<=target+60);
        }
    }
    // Independent second-by-second reference for many overlapping files,
    // arbitrary pauses, duplicate ranges, equality and clipping. Verify the
    // sweep and exact duration budget over deterministic randomized inputs.
    uint32_t rng=0x5a98123u;auto random=[&](unsigned n){rng=rng*1664525u+1013904223u;return (rng>>8)%n;};
    for(unsigned trial=0;trial<300;++trial){
        sampling::Point pts[6][2];TrackTiming times[6];PauseRange ps[6][3];bool active[120]{};
        playback::Timeline t;
        for(unsigned f=0;f<6;++f){unsigned begin=random(100),end=begin+1+random(120-begin);
            pts[f][0]=p(0,base+begin,uint16_t(f+1));pts[f][1]=p(1,base+end,uint16_t(f+1));
            for(unsigned j=0;j<3;++j){unsigned l=random(120),r=l+1+random(120-l);ps[f][j]={base+l,base+r};}
            times[f]={base+begin,base+end,ps[f],3,3,false};times[f].normalize();CHECK(t.add_points(pts[f],2,&times[f]));
            for(unsigned sec=begin;sec<end;++sec){bool paused=false;for(unsigned j=0;j<times[f].count;++j)paused|=base+sec>=ps[f][j].begin&&base+sec<ps[f][j].end;if(!paused)active[sec]=true;}
        }
        unsigned seconds=0;for(bool on:active)seconds+=on;
        CHECK(t.build()&&t.effective_seconds()==seconds&&t.count()==12);unsigned duration=0;
        for(unsigned i=0;i<t.count();++i){CHECK(t.interval_ms(i)>=40);duration+=t.interval_ms(i);}CHECK(duration==playback::duration_ms(t.count()));
    }
    // Seek updates the clock's proportional schedule prefix, retains speed,
    // and can restart after completion without replaying earlier intervals.
    const auto n=natural.count(),idx=1u;clock.start(n,100,natural.interval_ms(0),natural.min_interval_ms());
    clock.change_speed(100);CHECK(clock.speed()==2);
    CHECK(clock.seek(idx,200,natural.elapsed_ms(idx),natural.interval_ms(idx),false));
    CHECK(clock.state()==playback::State::Paused&&clock.index()==idx&&!clock.ready(50000));
    CHECK(!clock.seek(n,200,0,40,true)&&clock.index()==idx);
    clock.toggle(1000);const auto step=(natural.elapsed_ms(idx)+natural.interval_ms(idx))/2-natural.elapsed_ms(idx)/2;
    CHECK(!clock.tick(1000+step-1)&&clock.tick(1000+step,natural.interval_ms(idx+1))&&clock.index()==idx+1);
    CHECK(clock.seek(n-1,2000,natural.elapsed_ms(n-1),natural.interval_ms(n-1),true));
    const auto tail=natural.elapsed_ms(n)/2-natural.elapsed_ms(n-1)/2;
    CHECK(!clock.tick(2000+tail)&&clock.state()==playback::State::Finished);
    CHECK(clock.seek(0,3000,0,natural.interval_ms(0),true)&&clock.speed()==2&&clock.index()==0);
    // A long UI stall never skips a marker or loops through points.
    clock.start(400,0);CHECK(clock.tick(5000)&&clock.index()==1&&!clock.tick(5000));
    return 0;
}
