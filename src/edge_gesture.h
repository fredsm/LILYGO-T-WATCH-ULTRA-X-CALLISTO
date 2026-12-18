#pragma once
#include <stdint.h>

// Classify raw logical touch coordinates, before LVGL starts a scroll.
// Taps and horizontal/diagonal drags remain owned by LVGL.
class EdgeGesture {
public:
    enum class Direction { None, Up, Down };
    void begin(int x,int y,int width,int height){
        reset();
        if(y<0 || y>=height)return;
        if(y<26 && x>=width/4 && x<width*3/4)direction=Direction::Down;
        // A finger approaching from the bezel often first registers well
        // inside the display. Keep the corners free for side gestures.
        else if(y>=height-26 && x>=width/8 && x<width-width/8)direction=Direction::Up;
        start_x=x;start_y=y;
    }
    // The pull-down panel dismisses only on an upward swipe, anywhere.
    // Capture downward vertical drags too so they cannot toggle a tile.
    void begin_panel(int x,int y){
        reset();panel=true;start_x=x;start_y=y;
    }
    // Return true exactly once, when the system wins ownership of this contact.
    bool move(int x,int y){
        const int dx=x>=start_x?x-start_x:start_x-x;
        if(panel&&direction==Direction::None){
            const int signed_y=y-start_y;
            const int dy=signed_y>=0?signed_y:-signed_y;
            if(dy>=18&&dy*2>=dx*3)direction=signed_y<0?Direction::Up:Direction::Down;
            else if(dx>=18)reset();
        }
        if(direction==Direction::None)return false;
        const int dy=direction==Direction::Down?y-start_y:start_y-y;
        if(!captured){
            const bool bottom=!panel && direction==Direction::Up;
            if(dy>=(bottom?24:18) && (bottom?dy>=dx*2:dy*2>=dx*3))captured=true;
            else if(dx>=18 || dy<=-18){reset();return false;}
            else return false;
            qualifies=qualified(dx,dy);
            return true;
        }
        qualifies=qualified(dx,dy);
        return false;
    }
    bool candidate() const {return !panel && direction!=Direction::None;}
    // True while a bottom-edge contact is undecided or already captured.
    // Once rejected, the tool owns the remainder of the contact.
    bool bottom_candidate() const {return !panel && direction==Direction::Up;}
    Direction finish(){
        auto result=captured&&qualifies&&(!panel||direction==Direction::Up)?direction:Direction::None;
        reset();return result;
    }
    void reset(){direction=Direction::None;captured=qualifies=panel=false;}
private:
    bool qualified(int dx,int dy) const {
        if(!panel && direction==Direction::Up)return dy>=75 && dy>=dx*2;
        return dy>=64 && dy*2>=dx*3;
    }
    Direction direction=Direction::None;
    int start_x=0,start_y=0;
    bool captured=false,qualifies=false,panel=false;
};
