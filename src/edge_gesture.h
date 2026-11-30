#pragma once
#include <stdint.h>

// Classify raw logical touch coordinates, before LVGL starts a scroll.
// Taps and horizontal/diagonal drags remain owned by LVGL.
class EdgeGesture {
public:
    enum class Direction { None, Up, Down };
    void begin(int x,int y,int width,int height){
        reset();
        if(x<width/4 || x>=width*3/4 || y<0 || y>=height)return;
        if(y<26)direction=Direction::Down;
        else if(y>=height-26)direction=Direction::Up;
        start_x=x;start_y=y;
    }
    // Return true exactly once, when the system wins ownership of this contact.
    bool move(int x,int y){
        if(direction==Direction::None)return false;
        const int dx=x>=start_x?x-start_x:start_x-x;
        const int dy=direction==Direction::Down?y-start_y:start_y-y;
        if(!captured){
            if(dy>=18 && dy*2>=dx*3)captured=true;
            else if(dx>=18 || dy<=-18){reset();return false;}
            else return false;
            qualifies=dy>=64 && dy*2>=dx*3;
            return true;
        }
        qualifies=dy>=64 && dy*2>=dx*3;
        return false;
    }
    Direction finish(){
        auto result=captured&&qualifies?direction:Direction::None;
        reset();return result;
    }
    void reset(){direction=Direction::None;captured=qualifies=false;}
private:
    Direction direction=Direction::None;
    int start_x=0,start_y=0;
    bool captured=false,qualifies=false;
};
