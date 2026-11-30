#include "../../src/psram_table.h"
#include "../../src/tool_queue.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
struct Entry { unsigned value; char name[32]; };
int main(){
    Entry* entries=nullptr;auto owner=MemoryOwner::Scanner;
    CHECK(!ensure_psram_table(entries,0)&&!entries);
    CHECK(!ensure_psram_table(entries,SIZE_MAX)&&!entries);
    CHECK(ensure_psram_table(entries,32,owner));
    for(unsigned i=0;i<32;++i)CHECK(entries[i].value==0&&entries[i].name[0]==0);
    auto* original=entries;
    entries[7].value=42;
    CHECK(ensure_psram_table(entries,32,owner)&&entries==original&&entries[7].value==42);
    CHECK(tw_memory::stats(owner).bytes==32*sizeof(Entry));
    release_psram_table(entries,32,owner);
    CHECK(!entries&&tw_memory::stats(owner).bytes==0&&tw_memory::stats(owner).peak==32*sizeof(Entry));
    ToolQueue<Entry> q;Entry e{42,{}},out{};
    CHECK(!q.send(e)&&q.open(2,owner)&&q.send(e)&&q.send(e)&&!q.send(e));
    CHECK(q.receive(out)&&out.value==42);
    q.close();CHECK(!q&&!q.receive(out)&&!q.send(e)&&tw_memory::stats(owner).bytes==0);
    CHECK(q.open(2,owner)&&!q.receive(out)&&q.send(e));
    q.reset();CHECK(!q.receive(out));q.close();
}
