#pragma once
#include "track_projection.h"

namespace maps::playback {
// The duration is an overview budget, not a multiplier on elapsed GPS time.
// The span cap prevents a densely recorded short trip from becoming as
// slow to review as a day-long journey. Sparse selections finish sooner.
constexpr unsigned min_duration_ms=2000,max_duration_ms=30000;
inline unsigned duration_ms(unsigned count){
    if(!count)return 0;
    return min_duration_ms+(max_duration_ms-min_duration_ms)*(std::min(count,sampling::playback_target)-1)/(sampling::playback_target-1);
}
inline unsigned span_budget(uint32_t seconds){
    struct Band {uint32_t seconds;unsigned points;};
    constexpr Band bands[]={{0,16},{5*60,32},{30*60,64},{60*60,96},{2*3600,144},{4*3600,224},{10*3600,sampling::playback_target},{24*3600,sampling::playback_limit}};
    for(unsigned i=1;i<sizeof(bands)/sizeof(bands[0]);++i){
        const auto a=bands[i-1],b=bands[i];
        if(seconds<=b.seconds)return a.points+unsigned((seconds-a.seconds)*(b.points-a.points)/(b.seconds-a.seconds));
    }
    return sampling::playback_limit;
}
// Live playback owns a small immutable sample, not the recorder's buffers.
// Record order is authoritative even if the GPS clock is corrected.
class LiveSnapshot {
    sampling::Point points_[sampling::playback_target]{};
    unsigned count_=0;
public:
    map_geometry::FitBounds bounds{};
    bool build(const RoutePoint* points,const TrackProjected* projected,const uint32_t* utc,unsigned count){
        count_=0;bounds={};
        if(!points||!count)return false;
        const unsigned budget=std::min(count,count<=100?100u:count<=500?150u:count<=2000?300u:sampling::playback_target);
        sampling::Sampler<> sampler(points_,budget);
        for(unsigned i=0;i<count;++i){
            sampling::Point p{};
            const auto stamp=utc?sampling::utc_or_zero(utc[i]):0;
            if(projected)p={projected[i].x,projected[i].y(),stamp,0,uint8_t(projected[i].split()?sampling::Start:0),0};
            else if(!sampling::make(p,points[i].lat_e7/1e7,points[i].lon_e7/1e7,stamp,0,sampling::Kind::Track,points[i].starts_segment))return false;
            if(!sampler.push(p))return false;
            bounds.add(p.world());
        }
        count_=sampler.finish();return count_!=0;
    }
    unsigned count()const{return count_;}
    bool point(unsigned i,sampling::Point& out)const{if(i>=count_)return false;out=points_[i];return true;}
    unsigned elapsed_ms(unsigned i)const{return count_?unsigned(uint64_t(std::min(i,count_))*duration_ms(count_)/count_):0;}
    unsigned interval_ms(unsigned i)const{return i<count_?elapsed_ms(i+1)-elapsed_ms(i):0;}
    unsigned min_interval_ms()const{return count_?duration_ms(count_)/count_:0;}
};
static_assert(sizeof(LiveSnapshot)<=6656,"Live playback sample must remain lightweight");

// Borrows only the immutable Map Sampling buffers; the UI must discard this
// timeline before dereferencing a changed snapshot. No storage or LVGL work.
class Timeline {
    using Point=sampling::Point;
    using Ref=sampling::Ref;
    using Kind=sampling::Kind;
    static constexpr unsigned spans_limit=66,points_limit=sampling::map_budget+1024;
    struct Span {
        const void* data=nullptr;
        const Point& (*read)(const void*,unsigned)=nullptr;
        uint16_t first=0,count=0;
        Kind kind=Kind::Track;
        const TrackTiming* timing=nullptr;
        uint32_t begin=0,end=0;
    };
    Span spans_[spans_limit]{};
    Ref refs_[sampling::playback_limit]{};
    // Build scratch and final millisecond schedule are bounded PSRAM data,
    // not UI-stack arrays or a second copy of the sampled coordinates.
    uint16_t weights_[sampling::playback_limit]{},intervals_[sampling::playback_limit]{};
    struct Cursor {uint32_t begin=0,end=0,next=0;uint16_t pause=0;};
    Cursor cursors_[spans_limit]{};
    uint32_t effective_=0,union_begin_=0,union_end_=0;
    unsigned spans_count_=0,total_=0,count_=0,min_interval_=40;
    bool raw_=false,limited_=false;
    void next_range(unsigned i){
        auto& c=cursors_[i];const auto& s=spans_[i];c.begin=c.end=0;
        if(s.kind!=Kind::Track)return;
        const auto* t=raw_?nullptr:s.timing;
        while(c.next<s.end){
            const uint32_t from=c.next;
            while(t&&c.pause<t->count&&t->pauses[c.pause].end<=from)++c.pause;
            if(t&&c.pause<t->count&&t->pauses[c.pause].begin<s.end){
                const auto& p=t->pauses[c.pause++];c.next=std::max(from,p.end);
                if(p.begin>from){c.begin=from;c.end=p.begin;return;}
            }else{c.begin=from;c.end=s.end;c.next=s.end;return;}
        }
    }
    // Sweep the union of per-file active intervals. This avoids double
    // counting overlapping recordings and needs just one cursor per file.
    void next_union(){
        union_begin_=union_end_=0;
        for(;;){
            unsigned best=spans_count_;uint32_t first=UINT32_MAX;
            for(unsigned i=0;i<spans_count_;++i)if(cursors_[i].begin&&cursors_[i].begin<first){first=cursors_[i].begin;best=i;}
            if(best==spans_count_||(union_begin_&&first>union_end_))return;
            if(!union_begin_)union_begin_=first;
            union_end_=std::max(union_end_,cursors_[best].end);next_range(best);
        }
    }
    void reset_union(bool raw){
        raw_=raw;for(unsigned i=0;i<spans_count_;++i){cursors_[i]={};cursors_[i].next=spans_[i].begin;next_range(i);}next_union();
    }
    uint32_t covered(uint32_t a,uint32_t b){
        uint32_t result=0;
        while(union_begin_&&union_begin_<b){
            const uint32_t first=std::max(a,union_begin_),last=std::min(b,union_end_);
            if(last>first)result+=last-first;
            if(union_end_>b)break;
            next_union();
        }return result;
    }
    void schedule(){
        const unsigned duration=duration_ms(count_);
        // Each retained marker has an ordinary minimum visible time.
        // File transitions request 200 ms, capped collectively for dense views.
        const unsigned floor=40;unsigned extra=0;uint64_t sum=0;
        reset_union(false);uint64_t elapsed=0;
        for(unsigned i=0;i<count_;++i){
            const auto a=at(refs_[i].index).utc,b=i+1<count_?at(refs_[i+1].index).utc:a;
            const auto dt=covered(a,b);const uint64_t prior=elapsed;elapsed+=dt;
            weights_[i]=effective_?uint16_t(elapsed*65535/effective_-prior*65535/effective_):0;sum+=weights_[i];
            intervals_[i]=floor;
        }
        // If only discrete events or zero-length tracks are present, use
        // uniform animation. No arbitrary waits for dates between events.
        if(!sum){for(unsigned i=0;i<count_;++i)intervals_[i]=uint16_t((uint64_t(i+1)*duration/count_)-(uint64_t(i)*duration/count_));}
        else{
            reset_union(true);
            for(unsigned i=0;i+1<count_;++i){const auto a=at(refs_[i].index).utc,b=at(refs_[i+1].index).utc;
                // Uncovered wall time lies outside all selected track files.
                // A manual pause is inside a file and has no extra dwell.
                if(covered(a,b)<b-a){intervals_[i]=200;extra+=200-floor;}
            }
            const unsigned cap=std::min(extra,std::min(duration/5,duration-count_*floor));
            unsigned given=0,wanted=0;
            for(unsigned i=0;i<count_;++i){wanted+=intervals_[i]-floor;const unsigned next=extra?unsigned(uint64_t(wanted)*cap/extra):0;intervals_[i]=uint16_t(floor+next-given);given=next;}
            // Reserve zero-weight slots first, then fix positive slots
            // below their floor. Remaining positive slots get the exact
            // proportional share, with cumulative integer rounding.
            unsigned budget=duration;uint64_t weight=sum;
            for(unsigned i=0;i<count_;++i)if(!weights_[i])budget-=intervals_[i];
            bool changed=true;
            while(changed&&weight){changed=false;for(unsigned i=0;i<count_;++i){
                if(!weights_[i])continue;
                if(uint64_t(weights_[i])*budget<uint64_t(intervals_[i])*weight){budget-=intervals_[i];weight-=weights_[i];weights_[i]=0;changed=true;}
            }}
            if(weight){uint64_t cumulative=0;unsigned prior=0;
                for(unsigned i=0;i<count_;++i)if(weights_[i]){cumulative+=weights_[i];unsigned next=unsigned(cumulative*budget/weight);intervals_[i]=uint16_t(next-prior);prior=next;}
            }else if(budget){intervals_[count_-1]=uint16_t(intervals_[count_-1]+budget);}

        }
        min_interval_=UINT32_MAX;for(unsigned i=0;i<count_;++i)min_interval_=std::min(min_interval_,unsigned(intervals_[i]));
    }
    bool add(const void* data,const Point& (*read)(const void*,unsigned),unsigned n,Kind kind,const TrackTiming* timing=nullptr){
        if(!n)return true;
        if(!data||spans_count_==spans_limit||n>points_limit-total_)return false;
        spans_[spans_count_++]={data,read,uint16_t(total_),uint16_t(n),kind,timing,0,0};total_+=n;return true;
    }
    const Point& at(unsigned index)const{
        unsigned lo=0,hi=spans_count_;
        while(lo+1<hi){unsigned m=(lo+hi)/2;if(spans_[m].first<=index)lo=m;else hi=m;}
        const auto& s=spans_[lo];return s.read(s.data,index-s.first);
    }
    struct Access {
        const Timeline* timeline;
        bool read(const Ref& r,Point& p)const{
            if(r.index>=timeline->total_)return false;
            p=timeline->at(r.index);p.flags=r.flags;p.importance=r.importance;return p.valid();
        }
        void update(Ref& r,uint8_t flags,uint8_t importance)const{r.flags=flags;r.importance=importance;}
    };
public:
    map_geometry::FitBounds bounds{};
    bool add_points(const Point* points,unsigned n,const TrackTiming* timing=nullptr){
        return add(points,[](const void* p,unsigned i)->const Point&{return static_cast<const Point*>(p)[i];},n,Kind::Track,timing);
    }
    template<class T,Point T::*Member>
    bool add_records(const T* records,unsigned n,Kind kind){
        return add(records,[](const void* p,unsigned i)->const Point&{return static_cast<const T*>(p)[i].*Member;},n,kind);
    }
    bool build(){
        count_=0;bounds={};effective_=0;limited_=false;
        sampling::Demand demand[spans_limit]{};
        unsigned shares[spans_limit]{},dated=0,minima=0;
        for(unsigned i=0;i<spans_count_;++i){
            auto& s=spans_[i];demand[i].kind=s.kind;s.begin=s.end=0;
            for(unsigned j=0;j<s.count;++j){
                const auto& p=s.read(s.data,j);
                if(p.valid()&&p.dated()&&p.kind()==s.kind){
                    ++demand[i].count;++dated;bounds.add(p.world());if(!s.begin||p.utc<s.begin)s.begin=p.utc;s.end=std::max(s.end,p.utc);
                }
            }
            if(demand[i].count&&s.kind==Kind::Track&&s.timing){
                if(s.timing->first&&s.timing->last>=s.timing->first){s.begin=std::min(s.begin,s.timing->first);s.end=std::max(s.end,s.timing->last);}
                limited_|=s.timing->limited;
            }
            minima+=std::min(2u,demand[i].count);
        }
        if(!dated)return false;
        reset_union(false);effective_=covered(0,UINT32_MAX);
        const unsigned upper=dated<=sampling::playback_limit?dated:sampling::playback_target;
        // Always reserve per-source endpoint slots where the hard cap
        // permits; then size the reference stream for the trip overview.
        const unsigned budget=std::min(upper,std::max(minima,effective_?span_budget(effective_):upper));
        // Discrete events have priority, but must not consume all the
        // interior track slots in a dense mixed selection. Reserve up to
        // half the budget for the journey, then use the same quota policy.
        unsigned tracks=0;for(unsigned i=0;i<spans_count_;++i)if(demand[i].kind==Kind::Track)tracks+=demand[i].count;
        const unsigned event_budget=budget-std::min(tracks,budget/2);
        if(dated>budget&&tracks&&dated-tracks>event_budget){
            unsigned track_counts[spans_limit]{};
            for(unsigned i=0;i<spans_count_;++i)if(demand[i].kind==Kind::Track){track_counts[i]=demand[i].count;demand[i].count=0;}
            if(!sampling::quotas(demand,spans_count_,event_budget,shares))return false;
            for(unsigned i=0;i<spans_count_;++i)demand[i].count=demand[i].kind==Kind::Track?track_counts[i]:shares[i];
        }
        if(!sampling::quotas(demand,spans_count_,budget,shares))return false;
        for(unsigned i=0;i<spans_count_;++i){
            const auto& s=spans_[i];if(!shares[i])continue;
            sampling::Sampler<Ref,Access> sampler(refs_+count_,shares[i],Access{this});
            bool cut=false;
            for(unsigned j=0;j<s.count;++j){
                const auto& p=s.read(s.data,j);
                if(!p.valid()||!p.dated()||p.kind()!=s.kind){if(p.flags&(sampling::Start|sampling::GapAfter))cut=true;continue;}
                auto r=sampling::reference(uint16_t(s.first+j),p);
                if(cut){r.flags|=sampling::Start;cut=false;}
                if(!sampler.push(r)){count_=0;return false;}
            }
            count_+=sampler.finish();
        }
        std::sort(refs_,refs_+count_,[this](const Ref& a,const Ref& b){
            const auto ta=at(a.index).utc,tb=at(b.index).utc;
            return ta==tb?a.index<b.index:ta<tb;
        });
        if(!count_)return false;
        schedule();return true;
    }
    unsigned count()const{return count_;}
    bool point(unsigned i,Point& out)const{return i<count_&&Access{this}.read(refs_[i],out);}
    uint32_t effective_seconds()const{return effective_;}
    bool timing_limited()const{return limited_;}
    unsigned interval_ms(unsigned i)const{return i<count_?intervals_[i]:0;}
    unsigned min_interval_ms()const{return min_interval_;}
    // Prefix duration for an explicit seek, calculated from the existing
    // bounded schedule. No secondary index or coordinate allocation.
    unsigned elapsed_ms(unsigned index)const{unsigned elapsed=0;for(unsigned i=0;i<std::min(index,count_);++i)elapsed+=intervals_[i];return elapsed;}
};
static_assert(sizeof(Timeline)<=8192,"Playback index and timing scratch must remain lightweight");

enum class State:uint8_t { Idle,Playing,Paused,Finished };
class Clock {
    State state_=State::Idle;
    unsigned count_=0,index_=0,speed_=1,step_=0,elapsed_=0,current_=0,minimum_=40;
    uint32_t due_=0;
    unsigned scaled(unsigned value)const{return speed_==0?value*2:speed_==2?value/2:value;}
    unsigned uniform(unsigned i)const{return unsigned(uint64_t(i+1)*duration_ms(count_)/count_-uint64_t(i)*duration_ms(count_)/count_);}
    unsigned interval()const{return std::max(1u,scaled(elapsed_+current_)-scaled(elapsed_));}
public:
    State state()const{return state_;}
    unsigned index()const{return index_;}
    unsigned count()const{return count_;}
    unsigned speed()const{return speed_;}
    unsigned poll_ms()const{if(state_!=State::Playing||!count_)return 50;const unsigned regular=scaled(minimum_);return regular<50?16:regular<65?32:50;}
    void start(unsigned count,uint32_t now,unsigned first_interval=0,unsigned minimum=0){
        *this={};count_=count;state_=count?State::Playing:State::Idle;if(!count_)return;
        minimum_=minimum?minimum:duration_ms(count_)/count_;current_=first_interval?first_interval:uniform(0);
        step_=interval();due_=now+step_;
    }
    bool seek(unsigned index,uint32_t now,unsigned elapsed,unsigned current,bool playing){
        const unsigned duration=duration_ms(count_);
        if(state_==State::Idle||index>=count_||!current||elapsed>duration||current>duration-elapsed)return false;
        index_=index;elapsed_=elapsed;current_=current;state_=playing?State::Playing:State::Paused;
        step_=interval();due_=now+step_;return true;
    }
    void toggle(uint32_t now){
        if(state_==State::Playing)state_=State::Paused;
        else if(state_==State::Paused){state_=State::Playing;step_=interval();due_=now+step_;}
    }
    void change_speed(uint32_t now){speed_=(speed_+1)%3;step_=interval();due_=now+step_;}
    bool ready(uint32_t now)const{return state_==State::Playing&&int32_t(now-due_)>=0;}
    // At most one marker update per UI tick; no catch-up burst after a stall.
    bool tick(uint32_t now,unsigned next_interval=0){
        if(!ready(now))return false;
        if(index_+1==count_){state_=State::Finished;return false;}
        ++index_;elapsed_+=current_;current_=next_interval?next_interval:uniform(index_);step_=interval();
        due_+=step_;if(int32_t(now-due_)>=0)due_=now+step_;return true;
    }
};
}
