#include "map_vector_renderer.h"
#include "map_vector_tile.h"
#include "map_png_decoder.h"
#include "storage_manager.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <new>
namespace maps {
namespace {
using namespace mvt;
constexpr uint16_t rgb(unsigned r,unsigned g,unsigned b){return uint16_t((r>>3)<<11|(g>>2)<<5|(b>>3));}
constexpr uint16_t background=rgb(232,229,218);
struct Style {int pass;uint16_t color;int width;};
bool name(Span s,const char* v){return s.size==std::strlen(v)&&!std::memcmp(s.data,v,s.size);}
Style style(const Layer& l,const Feature& f,int z){
    auto n=l.name;
    if(f.type==Type::Polygon){
        if(name(n,"water")||name(n,"waterway")||name(n,"ocean"))return {1,rgb(145,190,222),1};
        if(name(n,"building")||name(n,"buildings"))return {2,rgb(193,179,166),1};
        if(name(n,"landcover")||name(n,"landuse")||name(n,"park")||name(n,"land")||name(n,"natural"))return {0,rgb(190,215,171),1};
        return {-1,0,0};
    }
    if(f.type==Type::Line){
        if(name(n,"waterway")||name(n,"water"))return {3,rgb(115,165,207),1};
        if(name(n,"transportation")||name(n,"road")||name(n,"roads")){
            auto cls=attribute(l,f,"class");
            if(!cls.size)cls=attribute(l,f,"highway");
            if(name(cls,"path")||name(cls,"footway")||name(cls,"track")||name(cls,"cycleway")||name(cls,"steps")||name(cls,"bridleway"))return {5,rgb(157,100,57),2};
            if(name(cls,"motorway")||name(cls,"trunk")||name(cls,"primary"))return {4,rgb(238,186,116),z>=14?4:3};
            return {4,rgb(254,252,240),z>=14?3:2};
        }
        if(name(n,"trail")||name(n,"path")||name(n,"paths"))return {5,rgb(157,100,57),2};
        if(name(n,"boundary"))return {3,rgb(155,150,164),1};
        return {-1,0,0};
    }
    if(f.type==Type::Point&&(name(n,"poi")||name(n,"place")||name(n,"mountain_peak")||name(n,"peak")))return {6,rgb(91,81,130),3};
    return {-1,0,0};
}
struct DrawItem {Feature feature;Style paint;uint32_t extent;};
constexpr unsigned max_items=16384;
struct DrawList {DrawItem* items;unsigned count=0;int zoom;unsigned capacity;};
bool collect(const Layer& l,const Feature& f,void* context){
    auto& list=*static_cast<DrawList*>(context);
    const Style paint=style(l,f,list.zoom);
    if(paint.pass<0)return true;
    if(list.count==list.capacity)return false;
    new(list.items+list.count++) DrawItem{f,paint,l.extent};
    return true;
}
struct Edge {int x0,y0,x1,y1;};
constexpr unsigned max_edges=4096;
// Bound total raster work per tile. Geometry parser separately bounds commands.
constexpr uint32_t work_limit=12000000;
uint16_t blend(uint16_t a,uint16_t b,unsigned opacity){
    if(opacity>=100)return b;if(!opacity)return a;
    unsigned inv=100-opacity;
    return uint16_t(((((a>>11)*inv+(b>>11)*opacity+50)/100)<<11)|(((((a>>5)&63)*inv+((b>>5)&63)*opacity+50)/100)<<5)|(((a&31)*inv+(b&31)*opacity+50)/100));
}
struct Canvas {
    uint16_t* pixels;Edge* edges;int* crossings;int zoom,pass;
    unsigned count=0;uint32_t work=0;bool exhausted=false;
    uint8_t opacity=100;Style paint{};uint32_t extent=4096;int x=0,y=0,sx=0,sy=0;
    bool spend(unsigned n){if(n>work_limit-work){exhausted=true;return false;}work+=n;return true;}
    void dot(int x,int y,int width,uint16_t c){
        int lo=-(width/2),hi=lo+width;
        for(int dy=lo;dy<hi;++dy)for(int dx=lo;dx<hi;++dx)
            if(x+dx>=0&&x+dx<256&&y+dy>=0&&y+dy<256){auto& p=pixels[(y+dy)*256+x+dx];p=blend(p,c,opacity);}
    }
    bool line(int ax,int ay,int bx,int by){
        // Skip clipping arithmetic for the common fully in-bounds segment.
        int x0=ax,y0=ay,x1=bx,y1=by;
        if(ax< -3||ax>258||ay< -3||ay>258||bx< -3||bx>258||by< -3||by>258){
        // Liang-Barsky clipping before Bresenham: bounded to tile plus stroke margin.
        double t0=0,t1=1,dx=double(bx)-ax,dy=double(by)-ay;
        const double p[]={-dx,dx,-dy,dy},q[]={double(ax+3),double(258-ax),double(ay+3),double(258-ay)};
        for(int i=0;i<4;++i){if(p[i]==0){if(q[i]<0)return true;continue;}double t=q[i]/p[i];if(p[i]<0)t0=std::max(t0,t);else t1=std::min(t1,t);if(t0>t1)return true;}
        x0=int(std::lround(ax+t0*dx));y0=int(std::lround(ay+t0*dy));
        x1=int(std::lround(ax+t1*dx));y1=int(std::lround(ay+t1*dy));
        }
        int a=std::abs(x1-x0),b=-std::abs(y1-y0),stepx=x0<x1?1:-1,stepy=y0<y1?1:-1,err=a+b;
        if(!spend(unsigned(std::max(a,-b)+1)*unsigned(paint.width*paint.width)))return false;
        for(;;){dot(x0,y0,paint.width,paint.color);if(x0==x1&&y0==y1)break;int e=2*err;if(e>=b){err+=b;x0+=stepx;}if(e<=a){err+=a;y0+=stepy;}}
        return true;
    }
    bool edge(int ax,int ay,int bx,int by){
        if(ay==by)return true;
        if(count==max_edges){exhausted=true;return false;}
        edges[count++]={ax,ay,bx,by};return true;
    }
    bool fill(){
        if(!count)return true;
        int low=256,high=0;
        for(unsigned i=0;i<count;++i){low=std::min(low,std::min(edges[i].y0,edges[i].y1));high=std::max(high,std::max(edges[i].y0,edges[i].y1));}
        low=std::max(0,low);high=std::min(256,high);
        for(int row=low;row<high;++row){
            if(!spend(count))return false;
            unsigned n=0;
            for(unsigned i=0;i<count;++i){
                auto e=edges[i];if(e.y0>e.y1){std::swap(e.x0,e.x1);std::swap(e.y0,e.y1);}
                if(row<e.y0||row>=e.y1)continue;
                const int64_t numerator=int64_t(2LL*row+1-2LL*e.y0)*(int64_t(e.x1)-e.x0);
                const int64_t denominator=2LL*(int64_t(e.y1)-e.y0);
                int64_t v=int64_t(e.x0)+numerator/denominator;
                crossings[n++]=int(std::max<int64_t>(-1,std::min<int64_t>(256,v)));
            }
            if(!spend(n*16))return false;
            std::sort(crossings,crossings+n);
            // Even-odd fill across all rings of one feature, including holes.
            for(unsigned i=0;i+1<n;i+=2){int a=std::max(0,crossings[i]),b=std::min(256,crossings[i+1]);if(b>a){if(!spend(unsigned(b-a)))return false;if(opacity==100)std::fill(pixels+row*256+a,pixels+row*256+b,paint.color);else for(int x=a;x<b;++x){auto& p=pixels[row*256+x];p=blend(p,paint.color,opacity);}}}
        }return true;
    }
};
bool command(Command cmd,int32_t x,int32_t y,void* context){
    auto& c=*static_cast<Canvas*>(context);
    int a=int(int64_t(x)*256/c.extent),b=int(int64_t(y)*256/c.extent);
    if(cmd==Command::Move){c.x=c.sx=a;c.y=c.sy=b;if(c.pass==6){if(!c.spend(9))return false;c.dot(a,b,c.paint.width,c.paint.color);}return true;}
    if(cmd==Command::Close)return c.edge(c.x,c.y,c.sx,c.sy);
    bool ok=c.pass<=2?c.edge(c.x,c.y,a,b):c.line(c.x,c.y,a,b);
    c.x=a;c.y=b;return ok;
}
bool draw(const DrawItem& item,Canvas& c){
    c.paint=item.paint;c.pass=item.paint.pass;c.count=0;c.extent=item.extent;
    if(!geometry(item.feature,command,&c))return false;
    return item.feature.type!=Type::Polygon||c.fill();
}
}
static TileStatus render(const uint8_t* data,size_t size,int zoom,uint16_t*& pixels,const uint16_t* base,uint8_t opacity){
    pixels=nullptr;
    if(!data||!size||size>max_png_bytes||zoom<0||zoom>max_zoom)return TileStatus::Invalid;
    auto* out=static_cast<uint16_t*>(storage_allocate(tile_bytes));
    auto* edges=static_cast<Edge*>(storage_allocate(max_edges*sizeof(Edge)));
    auto* crossings=static_cast<int*>(storage_allocate(max_edges*sizeof(int)));
    if(!out||!edges||!crossings){std::free(out);std::free(edges);std::free(crossings);return TileStatus::Retry;}
    // Parse and classify once; borrowed spans remain valid until render returns.
    const unsigned capacity=unsigned(std::min<size_t>(max_items,size/6+1));
    auto* items=static_cast<DrawItem*>(storage_allocate(capacity*sizeof(DrawItem)));
    if(!items){std::free(out);std::free(edges);std::free(crossings);return TileStatus::Retry;}
    DrawList list{items,0,zoom,capacity};
    bool ok=mvt::visit({data,size},collect,&list);
    if(base)std::memcpy(out,base,tile_bytes);else std::fill(out,out+tile_pixels,background);
    Canvas c{out,edges,crossings,zoom,0};c.opacity=opacity;
    for(int pass=base?3:0;pass<=6&&ok;++pass)for(unsigned i=0;i<list.count&&ok;++i)if(items[i].paint.pass==pass)ok=draw(items[i],c);
    std::free(items);
    std::free(edges);std::free(crossings);
    if(!ok){std::free(out);return TileStatus::Invalid;}
    pixels=out;return TileStatus::Ready;
}
TileStatus render_vector(const uint8_t* data,size_t size,int zoom,uint16_t*& pixels){return render(data,size,zoom,pixels,nullptr,100);}
TileStatus composite_vector(const uint8_t* data,size_t size,int zoom,uint16_t* base,uint8_t opacity){
    if(!base||opacity>100)return TileStatus::Invalid;if(!opacity)return TileStatus::Ready;
    uint16_t* staged=nullptr;auto status=render(data,size,zoom,staged,base,opacity);if(status==TileStatus::Ready)std::memcpy(base,staged,tile_bytes);std::free(staged);return status;
}
void blend_rgb565(uint16_t* base,const uint16_t* overlay,size_t count,uint8_t opacity){if(!base||!overlay)return;for(size_t i=0;i<count;++i)base[i]=blend(base[i],overlay[i],opacity);}
}
