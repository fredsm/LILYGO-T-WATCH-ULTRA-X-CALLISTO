#include "map_routing_graph.h"
#include "storage_manager.h"
#include <SD.h>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <new>
namespace maps {
bool valid_routing_graph_path(const char* p){
    constexpr char prefix[]="/maps/index/routing/";if(!p)return false;
    size_t n=std::strlen(p);if(n<=sizeof(prefix)+3||n>=192||std::strncmp(p,prefix,sizeof(prefix)-1)||std::strcmp(p+n-4,".rg2"))return false;
    const char* s=p+sizeof(prefix)-1;if(*s=='.'||std::strstr(s,".."))return false;
    for(;*s;++s)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='_'||*s=='-'||*s=='.'))return false;
    return true;
}
namespace rg2 {
constexpr unsigned page=4096, perPage=127, capacity=65536;
static uint32_t crc(const uint8_t* p,unsigned n){
    static constexpr uint32_t table[]={0,0x1db71064,0x3b6e20c8,0x26d930ac,
        0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,0xedb88320,0xf00f9344,
        0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c};
    uint32_t c=UINT32_MAX;
    while(n--){c^=*p++;c=(c>>4)^table[c&15];c=(c>>4)^table[c&15];}
    return ~c;
}
struct Entry {
    int32_t south,west,north,east;
    uint32_t offset,length,checksum,next;
    bool bounds()const{return south>=-900000000&&south<=north&&north<=900000000&&
        west>=-1800000000&&west<=east&&east<=1800000000;}
    bool near(const RoutePoint& p,double dx)const{
        if(double(p.lat_e7)<south-91000.0||double(p.lat_e7)>north+91000.0)return false;
        double x=p.lon_e7;
        return (x>=west-dx&&x<=east+dx)||x+3600000000.0<=east+dx||x-3600000000.0>=west-dx;
    }
};
struct Slot {
    uint32_t index=UINT32_MAX,used=0;
    uint8_t* bytes=nullptr;
    Cell cell;
    ~Slot(){std::free(bytes);}
};
struct Reader {
    File file;
    RoutingCancel cancel=nullptr;
    void* ctx=nullptr;
    uint32_t count=0,start=0,length=0,tick=0;
    Slot pages[4],cells[12];
    Entry region{};
    RoutingStatus& status;
    explicit Reader(RoutingStatus& s):status(s){}
    ~Reader(){if(file)file.close();}
    bool fail(RoutingStatus s=RoutingStatus::Invalid){status=s;return false;}
    bool stopped(){return cancel&&cancel(ctx);}
    bool read(uint32_t at,uint8_t* dst,unsigned len){
        if(stopped())return fail(RoutingStatus::Cancelled);
        if(!file.seek(at))return fail();
        while(len){
            if(stopped())return fail(RoutingStatus::Cancelled);
            unsigned n=len>page?page:len;
            if(file.read(dst,n)!=n)return fail();
            dst+=n;len-=n;
        }
        return true;
    }
    bool entry(unsigned i,Entry& e){
        if(i>=count)return fail();
        unsigned id=i/perPage;
        Slot& slot=pages[id%4];
        if(slot.index!=id){
            if(!slot.bytes)slot.bytes=static_cast<uint8_t*>(storage_allocate(page));
            if(!slot.bytes)return fail(RoutingStatus::Limit);
            if(!read((1+id)*page,slot.bytes,page))return false;
            if(read32(slot.bytes)!=id||crc(slot.bytes,page-4)!=read32(slot.bytes+page-4))return fail();
            slot.index=id;
        }
        auto p=slot.bytes+4+(i%perPage)*32;
        e={int32_t(read32(p)),int32_t(read32(p+4)),int32_t(read32(p+8)),int32_t(read32(p+12)),
           read32(p+16),read32(p+20),read32(p+24),read32(p+28)};
        if(!e.bounds()||e.next<=i||e.next>count)return fail();
        if(!e.offset)return (e.next>i+2&&!e.length&&!e.checksum)||fail();
        return (e.next==i+1&&e.offset>=start&&e.length>=28&&e.length<=capacity&&
                uint64_t(e.offset)+e.length<=length)||fail();
    }
    bool validate(Cell& c,const Entry& e){
        c.nodes=read32(c.data);c.edges=read32(c.data+4);c.extra=read32(c.data+8);
        if(!c.nodes||c.nodes>512||12+16*c.nodes+12ull*c.edges+c.extra>e.length||c.first(0))return fail();
        for(unsigned i=0;i<c.nodes;++i){
            auto p=c.point(i);
            if(p.lat_e7<e.south||p.lat_e7>e.north||p.lon_e7<e.west||p.lon_e7>e.east||
               c.first(i)>c.first(i+1)||c.first(i+1)>c.edges||c.access(i)>511)return fail();
        }
        for(unsigned i=0;i<c.edges;++i){
            auto p=c.edge(i);unsigned flags=read32(p+8);
            if((read32(p)>>9)>=count||!read32(p+4)||!(flags&15)||(flags&192))return fail();
            unsigned offset=flags>>8;
            if(offset){
                const uint8_t* labels=c.shortcuts()+c.extra;
                unsigned bytes=unsigned(c.data+e.length-labels);
                if(offset>bytes)return fail();
                const uint8_t* name=labels+offset-1;
                unsigned available=bytes-offset+1;
                auto end=static_cast<const uint8_t*>(std::memchr(name,0,available>65?65:available));
                if(!end||end==name)return fail();
                for(;name<end;++name)if(*name<32||*name==127)return fail();
            }
        }
        for(unsigned i=0;i<c.extra;){
            auto p=c.shortcuts()+i;
            if(c.extra-i<16)return fail();
            unsigned steps=read16(p+6);
            if(!steps||steps>=c.nodes||16+2*steps>c.extra-i||read16(p)>=c.nodes||!read16(p+4)||
               read16(p+4)>4095||!read32(p+12)||read32(p+8)<read32(p+12)||read16(p+2)!=read16(p+14+2*steps))return fail();
            for(unsigned j=0;j<steps;++j)if(read16(p+16+2*j)>=c.nodes)return fail();
            i+=16+2*steps;
        }
        return true;
    }
};
Graph::~Graph(){if(reader){reader->~Reader();std::free(reader);}}
bool Graph::open(const char* path,RoutingCancel cancel,void* ctx){
    if(reader||!valid_routing_graph_path(path)){status=RoutingStatus::Invalid;return false;}
    void* mem=storage_allocate(sizeof(Reader));
    if(!mem){status=RoutingStatus::Limit;return false;}
    reader=new(mem) Reader(status);
    auto& r=*reader;r.cancel=cancel;r.ctx=ctx;
    if(r.stopped())return r.fail(RoutingStatus::Cancelled);
    r.file=SD.open(path,FILE_READ);if(!r.file)return r.fail(RoutingStatus::Unavailable);
    auto* h=r.pages[0].bytes=static_cast<uint8_t*>(storage_allocate(page));
    if(!h)return r.fail(RoutingStatus::Limit);
    if(!r.read(0,h,page))return false;
    r.length=read32(h+8);r.count=read32(h+12);
    r.region={int32_t(read32(h+32)),int32_t(read32(h+36)),int32_t(read32(h+40)),int32_t(read32(h+44)),0,0,0,0};
    if(std::memcmp(h,"RGR2",4)||read32(h+4)!=2||crc(h,page-4)!=read32(h+page-4)||
       r.file.size()!=r.length||!r.count||r.count>=(1u<<23)||!read32(h+16)||!read32(h+20)||
       read32(h+24)>99000||!r.region.bounds())return r.fail();
    scale=read32(h+24)/1000.0;
    r.start=page*(1+(r.count+perPage-1)/perPage);
    return r.start<r.length||r.fail();
}
bool Graph::get(uint32_t id,Cell& c,const uint8_t* pinned){
    auto& r=*reader;
    unsigned idx=id>>9;
    Slot* victim=nullptr;
    for(auto& slot:r.cells){
        if(slot.index==idx){victim=&slot;break;}
        if(pinned&&slot.bytes==pinned)continue;
        if(!victim||slot.used<victim->used)victim=&slot;
    }
    auto& s=*victim;
    if(s.index!=idx){
        Entry e;
        if(!r.entry(idx,e))return false;
        if(!e.offset)return r.fail();
        if(!s.bytes)s.bytes=static_cast<uint8_t*>(storage_allocate(capacity));
        if(!s.bytes)return r.fail(RoutingStatus::Limit);
        if(!r.read(e.offset,s.bytes,e.length))return false;
        if(crc(s.bytes,e.length)!=e.checksum)return r.fail();
        s.cell.data=s.bytes;
        if(!r.validate(s.cell,e))return false;
        s.index=idx;
    }
    s.used=++r.tick;c=s.cell;
    return (id&511)<c.nodes||r.fail();
}
bool Graph::snap(const RoutePoint& p,unsigned required,const RoutingRequest& q,uint32_t& chosen){
    auto& r=*reader;
    double cosine=std::cos((std::fabs(double(p.lat_e7))+91000)*map_geometry::pi/1800000000.0);
    double dx=cosine>0.00001?91000/cosine:3600000000.0;
    if(!r.region.near(p,dx))return r.fail(RoutingStatus::NoRoute);
    double best=1000;chosen=UINT32_MAX;
    unsigned mask=1u<<unsigned(q.profile);
    for(unsigned i=0;i<r.count;){
        if(r.stopped())return r.fail(RoutingStatus::Cancelled);
        Entry e;if(!r.entry(i,e))return false;
        if(!e.near(p,dx)){i=e.next;continue;}
        if(!e.offset){++i;continue;}
        Cell cell;if(!get(i<<9,cell))return false;
        for(unsigned j=0;j<cell.nodes;++j){
            if((required&2)&&!(cell.access(j)&(mask<<(q.avoid_highways?4:0))))continue;
            if(required&1){
                bool ok=false;
                for(unsigned k=cell.first(j);k<cell.first(j+1);++k){
                    unsigned flags=read32(cell.edge(k)+8);
                    if((flags&mask)&&!(q.avoid_highways&&(flags&graph_highway))){ok=true;break;}
                }
                if(!ok)continue;
            }
            auto point=cell.point(j);
            if(std::fabs(double(point.lat_e7)-p.lat_e7)>91000)continue;
            double d=route_distance(route_coordinate(p),route_coordinate(point));
            if(d<=best&&(chosen==UINT32_MAX||d<best)){best=d;chosen=(i<<9)|j;}
        }
        ++i;
    }
    return chosen!=UINT32_MAX||r.fail(RoutingStatus::NoRoute);
}
}
}
