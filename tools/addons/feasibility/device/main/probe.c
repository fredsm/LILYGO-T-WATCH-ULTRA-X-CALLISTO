// Isolated experimental firmware, not part of the production build.
// Only a developer-built, embedded and trusted ELF is executed.
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "esp_elf.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lua.h"
#include "lauxlib.h"

#define QUOTA (128u * 1024)
#define CYCLES 1000
extern const uint8_t probe_start[] asm("_binary_probe_elf_start");
extern const uint8_t probe_end[] asm("_binary_probe_elf_end");

typedef struct { size_t used, peak; unsigned denied; } Budget;
static void *lua_memory(void *ud, void *ptr, size_t old_size, size_t size) {
    Budget *b = ud;
    // Lua supplies a type tag, not a size, on a new allocation.
    size_t old = ptr ? old_size : 0;
    if (size == 0) {
        if (ptr) { heap_caps_free(ptr); b->used -= old; }
        return NULL;
    }
    if (size > QUOTA - (b->used - old)) { ++b->denied; return NULL; }
    void *p = heap_caps_realloc(ptr, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) {
        b->used = b->used - old + size;
        if (b->used > b->peak) b->peak = b->used;
    }
    return p;
}
static void stop_hook(lua_State *L, lua_Debug *ar) {
    (void)ar;
    luaL_error(L, "probe instruction limit");
}
static void memory(const char *stage) {
    printf("%s internal=%u largest=%u min=%u psram=%u stack_highwater=%u\n",
           stage, (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
           (unsigned)uxTaskGetStackHighWaterMark(NULL));
}
static bool lua_probe(bool fault) {
    Budget b = {0};
    lua_State *L = lua_newstate(lua_memory, &b);
    if (!L) return false;
    int64_t start = esp_timer_get_time();
    int err = luaL_loadstring(L, "local s=0; for i=1,10000 do s=s+i end; return s");
    if (!err) err = lua_pcall(L, 0, 1, 0);
    bool ok = !err && lua_isinteger(L, -1) && lua_tointeger(L, -1) == 50005000;
    int64_t elapsed = esp_timer_get_time() - start;
    lua_settop(L, 0);
    if (fault && ok) {
        ok = luaL_loadstring(L, "while true do end") == LUA_OK;
        if (ok) {
            lua_sethook(L, stop_hook, LUA_MASKCOUNT, 10000);
            ok = lua_pcall(L, 0, 0, 0) == LUA_ERRRUN;
            lua_sethook(L, NULL, 0, 0);
        }
        lua_settop(L, 0);
        if (ok) {
            ok = luaL_loadstring(L, "local t={}; for i=1,1000000 do t[i]={i,i} end") == LUA_OK;
            if (ok) ok = lua_pcall(L, 0, 0, 0) == LUA_ERRMEM && b.denied > 0;
        }
    }
    lua_close(L);
    if (fault) printf("lua compile/run_us=%lld peak=%u denied=%u remaining=%u\n",
                      (long long)elapsed, (unsigned)b.peak, b.denied, (unsigned)b.used);
    return ok && b.used == 0;
}
static bool malformed_elf_rejected(void) {
    esp_elf_t elf;
    if (esp_elf_init(&elf) != 0) return false;
    int rc = esp_elf_relocate(&elf, probe_start, 4);
    esp_elf_deinit(&elf);
    printf("truncated ELF rc=%d\n", rc);
    return rc != 0;
}
static bool elf_probe(bool first) {
    esp_elf_t elf;
    int rc = esp_elf_init(&elf);
    if (rc != 0) return false;
    int64_t start = esp_timer_get_time();
    rc = esp_elf_relocate(&elf, probe_start, probe_end - probe_start);
    int64_t relocated = esp_timer_get_time();
    char name[] = "probe", marker[] = "0";
    char *args[] = {name, marker, NULL};
    if (rc == 0 && first) memory("elf_loaded");
    int64_t run_start = esp_timer_get_time();
    if (rc == 0) rc = esp_elf_request(&elf, 0, 2, args);
    int64_t executed = esp_timer_get_time();
    esp_elf_deinit(&elf);
    if (first) printf("elf relocate_us=%lld run_us=%lld unload_us=%lld marker=%s rc=%d\n",
        (long long)(relocated-start), (long long)(executed-run_start),
        (long long)(esp_timer_get_time()-executed), marker, rc);
    return rc == 0 && marker[0] == '1';
}
static void run(void *unused) {
    (void)unused;
    memory("baseline");
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < QUOTA) {
        printf("FAIL: PSRAM unavailable\n"); vTaskDelete(NULL); return;
    }
    if (!malformed_elf_rejected()) {
        printf("FAIL: truncated ELF accepted\n"); vTaskDelete(NULL); return;
    }
    for (unsigned i = 0; i < CYCLES; ++i) {
        if (!lua_probe(i == 0) || !elf_probe(i == 0)) {
            printf("FAIL cycle=%u\n", i); vTaskDelete(NULL); return;
        }
        if (i % 100 == 0) memory("cycle");
        vTaskDelay(1);
    }
    memory("unloaded");
    printf("PASS: %u Lua/ELF load/run/unload cycles\n", CYCLES);
    vTaskDelete(NULL);
}
void app_main(void) {
    if (xTaskCreatePinnedToCore(run, "addon-probe", 12 * 1024, NULL, 2, NULL, 0) != pdPASS)
        printf("FAIL: worker creation\n");
}
