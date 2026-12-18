#pragma once
#include <stdint.h>
namespace maps {
enum class MenuPage:uint8_t {None,Main,Location,Layers,Settings,Destination,Coordinates,Car,CarError,WaypointGroups,NewWaypointGroup,WaypointSession,WaypointName,History,Notice};
// Small UI-owned trail: never stores widgets or sensitive records.
struct MenuTrail {
    MenuPage pages[8]{};
    uint8_t count=0;
    MenuPage current() const{return count?pages[count-1]:MenuPage::None;}
    void clear(){count=0;}
    void enter(MenuPage page){
        if(page==MenuPage::None){clear();return;}
        for(uint8_t i=0;i<count;++i)if(pages[i]==page){count=i+1;return;}
        if(count<sizeof(pages)/sizeof(pages[0]))pages[count++]=page;
    }
    MenuPage back(){if(count)--count;return current();}
};
}
