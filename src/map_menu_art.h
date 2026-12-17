#pragma once
#include <array>
#include <cstdint>
#include <cstddef>

// Two small antialiased alpha masks in flash. The lower-right circular cutout
// removes approximately 30% of the original circular body, not the tap target.
// All geometry is constexpr, with no heap, file, or per-frame rasterization.
namespace maps::menu_art {
constexpr int size=52,x=322,y=426;
constexpr int icon_x=8,icon_y=8;
constexpr int square(int v){return v*v;}
constexpr bool outer(int sx,int sy,int r=25){
    return square(sx-26*8)+square(sy-26*8)<=square(r*8);
}
constexpr bool notch(int sx,int sy,int r=28){
    return square(sx-49*8)+square(sy-49*8)<=square(r*8);
}
constexpr std::array<uint8_t,size*size> mask(bool border){
    std::array<uint8_t,size*size> out{};
    for(int py=0;py<size;++py)for(int px=0;px<size;++px){
        unsigned covered=0;
        for(int j=0;j<4;++j)for(int i=0;i<4;++i){
            int sx=px*8+2*i+1,sy=py*8+2*j+1;
            bool visible=outer(sx,sy)&&!notch(sx,sy);
            bool rim=!outer(sx,sy,24)||notch(sx,sy,29);
            if(visible&&(!border||rim))++covered;
        }
        out[py*size+px]=uint8_t((covered*255+8)/16);
    }
    return out;
}
alignas(4) inline constexpr auto fill=mask(false);
alignas(4) inline constexpr auto rim=mask(true);
}
