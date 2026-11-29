// Freestanding, no runtime imports. Validate text, data and BSS relocation.
#include <stdint.h>
static volatile uint32_t initialized = 11;
static volatile uint32_t zero_initialized;
class Accumulator {
    uint32_t value_ = 0;
public:
    void add(uint32_t value) { value_ += value; }
    uint32_t value() const { return value_; }
};
extern "C" int main(int argc, char** argv) {
    if (argc != 2 || !argv || !argv[1]) return 1;
    Accumulator acc;
    for (uint32_t i = 1; i <= 10000; ++i) acc.add(i);
    const bool ok = initialized == 11 && zero_initialized == 0 &&
                    acc.value() == 50005000u;
    ++initialized;
    ++zero_initialized;
    argv[1][0] = ok ? '1' : '0';
    return ok ? 0 : 1;
}
// Allows normal ESP-IDF host linking as well as the ELF-specific target.
extern "C" void app_main(void) {}
