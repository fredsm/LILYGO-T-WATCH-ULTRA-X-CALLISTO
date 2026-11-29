#include "tech_art.h"
#include <stddef.h>

namespace {
constexpr uint32_t trace=0x157C72, green=0x00E6A0, cyan=0x00D9F5;
constexpr uint32_t faint=0x12423F, panel=0x061B1C, highlight=0xA4FFDC;

void decorative(lv_obj_t* o){
    lv_obj_clear_flag(o,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE));
}
lv_obj_t* root(lv_obj_t* parent,int size){
    auto* o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o,size,size);
    decorative(o);
    return o;
}
lv_obj_t* box(lv_obj_t* parent,int x,int y,int w,int h,int radius,
              uint32_t stroke,int thickness,uint32_t fill=0,lv_opa_t opacity=LV_OPA_TRANSP){
    auto* o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o,w,h);lv_obj_set_pos(o,x,y);
    lv_obj_set_style_radius(o,radius,0);
    lv_obj_set_style_border_width(o,thickness,0);
    lv_obj_set_style_border_color(o,lv_color_hex(stroke),0);
    lv_obj_set_style_border_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(o,lv_color_hex(fill),0);
    lv_obj_set_style_bg_opa(o,opacity,0);
    decorative(o);
    return o;
}
void node(lv_obj_t* parent,int x,int y,int diameter,uint32_t color,bool filled=false){
    box(parent,x-diameter/2,y-diameter/2,diameter,diameter,LV_RADIUS_CIRCLE,
        color,2,filled?color:0,filled?LV_OPA_COVER:LV_OPA_TRANSP);
}
template<size_t N> void path(lv_obj_t* parent,const lv_point_precise_t (&points)[N],uint32_t color,int width){
    // LVGL retains the point array until the object is deleted; callers use
    // static constant arrays. No transient buffers or per-frame allocation.
    auto* line=lv_line_create(parent);
    lv_line_set_points(line,points,N);
    lv_obj_set_pos(line,0,0);
    lv_obj_set_style_line_width(line,width,0);
    lv_obj_set_style_line_color(line,lv_color_hex(color),0);
    lv_obj_set_style_line_opa(line,LV_OPA_COVER,0);
    lv_obj_set_style_line_rounded(line,true,0);
    decorative(line);
}
}

lv_obj_t* tech_clock_art_create(lv_obj_t* parent){
    auto* art=root(parent,200);
    // Compact, symmetrical PCB traces, terminating in small network nodes.
    static const lv_point_precise_t lt[]={{18,30},{37,30},{55,48},{55,69}};
    static const lv_point_precise_t lm[]={{14,100},{53,100}};
    static const lv_point_precise_t lb[]={{18,170},{37,170},{55,152},{55,131}};
    static const lv_point_precise_t rt[]={{182,30},{163,30},{145,48},{145,69}};
    static const lv_point_precise_t rm[]={{186,100},{147,100}};
    static const lv_point_precise_t rb[]={{182,170},{163,170},{145,152},{145,131}};
    path(art,lt,trace,2);path(art,lm,cyan,2);path(art,lb,trace,2);
    path(art,rt,trace,2);path(art,rm,cyan,2);path(art,rb,trace,2);
    node(art,18,30,9,green);node(art,14,100,9,cyan,true);node(art,18,170,9,green);
    node(art,182,30,9,green);node(art,186,100,9,cyan,true);node(art,182,170,9,green);

    // Processor package, power pins and a terminal prompt etched on the die.
    box(art,52,52,96,96,12,green,3,panel,LV_OPA_COVER);
    box(art,63,63,74,74,7,faint,2);
    for(int i=0;i<4;++i){
        const int x=65+i*20;
        box(art,x,40,6,11,2,trace,0,trace,LV_OPA_COVER);
        box(art,x,149,6,11,2,trace,0,trace,LV_OPA_COVER);
    }
    static const lv_point_precise_t prompt[]={{76,84},{91,100},{76,116}};
    static const lv_point_precise_t cursor[]={{102,116},{124,116}};
    path(art,prompt,highlight,4);path(art,cursor,cyan,4);
    node(art,127,73,5,green,true);
    return art;
}

lv_obj_t* tech_boot_art_create(lv_obj_t* parent){
    auto* art=root(parent,320);
    // A larger circuit-board emblem for startup. The concentric HUD guides
    // and connected traces frame an original shield-and-processor mark.
    box(art,18,18,284,284,LV_RADIUS_CIRCLE,faint,2);
    box(art,30,30,260,260,LV_RADIUS_CIRCLE,trace,1);
    static const lv_point_precise_t tl[]={{22,54},{62,54},{88,80},{88,114}};
    static const lv_point_precise_t tr[]={{298,54},{258,54},{232,80},{232,114}};
    static const lv_point_precise_t bl[]={{22,266},{62,266},{88,240},{88,206}};
    static const lv_point_precise_t br[]={{298,266},{258,266},{232,240},{232,206}};
    static const lv_point_precise_t ml[]={{16,160},{87,160}};
    static const lv_point_precise_t mr[]={{304,160},{233,160}};
    static const lv_point_precise_t mt[]={{160,12},{160,87}};
    static const lv_point_precise_t mb[]={{160,308},{160,233}};
    path(art,tl,trace,3);path(art,tr,trace,3);path(art,bl,trace,3);path(art,br,trace,3);
    path(art,ml,cyan,3);path(art,mr,cyan,3);path(art,mt,green,3);path(art,mb,green,3);
    node(art,22,54,12,green);node(art,298,54,12,green);
    node(art,22,266,12,green);node(art,298,266,12,green);
    node(art,16,160,11,cyan,true);node(art,304,160,11,cyan,true);
    node(art,160,12,11,green,true);node(art,160,308,11,green,true);

    box(art,86,86,148,148,18,green,4,panel,LV_OPA_COVER);
    box(art,98,98,124,124,12,faint,2);
    const int pins[]={110,130,184,204};
    for(int n:pins){
        box(art,n,73,7,12,2,trace,0,trace,LV_OPA_COVER);
        box(art,n,235,7,12,2,trace,0,trace,LV_OPA_COVER);
        box(art,73,n,12,7,2,trace,0,trace,LV_OPA_COVER);
        box(art,235,n,12,7,2,trace,0,trace,LV_OPA_COVER);
    }
    static const lv_point_precise_t shield[]={{160,115},{199,132},{199,163},
        {190,183},{160,207},{130,183},{121,163},{121,132},{160,115}};
    static const lv_point_precise_t check[]={{141,159},{155,173},{181,145}};
    path(art,shield,cyan,4);path(art,check,highlight,6);
    return art;
}
