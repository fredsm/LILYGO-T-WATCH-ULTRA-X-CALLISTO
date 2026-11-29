// Linux-native adapter smoke test. Not an Xtensa ELF loader or sandbox.
#include <dlfcn.h>
#include <cstdio>
#include <chrono>

int main(int argc, char** argv) {
    if (argc != 2) { std::fprintf(stderr, "Usage: native_host_probe <locally built probe.so>\n"); return 2; }
    using Entry = int (*)(int, char**);
    unsigned cycles = 0;
    auto start = std::chrono::steady_clock::now();
    for (; cycles < 1000; ++cycles) {
        void* module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (!module) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
        auto entry = reinterpret_cast<Entry>(dlsym(module, "main"));
        char name[] = "probe", marker[] = "0";
        char* args[] = {name, marker, nullptr};
        bool valid = entry && entry(2, args) == 0 && marker[0] == '1';
        // Entry is never used after dlclose.
        entry = nullptr;
        if (dlclose(module) != 0 || !valid) {
            std::fprintf(stderr, "Native host probe failed cycle %u\n", cycles);
            return 1;
        }
    }
    auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
    std::printf("Linux native module: %u load/run/unload cycles passed; total_us=%lld\n",
                cycles, static_cast<long long>(elapsed));
}
