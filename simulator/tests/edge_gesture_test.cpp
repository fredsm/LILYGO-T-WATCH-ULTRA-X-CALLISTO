#include "../../src/edge_gesture.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
int main(){
    EdgeGesture g;
    using D=EdgeGesture::Direction;
    g.begin(205,10,410,502);
    CHECK(!g.bottom_candidate());
    CHECK(!g.move(205,20));CHECK(g.move(205,30));
    CHECK(!g.move(205,90));CHECK(g.finish()==D::Down);
    // Home gesture: exactly 26 px starting band, 24 px capture, 75 px
    // completion and vertical-to-horizontal ratio of at least 2:1.
    g.begin(205,491,410,502);
    CHECK(g.bottom_candidate());CHECK(!g.move(205,468));CHECK(g.bottom_candidate());
    CHECK(g.move(205,467));CHECK(g.bottom_candidate());
    CHECK(!g.move(205,417));CHECK(g.finish()==D::None); // 74 px
    g.begin(205,491,410,502);CHECK(g.move(205,467));CHECK(!g.move(205,416));CHECK(g.finish()==D::Up);
    g.begin(85,476,410,502);CHECK(g.candidate());CHECK(g.move(99,401));CHECK(g.finish()==D::Up);
    g.begin(350,480,410,502);CHECK(g.move(348,405));CHECK(g.finish()==D::Up);
    g.begin(205,475,410,502);CHECK(!g.candidate());CHECK(!g.move(205,360));CHECK(g.finish()==D::None);
    g.begin(205,462,410,502);CHECK(!g.candidate());CHECK(!g.move(205,350));CHECK(g.finish()==D::None);
    g.begin(51,490,410,502);CHECK(g.candidate());CHECK(g.move(51,415));CHECK(g.finish()==D::Up);
    g.begin(358,490,410,502);CHECK(g.candidate());CHECK(g.move(358,415));CHECK(g.finish()==D::Up);
    g.begin(50,491,410,502);CHECK(!g.candidate());CHECK(!g.move(50,390));CHECK(g.finish()==D::None);
    g.begin(359,491,410,502);CHECK(!g.candidate());CHECK(!g.move(359,390));CHECK(g.finish()==D::None);
    g.begin(205,491,410,502);CHECK(g.move(217,467));CHECK(!g.move(245,411));CHECK(g.finish()==D::Up);
    g.begin(205,491,410,502);CHECK(g.move(217,467));CHECK(!g.move(246,411));CHECK(g.finish()==D::None);
    g.begin(205,491,410,502);CHECK(!g.move(242,467));CHECK(!g.candidate()&&!g.bottom_candidate());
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
