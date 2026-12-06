#include "../../src/network_access.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "io_backend.h"
#include "internal_flash_gate.h"
#include "FFat.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace twatch::sdk;
static RequestJob job(tw_request_kind kind,const char* key,const char* tool="app"){
    RequestJob j{};std::strcpy(j.identity.package_id,"example.test");std::strcpy(j.identity.tool_id,tool);
    j.identity.granted=TW_PERM_STORAGE_PRIVATE|TW_PERM_NETWORK_HTTPS;
    j.spec.kind=kind;j.spec.target_length=uint16_t(std::strlen(key));std::strcpy(j.spec.target,key);
    if(kind==TW_STORAGE_READ||kind==TW_NETWORK_HTTPS)j.spec.read_limit=TW_PAYLOAD_MAX;
    if(kind==TW_NETWORK_HTTPS)j.spec.method=TW_HTTP_GET;
    if(kind==TW_STORAGE_REPLACE){j.spec.body.length=3;std::memcpy(j.spec.body.bytes,"old",3);}
    return j;
}
static bool allowed(const tw_identity&,const Authority& a){return (!std::strcmp(a.host,"example.test")||!std::strcmp(a.host,"192.168.4.20"))&&a.port==443;}
int main(){
    FirmwareIo io(allowed);std::atomic<bool> cancel{false};
    const char* key="settings/prefs.json";
    auto w=job(TW_STORAGE_REPLACE,key),r=job(TW_STORAGE_READ,key);
    assert(io.execute(r,cancel).status==TW_NOT_FOUND);
    assert(io.execute(w,cancel).status==TW_OK);
    auto out=io.execute(r,cancel);
    assert(out.status==TW_OK&&out.detail==3&&out.body.length==3&&!memcmp(out.body.bytes,"old",3));
    r.spec.offset=1;r.spec.read_limit=1;
    out=io.execute(r,cancel);assert(out.status==TW_OK&&out.body.length==1&&out.body.bytes[0]=='l');
    r.spec.offset=0;r.spec.read_limit=TW_PAYLOAD_MAX;
    assert(io.execute(job(TW_STORAGE_READ,key,"other"),cancel).status==TW_NOT_FOUND);
    assert(io.execute(job(TW_STORAGE_READ,"../layout.txt"),cancel).status==TW_INVALID);
    std::memcpy(w.spec.body.bytes,"new",3);
    sim_ffat_fail_publish=true;
    assert(io.execute(w,cancel).status==TW_IO_ERROR);
    out=io.execute(r,cancel);assert(out.status==TW_OK&&!memcmp(out.body.bytes,"old",3));
    sim_ffat_fail_write=true;assert(io.execute(w,cancel).status==TW_IO_ERROR);
    assert(io.execute(w,cancel).status==TW_OK);
    // Simulate reset between primary-to-backup and temp-to-primary rename.
    const std::string root="/AddonData/example.test/app";
    assert(FFat.rename((root+".dat").c_str(),(root+".bak").c_str()));
    out=io.execute(r,cancel);assert(out.status==TW_OK&&!memcmp(out.body.bytes,"new",3));
    cancel.store(true);assert(io.execute(w,cancel).status==TW_CANCELLED);cancel.store(false);
    {InternalFlashLease lease;assert(lease);assert(io.execute(w,cancel).status==TW_BUSY);}
    assert(io.execute(job(TW_STORAGE_REMOVE,key),cancel).status==TW_OK);
    assert(io.execute(r,cancel).status==TW_NOT_FOUND);
    for(unsigned i=0;i<FirmwareIo::store_records;++i){
        char name[20];std::snprintf(name,sizeof(name),"f%u",i);
        assert(io.execute(job(TW_STORAGE_REPLACE,name),cancel).status==TW_OK);
    }
    assert(io.execute(job(TW_STORAGE_REPLACE,"extra"),cancel).status==TW_LIMIT);
    auto big=job(TW_STORAGE_REPLACE,"big","quota");big.spec.body.length=1024;
    for(unsigned i=0;i<31;++i){
        std::snprintf(big.spec.target,sizeof(big.spec.target),"file%u",i);big.spec.target_length=uint16_t(std::strlen(big.spec.target));
        assert(io.execute(big,cancel).status==TW_OK);
    }
    std::strcpy(big.spec.target,"extra");big.spec.target_length=5;
    assert(io.execute(big,cancel).status==TW_LIMIT);
    sim_ffat_available=false;assert(io.execute(w,cancel).status==TW_UNAVAILABLE);
    assert(!sim_ffat_available);sim_ffat_available=true;
    assert(io.execute(job(TW_NETWORK_HTTPS,"https://wrong.test"),cancel).status==TW_DENIED);
    network_access_load();assert(!network_access_enabled());
    assert(io.execute(job(TW_NETWORK_HTTPS,"https://example.test/api"),cancel).status==TW_DENIED);
    assert(io.execute(job(TW_NETWORK_HTTPS,"https://192.168.4.20/api"),cancel).status==TW_UNAVAILABLE); // policy admits; fixture has no network
    assert(network_access_set_enabled(true));
    assert(io.execute(job(TW_NETWORK_HTTPS,"https://wrong.test"),cancel).status==TW_DENIED); // grant still required
    assert(io.execute(job(TW_NETWORK_HTTPS,"https://example.test/api"),cancel).status==TW_UNAVAILABLE);
    std::puts("FFat backend: isolation, quotas, failure recovery, cancellation and deny-by-default passed");
}
