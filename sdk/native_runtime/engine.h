#pragma once
#include "transport.h"
#include "api_dispatch.h"
#include <twatch/native.h>
#include <string_view>
namespace twatch::addons::native {
// Experimental loader boundary. Only a verified, trusted package may reach
// this layer. Real ESP backend currently exists only in the isolated probe.
class Backend {
public:
    virtual ~Backend()=default;
    virtual tw_status call(tw_native_frame&)=0;
    virtual void unload()=0;
};
class Engine {
public:
    Engine(sdk::Transport& t,Backend& b,sdk::ApiDispatch::Clock clock):transport_(t),backend_(b),api_(t.runtime,clock),clock_(clock){}
    Engine(const Engine&)=delete;
    Engine& operator=(const Engine&)=delete;
    // Backend must already be relocated and owned exclusively by this
    // dispatcher. Startup failure leaves no active owner and unloads it.
    tw_status start(std::string_view package,std::string_view tool,tw_permissions requested,tw_permissions granted);
    void tick(uint64_t now);
    bool active()const{return !sdk::empty(owner_);}
    tw_owner owner()const{return owner_;}
    tw_status status()const{return status_;}
    uint64_t max_callback_ms()const{return max_ms_;}
private:
    sdk::Transport& transport_;Backend& backend_;sdk::ApiDispatch api_;sdk::ApiDispatch::Clock clock_;
    tw_owner owner_{};tw_status status_=TW_OK;
    bool started_=false,stopped_=false;
    uint64_t max_ms_=0;
    tw_status callback(uint32_t op,const tw_event* event=nullptr);
    void fail(tw_status rc);
};
}
