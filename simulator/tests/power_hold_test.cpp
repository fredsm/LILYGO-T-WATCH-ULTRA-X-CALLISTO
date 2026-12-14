#include "../../src/power_hold.h"
#include <cstdio>
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"failure at %d: %s\n", __LINE__, #expr); return 1; } } while (0)
int main() {
    static_assert(PowerHold::hold_ms==3000,"Power and wake use three seconds");
    PowerHold hold;
    CHECK(!hold.release(1));
    hold.press(10); CHECK(!hold.update(3009)); CHECK(!hold.release(3009));
    CHECK(!hold.armed());
    hold.press(10000); hold.press(10100); // repeated down cannot restart timer
    CHECK(!hold.update(12999)); CHECK(hold.update(13000));
    CHECK(!hold.update(13001)); CHECK(hold.release(13100)); CHECK(!hold.down());
    hold.reset(); hold.press(0xfffffff0u); CHECK(hold.update(2984));
    CHECK(hold.release(2985)); hold.reset();
    hold.press(100); CHECK(hold.release(3100)); // release before next tick
    return 0;
}
