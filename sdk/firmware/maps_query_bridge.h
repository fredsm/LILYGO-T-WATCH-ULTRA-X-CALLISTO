#pragma once
#include "../host/runtime.h"
#include "../../src/map_service_data.h"
#include "../../src/storage_manager.h"
#include "../../src/vault_manager.h"
#include "../../src/power_manager.h"
#include "../../src/pin_lock_screen.h"
#include "../../src/tool_policy.h"
#include "../../src/event_manager.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
namespace twatch::sdk {
// Main-task only. No worker retains this object, owner token, or SDK pointer.
class MapsQueryBridge {
public:
    explicit MapsQueryBridge(Runtime& r):runtime_(r){
        r.maps_context=this;
        r.maps_start_hook=[](void* p,const tw_map_query& q,uint32_t& t){return static_cast<MapsQueryBridge*>(p)->start(q,t);};
        r.maps_poll_hook=[](void* p,uint32_t t,tw_payload& out){return static_cast<MapsQueryBridge*>(p)->poll(t,out);};
        r.maps_cancel_hook=[](void* p,uint32_t t){return static_cast<MapsQueryBridge*>(p)->cancel(t);};
    }
    ~MapsQueryBridge(){reset();runtime_.maps_context=nullptr;runtime_.maps_start_hook=nullptr;runtime_.maps_poll_hook=nullptr;runtime_.maps_cancel_hook=nullptr;}
    MapsQueryBridge(const MapsQueryBridge&)=delete;
    MapsQueryBridge& operator=(const MapsQueryBridge&)=delete;
    void tick(bool visible){if(ticket_&&(!visible||!authorized()))reset();}
    void reset(){if(ticket_)maps::maps_query_cancel(ticket_);ticket_=0;owner_={};required_=0;}
private:
    Runtime& runtime_;
    uint32_t ticket_=0,epoch_=0;
    tw_owner owner_{};
    tw_permissions required_=0;
    bool authorized() const {
        return ui_task_is_owner()&&!power_screen_locked()&&!power_screen_off()&&!pin_lock_active()&&!power_shutting_down()&&
            epoch_==vault::session_epoch()&&tool_policy_enabled("tool:gps/map")&&
            (!(required_&TW_PERM_MAPS_PERSONAL_READ)||tool_policy_enabled("tool:gps/savedplaces"))&&
            runtime_.foreground(owner_)&&runtime_.owners.authorize(owner_,required_)==TW_OK;
    }
    static tw_status status(maps::MapQueryStatus s){
        using S=maps::MapQueryStatus;
        switch(s){case S::Ready:case S::Partial:return TW_OK;case S::Working:case S::Busy:return TW_BUSY;case S::NotFound:return TW_NOT_FOUND;case S::Invalid:return TW_INVALID;case S::Denied:return TW_DENIED;case S::Cancelled:return TW_CANCELLED;default:return TW_UNAVAILABLE;}
    }
    tw_status start(const tw_map_query& q,uint32_t& out){
        out=0;if(ticket_)return TW_BUSY;
        if(q.kind>4||q.reserved||!std::memchr(q.query,0,sizeof(q.query)))return TW_INVALID;
        owner_=runtime_.ui.foreground();epoch_=vault::session_epoch();
        required_=TW_PERM_MAPS_READ|((q.kind==1||q.kind==2)?TW_PERM_MAPS_PERSONAL_READ:0);
        if(!authorized()){reset();return TW_DENIED;}
        maps::MapQueryRequest req{};
        switch(q.kind){
        case 0:case 1:
            req.kind=maps::MapQueryKind::Search;req.search.filter=q.kind==0?maps::SearchFilter::MapData:maps::SearchFilter::Personal;
            std::memcpy(req.search.query,q.query,sizeof(req.search.query));break;
        case 2:req.kind=maps::MapQueryKind::SavedPlace;req.saved_id=q.saved_id;break;
        case 3:req.kind=maps::MapQueryKind::Sources;break;
        case 4:req.kind=maps::MapQueryKind::Coverage;req.point={q.point.latitude_e7,q.point.longitude_e7,false};req.zoom=q.zoom;break;
        }
        auto s=maps::maps_query_start(req,ticket_);
        if(s!=maps::MapQueryStatus::Working){reset();return status(s);}
        out=ticket_;return TW_OK;
    }
    // JSON contains only fixed numeric fields and escaped bounded strings.
    struct Writer {
        char buf[TW_PAYLOAD_MAX+1]{};size_t n=0;
        bool add(const char* s){size_t len=std::strlen(s);if(len>TW_PAYLOAD_MAX-n)return false;std::memcpy(buf+n,s,len);n+=len;buf[n]=0;return true;}
        bool quoted(const char* s){
            if(!add("\""))return false;
            for(const unsigned char* p=reinterpret_cast<const unsigned char*>(s);*p;++p){
                char x[7]{};
                if(*p=='"'||*p=='\\'){x[0]='\\';x[1]=char(*p);}
                else if(*p<32||*p>=127){std::snprintf(x,sizeof(x),"\\u%04x",unsigned(*p));}
                else x[0]=char(*p);
                if(!add(x))return false;
            }
            return add("\"");
        }
        bool location(const maps::GeographicLocation& l){
            char b[128];std::snprintf(b,sizeof(b),"{\"id\":%lu,\"lat_e7\":%ld,\"lon_e7\":%ld,\"source\":%u,\"name\":",(unsigned long)l.id,(long)l.point.lat_e7,(long)l.point.lon_e7,unsigned(l.source));
            return add(b)&&quoted(l.name)&&add("}");
        }
        void rewind(size_t pos){n=pos;buf[n]=0;}
    };
    static bool encode(const maps::MapQueryResult& r,tw_payload& out){
        Writer w;char b[160];bool partial=r.status==maps::MapQueryStatus::Partial;
        if(r.kind==maps::MapQueryKind::SavedPlace){if(!w.add("{\"place\":")||!w.location(r.place))return false;}
        else if(r.kind==maps::MapQueryKind::Coverage){
            std::snprintf(b,sizeof(b),"{\"coverage_known\":%s,\"covered\":%s",r.coverage_known?"true":"false",r.covered?"true":"false");if(!w.add(b))return false;
        }else{
            const bool search=r.kind==maps::MapQueryKind::Search;
            unsigned count=search?r.search.count:r.source_count,emitted=0;
            if(!w.add(search?"{\"hits\":[":"{\"sources\":["))return false;
            for(unsigned i=0;i<count;++i){
                size_t mark=w.n;bool ok=!emitted||w.add(",");
                if(search)ok=ok&&w.location(r.search.hits[i].location);
                else{
                    auto& s=r.sources[i];std::snprintf(b,sizeof(b),"{\"min_zoom\":%u,\"max_zoom\":%u,\"tile_type\":%u,\"path\":",unsigned(s.min_zoom),unsigned(s.max_zoom),unsigned(s.tile_type));
                    ok=ok&&w.add(b)&&w.quoted(s.path)&&w.add("}");
                }
                if(!ok||w.n>TW_PAYLOAD_MAX-100){w.rewind(mark);partial=true;break;}++emitted;
            }
            unsigned total=search?count:r.total_sources;
            std::snprintf(b,sizeof(b),"],\"count\":%u,\"total\":%u",emitted,total);
            if(!w.add(b))return false;partial=partial||r.truncated||emitted<total;
        }
        if(!w.add(partial?",\"partial\":true}":",\"partial\":false}"))return false;
        out.length=uint16_t(w.n);std::memcpy(out.bytes,w.buf,w.n);return true;
    }
    tw_status poll(uint32_t t,tw_payload& out){
        out={};if(!ticket_||t!=ticket_)return TW_STALE;
        if(!authorized()){reset();return TW_CANCELLED;}
        auto* p=storage_allocate(sizeof(maps::MapQueryResult));if(!p)return TW_UNAVAILABLE;
        auto* r=new(p) maps::MapQueryResult{};
        auto s=maps::maps_query_poll(ticket_,*r);auto rc=status(s);
        if(s!=maps::MapQueryStatus::Working){ticket_=0;owner_={};required_=0;if(rc==TW_OK&&!encode(*r,out))rc=TW_LIMIT;}
        maps::maps_query_release(*r);std::free(r);return rc;
    }
    tw_status cancel(uint32_t t){if(!ticket_||t!=ticket_)return TW_STALE;reset();return TW_OK;}
};
}
