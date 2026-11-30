#include "../../src/psram_table.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
struct Entry { unsigned value; char name[32]; };
int main(){
    Entry* entries=nullptr;
    CHECK(!ensure_psram_table(entries,0)&&!entries);
    CHECK(!ensure_psram_table(entries,SIZE_MAX)&&!entries);
    CHECK(ensure_psram_table(entries,32));
    for(unsigned i=0;i<32;++i)CHECK(entries[i].value==0&&entries[i].name[0]==0);
    auto* original=entries;
    entries[7].value=42;
    CHECK(ensure_psram_table(entries,32)&&entries==original&&entries[7].value==42);
    heap_caps_free(entries);
}
