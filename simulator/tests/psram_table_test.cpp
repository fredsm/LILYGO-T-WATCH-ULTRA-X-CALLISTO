#include "../../src/psram_table.h"
#include "../../src/tool_queue.h"
#include "../../src/memory_details_data.h"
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
    CHECK(tw_memory::stats(owner).min_stack_free==UINT32_MAX);
    tw_memory::record_stack_headroom(owner,1500);
    tw_memory::record_stack_headroom(owner,2000);
    tw_memory::record_stack_headroom(owner,800);
    CHECK(tw_memory::stats(owner).min_stack_free==800);
    memory_details::Region r{};r.free=45000;r.largest=11000;
    CHECK(memory_details::fragmentation(r)==75);
    r.largest=50000;CHECK(memory_details::fragmentation(r)==0);
    r.free=0;CHECK(memory_details::fragmentation(r)==0);
    CHECK(memory_details::delta(100,500)==-400&&memory_details::delta(1000,500)==500);
    memory_details::Sample s{};s.owners[0].bytes=2048;s.owners[0].stack=4096;
    CHECK(memory_details::tracked_stack(s)==4096&&memory_details::tracked_psram(s)==2048);
    CHECK(memory_details::remainder(100,200)==0);
}
