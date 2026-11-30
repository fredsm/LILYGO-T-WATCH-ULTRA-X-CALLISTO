#pragma once
#include "resources.h"
#include <twatch/services.h>
#include <cstring>
#include <cstdlib>
#if defined(ARDUINO) && !defined(TWATCH_SIMULATOR)
#include "../../src/memory_manager.h"
#endif
namespace twatch::sdk {
// Host-owned PSRAM buffers. Opaque handles, bounded per session and global
// slots; no pointers shared with add-ons. Dispatcher context only.
class MemoryService {
public:
    static constexpr uint32_t quota=32*1024, max_buffer=16*1024;
    explicit MemoryService(Resources& r):resources_(r){}
    ~MemoryService(){for(auto& e:entries_)discard(e);}
    tw_status allocate(tw_owner o,uint32_t size,tw_handle& out){
        out={};if(!size||size>max_buffer)return TW_INVALID;
        uint32_t used=0; Entry* slot=nullptr;
        for(auto& e:entries_){if(e.data&&same(e.owner,o))used+=e.size;else if(!e.data&&!slot)slot=&e;}
        if(!slot||size>quota-used)return TW_LIMIT;
        auto rc=resources_.allocate(o,ResourceKind::Memory,out);if(rc!=TW_OK)return rc;
#if defined(ARDUINO) && !defined(TWATCH_SIMULATOR)
        auto* p=static_cast<uint8_t*>(tw_memory::allocate(MemoryOwner::Addon,size));
#else
        auto* p=static_cast<uint8_t*>(std::calloc(1,size));
#endif
        if(!p){resources_.release(o,out,ResourceKind::Memory);out={};return TW_UNAVAILABLE;}
        *slot={o,out,p,size};return TW_OK;
    }
    tw_status read(tw_owner o,tw_handle h,uint32_t offset,uint16_t count,tw_payload& out){
        out={};Entry* e=nullptr;auto rc=find(o,h,e);if(rc!=TW_OK)return rc;
        if(count>TW_PAYLOAD_MAX||offset>e->size||count>e->size-offset)return TW_INVALID;
        out.length=count;std::memcpy(out.bytes,e->data+offset,count);return TW_OK;
    }
    tw_status write(tw_owner o,tw_handle h,uint32_t offset,const tw_payload& in){
        Entry* e=nullptr;auto rc=find(o,h,e);if(rc!=TW_OK)return rc;
        if(in.length>TW_PAYLOAD_MAX||offset>e->size||in.length>e->size-offset)return TW_INVALID;
        std::memcpy(e->data+offset,in.bytes,in.length);return TW_OK;
    }
    tw_status free(tw_owner o,tw_handle h){
        Entry* e=nullptr;auto rc=find(o,h,e);if(rc!=TW_OK)return rc;
        rc=resources_.release(o,h,ResourceKind::Memory);if(rc==TW_OK)discard(*e);return rc;
    }
    void clear(tw_owner o){for(auto& e:entries_)if(e.data&&same(e.owner,o))discard(e);}
private:
    struct Entry {tw_owner owner{};tw_handle h{};uint8_t* data=nullptr;uint32_t size=0;};
    Resources& resources_;Entry entries_[16]{};
    tw_status find(tw_owner o,tw_handle h,Entry*& out){
        auto rc=resources_.check(o,h,ResourceKind::Memory);if(rc!=TW_OK)return rc;
        for(auto& e:entries_)if(e.data&&e.h.slot==h.slot&&e.h.generation==h.generation){out=&e;return TW_OK;}
        return TW_STALE;
    }
    static void discard(Entry& e){
        if(!e.data)return;
#if defined(ARDUINO) && !defined(TWATCH_SIMULATOR)
        tw_memory::release(MemoryOwner::Addon,e.data,e.size);
#else
        std::free(e.data);
#endif
        e={};
    }
};
}
