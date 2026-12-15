#pragma once
#include "map_vector_tile.h"
#include <cstring>
#include <cstdlib>
namespace maps { namespace labels {
// Small worker-safe 5x7 alphabet, one byte per column. No LVGL calls or
// font cache sharing between the storage worker and the display task.
inline const uint8_t* glyph(uint8_t c){
    static constexpr uint8_t alpha[][5]={
        {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
        {127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},
        {0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},
        {127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},
        {62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
        {63,64,64,64,63},{31,32,64,32,31},{127,32,24,32,127},{99,20,8,20,99},
        {3,4,120,4,3},{97,81,73,69,67}
    };
    static constexpr uint8_t digits[][5]={
        {62,81,73,69,62},{0,66,127,64,0},{98,81,73,73,70},{34,65,73,73,54},
        {24,20,18,127,16},{39,69,69,69,57},{62,73,73,73,48},{1,113,9,5,3},
        {54,73,73,73,54},{6,73,73,73,62}
    };
    static constexpr uint8_t blank[5]={},dash[5]={8,8,8,8,8},dot[5]={0,96,96,0,0},quote[5]={0,3,0,0,0};
    if(c>='a'&&c<='z')c-=32;
    if(c>='A'&&c<='Z')return alpha[c-'A'];
    if(c>='0'&&c<='9')return digits[c-'0'];
    return c==' '?blank:c=='-'?dash:c=='.'?dot:c==39?quote:nullptr;
}
struct Anchor {
    int x=0,y=0,prev_x=0,prev_y=0;
    unsigned extent=4096;
    int length=-1;
    static bool point(mvt::Command cmd,int32_t x,int32_t y,void* ctx){
        auto& a=*static_cast<Anchor*>(ctx);
        // Only label segments whose centre belongs to this tile.
        const int px=cmd==mvt::Command::Move?x:(x+a.prev_x)/2;
        const int py=cmd==mvt::Command::Move?y:(y+a.prev_y)/2;
        const int size=cmd==mvt::Command::Move?0:std::abs(x-a.prev_x)+std::abs(y-a.prev_y);
        if(size>a.length && px>=0 && py>=0 && unsigned(px)<a.extent && unsigned(py)<a.extent){
            a.x=int(int64_t(px)*256/a.extent);a.y=int(int64_t(py)*256/a.extent);a.length=size;
        }
        a.prev_x=x;a.prev_y=y;return true;
    }
};
struct Label {mvt::Span text;int x=0,y=0,width=0;bool city=false;};
struct Set {
    static constexpr unsigned limit=12;
    Label placed[limit];
    unsigned count=0,attempts[2]{};
    void offer(const mvt::Layer& layer,const mvt::Feature& f,bool city){
        if(count>=limit || attempts[city]>=48 || (!city && count>=8))return;
        auto text=mvt::attribute(layer,f,"name:en");
        if(!text.size)text=mvt::attribute(layer,f,"name_en");
        if(!text.size)text=mvt::attribute(layer,f,"name");
        if(!text.size || text.size>20)return;
        ++attempts[city];
        for(unsigned i=0;i<text.size;++i)if(!glyph(text.data[i]))return;
        Anchor anchor;anchor.extent=layer.extent;
        if(!mvt::draw_validated(f,Anchor::point,&anchor)||anchor.length<0)return;
        Label candidate;
        candidate.city=city;candidate.text=text;candidate.width=int(text.size)*12-2;
        candidate.x=anchor.x-candidate.width/2;candidate.y=anchor.y-(city?19:7);
        if(candidate.x<2||candidate.x+candidate.width>254||candidate.y<2||candidate.y>240)return;
        for(unsigned i=0;i<count;++i){
            const auto& old=placed[i];
            if(old.text.size==text.size&&!std::memcmp(old.text.data,text.data,text.size))return;
            if(std::abs(old.y-candidate.y)<19 && old.x<candidate.x+candidate.width+5 &&
               candidate.x<old.x+old.width+5)return;
        }
        placed[count++]=candidate;
    }
    template<class Pixel> void paint(Pixel pixel) const {
        for(unsigned i=0;i<count;++i){
            const auto& l=placed[i];
            // Paint a light halo first, then dark glyphs for contrast.
            for(int radius=1;radius>=0;--radius)for(unsigned j=0;j<l.text.size;++j){
                auto columns=glyph(l.text.data[j]);
                for(int x=0;x<5;++x)for(int y=0;y<7;++y)if(columns[x]&(1<<y))
                    for(int v=-radius;v<2+radius;++v)for(int u=-radius;u<2+radius;++u)
                        pixel(l.x+int(j)*12+x*2+u,l.y+y*2+v,radius!=0,l.city);
            }
        }
    }
};
}}
