#include "map_vector_renderer.h"
#include "map_vector_tile.h"
#include "map_vector_labels.h"
#include <atomic>
#include "map_png_decoder.h"
#include "storage_manager.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <new>
namespace maps {
static std::atomic<uint32_t> visible_groups{AllVectorGroups};
uint32_t vector_groups(){return visible_groups.load();}
void set_vector_groups(uint32_t groups){visible_groups.store(groups&AllVectorGroups);}
namespace {
using namespace mvt;
constexpr uint16_t rgb(unsigned r,unsigned g,unsigned b){return uint16_t((r>>3)<<11|(g>>2)<<5|(b>>3));}
constexpr uint16_t background=rgb(232,229,218);
struct Style {int pass;uint16_t color;int width;};
bool name(Span s,const char* v){return s.size==std::strlen(v)&&!std::memcmp(s.data,v,s.size);}
enum class Kind { Other, Water, Land, Building, Road, Rail, Trail, Boundary, Place, Poi, StreetName };
Kind classify(Span n){
    if(name(n,"water")||name(n,"waterway")||name(n,"ocean")||name(n,"waterways"))return Kind::Water;
    if(name(n,"building")||name(n,"buildings"))return Kind::Building;
    if(name(n,"landcover")||name(n,"landuse")||name(n,"park")||name(n,"parks")||name(n,"land")||name(n,"natural"))return Kind::Land;
    if(name(n,"transportation")||name(n,"road")||name(n,"roads")||name(n,"street"))return Kind::Road;
    if(name(n,"rail")||name(n,"railway")||name(n,"railways"))return Kind::Rail;
    if(name(n,"transportation_name")||name(n,"road_label")||name(n,"street_name"))return Kind::StreetName;
    if(name(n,"trail")||name(n,"trails")||name(n,"path")||name(n,"paths"))return Kind::Trail;
    if(name(n,"boundary")||name(n,"boundaries")||name(n,"admin"))return Kind::Boundary;
    if(name(n,"place")||name(n,"places")||name(n,"place_label"))return Kind::Place;
    if(name(n,"poi")||name(n,"pois")||name(n,"mountain_peak")||name(n,"peak"))return Kind::Poi;
    return Kind::Other;
}
struct DrawItem {
    Span geometry;uint32_t extent;Style paint;Type type;uint16_t next;
};
constexpr unsigned max_items=16384;
struct DrawList {
    DrawItem* items;
    unsigned count=0;
    int zoom;
    unsigned capacity;
    uint32_t groups;
    labels::Set names;
    const uint8_t* layer=nullptr;
    Kind kind=Kind::Other;
    uint16_t first[7]{},last[7]{};
    bool add(const Layer& l,const Feature& f,Style paint){
        if(count==capacity)return false;
        new(items+count) DrawItem{f.geometry,l.extent,paint,f.type,0};
        // One-based links retain feature order without seven full PSRAM scans.
        uint16_t current=uint16_t(++count);
        if(last[paint.pass])items[last[paint.pass]-1].next=current;
        else first[paint.pass]=current;
        last[paint.pass]=current;
        return true;
    }
};
bool collect(const Layer& l,const Feature& f,void* context){
    auto& list=*static_cast<DrawList*>(context);
    if(list.layer!=l.fields.data){list.layer=l.fields.data;list.kind=classify(l.name);}
    const Kind k=list.kind;
    const uint32_t mask=list.groups;
    const int z=list.zoom;
    if(f.type==Type::Polygon){
        if(k==Kind::Water && (mask&Water))return list.add(l,f,{1,rgb(145,190,222),1});
        if(k==Kind::Building && (mask&Buildings))return list.add(l,f,{2,rgb(193,179,166),1});
        if(k==Kind::Land && (mask&Land))return list.add(l,f,{0,rgb(190,215,171),1});
    }else if(f.type==Type::Line){
        if(k==Kind::Water && (mask&Water))return list.add(l,f,{3,rgb(115,165,207),1});
        if(k==Kind::Boundary && (mask&Boundaries))return list.add(l,f,{3,rgb(155,150,164),1});
        if(k==Kind::Rail && (mask&Roads))return list.add(l,f,{4,rgb(141,134,132),1});
        if(k==Kind::Trail && (mask&Trails))return list.add(l,f,{5,rgb(157,100,57),2});
        if(k==Kind::Road && (mask&(Roads|Trails|Streets))){
            auto cls=attribute(l,f,"class");
            if(!cls.size)cls=attribute(l,f,"highway");
            if(name(cls,"path")||name(cls,"footway")||name(cls,"track")||name(cls,"cycleway")||name(cls,"steps")||name(cls,"bridleway"))
                return !(mask&Trails)||list.add(l,f,{5,rgb(157,100,57),2});
            if(name(cls,"rail")||name(cls,"railway")||name(cls,"transit"))
                return !(mask&Roads)||list.add(l,f,{4,rgb(141,134,132),1});
            if((mask&Streets)&&z>=12)list.names.offer(l,f,false);
            if(!(mask&Roads))return true;
            if(name(cls,"motorway")||name(cls,"trunk")||name(cls,"primary"))return list.add(l,f,{4,rgb(238,186,116),z>=14?4:3});
            return list.add(l,f,{4,rgb(254,252,240),z>=14?3:2});
        }
    }
    if(k==Kind::StreetName && (mask&Streets) && z>=12 && f.type!=Type::Polygon)list.names.offer(l,f,false);
    if(f.type==Type::Point){
        if(k==Kind::Place && (mask&Places))list.names.offer(l,f,true);
        if((k==Kind::Poi && (mask&Points)) || (k==Kind::Place && (mask&Places)))
            return list.add(l,f,{6,rgb(91,81,130),3});
    }
    return true;
}
// Even-odd fill only needs the parity of crossings at each output column.
constexpr unsigned words_per_row=256/32,mask_words=256*words_per_row;
// Bound total raster work per tile. Geometry parser separately bounds commands.
constexpr uint32_t work_limit=12000000;
uint16_t blend(uint16_t a,uint16_t b,unsigned opacity){
    if(opacity>=100)return b;if(!opacity)return a;
    unsigned inv=100-opacity;
    return uint16_t(((((a>>11)*inv+(b>>11)*opacity+50)/100)<<11)|(((((a>>5)&63)*inv+((b>>5)&63)*opacity+50)/100)<<5)|(((a&31)*inv+(b&31)*opacity+50)/100));
}
struct Canvas {
    uint16_t* pixels;uint32_t* crossings;int zoom,pass;
    int low=256,high=0;uint32_t work=0;bool exhausted=false;
    uint8_t opacity=100;Style paint{};uint32_t extent=4096;int x=0,y=0,sx=0,sy=0;
    bool spend(unsigned n){if(n>work_limit-work){exhausted=true;return false;}work+=n;return true;}
    void dot(int x,int y,int width,uint16_t c){
        const int lo=-(width/2),hi=lo+width;
        const int left=std::max(0,x+lo),right=std::min(256,x+hi);
        const int top=std::max(0,y+lo),bottom=std::min(256,y+hi);
        if(left>=right||top>=bottom)return;
        // Most road strokes are opaque. Clip once per stamp and write
        // contiguous RGB565 spans instead of blending/bounds-checking
        // every pixel separately; alpha overlays keep the same math.
        for(int row=top;row<bottom;++row){
            auto* start=pixels+row*256+left;auto* end=start+right-left;
            if(opacity==100)std::fill(start,end,c);
            else for(auto* p=start;p<end;++p)*p=blend(*p,c,opacity);
        }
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
        if(ay>by){std::swap(ax,bx);std::swap(ay,by);}
        const int start=std::max(0,ay),end=std::min(256,by);
        if(start>=end)return true;
        if(!spend(unsigned(end-start)*16))return false;
        low=std::min(low,start);high=std::max(high,end);
        const int64_t denominator=2LL*(int64_t(by)-ay);
        for(int row=start;row<end;++row){
            const int64_t numerator=(2LL*row+1-2LL*ay)*(int64_t(bx)-ax);
            const int64_t col=int64_t(ax)+numerator/denominator;
            // Left-of-tile crossings change parity at zero. Right-of-tile
            // crossings have no effect on any visible pixel.
            if(col>=256)continue;
            unsigned x=col<0?0:unsigned(col);
            crossings[row*words_per_row+x/32]^=uint32_t(1)<<(x%32);
        }
        return true;
    }
    bool span(int row,int left,int right){
        if(!spend(unsigned(right-left)))return false;
        auto* line=pixels+row*256;
        if(opacity==100)std::fill(line+left,line+right,paint.color);
        else for(int x=left;x<right;++x)line[x]=blend(line[x],paint.color,opacity);
        return true;
    }
    bool fill(){
        for(int row=low;row<high;++row){
            if(!spend(words_per_row))return false;
            int left=-1;
            for(unsigned w=0;w<words_per_row;++w){
                auto& bits=crossings[row*words_per_row+w];
                while(bits){
                    int x=int(w*32)+__builtin_ctz(bits);
                    bits&=bits-1; // Consuming the set bits clears this row for the next feature.
                    if(left<0)left=x;
                    else{if(!span(row,left,x))return false;left=-1;}
                }
            }
            if(left>=0&&!span(row,left,256))return false;
        }
        return true;
    }
};
// Standard MVT extents are divisible by the 256-pixel output tile.
// Keep signed truncation identical while avoiding software 64-bit division
// on the ESP32 for every common geometry coordinate.
int64_t tile_coordinate(int32_t n,uint32_t extent){
    if(extent==4096)return n/16;
    if(extent&&extent%256==0)return n/int32_t(extent/256);
    return int64_t(n)*256/extent;
}
bool command(Command cmd,int32_t x,int32_t y,void* context){
    auto& c=*static_cast<Canvas*>(context);
    const int64_t px=tile_coordinate(x,c.extent),py=tile_coordinate(y,c.extent);
    // Bound products in the scanline intersection even for tiny input extents.
    constexpr int64_t limit=1LL<<29;
    if(px< -limit||px>limit||py< -limit||py>limit)return false;
    int a=int(px),b=int(py);
    if(cmd==Command::Move){c.x=c.sx=a;c.y=c.sy=b;if(c.pass==6){if(!c.spend(9))return false;c.dot(a,b,c.paint.width,c.paint.color);}return true;}
    if(cmd==Command::Close)return c.edge(c.x,c.y,c.sx,c.sy);
    bool ok=c.pass<=2?c.edge(c.x,c.y,a,b):c.line(c.x,c.y,a,b);
    c.x=a;c.y=b;return ok;
}
bool draw(const DrawItem& item,Canvas& c){
    c.paint=item.paint;c.pass=item.paint.pass;c.low=256;c.high=0;c.extent=item.extent;
    Feature f;f.geometry=item.geometry;f.type=item.type;
    if(!draw_validated(f,command,&c))return false;
    return item.type!=Type::Polygon||c.fill();
}
}
static TileStatus render(const uint8_t* data,size_t size,int zoom,uint16_t*& pixels,const uint16_t* base,uint8_t opacity){
    pixels=nullptr;
    if(!data||!size||size>max_png_bytes||zoom<0||zoom>max_zoom)return TileStatus::Invalid;
    auto* out=static_cast<uint16_t*>(storage_allocate(tile_bytes));
    auto* crossings=static_cast<uint32_t*>(storage_allocate(mask_words*sizeof(uint32_t)));
    if(!out||!crossings){std::free(out);std::free(crossings);return TileStatus::Retry;}
    // Parse and classify once; borrowed spans remain valid until render returns.
    // A valid point requires at least nine bytes including the feature
    // envelope, type, geometry envelope, MoveTo and its two coordinates.
    const unsigned capacity=unsigned(std::min<size_t>(max_items,size/9+1));
    auto* items=static_cast<DrawItem*>(storage_allocate(capacity*sizeof(DrawItem)));
    if(!items){std::free(out);std::free(crossings);return TileStatus::Retry;}
    DrawList list{items,0,zoom,capacity,vector_groups()};
    // Reuse polygon scratch while parsing. No extra allocation or task stack.
    static_assert(sizeof(AttributeIndex)<=mask_words*sizeof(uint32_t),"attribute scratch too large");
    auto* index=new(crossings) AttributeIndex;
    bool ok=mvt::visit({data,size},collect,&list,index);
    index->~AttributeIndex();
    if(base)std::memcpy(out,base,tile_bytes);else std::fill(out,out+tile_pixels,background);
    std::fill(crossings,crossings+mask_words,0u);
    Canvas c{out,crossings,zoom,0};c.opacity=opacity;
    for(int pass=base?3:0;pass<=6&&ok;++pass)
        for(unsigned i=list.first[pass];i&&ok;i=items[i-1].next)ok=draw(items[i-1],c);
    if(ok)list.names.paint([&](int x,int y,bool halo,bool city){
        auto& pixel=out[y*256+x];
        pixel=blend(pixel,halo?rgb(255,255,252):city?rgb(27,44,59):rgb(63,65,68),opacity);
    });
    std::free(items);
    std::free(crossings);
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
