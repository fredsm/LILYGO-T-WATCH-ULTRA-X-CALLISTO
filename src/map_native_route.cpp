#include "map_native_route.h"
#include "map_native_maneuvers.h"
#include "storage_manager.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <new>
namespace maps {
namespace {
constexpr uint32_t none=UINT32_MAX;
constexpr uint64_t infinity=UINT64_MAX;
struct State {uint64_t cost,priority;uint32_t parent,pos;};
struct Scratch {
    State* states=nullptr;uint32_t* heap=nullptr;uint8_t* access=nullptr;unsigned size=0;
    ~Scratch(){std::free(states);std::free(heap);std::free(access);}
    bool init(unsigned n){
        states=static_cast<State*>(storage_allocate(std::max(size_t(1024),n*sizeof(State))));
        heap=static_cast<uint32_t*>(storage_allocate(std::max(size_t(1024),n*sizeof(uint32_t))));
        access=static_cast<uint8_t*>(storage_allocate(std::max(size_t(1024),size_t(n))));
        if(access)std::fill(access,access+n,0);
        return states&&heap&&access;
    }
    void reset(unsigned n){size=0;for(unsigned i=0;i<n;++i)new(states+i) State{infinity,infinity,none,none};}
    bool less(unsigned a,unsigned b)const{
        auto x=heap[a],y=heap[b];return states[x].priority<states[y].priority||(states[x].priority==states[y].priority&&x<y);
    }
    void swap(unsigned a,unsigned b){std::swap(heap[a],heap[b]);states[heap[a]].pos=a;states[heap[b]].pos=b;}
    void push_or_decrease(uint32_t node){
        unsigned i=states[node].pos;
        if(i==none){i=size++;heap[i]=node;states[node].pos=i;}
        while(i){unsigned p=(i-1)/2;if(!less(i,p))break;swap(i,p);i=p;}
    }
    uint32_t pop(){
        uint32_t node=heap[0];states[node].pos=none;--size;
        if(size){heap[0]=heap[size];states[heap[0]].pos=0;unsigned i=0;
            while(i*2+1<size){unsigned c=i*2+1;if(c+1<size&&less(c+1,c))++c;if(!less(c,i))break;swap(c,i);i=c;}}
        return node;
    }
};
RoutePoint point(const GraphNode& n){return {n.lat_e7,n.lon_e7,false};}
double distance(const GraphNode& a,const GraphNode& b){return route_distance(route_coordinate(point(a)),route_coordinate(point(b)));}
bool stopped(RoutingCancel cancel,void* context){return cancel&&cancel(context);}
bool allowed(const GraphEdge& edge,const RoutingRequest& q){
    return (edge.flags&(1u<<unsigned(q.profile)))&&(!q.avoid_highways||!(edge.flags&graph_highway));
}
uint64_t edge_cost(const GraphEdge& edge,const RoutingRequest& q){
    uint64_t cost=edge.distance_cm;
    if(q.prefer_trails&&(q.profile==TravelProfile::Hiking||q.profile==TravelProfile::Walking)&&!(edge.flags&graph_trail))cost+=cost/4;
    return cost;
}
uint32_t speed_cm_s(TravelProfile p){
    const uint32_t speeds[]={111,139,417,1111};return speeds[unsigned(p)];
}
uint32_t snap(const RoutingGraph& g,const RoutePoint& target,const uint8_t* access,uint8_t required,RoutingCancel cancel,void* ctx){
    double best=1000.0;uint32_t chosen=none;auto c=route_coordinate(target);
    for(unsigned i=0;i<g.node_count;++i){
        if((i&127u)==0&&stopped(cancel,ctx))return none;
        if((access[i]&required)!=required)continue;
        double d=route_distance(c,route_coordinate(point(g.nodes[i])));
        if(d<=best&&(chosen==none||d<best)){best=d;chosen=i;}
    }return chosen;
}
uint64_t heuristic(const RoutingGraph& g,uint32_t n,uint32_t goal,double scale){
    return uint64_t(distance(g.nodes[n],g.nodes[goal])*scale);
}
RoutingStatus leg(const RoutingGraph& g,const RoutingRequest& q,Scratch& s,uint32_t start,uint32_t goal,double scale,CalculatedRoute& r,uint64_t& total,RoutingCancel cancel,void* ctx){
    if(start==goal){if(!r.count)r.points[r.count++]=point(g.nodes[start]);return RoutingStatus::Ready;}
    s.reset(g.node_count);s.states[start].cost=0;s.states[start].priority=heuristic(g,start,goal,scale);s.push_or_decrease(start);
    unsigned operations=0;
    while(s.size){
        if(stopped(cancel,ctx))return RoutingStatus::Cancelled;
        uint32_t u=s.pop();if(u==goal)break;
        for(unsigned i=g.nodes[u].first_edge;i<g.edge_end(u);++i){
            if((++operations&127u)==0&&stopped(cancel,ctx))return RoutingStatus::Cancelled;
            if(operations>graph_edge_limit*4u)return RoutingStatus::Limit;
            const auto& e=g.edges[i];if(!allowed(e,q))continue;
            uint64_t next=s.states[u].cost+edge_cost(e,q);
            auto& v=s.states[e.target];if(next>=v.cost)continue;
            v.cost=next;v.parent=i;v.priority=next+heuristic(g,e.target,goal,scale);s.push_or_decrease(e.target);
        }
    }
    if(s.states[goal].cost==infinity)return RoutingStatus::NoRoute;
    unsigned first=r.count;uint32_t u=goal;
    while(u!=start){
        if(u==none||r.count>=q.max_points)return RoutingStatus::Limit;
        r.points[r.count++]=point(g.nodes[u]);
        uint32_t edge=s.states[u].parent;if(edge>=g.edge_count)return RoutingStatus::Invalid;
        total+=g.edges[edge].distance_cm;
        // CSR offsets are monotonic; upper bound identifies the source of an edge.
        unsigned lo=0,hi=g.node_count;
        while(lo+1<hi){unsigned mid=lo+(hi-lo)/2;if(g.nodes[mid].first_edge<=edge)lo=mid;else hi=mid;}
        u=lo;
    }
    if(!first){if(r.count>=q.max_points)return RoutingStatus::Limit;r.points[r.count++]=point(g.nodes[start]);}
    std::reverse(r.points+first,r.points+r.count);
    return RoutingStatus::Ready;
}
}
RoutingStatus calculate_native_route(const RoutingGraph& g,const RoutingRequest& q,CalculatedRoute& r,RoutingCancel cancel,void* ctx){
    r.count=r.maneuver_count=r.distance_m=r.duration_s=r.request_id=0;r.engine=RouteEngine::Native;r.profile=q.profile;
    auto fail=[&](RoutingStatus s){r.count=r.maneuver_count=r.distance_m=r.duration_s=r.request_id=0;return s;};
    if(!valid_routing_request(q)||!g.nodes||!g.edges||!g.node_count||!g.edge_count||g.node_count>graph_node_limit||g.edge_count>graph_edge_limit)return RoutingStatus::Invalid;
    if(stopped(cancel,ctx))return RoutingStatus::Cancelled;
    // Derive a conservative lower bound on cost per geographic metre.
    // Arbitrary imported edge costs may be shorter than geographic distances.
    // A zero bound degenerates to Dijkstra rather than risking a wrong path.
    Scratch scratch;if(!scratch.init(g.node_count))return RoutingStatus::Limit;
    double scale=100.0;
    for(unsigned u=0;u<g.node_count;++u){
        if((u&127u)==0&&stopped(cancel,ctx))return RoutingStatus::Cancelled;
        auto& n=g.nodes[u];unsigned end=g.edge_end(u);
        if(n.lat_e7<-900000000||n.lat_e7>900000000||n.lon_e7<-1800000000||n.lon_e7>1800000000||(!u&&n.first_edge)||n.first_edge>end||end>g.edge_count)return RoutingStatus::Invalid;
    }
    for(unsigned u=0;u<g.node_count;++u){
        for(unsigned i=g.nodes[u].first_edge;i<g.edge_end(u);++i){
            if((i&127u)==0&&stopped(cancel,ctx))return RoutingStatus::Cancelled;
            auto& e=g.edges[i];if(e.target>=g.node_count||!e.distance_cm||!(e.flags&graph_profile_mask)||(e.flags&~graph_flag_mask))return RoutingStatus::Invalid;
            if(!allowed(e,q))continue;
            scratch.access[u]|=1;scratch.access[e.target]|=2;
            double d=distance(g.nodes[u],g.nodes[e.target]);if(d>0)scale=std::min(scale,double(edge_cost(e,q))/d);
        }
    }
    scale*=0.99;
    uint32_t stops[routing_via_limit+2]{};
    for(unsigned i=0;i<q.via_count+2;++i){
        const RoutePoint& p=i==0?q.origin.point:i==q.via_count+1?q.destination.point:q.via[i-1].point;
        uint8_t required=i==0?1:i==q.via_count+1?2:3;
        stops[i]=snap(g,p,scratch.access,required,cancel,ctx);if(stopped(cancel,ctx))return RoutingStatus::Cancelled;if(stops[i]==none)return RoutingStatus::NoRoute;
    }
    uint64_t total=0;
    for(unsigned i=1;i<q.via_count+2;++i){
        auto s=leg(g,q,scratch,stops[i-1],stops[i],scale,r,total,cancel,ctx);
        if(s!=RoutingStatus::Ready)return fail(s);
    }
    if(stopped(cancel,ctx))return fail(RoutingStatus::Cancelled);
    if(r.count<2||!total)return fail(RoutingStatus::NoRoute);
    if(total/100>UINT32_MAX)return fail(RoutingStatus::Limit);
    uint64_t duration=(total+speed_cm_s(q.profile)-1)/speed_cm_s(q.profile);
    if(duration>UINT32_MAX)return fail(RoutingStatus::Limit);
    r.request_id=q.id;r.distance_m=uint32_t(total/100);r.duration_s=uint32_t(duration);
    if(!generate_native_maneuvers(r,cancel,ctx))return fail(stopped(cancel,ctx)?RoutingStatus::Cancelled:RoutingStatus::Invalid);
    return valid_calculated_route(q,r)?RoutingStatus::Ready:fail(RoutingStatus::Invalid);
}
RoutingStatus calculate_native_route_file(const char* path,const RoutingRequest& q,CalculatedRoute& r,RoutingCancel cancel,void* ctx){
    r.count=r.maneuver_count=r.distance_m=r.duration_s=r.request_id=0;
    if(!valid_routing_request(q))return RoutingStatus::Invalid;
    RoutingGraph graph;auto s=load_routing_graph(path,graph,cancel,ctx);
    switch(s){
        case GraphStatus::Ready:return calculate_native_route(graph,q,r,cancel,ctx);
        case GraphStatus::Unavailable:return RoutingStatus::Unavailable;
        case GraphStatus::Limit:return RoutingStatus::Limit;
        case GraphStatus::Cancelled:return RoutingStatus::Cancelled;
        default:return RoutingStatus::Invalid;
    }
}
}
