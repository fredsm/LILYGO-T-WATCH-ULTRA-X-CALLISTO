#pragma once

#include "map_geometry.h"
#include "track_format.h"
#include <algorithm>
#include <cstdint>
#include <cmath>

namespace maps::sampling {
constexpr unsigned map_budget=4096,playback_target=400,playback_limit=512,source_limit=128;
enum class Kind:uint8_t { Track=0,Waypoint=1,CarHistory=2 };
enum Flag:uint8_t { KindMask=3,Start=4,End=8,GapAfter=16 };

// Session-local source/stream id, not a persistent file or navigation id.
// X wraps at 2^32; Y uses 31 bits, matching TrackProjected world coordinates.
// GapAfter is a discarded segment break that must survive further thinning.
struct Point {
    uint32_t x=0,y=0,utc=0;
    uint16_t source=0;
    uint8_t flags=0,importance=0;
    Kind kind()const{return Kind(flags&KindMask);}
    bool split()const{return flags&Start;}
    bool dated()const{return utc!=0&&track_format::time_valid(utc);}
    bool valid()const{return y<=0x7fffffffu&&unsigned(kind())<=unsigned(Kind::CarHistory)&&!(flags&~uint8_t(KindMask|Start|End|GapAfter))&&track_format::time_valid(utc);}
    map_geometry::Point world()const{return {double(x)/16777216.0,double(y)/8388608.0};}
};
static_assert(sizeof(Point)==16,"Bounded map sampling record");

inline uint32_t utc_or_zero(int64_t utc){return utc>=track_format::min_utc&&utc<track_format::max_utc?uint32_t(utc):0;}
inline bool make(Point& out,double lat,double lon,int64_t utc,uint16_t source,Kind kind,bool split=false){
    if(!std::isfinite(lat)||!std::isfinite(lon)||std::abs(lat)>90||std::abs(lon)>180||unsigned(kind)>unsigned(Kind::CarHistory))return false;
    const auto p=map_geometry::project({lat,lon},0);
    out={uint32_t(p.x*16777216.0),uint32_t(p.y*8388608.0),utc_or_zero(utc),source,uint8_t(unsigned(kind)|(split?Start:0)),0};return true;
}
inline bool from_track(Point& out,const track_format::Record& r,uint16_t source){
    return r.valid()&&make(out,r.lat()/1e7,r.lon()/1e7,r.utc(),source,Kind::Track,r.split());
}

// Small playback reference; never changes the retained Maps points. Flags
// and importance belong to this sampling level (not the backing snapshot).
struct Ref {uint16_t index=0;uint8_t flags=0,importance=0;};
static_assert(sizeof(Ref)==4,"Bounded playback reference");
struct PointAccess {
    bool read(const Point& p,Point& out)const{out=p;return p.valid();}
    void update(Point& p,uint8_t flags,uint8_t importance)const{p.flags=flags;p.importance=importance;}
};
struct RefAccess {
    const Point* points=nullptr;unsigned count=0;
    bool read(const Ref& r,Point& out)const{if(!points||r.index>=count||!points[r.index].valid())return false;out=points[r.index];out.flags=r.flags;out.importance=r.importance;return out.valid()&&out.kind()==points[r.index].kind();}
    void update(Ref& r,uint8_t flags,uint8_t importance)const{r.flags=flags;r.importance=importance;}
};
inline Ref reference(uint16_t index,const Point& p){return {index,p.flags,p.importance};}

// Wrapped world-space differences, scaled to keep squared products safely
// within float range even for intercontinental tracks. No trig per point.
inline float dx(const Point& a,const Point& b){return float(track_format::signed32(b.x-a.x))/1024.f;}
inline float dy(const Point& a,const Point& b){return float(int64_t(b.y)-a.y)/512.f;}
inline uint8_t bend(const Point& a,const Point& b,const Point& c){
    if(a.kind()!=Kind::Track||b.kind()!=Kind::Track||c.kind()!=Kind::Track||a.source!=b.source||b.source!=c.source||
       (a.flags&GapAfter)||(b.flags&(Start|GapAfter))||(c.flags&Start))return 0;
    const float ax=dx(a,b),ay=dy(a,b),bx=dx(b,c),by=dy(b,c);
    const float aa=ax*ax+ay*ay,bb=bx*bx+by*by;
    // Conservative ~6m minimum leg, adjusted in latitude bands for Mercator
    // scale. Reject GPS jitter rather than treating a tiny reversal as a turn.
    constexpr float min_leg[]={.70f,.85f,1.15f,1.60f,2.30f,3.40f,5.00f,7.40f};
    const unsigned band=unsigned(std::abs(int64_t(b.y)-0x40000000LL)>>27);
    const float min2=min_leg[std::min(7u,band)]*min_leg[std::min(7u,band)];
    if(aa<min2||bb<min2)return 0;
    const float dot=ax*bx+ay*by,cross=ax*by-ay*bx;
    const float cx=ax+bx,cy=ay+by,chord=cx*cx+cy*cy;
    // Distance to the finite chord: a reversal beyond an endpoint must not
    // be classified as a straight line merely because cross == 0.
    const float deviation=chord<min2||ax*cx+ay*cy<=0||bx*cx+by*cy<=0?std::min(aa,bb):cross*cross/chord;
    const float angle=dot<=0?1.f:std::min(1.f,cross*cross/(aa*bb));
    // Log-like distance bands reward broad curves as well as sharp corners.
    unsigned scale=0;for(float d=deviation/min2;d>=1.f&&scale<15;d*=.25f)++scale;
    return uint8_t(std::min(255u,scale*12+unsigned(75.f*angle)));
}

// Allocate per-source budgets before streaming. Reserve endpoints first,
// prioritize discrete user events, then distribute the remaining slots
// proportionally to unsatisfied counts. Caller supplies all arrays.
struct Demand {uint32_t count=0;Kind kind=Kind::Track;};
inline bool quotas(const Demand* demand,unsigned n,unsigned budget,unsigned* out){
    if((n&&(!demand||!out))||n>source_limit||budget>map_budget)return false;
    for(unsigned i=0;i<n;++i){if(unsigned(demand[i].kind)>unsigned(Kind::CarHistory))return false;out[i]=0;}
    // If even the minima cannot fit, spread one point per source before
    // granting the second. Stable order, discrete records first in each pass.
    for(unsigned slot=0;slot<2;++slot)for(unsigned events=0;events<2;++events)
        for(unsigned i=0;i<n&&budget;++i)if((demand[i].kind!=Kind::Track)==(events==0)&&out[i]==slot&&demand[i].count>slot){++out[i];--budget;}
    for(unsigned pass=0;pass<2&&budget;++pass){
        uint64_t total=0;for(unsigned i=0;i<n;++i)if((demand[i].kind!=Kind::Track)==(pass==0))total+=demand[i].count-out[i];
        if(!total)continue;
        const unsigned give=unsigned(std::min<uint64_t>(budget,total));uint64_t cumulative=0;unsigned previous=0;
        for(unsigned i=0;i<n;++i)if((demand[i].kind!=Kind::Track)==(pass==0)){
            cumulative+=demand[i].count-out[i];const unsigned next=unsigned(cumulative*give/total);out[i]+=next-previous;previous=next;}
        budget-=give;
    }return true;
}

// One ordered source per sampler, fed incrementally (e.g. validated SD
// blocks or refs into an immutable map snapshot). First and last are reserved
// when capacity >= 2. Adjacent time/ordinal buckets merge in-place at pressure;
// the interval doubles, retaining the better actual point in each bucket.
// No heap, sorting, I/O or UI dependencies. Caller owns the bounded buffer.
template<class Record=Point,class Access=PointAccess> class Sampler {
    Record* out_;unsigned capacity_,count_=0,seen_=0,stride_=1,fill_=0;
    Access access_;unsigned raw_gap_seconds_=0;Record previous_{},before_{},bucket_{};bool finished_=false,discarded_cut_=false;
    Point value(const Record& r)const{Point p{};access_.read(r,p);return p;}
    void flag(Record& r,uint8_t flags){const auto p=value(r);access_.update(r,p.flags|flags,p.importance);}
    void importance(Record& r,uint8_t value){const auto p=this->value(r);access_.update(r,p.flags,std::max(p.importance,value));}
    void score(Record& r,const Record& a,const Record& c){const auto p=value(r);access_.update(r,p.flags,std::max(p.importance,bend(value(a),p,value(c))));}
    static unsigned rank(const Point& p){return (p.flags&(Start|End|GapAfter))?3u:p.kind()!=Kind::Track?2u:1u;}
    Record merge(Record a,Record b){
        const auto pa=value(a),pb=value(b);const auto ar=rank(pa),br=rank(pb);
        if(br>ar||(br==ar&&pb.importance>pa.importance)){
            if(pa.flags&(Start|GapAfter))flag(b,Start);
            return b;
        }
        if(pb.flags&(Start|GapAfter))flag(a,GapAfter);
        return a;
    }
    void compact(){
        // Re-evaluate across the wider remaining neighborhood so gentle
        // curves can gain importance at successively coarser levels.
        for(unsigned i=1;i+1<count_;++i)score(out_[i],out_[i-1],out_[i+1]);
        if(count_>1)score(out_[count_-1],out_[count_-2],previous_);
        unsigned write=1;for(unsigned i=1;i+1<count_;i+=2)out_[write++]=merge(out_[i],out_[i+1]);
        if((count_-1)&1u){bucket_=out_[count_-1];fill_=stride_;}else fill_=0;
        count_=write;stride_*=2;
    }
    void interior(Record r){
        if(capacity_<=2){discarded_cut_|=bool(value(r).flags&(Start|GapAfter));return;}
        if(!fill_&&count_==capacity_-1)compact();
        if(fill_)bucket_=merge(bucket_,r);else bucket_=r;
        if(++fill_==stride_){out_[count_++]=bucket_;fill_=0;}
    }
public:
    Sampler(Record* output,unsigned capacity,Access access={},unsigned raw_gap_seconds=0):out_(output),capacity_(output&&capacity<=map_budget?capacity:0),access_(access),raw_gap_seconds_(raw_gap_seconds){}
    unsigned seen()const{return seen_;}
    bool push(Record r){
        Point p;if(finished_||!capacity_||seen_==track_format::file_point_limit||!access_.read(r,p)||!p.valid())return false;
        if(seen_){const auto last=value(previous_);if(last.source!=p.source||last.kind()!=p.kind())return false;}
        if(!seen_){if(p.kind()==Kind::Track)flag(r,Start);out_[0]=previous_=r;count_=seen_=1;return true;}
        if(p.kind()==Kind::Track){
            if(p.flags&Start)flag(previous_,End);
            // Prioritize the actual location before a large ORIGINAL gap,
            // and its following observation. This is temporal importance,
            // not stop detection or a new geometric discontinuity. The next
            // sampling level inherits the score; it doesn't infer gaps from
            // already-thinned points.
            const auto last=value(previous_);
            if(raw_gap_seconds_&&p.dated()&&last.dated()&&p.utc>last.utc&&p.utc-last.utc>=raw_gap_seconds_){
                importance(previous_,255);importance(r,240);
            }
        }
        if(seen_==1)out_[0]=previous_;
        else {score(previous_,before_,r);interior(previous_);}
        before_=previous_;previous_=r;++seen_;return true;
    }
    unsigned finish(){
        if(finished_)return count_;
        finished_=true;if(!seen_)return 0;
        if(value(previous_).kind()==Kind::Track)flag(previous_,End);
        if(seen_==1){out_[0]=previous_;return count_;}
        if(capacity_==1)return count_;
        if(fill_)out_[count_++]=bucket_;
        if(discarded_cut_)flag(previous_,Start);
        out_[count_++]=previous_;
        for(unsigned i=1;i<count_;++i)if(value(out_[i-1]).flags&GapAfter)flag(out_[i],Start);
        return count_;
    }
};
}
