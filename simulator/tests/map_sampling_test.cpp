#include "../../src/map_sampling.h"
#include <array>
#include <cstdio>
#include <cstring>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
using namespace maps::sampling;
static constexpr uint32_t base=track_format::min_utc;
static Point point(int x,int y,unsigned i,uint8_t flags=0,uint16_t source=1){
    return {uint32_t(0x80000000u+x*2048),uint32_t(0x40000000u+y*1024),base+i,source,flags,0};
}
static bool split_at(unsigned i){return i&&i%17==0;}
int main(){
    Point p;const auto native=track_format::make(350000000,-800000000,base+1,0,false,true,false);
    CHECK(from_track(p,native,7)&&p.dated()&&p.utc==base+1&&p.source==7&&(p.flags&Start));
    CHECK(make(p,35,-80,0,8,Kind::Waypoint)&&!p.dated()&&p.kind()==Kind::Waypoint);
    CHECK(make(p,35,-80,base,9,Kind::CarHistory)&&p.dated());
    CHECK(!make(p,91,0,base,9,Kind::Track));
    CHECK(utc_or_zero(-1)==0&&utc_or_zero(track_format::max_utc)==0);

    const auto a=point(0,0,0),b=point(1,0,1),c=point(1,1,2),straight=point(2,0,2),reverse=point(0,0,2);
    CHECK(bend(a,b,c)>0&&bend(a,b,reverse)>0&&bend(a,b,straight)==0);
    auto jitter=b;jitter.x=a.x+1;CHECK(bend(a,jitter,a)==0);
    auto cut=c;cut.flags=Start;CHECK(!bend(a,b,cut));
    auto wrap_a=a,wrap_b=b,wrap_c=c;wrap_a.x=UINT32_MAX-2047;wrap_b.x=0;wrap_c.x=2048;wrap_c.y=wrap_a.y;
    CHECK(dx(wrap_a,wrap_b)==2.f&&bend(wrap_a,wrap_b,wrap_c)==0);

    // A short source is not simplified even with an odd-sized budget.
    Point small[5]{};Sampler<> short_run(small,5);
    for(unsigned i=0;i<5;++i)CHECK(short_run.push(point(i,0,i)));
    CHECK(short_run.finish()==5&&short_run.finish()==5&&!short_run.push(point(5,0,5)));
    for(unsigned i=0;i<5;++i)CHECK(small[i].utc==base+i);

    // The actual right-angle sample survives coarse sampling, rather than
    // replacing it with an invented coordinate on the chord.
    Point corner[6]{};Sampler<> turn(corner,6);
    for(unsigned i=0;i<41;++i)CHECK(turn.push(point(std::min(i,20u),i>20?int(i-20):0,i)));
    const unsigned nc=turn.finish();CHECK(nc<=6&&corner[0].utc==base&&corner[nc-1].utc==base+40);
    bool kept=false;for(unsigned i=0;i<nc;++i)kept|=corner[i].utc==base+20;CHECK(kept);

    // Timing significance is assigned on the original observed gap edge,
    // never inferred from sampled intervals or turned into a segment break.
    Point timed[12];Ref glance[5];Sampler<> timing(timed,12,{},60);
    for(unsigned i=0;i<80;++i)CHECK(timing.push(point(i,0,i+(i>=40?1800:0))));
    const auto nt=timing.finish();Sampler<Ref,RefAccess> again(glance,5,{timed,nt});
    bool edge=false;for(unsigned i=0;i<nt;++i){if(timed[i].utc==base+39){CHECK(timed[i].importance==255&&!(timed[i].flags&(Start|GapAfter)));edge=true;}CHECK(again.push(reference(i,timed[i])));}
    CHECK(edge);edge=false;for(unsigned i=0,n=again.finish();i<n;++i){Point v;CHECK((RefAccess{timed,nt}).read(glance[i],v));edge|=v.utc==base+39;}
    CHECK(edge);

    // Check all odd/even and tiny budgets across a complete maximum-size
    // file; discarded segment boundaries must never bridge two journeys.
    static std::array<Point,map_budget+2> buffer;
    for(unsigned budget:{1u,2u,3u,4u,5u,6u,7u,31u,512u,map_budget}){
        buffer[budget]=point(9,9,999);buffer[budget+1]=point(8,8,998);
        Sampler<> run(buffer.data(),budget);
        for(unsigned i=0;i<track_format::file_point_limit;++i)CHECK(run.push(point(int(i%100),int(i/100),i,split_at(i)?Start:0)));
        CHECK(!run.push(point(0,0,0)));const unsigned n=run.finish();
        CHECK(n&&n<=budget&&run.seen()==track_format::file_point_limit&&buffer[0].utc==base);
        CHECK(buffer[budget].utc==base+999&&buffer[budget+1].utc==base+998);
        if(budget>1)CHECK(buffer[n-1].utc==base+track_format::file_point_limit-1);
        for(unsigned i=1;i<n;++i){const unsigned prev=buffer[i-1].utc-base,cur=buffer[i].utc-base;CHECK(cur>prev);
            if(prev/17!=cur/17)CHECK(buffer[i].flags&Start);}
    }
    // Both levels run the exact same selection logic, and reference sampling
    // does not mutate the published visualization points.
    static Point original[128],direct[17];static Ref refs[17];
    for(unsigned i=0;i<128;++i)original[i]=point(i<64?int(i):64,i<64?0:int(i-64),i,split_at(i)?Start:0);
    static Point snapshot[128];std::memcpy(snapshot,original,sizeof(original));
    Sampler<> map(direct,17);Sampler<Ref,RefAccess> playback(refs,17,{original,128});
    for(unsigned i=0;i<128;++i){CHECK(map.push(original[i]));CHECK(playback.push(reference(i,original[i])));}
    const auto count=map.finish();CHECK(count==playback.finish()&&std::memcmp(snapshot,original,sizeof(original))==0);
    for(unsigned i=0;i<count;++i){Point v;CHECK((RefAccess{original,128}).read(refs[i],v)&&std::memcmp(&v,&direct[i],sizeof(v))==0);}
    Sampler<Ref,RefAccess> invalid(refs,17,{original,128});CHECK(!invalid.push({128,0,0}));
    Sampler<> no_space(nullptr,17);CHECK(!no_space.push(a)&&no_space.finish()==0);
    Sampler<> mixed(small,5);CHECK(mixed.push(a)&&!mixed.push(point(1,1,1,0,2))&&mixed.finish()==1);
    // Deliberate user points and short tracks get a share even alongside
    // a very large track; no allocation exceeds its source size or budget.
    Demand demands[]={{65536,Kind::Track},{20,Kind::Track},{12,Kind::Waypoint},{6,Kind::CarHistory},{0,Kind::Track}};
    unsigned shares[5]{};CHECK(quotas(demands,5,400,shares));
    CHECK(shares[0]+shares[1]+shares[2]+shares[3]==400&&shares[1]>=2&&shares[2]==12&&shares[3]==6&&shares[4]==0);
    CHECK(quotas(demands,5,4,shares)&&shares[0]==1&&shares[1]==1&&shares[2]==1&&shares[3]==1);
    CHECK(quotas(demands,5,0,shares)&&shares[0]==0&&shares[2]==0);
    return 0;
}
