#include "../../src/lvgl_profile_data.h"
#include <cstdlib>
#define CHECK(x) do{if(!(x))std::abort();}while(0)
int main(){
    LvglProfile p;
    p.frame(LvglScreenTag::Tools,120,15,40,65,false,500);
    p.frame(LvglScreenTag::Tools,90,10,30,50,true,120);
    const auto& t=p.screens[unsigned(LvglScreenTag::Tools)];
    CHECK(t.frames==2&&t.gaps==1&&t.slow_gaps==1&&t.max_gap==120&&t.max_refresh==120&&t.max_other==65);
    p.frame(LvglScreenTag::Settings,40,4,15,21,true,45);
    CHECK(p.screens[unsigned(LvglScreenTag::Settings)].slow_gaps==0);
    p.timer(LvglScreenTag::Tools,LvglTimerKind::Input,1,19);
    CHECK(!p.timers[0].count);
    p.timer(LvglScreenTag::Tools,LvglTimerKind::Input,1,21);
    p.timer(LvglScreenTag::Tools,LvglTimerKind::Input,1,90);
    CHECK(p.timers[0].count==2&&p.timers[0].max_ms==90);
    for(unsigned i=2;i<=8;++i)p.timer(LvglScreenTag::Tools,LvglTimerKind::Application,i,20+i);
    p.timer(LvglScreenTag::Tools,LvglTimerKind::Application,9,100);
    bool retained=false,evicted=true;
    for(const auto& x:p.timers){retained|=x.callback==9;evicted&=x.callback!=2;}
    CHECK(retained&&evicted);
}
