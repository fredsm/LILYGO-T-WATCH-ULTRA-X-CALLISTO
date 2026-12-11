#include "api_dispatch.h"
#include "encryption_service.h"
#include "maps_service.h"

namespace twatch::sdk {
ApiDispatch* ApiDispatch::bound_ = nullptr;
tw_status ApiDispatch::bind() {
    if (!clock_) return TW_INVALID;
    if (bound_ && bound_!=this) return TW_BUSY;
    bound_=this; return TW_OK;
}
void ApiDispatch::unbind() {
    if (bound_==this) { current_={}; bound_=nullptr; }
}
tw_status ApiDispatch::enter(tw_owner owner) {
    if (bound_!=this) return TW_UNAVAILABLE;
    if (!empty(current_)) return TW_BUSY;
    auto rc=runtime_.owners.authorize(owner,0);
    if (rc!=TW_OK) return rc;
    const bool fg=runtime_.ui.foreground_available() && same(runtime_.ui.foreground(),owner);
    if (!fg && runtime_.owners.authorize(owner,TW_PERM_BACKGROUND)!=TW_OK) return TW_DENIED;
    current_=owner; return TW_OK;
}
void ApiDispatch::leave() { current_={}; }
const tw_sdk_api* ApiDispatch::table() const { return bound_==this ? &api_ : nullptr; }
tw_status ApiDispatch::context(tw_owner owner, ApiDispatch*& result) {
    result=nullptr;
    if (!bound_) return TW_UNAVAILABLE;
    if (!same(bound_->current_,owner) || empty(owner)) return TW_DENIED;
    const auto rc=bound_->runtime_.owners.authorize(owner,0);
    if (rc!=TW_OK) return rc;
    result=bound_; return TW_OK;
}
// Each function validates the active callback scope again and clears output
// on failure. Service-specific permission, bounds and handles are then checked
// by the same portable implementation used by all runtimes.
#define CONTEXT() ApiDispatch* d=nullptr; auto rc=context(o,d); if(rc!=TW_OK) return rc
#define OUT() if(!out) return TW_INVALID; *out={}
const tw_sdk_api ApiDispatch::api_ = {
    {sizeof(tw_sdk_api),TW_SDK_MAJOR,TW_SDK_MINOR},
    [](tw_owner o,tw_identity* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.owners.identity(o,*out); },
    [](tw_owner o,const tw_widget_spec* s,tw_handle* out)->tw_status { OUT(); if(!s) return TW_INVALID; CONTEXT(); return d->runtime_.ui.create(o,*s,*out); },
    [](tw_owner o,tw_handle h,const tw_text* t)->tw_status { if(!t) return TW_INVALID; CONTEXT(); return d->runtime_.ui.set_text(o,h,*t); },
    [](tw_owner o,tw_handle h,int32_t v)->tw_status { CONTEXT(); return d->runtime_.ui.set_value(o,h,v); },
    [](tw_owner o,tw_handle h)->tw_status { CONTEXT(); return d->runtime_.ui.destroy(o,h); },
    [](tw_owner o,tw_handle h)->tw_status { CONTEXT(); return d->runtime_.ui.show(o,h); },
    [](tw_owner o)->tw_status { CONTEXT(); return d->runtime_.ui.back(o); },
    [](tw_owner o,tw_event_kind k,uint8_t enabled)->tw_status { if(enabled>1) return TW_INVALID; CONTEXT(); return d->runtime_.subscribe(o,k,enabled!=0); },
    [](tw_owner o,const tw_timer_spec* s,tw_handle* out)->tw_status { OUT(); if(!s) return TW_INVALID; CONTEXT(); return d->runtime_.start_timer(o,*s,d->clock_(),*out); },
    [](tw_owner o,tw_handle h)->tw_status { CONTEXT(); return d->runtime_.timers.cancel(o,h); },
    [](tw_owner o,const tw_request_spec* s,tw_handle* out)->tw_status { OUT(); if(!s) return TW_INVALID; CONTEXT(); return d->runtime_.submit_request(o,*s,d->clock_(),*out); },
    [](tw_owner o,tw_handle h)->tw_status { CONTEXT(); return d->runtime_.requests.cancel(o,h); },
    [](tw_owner o,tw_handle h,tw_request_result* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.requests.take_result(o,h,*out); },
    [](tw_owner o,uint32_t age,tw_power_snapshot* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.snapshots.power(o,d->clock_(),age,*out); },
    [](tw_owner o,uint32_t age,tw_time_snapshot* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.snapshots.time(o,d->clock_(),age,*out); },
    [](tw_owner o,uint32_t age,tw_gps_snapshot* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.snapshots.gps(o,d->clock_(),age,*out); },
    [](tw_owner o,uint32_t age,tw_sensor_snapshot* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.snapshots.sensors(o,d->clock_(),age,*out); },
    [](tw_owner o,uint32_t age,tw_diagnostics_snapshot* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.snapshots.diagnostics(o,d->clock_(),age,*out); },
    [](tw_owner o)->tw_status { CONTEXT(); return d->runtime_.background_detach(o); },
    [](tw_owner o)->tw_status { CONTEXT(); return d->runtime_.begin_stop(o); },
    [](tw_owner o,uint32_t n,tw_handle* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.memory.allocate(o,n,*out); },
    [](tw_owner o,tw_handle h,uint32_t offset,uint16_t count,tw_payload* out)->tw_status { OUT(); CONTEXT(); return d->runtime_.memory.read(o,h,offset,count,*out); },
    [](tw_owner o,tw_handle h,uint32_t offset,const tw_payload* in)->tw_status { if(!in)return TW_INVALID; CONTEXT(); return d->runtime_.memory.write(o,h,offset,*in); },
    [](tw_owner o,tw_handle h)->tw_status { CONTEXT(); return d->runtime_.memory.free(o,h); },
    [](tw_owner o,const uint8_t* key,const tw_payload* in,tw_payload* out)->tw_status { if(in==out)return TW_INVALID; OUT(); if(!in)return TW_INVALID; CONTEXT(); return crypto_payload(d->runtime_.owners,o,false,key,*in,*out); },
    [](tw_owner o,const uint8_t* key,const tw_payload* in,tw_payload* out)->tw_status { if(in==out)return TW_INVALID; OUT(); if(!in)return TW_INVALID; CONTEXT(); return crypto_payload(d->runtime_.owners,o,true,key,*in,*out); },
    [](tw_owner o,const tw_request_spec* s,const tw_http_headers* h,tw_handle* out)->tw_status { OUT(); if(!s||!h)return TW_INVALID; CONTEXT(); return d->runtime_.submit_request(o,*s,d->clock_(),*out,*h); },
    [](tw_owner o,const tw_map_launch* m)->tw_status {if(!m)return TW_INVALID; CONTEXT(); return d->runtime_.ui.open_maps(o,*m);},
    [](tw_owner o,const tw_map_point* a,const tw_map_point* b,tw_map_measurement* out)->tw_status {OUT();if(!a||!b)return TW_INVALID; CONTEXT();if(!d->runtime_.foreground(o))return TW_DENIED;return measure_maps(d->runtime_.owners,o,*a,*b,*out);},
    [](tw_owner o,const tw_map_query* q,uint32_t* out)->tw_status {OUT();if(!q)return TW_INVALID;CONTEXT();return d->runtime_.maps_start(o,*q,*out);},
    [](tw_owner o,uint32_t ticket,tw_payload* out)->tw_status {OUT();CONTEXT();return d->runtime_.maps_poll(o,ticket,*out);},
    [](tw_owner o,uint32_t ticket)->tw_status {CONTEXT();return d->runtime_.maps_cancel(o,ticket);}
};
#undef OUT
#undef CONTEXT
} // namespace twatch::sdk
