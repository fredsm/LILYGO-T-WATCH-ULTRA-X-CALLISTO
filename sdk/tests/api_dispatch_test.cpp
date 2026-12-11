#ifdef NDEBUG
#undef NDEBUG
#endif
#include "api_dispatch.h"
#include <cassert>
#include <cstdio>
using namespace twatch::sdk;
static uint64_t now=100;
static uint64_t clock_ms() { return now; }
int main() {
    Runtime r;
    ApiDispatch d(r,clock_ms), other(r,clock_ms);
    assert(d.bind()==TW_OK && other.bind()==TW_BUSY);
    auto* api=d.table();
    assert(api && !other.table());
    assert(tw_sdk_check_header(&api->header,sizeof(*api),1,0,TW_SDK_MEMBER_BYTES(diagnostics_read))==TW_OK);
    tw_owner a{},b{};
    assert(r.owners.activate("example.test","app",TW_PERM_POWER_READ|TW_PERM_STORAGE_PRIVATE,TW_PERM_POWER_READ|TW_PERM_STORAGE_PRIVATE,a)==TW_OK);
    assert(r.owners.activate("example.test","other",0,0,b)==TW_OK);
    assert(d.enter(a)==TW_DENIED);
    r.ui.available(true);
    assert(r.ui.attach(a)==TW_OK);
    assert(d.enter(a)==TW_OK && d.enter(b)==TW_BUSY);
    tw_identity id{};
    assert(api->identity(a,&id)==TW_OK && same(id.owner,a));
    assert(api->identity(b,&id)==TW_DENIED && empty(id.owner));
    assert(api->identity(a,nullptr)==TW_INVALID);
    assert(api->background_detach(a)==TW_DENIED);
    assert(tw_sdk_check_header(&api->header,sizeof(*api),1,5,TW_SDK_MEMBER_BYTES(maps_query_cancel))==TW_OK);
    tw_map_launch ml{};tw_map_query mq{};uint32_t mt=42;tw_payload mp{};
    tw_map_point ma{0,0},mb{0,10000000};tw_map_measurement mm{};
    assert(api->maps_open(a,&ml)==TW_DENIED);
    assert(api->maps_measure(a,&ma,&mb,&mm)==TW_DENIED);
    assert(api->maps_query_start(a,&mq,&mt)==TW_DENIED&&mt==0);
    assert(api->maps_query_poll(a,1,&mp)==TW_DENIED&&mp.length==0);
    assert(api->maps_query_cancel(b,1)==TW_DENIED);
    assert(tw_sdk_check_header(&api->header,sizeof(*api),1,2,TW_SDK_MEMBER_BYTES(memory_free))==TW_OK);
    tw_handle buf{},other_buf{};tw_payload data{};
    uint8_t key[16]={1};tw_payload secret{},cipher{},restored{};secret.length=4;secret.bytes[0]=42;
    assert(api->encrypt_payload(a,key,&secret,&cipher)==TW_OK&&cipher.length==60);
    assert(api->decrypt_payload(a,key,&cipher,&restored)==TW_OK&&restored.length==4&&restored.bytes[0]==42);
    assert(api->decrypt_payload(b,key,&cipher,&restored)==TW_DENIED&&restored.length==0);
    key[0]=2;assert(api->decrypt_payload(a,key,&cipher,&restored)==TW_DENIED&&restored.length==0);
    assert(api->memory_alloc(a,16384,&buf)==TW_OK);
    assert(api->memory_alloc(a,16384,&other_buf)==TW_OK);
    tw_handle rejected{};
    assert(api->memory_alloc(a,1,&rejected)==TW_LIMIT);
    assert(api->memory_read(a,buf,0,2,&data)==TW_OK&&data.length==2&&!data.bytes[0]);
    data.bytes[0]=42;
    assert(api->memory_write(a,buf,16382,&data)==TW_OK);
    assert(api->memory_read(a,buf,16382,2,&data)==TW_OK&&data.bytes[0]==42);
    assert(api->memory_read(a,buf,16383,2,&data)==TW_INVALID);
    assert(api->memory_read(b,buf,0,1,&data)==TW_DENIED);
    assert(api->memory_free(a,buf)==TW_OK);
    assert(api->memory_free(a,buf)==TW_STALE);
    tw_widget_spec screen{}; screen.kind=TW_WIDGET_SCREEN;
    tw_handle h{};
    assert(api->ui_create(a,&screen,&h)==TW_OK);
    assert(api->navigate_show(a,h)==TW_OK);
    tw_timer_spec timer{50,0,0}; tw_handle t{};
    assert(api->timer_start(a,&timer,&t)==TW_OK);
    assert(r.next_deadline()==150);
    assert(r.snapshots.publish(tw_power_snapshot{100,80,80,0,0,0,0}));
    tw_power_snapshot p{};
    assert(api->power_read(a,10,&p)==TW_OK && p.battery_percent==80);
    now=111; assert(api->power_read(a,10,&p)==TW_UNAVAILABLE);
    tw_time_snapshot tm{}; assert(api->time_read(a,10,&tm)==TW_DENIED);
    d.leave();
    assert(api->identity(a,&id)==TW_DENIED);
    r.ui.available(false);
    assert(d.enter(a)==TW_DENIED);
    r.ui.available(true);
    assert(d.enter(a)==TW_OK);
    assert(r.begin_stop(a)==TW_OK);
    assert(api->identity(a,&id)==TW_CANCELLED);
    d.leave(); assert(d.enter(a)==TW_CANCELLED);
    tw_owner clear{}; assert(r.ui.take_cleanup(clear));
    assert(r.ui.finish_cleanup(a)==TW_OK && r.finish_stop(a,true)==TW_OK);
    assert(d.enter(a)==TW_STALE);
    d.unbind(); assert(api->identity(a,&id)==TW_UNAVAILABLE && !d.table());
    assert(other.bind()==TW_OK);
    puts("SDK function-table dispatch and callback scope: PASS");
}
