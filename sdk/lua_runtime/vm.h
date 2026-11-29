#pragma once
#include "document.h"
#include "transport.h"
#include <array>
#include <string_view>
struct lua_State;
struct lua_Debug;
namespace twatch::addons::lua {
constexpr size_t max_source=8192;
class Vm {
public:
    Vm()=default;
    ~Vm();
    Vm(const Vm&)=delete;
    Vm& operator=(const Vm&)=delete;
    bool start(std::string_view source,size_t quota,sdk::Transport&,tw_owner,
               const ui::Document&,const std::array<tw_handle,ui::max_nodes>&,uint64_t now,bool headless=false);
    bool event(const tw_event&,uint64_t now);
    void close();
    const char* error()const{return error_.data();}
    size_t used()const{return used_;}
private:
    lua_State* L_=nullptr;
    size_t used_=0,quota_=0;
    sdk::Transport* transport_=nullptr;
    tw_owner owner_{};
    const ui::Document* doc_=nullptr;
    const std::array<tw_handle,ui::max_nodes>* handles_=nullptr;
    uint64_t now_=0,deadline_=0;
    unsigned instructions_=0,calls_=0;
    bool headless_=false;
    std::string_view source_;
    const tw_event* event_=nullptr;
    std::array<char,161> error_{};
    static void* allocate(void*,void*,size_t,size_t);
    static Vm& self(lua_State*);
    static void hook(lua_State*,lua_Debug*);
    static int init(lua_State*);
    static int invoke(lua_State*);
    static int sdk_call(lua_State*);
    bool run(int(*fn)(lua_State*));
    tw_handle widget(lua_State*,int);
};
}
