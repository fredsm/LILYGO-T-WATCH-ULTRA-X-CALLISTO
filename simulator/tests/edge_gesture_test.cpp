#include "../../src/edge_gesture.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
int main(){
    EdgeGesture g;
    using D=EdgeGesture::Direction;
    g.begin(205,10,410,502);
    CHECK(!g.move(205,20));CHECK(g.move(205,30));
    CHECK(!g.move(205,90));CHECK(g.finish()==D::Down);
    g.begin(205,491,410,502);
    CHECK(g.move(205,470));CHECK(!g.move(202,400));CHECK(g.finish()==D::Up);
    g.begin(85,462,410,502);CHECK(g.candidate());CHECK(g.move(99,387));CHECK(g.finish()==D::Up);
    g.begin(350,460,410,502);CHECK(g.move(348,410));CHECK(g.finish()==D::Up);
    g.begin(35,491,410,502);CHECK(!g.candidate());CHECK(!g.move(35,390));CHECK(g.finish()==D::None);
    g.begin(205,470,410,502);CHECK(!g.move(242,467));CHECK(!g.candidate());
    // Ordinary content scrolling and corner contacts are not system gestures.
    g.begin(205,400,410,502);CHECK(!g.move(205,280));CHECK(g.finish()==D::None);
    g.begin(55,12,410,502);CHECK(!g.move(55,120));CHECK(g.finish()==D::None);
    // Edge taps, insufficient travel, horizontal and diagonal movement.
    g.begin(205,10,410,502);CHECK(g.finish()==D::None);
    g.begin(205,10,410,502);CHECK(g.move(205,30));CHECK(g.finish()==D::None);
    g.begin(205,10,410,502);CHECK(!g.move(240,12));CHECK(!g.move(240,120));CHECK(g.finish()==D::None);
    g.begin(205,491,410,502);CHECK(!g.move(230,470));CHECK(g.finish()==D::None);
    // A captured contact that reverses before release does not navigate.
    g.begin(205,491,410,502);CHECK(g.move(205,380));CHECK(!g.move(205,480));CHECK(g.finish()==D::None);
    g.begin(205,10,410,502);CHECK(g.move(205,100));g.reset();CHECK(g.finish()==D::None);
    // The quick panel closes on upward finger movement anywhere, never down.
    g.begin_panel(5,400);CHECK(g.move(5,375));CHECK(!g.move(5,250));CHECK(g.finish()==D::Up);
    g.begin_panel(100,150);CHECK(g.move(100,180));CHECK(!g.move(100,350));CHECK(g.finish()==D::None);
    g.begin_panel(100,150);CHECK(g.finish()==D::None);
    g.begin_panel(100,150);CHECK(!g.move(130,150));CHECK(g.finish()==D::None);
    g.begin_panel(100,150);CHECK(g.move(100,125));CHECK(g.finish()==D::None);
}
