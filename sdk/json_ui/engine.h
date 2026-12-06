#pragma once
#include "document.h"
#include "transport.h"
#include <memory>
namespace twatch::addons::lua { class Vm; }
namespace twatch::addons::ui {
struct Launch {
    Document document;
    std::string package,tool;
    tw_permissions requested=0,granted=0;
    std::string script; // empty for JSON-only tools
    uint16_t heap_kib=128;
    std::vector<std::string> https_origins;
};
// Host-owned declarative interpreter with optional bounded Lua callbacks.
// JSON-only tools have no script callbacks, filesystem or background jobs. Methods run
// on one dispatcher (the UI owner for this bounded, pure JSON engine).
class Engine {
public:
    explicit Engine(sdk::Transport& transport);
    ~Engine();
    tw_status start(Launch&&,bool headless=false);
    void tick(uint64_t now);
    bool active()const{return !sdk::empty(owner_);}
    tw_owner owner()const{return owner_;}
    tw_status status()const{return status_;}
    const char* error()const{return error_;}
private:
    sdk::Transport& transport_;
    Document document_;
    std::array<tw_handle,max_nodes> handles_{};
    tw_owner owner_{};
    unsigned built_=0;
    bool shown_=false;
    tw_status status_=TW_OK;
    uint64_t now_=0;
    std::unique_ptr<lua::Vm> vm_;
    std::string script_;
    size_t lua_quota_=0;
    const char* error_=nullptr;
    bool lua_started_=false,headless_=false;
    void step();
    tw_status act(const Action&,const tw_event&);
    void fail(tw_status);
};
}
