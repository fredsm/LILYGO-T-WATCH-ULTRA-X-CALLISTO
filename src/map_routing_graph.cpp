#include "map_routing_graph.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdlib>
#include <new>
namespace maps {
namespace {
uint32_t u32(const uint8_t* p){return uint32_t(p[0])|uint32_t(p[1])<<8|uint32_t(p[2])<<16|uint32_t(p[3])<<24;}
int32_t i32(const uint8_t* p){uint32_t v=u32(p);int32_t n;std::memcpy(&n,&v,4);return n;}
uint32_t hash(uint32_t h,const uint8_t* p,unsigned n){while(n--)h=(h^*p++)*16777619u;return h;}
}
void RoutingGraph::clear(){std::free(nodes);std::free(edges);nodes=nullptr;edges=nullptr;node_count=edge_count=0;}
RoutingGraph::~RoutingGraph(){clear();}
unsigned RoutingGraph::edge_end(unsigned n) const{return nodes&&n<node_count?(n+1<node_count?nodes[n+1].first_edge:edge_count):0;}
bool valid_routing_graph_path(const char* p){
    constexpr char prefix[]="/maps/index/routing/";if(!p)return false;
    size_t n=std::strlen(p);if(n<=sizeof(prefix)+3||n>=192||std::strncmp(p,prefix,sizeof(prefix)-1)||std::strcmp(p+n-4,".rg1"))return false;
    const char* s=p+sizeof(prefix)-1;if(*s=='.'||std::strstr(s,".."))return false;
    for(;*s;++s)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='_'||*s=='-'||*s=='.'))return false;
    return true;
}
GraphStatus load_routing_graph(const char* path,RoutingGraph& out,GraphCancel cancel,void* context){
    out.clear();if(!valid_routing_graph_path(path))return GraphStatus::Invalid;
    if(cancel&&cancel(context))return GraphStatus::Cancelled;
    auto f=SD.open(path,FILE_READ);if(!f)return GraphStatus::Unavailable;
    uint8_t h[32]{};if(f.read(h,sizeof(h))!=sizeof(h)||std::memcmp(h,"RGR1",4)||u32(h+4)!=1||u32(h+20)!=12||u32(h+24)!=12||u32(h+28)){f.close();return GraphStatus::Invalid;}
    const unsigned n=u32(h+8),e=u32(h+12);
    if(n>graph_node_limit||e>graph_edge_limit){f.close();return GraphStatus::Limit;}
    if(!n||!e||f.size()!=32+uint64_t(n+e)*12){f.close();return GraphStatus::Invalid;}
    RoutingGraph staged;
    auto alloc=[](size_t bytes){return storage_allocate(bytes<1024?1024:bytes);};
    staged.nodes=static_cast<GraphNode*>(alloc(n*sizeof(GraphNode)));
    staged.edges=static_cast<GraphEdge*>(alloc(e*sizeof(GraphEdge)));
    auto* bytes=static_cast<uint8_t*>(alloc(3072));
    GraphStatus status=GraphStatus::Ready;uint32_t sum=2166136261u,previous=0;
    if(!staged.nodes||!staged.edges||!bytes)status=GraphStatus::Limit;
    for(unsigned section=0;section<2&&status==GraphStatus::Ready;++section){
        unsigned count=section?e:n;
        for(unsigned i=0;i<count&&status==GraphStatus::Ready;){
            if(cancel&&cancel(context)){status=GraphStatus::Cancelled;break;}
            unsigned batch=count-i>256?256:count-i,len=batch*12;
            if(f.read(bytes,len)!=len){status=GraphStatus::Invalid;break;}
            sum=hash(sum,bytes,len);
            for(unsigned j=0;j<batch;++j){
                const uint8_t* p=bytes+j*12;
                if(!section){
                    GraphNode node{i32(p),i32(p+4),u32(p+8)};
                    if(node.lat_e7<-900000000||node.lat_e7>900000000||node.lon_e7<-1800000000||node.lon_e7>1800000000||node.first_edge>e||node.first_edge<previous||(!i&&!j&&node.first_edge)){status=GraphStatus::Invalid;break;}
                    previous=node.first_edge;new(staged.nodes+i+j) GraphNode(node);
                }else{
                    GraphEdge edge{u32(p),u32(p+4),u32(p+8)};
                    if(edge.target>=n||!edge.distance_cm||!(edge.flags&graph_profile_mask)||(edge.flags&~graph_flag_mask)){status=GraphStatus::Invalid;break;}
                    new(staged.edges+i+j) GraphEdge(edge);
                }
            }
            i+=batch;
        }
    }
    f.close();std::free(bytes);
    if(status==GraphStatus::Ready&&sum!=u32(h+16))status=GraphStatus::Invalid;
    if(status==GraphStatus::Ready&&cancel&&cancel(context))status=GraphStatus::Cancelled;
    if(status==GraphStatus::Ready){out.nodes=staged.nodes;out.edges=staged.edges;out.node_count=n;out.edge_count=e;staged.nodes=nullptr;staged.edges=nullptr;}
    return status;
}
}
