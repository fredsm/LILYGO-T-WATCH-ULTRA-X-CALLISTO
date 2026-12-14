#include "map_native_route.h"
#include "map_native_maneuvers.h"
#include "storage_manager.h"
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <new>
namespace maps {
namespace {
using namespace rg2;
constexpr uint32_t none=UINT32_MAX;
constexpr unsigned slots=32768, limit=24576;
struct State {
    uint64_t cost=UINT64_MAX,priority=UINT64_MAX;
    uint32_t id=none,distance=0;
    uint16_t parent=UINT16_MAX,pos=UINT16_MAX,shortcut=UINT16_MAX;
};
struct Scratch {
    State* states=nullptr;
    uint16_t* heap=nullptr;
    uint32_t* path=nullptr;
    unsigned size=0,used=0;
    ~Scratch(){std::free(states);std::free(heap);std::free(path);}
    bool init(){
        states=static_cast<State*>(storage_allocate(slots*sizeof(State)));
        heap=static_cast<uint16_t*>(storage_allocate(limit*sizeof(uint16_t)));
        path=static_cast<uint32_t*>(storage_allocate(routing_point_limit*sizeof(uint32_t)));
        return states&&heap&&path;
    }
    void reset(){
        size=used=0;
        for(unsigned i=0;i<slots;++i)new(states+i) State{};
    }
    unsigned find(uint32_t id){
        unsigned i=(id*2654435761u)>>17;
        while(states[i].id!=id){
            if(states[i].id==none){
                if(used>=limit)return none;
                ++used;states[i].id=id;break;
            }
            i=(i+1)&(slots-1);
        }
        return i;
    }
    bool less(unsigned a,unsigned b)const{
        auto x=heap[a],y=heap[b];return states[x].priority<states[y].priority||(states[x].priority==states[y].priority&&x<y);
    }
    void swap(unsigned a,unsigned b){std::swap(heap[a],heap[b]);states[heap[a]].pos=a;states[heap[b]].pos=b;}
    void push_or_decrease(unsigned node){
        unsigned i=states[node].pos;
        if(i==UINT16_MAX){i=size++;heap[i]=node;states[node].pos=i;}
        while(i){unsigned p=(i-1)/2;if(!less(i,p))break;swap(i,p);i=p;}
    }
    unsigned pop(){
        unsigned node=heap[0];states[node].pos=UINT16_MAX;--size;
        if(size){heap[0]=heap[size];states[heap[0]].pos=0;unsigned i=0;
            while(i*2+1<size){unsigned c=i*2+1;if(c+1<size&&less(c+1,c))++c;if(!less(c,i))break;swap(c,i);i=c;}}
        return node;
    }
};
bool stopped(RoutingCancel cancel,void* context){return cancel&&cancel(context);}
RoutingStatus leg(Graph& g,const RoutingRequest& q,Scratch& s,uint32_t start,uint32_t goal,
                  CalculatedRoute& r,uint64_t& total,RoutingCancel cancel,void* ctx){
    if(start==goal)return RoutingStatus::Ready;
    Cell cell;
    if(!g.get(goal,cell))return g.status;
    auto dest=route_coordinate(cell.point(goal&511));
    unsigned profile=unsigned(q.profile);
    bool trails=profile<2&&q.prefer_trails;
    unsigned mode=profile<2?profile*4+2*q.avoid_highways+trails:8+(profile-2)*2+q.avoid_highways;
    s.reset();
    unsigned first=s.find(start);
    s.states[first].cost=0;s.states[first].priority=0;s.push_or_decrease(first);
    unsigned found=none,operations=0;
    while(s.size){
        if(stopped(cancel,ctx))return RoutingStatus::Cancelled;
        unsigned u=s.pop();
        const auto& current=s.states[u];
        uint32_t id=current.id,base=id&~511u,slot=id&511;
        if(id==goal){found=u;break;}
        if(!g.get(id,cell))return g.status;
        auto relax=[&](uint32_t target,uint64_t weight,uint32_t distance,unsigned shortcut)->RoutingStatus{
            if(++operations>500000)return RoutingStatus::Limit;
            unsigned index=s.find(target);
            if(index==none)return RoutingStatus::Limit;
            auto& v=s.states[index];
            uint64_t cost=current.cost+weight;
            if(cost>=v.cost)return RoutingStatus::Ready;
            if(v.cost==UINT64_MAX){
                Cell other;
                if(!g.get(target,other,cell.data))return g.status;
                v.priority=uint64_t(route_distance(route_coordinate(other.point(target&511)),dest)*g.scale);
            }else v.priority-=v.cost;
            v.cost=cost;v.priority+=cost;v.parent=u;v.distance=distance;v.shortcut=shortcut;
            s.push_or_decrease(index);
            return RoutingStatus::Ready;
        };
        // In transit cells, boundary-to-boundary paths replace internal edges.
        bool transit=cell.extra&&(cell.access(slot)&256)&&(start>>9)!=(id>>9)&&(goal>>9)!=(id>>9);
        for(unsigned i=cell.first(slot);i<cell.first(slot+1);++i){
            const auto* edge=cell.edge(i);
            unsigned target=read32(edge),distance=read32(edge+4),flags=read32(edge+8);
            if(transit&&(target>>9)==(id>>9))continue;
            if(!(flags&(1u<<profile))||(q.avoid_highways&&(flags&graph_highway)))continue;
            uint64_t cost=distance;
            if(trails&&!(flags&graph_trail))cost+=cost/4;
            auto status=relax(target,cost,distance,UINT16_MAX);
            if(status!=RoutingStatus::Ready)return status;
        }
        if(transit){
            for(unsigned off=0;off<cell.extra;){
                auto p=cell.shortcuts()+off;
                if(read16(p)>slot)break;
                if(read16(p)==slot&&(read16(p+4)&(1u<<mode))){
                    auto status=relax(base|read16(p+2),read32(p+8),read32(p+12),off);
                    if(status!=RoutingStatus::Ready)return status;
                }
                off+=16+2*read16(p+6);
            }
        }
    }
    if(found==none)return RoutingStatus::NoRoute;
    unsigned begin=r.count;
    for(unsigned i=found;i!=first;){
        if(stopped(cancel,ctx))return RoutingStatus::Cancelled;
        const auto& v=s.states[i];
        if(!g.get(v.id,cell))return g.status;
        total+=v.distance;
        if(v.shortcut!=UINT16_MAX){
            if(unsigned(v.shortcut)+16>cell.extra)return RoutingStatus::Invalid;
            auto p=cell.shortcuts()+v.shortcut;
            unsigned n=read16(p+6);
            if(v.shortcut+16+2*n>cell.extra||read16(p+2)!=(v.id&511))return RoutingStatus::Invalid;
            if(r.count+n>q.max_points)return RoutingStatus::Limit;
            while(n){
                --n;
                auto slot=read16(p+16+2*n);
                if(slot>=cell.nodes)return RoutingStatus::Invalid;
                s.path[r.count]=(v.id&~511u)|slot;
                r.points[r.count++]=cell.point(slot);
            }
        }else{
            if(r.count>=q.max_points)return RoutingStatus::Limit;
            s.path[r.count]=v.id;
            r.points[r.count++]=cell.point(v.id&511);
        }
        i=v.parent;
    }
    if(!begin){
        if(r.count>=q.max_points)return RoutingStatus::Limit;
        if(!g.get(start,cell))return g.status;
        s.path[r.count]=start;
        r.points[r.count++]=cell.point(start&511);
    }
    std::reverse(s.path+begin,s.path+r.count);
    std::reverse(r.points+begin,r.points+r.count);
    return RoutingStatus::Ready;
}
}
RoutingStatus calculate_native_route_file(const char* path,const RoutingRequest& q,CalculatedRoute& r,RoutingCancel cancel,void* ctx){
    r.count=r.maneuver_count=r.distance_m=r.duration_s=r.request_id=0;r.engine=RouteEngine::Native;r.profile=q.profile;
    auto fail=[&](RoutingStatus s){r.count=r.maneuver_count=r.distance_m=r.duration_s=r.request_id=0;return s;};
    if(!valid_routing_request(q))return RoutingStatus::Invalid;
    rg2::Graph graph;
    if(!graph.open(path,cancel,ctx))return graph.status;
    uint32_t stops[routing_via_limit+2]{};
    for(unsigned i=0;i<q.via_count+2;++i){
        const auto& point=i==0?q.origin.point:i==q.via_count+1?q.destination.point:q.via[i-1].point;
        if(!graph.snap(point,i==0?1:i==q.via_count+1?2:3,q,stops[i]))return graph.status;
    }
    Scratch scratch;if(!scratch.init())return RoutingStatus::Limit;
    uint64_t total=0;
    for(unsigned i=1;i<q.via_count+2;++i){
        auto status=leg(graph,q,scratch,stops[i-1],stops[i],r,total,cancel,ctx);
        if(status!=RoutingStatus::Ready)return fail(status);
    }
    if(stopped(cancel,ctx))return fail(RoutingStatus::Cancelled);
    if(r.count<2||!total)return fail(RoutingStatus::NoRoute);
    constexpr unsigned speeds[]={111,139,417,1111};
    unsigned speed=speeds[unsigned(q.profile)];
    uint64_t duration=(total+speed-1)/speed;
    if(duration>UINT32_MAX||total/100>UINT32_MAX)return fail(RoutingStatus::Limit);
    r.request_id=q.id;r.distance_m=uint32_t(total/100);r.duration_s=uint32_t(duration);
    if(!generate_native_maneuvers(r,cancel,ctx))return fail(stopped(cancel,ctx)?RoutingStatus::Cancelled:RoutingStatus::Invalid);
    // Resolve outgoing street names only for actual turns. Omit ambiguous parallel roads.
    for(unsigned i=1;i+1<r.maneuver_count;++i){
        if(stopped(cancel,ctx))return fail(RoutingStatus::Cancelled);
        auto& m=r.maneuvers[i];
        unsigned j=m.point_index;
        if(j+1>=r.count)continue;
        uint32_t id=scratch.path[j];
        rg2::Cell cell;
        if(!graph.get(id,cell))return fail(graph.status);
        unsigned slot=id&511,offset=0;bool seen=false;
        for(unsigned k=cell.first(slot);k<cell.first(slot+1);++k){
            auto p=cell.edge(k);
            if(rg2::read32(p)!=scratch.path[j+1])continue;
            unsigned flags=rg2::read32(p+8);
            if(!(flags&(1u<<unsigned(q.profile)))||(q.avoid_highways&&(flags&graph_highway)))continue;
            if(seen){offset=0;break;}
            seen=true;
            offset=flags>>8;
        }
        if(offset){
            auto name=reinterpret_cast<const char*>(cell.shortcuts()+cell.extra+offset-1);
            size_t used=std::strlen(m.instruction);
            std::snprintf(m.instruction+used,sizeof(m.instruction)-used," onto %s",name);
        }
    }
    return valid_calculated_route(q,r)?RoutingStatus::Ready:fail(RoutingStatus::Invalid);
}
}
