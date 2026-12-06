#ifdef NDEBUG
#undef NDEBUG
#endif
#include "runtime.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace twatch::sdk;

static bool approved(const tw_identity& id,const Authority& a) {
    return std::strcmp(id.package_id,"example.test")==0 &&
           std::strcmp(a.host,"master.webtoweb.net")==0 && a.port==443;
}
static tw_request_spec spec(tw_request_kind kind,const char* target) {
    tw_request_spec s{}; s.kind=kind;
    s.target_length=uint16_t(std::strlen(target));
    assert(s.target_length<=TW_URL_MAX);
    std::memcpy(s.target,target,s.target_length);
    if(kind==TW_STORAGE_READ || kind==TW_NETWORK_HTTPS) s.read_limit=TW_PAYLOAD_MAX;
    if(kind==TW_NETWORK_HTTPS) s.method=TW_HTTP_GET;
    return s;
}
static void finish(Runtime& r,tw_owner owner) {
    tw_owner token{};
    if(r.ui.take_cleanup(token)) assert(r.ui.finish_cleanup(token)==TW_OK);
    assert(r.finish_stop(owner,true)==TW_OK);
}
int main() {
    Runtime r(approved);
    tw_owner a{}, b{};
    const auto grants=TW_PERM_STORAGE_PRIVATE|TW_PERM_NETWORK_HTTPS|TW_PERM_POWER_READ|
        TW_PERM_TIME_READ|TW_PERM_GPS_READ|TW_PERM_SENSORS_READ|TW_PERM_DIAGNOSTICS;
    assert(r.owners.activate("example.test","app",grants,grants,a)==TW_OK);
    assert(r.owners.activate("example.test","other",TW_PERM_BACKGROUND,TW_PERM_BACKGROUND,b)==TW_OK);
    r.ui.available(true); assert(r.ui.attach(a)==TW_OK);
    assert(private_path("settings/preferences.json"));
    for(const char* p:{"../secret","a/../secret","/abs","a//b","a/","c:file","con.txt","a/nul","UP","a.","a\\b","a%2fb",""}) assert(!private_path(p));
    Authority endpoint{};
    assert(https_authority("https://master.webtoweb.net/api?a=1",endpoint));
    assert(std::strcmp(endpoint.host,"master.webtoweb.net")==0 && endpoint.port==443);
    for(const char* u:{"http://host/path","https://user@host/path","https://host:0","https://host:99999","https://host:0443","https://host#frag","https://host/a%","https://host/%0d%0a","https://host/%5c","https://host/a b","https://host\\x","https://host..com","https://host.com./","https://-host/","https://[::1]/"}) assert(!https_authority(u,endpoint));
    tw_handle req{}, read{}, write{};
    auto http=spec(TW_NETWORK_HTTPS,"https://master.webtoweb.net/api");
    assert(r.requests.submit(b,http,req)==TW_DENIED && empty(req));
    assert(r.requests.submit(a,spec(TW_NETWORK_HTTPS,"https://other.example/api"),req)==TW_DENIED);
    assert(r.requests.submit(a,spec(TW_NETWORK_HTTPS,"http://master.webtoweb.net"),req)==TW_INVALID);
    assert(r.requests.submit(a,spec(TW_STORAGE_READ,"../secret"),req)==TW_INVALID);
    http.flags=TW_REQUEST_BACKGROUND;
    assert(r.requests.submit(a,http,req)==TW_DENIED);
    http.flags=0;
    tw_http_headers headers{};
    assert(tw_http_header_add(&headers,TW_HTTP_HEADER_LITERAL,"Content-Type","application/json")==TW_OK);
    assert(tw_http_header_add(&headers,TW_HTTP_HEADER_VAULT,"CF-Access-Client-Secret","api-header-home-secret")==TW_OK);
    assert(tw_http_header_add(&headers,TW_HTTP_HEADER_LITERAL,"CF-Access-Client-Id","test-client")==TW_OK);
    std::array<HttpHeader,TW_HTTP_HEADER_COUNT> parsed{};size_t count=0;
    assert(http_headers_parse(headers,parsed,count)&&count==3);
    assert(parsed[1].source==TW_HTTP_HEADER_VAULT&&!strcmp(parsed[1].value,"api-header-home-secret"));
    for(const char* name:{"Host","content-LENGTH","Transfer-Encoding","Connection","Proxy-Authorization","X-Forwarded-Host","Accept-Encoding","Bad Name","X:Header"}){
        tw_http_headers bad{};assert(tw_http_header_add(&bad,TW_HTTP_HEADER_LITERAL,name,"test")==TW_OK);
        assert(r.requests.submit(a,http,req,bad)==TW_INVALID);
    }
    auto bad=headers;assert(tw_http_header_add(&bad,TW_HTTP_HEADER_LITERAL,"content-type","duplicate")==TW_OK);
    assert(r.requests.submit(a,http,req,bad)==TW_INVALID);
    bad={};assert(tw_http_header_add(&bad,TW_HTTP_HEADER_LITERAL,"X-Test","ok\r\nHost: evil")==TW_OK);
    assert(r.requests.submit(a,http,req,bad)==TW_INVALID);
    bad=headers;--bad.length;assert(r.requests.submit(a,http,req,bad)==TW_INVALID);
    bad={};assert(tw_http_header_add(&bad,TW_HTTP_HEADER_VAULT,"Authorization","wifi-ssid-home")==TW_OK);
    assert(r.requests.submit(a,http,req,bad)==TW_INVALID);
    assert(r.requests.submit(a,spec(TW_STORAGE_READ,"data.json"),req,headers)==TW_INVALID);
    assert(r.requests.submit(a,spec(TW_NETWORK_HTTPS,"https://other.example/api"),req,headers)==TW_DENIED);
    assert(r.requests.submit(a,http,req,headers)==TW_OK);
    auto file=spec(TW_STORAGE_READ,"data.json");
    assert(r.requests.submit(a,file,read)==TW_OK);
    auto replace=spec(TW_STORAGE_REPLACE,"data.json"); replace.body.length=3;
    std::memcpy(replace.body.bytes,"abc",3);
    assert(r.requests.submit(a,replace,write)==TW_OK);
    r.ui.available(false); RequestJob job{};
    assert(r.next_job(1,job)==TW_NOT_FOUND);
    r.ui.available(true); assert(r.next_job(1,job)==TW_OK && same(job.handle,req));
    assert(std::strcmp(job.identity.tool_id,"app")==0);
    assert(http_headers_parse(job.headers,parsed,count)&&count==3&&!strcmp(parsed[2].value,"test-client"));
    assert(r.next_job(1,job)==TW_BUSY);
    tw_request_result reply{}; reply.status=TW_OK; reply.detail=200; reply.body.length=2;
    std::memcpy(reply.body.bytes,"ok",2);
    assert(r.requests.complete(a,req,reply,10)==TW_OK);
    tw_event event{};
    assert(r.take_event(a,event)==TW_OK && event.kind==TW_EVENT_NETWORK && same(event.subject,req));
    tw_request_result result{};
    assert(r.requests.take_result(b,req,result)==TW_DENIED);
    assert(r.requests.take_result(a,req,result)==TW_OK && result.detail==200 && result.body.length==2);
    assert(r.requests.take_result(a,req,result)==TW_STALE);
    assert(r.next_job(1,job)==TW_OK && same(job.handle,read));
    reply.body.length=TW_PAYLOAD_MAX+1;
    assert(r.requests.complete(a,read,reply,12)==TW_OK);
    assert(r.take_event(a,event)==TW_OK && event.status==TW_IO_ERROR);
    assert(r.requests.take_result(a,read,result)==TW_OK && result.status==TW_IO_ERROR);
    assert(r.next_job(1,job)==TW_OK && same(job.handle,write));
    assert(r.begin_stop(a)==TW_OK);
    assert(r.requests.cancelled(a,write));
    tw_owner clear{}; assert(r.ui.take_cleanup(clear) && r.ui.finish_cleanup(a)==TW_OK);
    assert(r.finish_stop(a,true)==TW_BUSY); // worker ACK still outstanding
    assert(r.requests.complete(a,write,{},20)==TW_CANCELLED);
    assert(r.finish_stop(a,true)==TW_OK);
    assert(r.requests.complete(a,write,{},21)==TW_STALE);

    assert(r.owners.activate("example.test","app",grants,grants,a)==TW_OK);
    assert(r.ui.attach(a)==TW_OK);
    // Completion is retained even while the event queue is saturated.
    assert(r.requests.submit(a,file,read)==TW_OK);
    assert(r.next_job(1,job)==TW_OK && same(job.handle,read));
    tw_event edge{}; edge.kind=TW_EVENT_CLICK;
    for(unsigned i=0;i<Events::owner_limit;++i) assert(r.events.enqueue(a,edge,false)==TW_OK);
    assert(r.requests.complete(a,read,{},30)==TW_OK);
    assert(r.events.pending()==Events::owner_limit);
    for(unsigned i=0;i<Events::owner_limit;++i) assert(r.take_event(a,event)==TW_OK && event.kind==TW_EVENT_CLICK);
    assert(r.take_event(a,event)==TW_OK && event.kind==TW_EVENT_STORAGE && same(event.subject,read));
    assert(r.requests.take_result(a,read,result)==TW_OK);
    // A background-approved app cannot receive ordinary foreground events.
    assert(r.events.enqueue(b,edge,false)==TW_OK);
    assert(r.take_event(b,event)==TW_NOT_FOUND);
    tw_handle timer{}; assert(r.timers.start(b,{1000,0,TW_TIMER_BACKGROUND},40,timer)==TW_OK);
    r.tick(1040);
    assert(r.take_event(b,event)==TW_OK && same(event.subject,timer) && event.flags==TW_EVENT_BACKGROUND);
    // Snapshots: permission, availability, age, invalid samples, no fabricated readings.
    tw_power_snapshot power{}; assert(r.snapshots.power(a,100,50,power)==TW_UNAVAILABLE);
    assert(r.snapshots.publish(tw_power_snapshot{90,85,80,1,0,0,0}));
    assert(r.snapshots.power(a,100,50,power)==TW_OK && power.battery_percent==85);
    assert(r.snapshots.power(b,100,50,power)==TW_DENIED && power.battery_percent==0);
    assert(r.snapshots.power(a,200,50,power)==TW_UNAVAILABLE);
    assert(!r.snapshots.publish(tw_power_snapshot{80,50,80,0,0,0,0}));
    assert(!r.snapshots.publish(tw_power_snapshot{91,101,80,0,0,0,0}));
    tw_gps_snapshot gps{}; assert(!r.snapshots.publish(tw_gps_snapshot{90,900000001,0,1}));
    assert(r.snapshots.publish(tw_gps_snapshot{90,350000000,-800000000,1}));
    assert(r.snapshots.gps(a,100,50,gps)==TW_OK && gps.valid_fix);
    assert(r.snapshots.publish(tw_gps_snapshot{100,123,456,0}));
    assert(r.snapshots.gps(a,100,50,gps)==TW_OK && !gps.valid_fix && gps.latitude_e7==0);
    tw_time_snapshot tm{}; assert(r.snapshots.publish(tw_time_snapshot{90,123456}));
    assert(r.snapshots.time(a,100,50,tm)==TW_OK && tm.utc_seconds==123456);
    tw_sensor_snapshot sensor{}; assert(r.snapshots.publish(tw_sensor_snapshot{90,{10,20,1000},1}));
    assert(r.snapshots.sensors(a,100,50,sensor)==TW_OK && sensor.acceleration_mg[2]==1000);
    tw_diagnostics_snapshot diag{}; diag.sample_ms=90; diag.internal_free=50;
    diag.internal_min=40; diag.internal_largest=30; diag.core_load[0]=-1; diag.core_load[1]=80;
    assert(r.snapshots.publish(diag));
    assert(r.snapshots.diagnostics(a,100,50,diag)==TW_OK && diag.core_load[0]==-1);
    assert(r.snapshots.diagnostics(b,100,50,diag)==TW_DENIED);
    r.snapshots.invalidate(); assert(r.snapshots.power(a,100,50,power)==TW_UNAVAILABLE);
    assert(r.begin_stop(a)==TW_OK); finish(r,a);
    assert(r.begin_stop(b)==TW_OK); finish(r,b);
    std::printf("Storage, HTTPS admission, worker ACK, snapshots and permissions: PASS; host model %zu bytes\n",sizeof(Runtime));
}
