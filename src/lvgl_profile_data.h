#pragma once
#include <stdint.h>
#include <stddef.h>

enum class LvglScreenTag:uint8_t { Other, Home, Tools, Shortcuts, Recent, Settings, Memory, Diagnostics, ToolsManager, Count };
enum class LvglTimerKind:uint8_t { Application, Refresh, Input, Animation };
inline const char* lvgl_screen_name(LvglScreenTag tag){
    static const char* const names[]={"Other","Home","Tools","Shortcuts","Recent Tools","Settings","Memory Details","Diagnostics","Tools Manager"};
    const auto i=unsigned(tag);return i<unsigned(LvglScreenTag::Count)?names[i]:"Other";
}
inline const char* lvgl_timer_kind_name(LvglTimerKind kind){
    switch(kind){case LvglTimerKind::Refresh:return "Display refresh";case LvglTimerKind::Input:return "Input/navigation";case LvglTimerKind::Animation:return "Animation";default:return "Application timer";}
}
struct LvglScreenTiming {
    uint32_t frames=0,gaps=0,slow_gaps=0,max_gap=0,max_refresh=0,max_layout=0,max_display=0,max_other=0;
};
struct LvglTimerTiming {
    uintptr_t callback=0;
    uint32_t count=0,max_ms=0;
    LvglScreenTag screen=LvglScreenTag::Other;
    LvglTimerKind kind=LvglTimerKind::Application;
};
struct LvglProfile {
    static constexpr unsigned timer_capacity=8;
    static constexpr uint32_t slow_ms=20;
    LvglScreenTiming screens[unsigned(LvglScreenTag::Count)]{};
    LvglTimerTiming timers[timer_capacity]{};
    static void peak(uint32_t& out,uint32_t v){if(v>out)out=v;}
    void frame(LvglScreenTag tag,uint32_t refresh,uint32_t layout,uint32_t display,uint32_t other,bool gap_valid,uint32_t gap){
        auto& s=screens[unsigned(tag)];++s.frames;
        peak(s.max_refresh,refresh);peak(s.max_layout,layout);peak(s.max_display,display);peak(s.max_other,other);
        if(gap_valid){++s.gaps;if(gap>50)++s.slow_gaps;peak(s.max_gap,gap);}
    }
    void timer(LvglScreenTag screen,LvglTimerKind kind,uintptr_t callback,uint32_t ms){
        if(ms<slow_ms||!callback)return;
        LvglTimerTiming* smallest=&timers[0];
        for(auto& t:timers){
            if(t.count&&t.callback==callback&&t.kind==kind&&t.screen==screen){++t.count;peak(t.max_ms,ms);return;}
            if(t.max_ms<smallest->max_ms)smallest=&t;
        }
        if(smallest->count&&ms<=smallest->max_ms)return;
        smallest->callback=callback;smallest->count=1;smallest->max_ms=ms;
        smallest->screen=screen;smallest->kind=kind;
    }
};
