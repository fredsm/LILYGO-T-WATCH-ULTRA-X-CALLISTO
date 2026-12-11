#include "vm.h"
#include "../host/encryption_service.h"
#include "../host/maps_service.h"
#include <limits.h>
// Xtensa GCC/newlib exposes long long in C++, but its limits.h can hide
// C99 LLONG_* macros in C++ mode. Lua 5.4 uses LLONG_MAX as its feature
// test, so restore the compiler-provided limits before including Lua's
// headers. Keep the same 64-bit integer ABI as the compiled Lua C core.
#if defined(__LONG_LONG_MAX__)
#ifndef LLONG_MAX
#define LLONG_MAX __LONG_LONG_MAX__
#endif
#ifndef LLONG_MIN
#define LLONG_MIN (-LLONG_MAX - 1LL)
#endif
#ifndef ULLONG_MAX
#define ULLONG_MAX (LLONG_MAX * 2ULL + 1ULL)
#endif
#endif
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <limits>
#if defined(ARDUINO) && !defined(TWATCH_SIMULATOR)
#include "../../src/memory_manager.h"
#endif
namespace twatch::addons::lua {
namespace {
uint64_t micros_now(){
    using namespace std::chrono;
    return uint64_t(duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}
enum Op { Text,Value,Show,Back,Exit,Battery,Cpu,Utc,Gps,Acceleration,Timer,CancelTimer,Subscribe,Read,Write,Remove,CancelRequest,Https,Diagnostics,Background,Foreground,MemAlloc,MemRead,MemWrite,MemFree,Encrypt,Decrypt,MapsOpen,MapsShow,MapsNavigate,MapsMeasure,MapsQuery,MapsPoll,MapsCancel };
const char* const names[]={"set_text","set_value","show","back","exit","battery","cpu_mhz","utc","gps","acceleration","timer","cancel_timer","subscribe","storage_read","storage_write","storage_remove","cancel_request","https","diagnostics","background","foreground","memory_alloc","memory_read","memory_write","memory_free","encrypt_payload","decrypt_payload","maps_open","maps_show_location","maps_navigate","maps_measure","maps_query","maps_poll","maps_cancel"};
const char* kind(tw_event_kind k){
    switch(k){case TW_EVENT_CLICK:return "click";case TW_EVENT_CHANGE:return "change";case TW_EVENT_SUBMIT:return "submit";
      case TW_EVENT_TIMER:return "timer";case TW_EVENT_BATTERY:return "battery";case TW_EVENT_TIME:return "time";case TW_EVENT_GPS:return "gps";
      case TW_EVENT_STORAGE:return "storage";case TW_EVENT_NETWORK:return "https";default:return "unknown";}
}
static_assert(sizeof(lua_Integer)>=8,"SDK tokens require 64-bit Lua integers");
lua_Integer token(tw_handle h){return static_cast<lua_Integer>((uint64_t(h.generation)<<32)|h.slot);}
tw_handle handle(lua_State* L,int i){auto t=uint64_t(luaL_checkinteger(L,i));return {uint32_t(t),uint32_t(t>>32)};}
int status(lua_State* L,tw_status rc){lua_pushinteger(L,rc);return 1;}
int number(lua_State* L,tw_status rc,lua_Integer n){lua_pushinteger(L,rc);if(rc==TW_OK)lua_pushinteger(L,n);else lua_pushnil(L);return 2;}
bool int_range(lua_State* L,int i,int64_t lo,int64_t hi,lua_Integer& v){v=luaL_checkinteger(L,i);return v>=lo&&v<=hi;}
}
Vm::~Vm(){close();}
void* Vm::allocate(void* ud,void* ptr,size_t old,size_t n){
    auto& s=*static_cast<Vm*>(ud);
    if(!ptr)old=0;
    if(!n){
#if defined(ARDUINO) && !defined(TWATCH_SIMULATOR)
        tw_memory::release(MemoryOwner::Lua,ptr,old);
#else
        std::free(ptr);
#endif
        if(old<=s.used_)s.used_-=old;return nullptr;
    }
    if(old>s.used_||n>s.quota_-(s.used_-old))return nullptr;
#if defined(ARDUINO) && !defined(TWATCH_SIMULATOR)
    void* next=heap_caps_realloc(ptr,n,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(next)tw_memory::change(MemoryOwner::Lua,old,n);else tw_memory::failed(MemoryOwner::Lua);
#else
    void* next=std::realloc(ptr,n);
#endif
    if(next)s.used_=s.used_-old+n;
    return next;
}
Vm& Vm::self(lua_State* L){return **static_cast<Vm**>(lua_getextraspace(L));}
void Vm::hook(lua_State* L,lua_Debug*){
    auto& s=self(L);
    if(s.instructions_<=100||micros_now()>=s.deadline_||!s.transport_->callbacks_allowed())
        luaL_error(L,"Lua callback budget exceeded");
    s.instructions_-=100;
}
tw_handle Vm::widget(lua_State* L,int i){
    size_t n=0;auto* id=luaL_checklstring(L,i,&n);
    if(n>ui::max_id)return {};
    for(size_t j=0;j<doc_->nodes.size();++j)
        if(doc_->nodes[j].id.size()==n&&!std::memcmp(doc_->nodes[j].id.data(),id,n))return (*handles_)[j];
    return {};
}
int Vm::sdk_call(lua_State* L){
    auto& s=self(L);
    if(++s.calls_>32||micros_now()>=s.deadline_||!s.transport_->callbacks_allowed())
        return luaL_error(L,"SDK callback budget exceeded");
    auto& r=s.transport_->runtime;auto o=s.owner_;
    auto op=static_cast<Op>(lua_tointeger(L,lua_upvalueindex(1)));
    lua_Integer v=0,w=0;
    switch(op){
    case Text:{
        auto h=s.widget(L,1);size_t n=0;auto* p=luaL_checklstring(L,2,&n);tw_text t{};
        if(n>TW_TEXT_MAX)return status(L,TW_LIMIT);
        t.length=uint16_t(n);std::memcpy(t.bytes,p,n);
        return status(L,r.ui.set_text(o,h,t));
    }
    case Value:{auto h=s.widget(L,1);if(!int_range(L,2,INT32_MIN,INT32_MAX,v))return status(L,TW_INVALID);return status(L,r.ui.set_value(o,h,int32_t(v)));}
    case Show:return status(L,r.ui.show(o,s.widget(L,1)));
    case Back:return status(L,r.ui.back(o));
    case Exit:s.transport_->request_exit();return status(L,TW_OK);
    case Background:return status(L,r.background_detach(o));
    case Foreground:lua_pushboolean(L,r.foreground(o));return 1;
    case Battery:case Cpu:{
        tw_power_snapshot p{};auto rc=r.snapshots.power(o,s.now_,5000,p);
        auto val=op==Battery?int64_t(p.battery_percent):int64_t(p.cpu_mhz);
        if(rc==TW_OK&&(val<0||(op==Cpu&&!val)))rc=TW_UNAVAILABLE;
        return number(L,rc,val);
    }
    case Utc:{tw_time_snapshot p{};auto rc=r.snapshots.time(o,s.now_,5000,p);if(rc==TW_OK&&p.utc_seconds<0)rc=TW_UNAVAILABLE;return number(L,rc,p.utc_seconds);}
    case Gps:{
        tw_gps_snapshot p{};auto rc=r.snapshots.gps(o,s.now_,5000,p);if(rc==TW_OK&&!p.valid_fix)rc=TW_UNAVAILABLE;
        lua_pushinteger(L,rc);if(rc!=TW_OK)return 1;lua_pushinteger(L,p.latitude_e7);lua_pushinteger(L,p.longitude_e7);return 3;
    }
    case Acceleration:{
        tw_sensor_snapshot p{};auto rc=r.snapshots.sensors(o,s.now_,5000,p);if(rc==TW_OK&&!(p.valid_mask&1))rc=TW_UNAVAILABLE;
        lua_pushinteger(L,rc);if(rc!=TW_OK)return 1;for(auto a:p.acceleration_mg)lua_pushinteger(L,a);return 4;
    }
    case Timer:{
        if(!int_range(L,1,0,UINT32_MAX,v)||(!lua_isnoneornil(L,2)&&!int_range(L,2,0,UINT32_MAX,w)))return number(L,TW_INVALID,0);
        tw_handle h{};auto rc=r.start_timer(o,{uint32_t(v),uint32_t(w),lua_toboolean(L,3)?TW_TIMER_BACKGROUND:0u},s.now_,h);return number(L,rc,token(h));
    }
    case CancelTimer:return status(L,r.timers.cancel(o,handle(L,1)));
    case Subscribe:{
        size_t n=0;auto* p=luaL_checklstring(L,1,&n);tw_event_kind k=0;
        if(n==7&&!std::memcmp(p,"battery",7))k=TW_EVENT_BATTERY;
        if(n==4&&!std::memcmp(p,"time",4))k=TW_EVENT_TIME;
        if(n==3&&!std::memcmp(p,"gps",3))k=TW_EVENT_GPS;
        return status(L,r.subscribe(o,k,lua_toboolean(L,2)));
    }
    case Read:case Write:case Remove:{
        tw_request_spec req{};size_t n=0;auto* p=luaL_checklstring(L,1,&n);
        if(n>TW_PATH_MAX)return number(L,TW_INVALID,0);
        req.kind=op==Read?TW_STORAGE_READ:op==Write?TW_STORAGE_REPLACE:TW_STORAGE_REMOVE;
        req.target_length=uint16_t(n);std::memcpy(req.target,p,n);
        if(op==Read)req.read_limit=TW_PAYLOAD_MAX;
        if(op==Write){p=luaL_checklstring(L,2,&n);if(n>TW_PAYLOAD_MAX)return number(L,TW_LIMIT,0);req.body.length=uint16_t(n);std::memcpy(req.body.bytes,p,n);}
        req.flags=lua_toboolean(L,op==Write?3:2)?TW_REQUEST_BACKGROUND:0u;
        tw_handle h{};auto rc=r.submit_request(o,req,s.now_,h);return number(L,rc,token(h));
    }
    case CancelRequest:return status(L,r.requests.cancel(o,handle(L,1)));
    case Https:{
        tw_request_spec req{};size_t n=0;auto* method=luaL_checklstring(L,1,&n);
        constexpr const char* methods[]={"GET","POST","PUT","PATCH","DELETE"};
        for(unsigned i=0;i<5;++i)if(n==std::strlen(methods[i])&&!std::memcmp(method,methods[i],n))req.method=i+1;
        if(!req.method)return number(L,TW_INVALID,0);
        auto* p=luaL_checklstring(L,2,&n);
        if(n>TW_URL_MAX)return number(L,TW_LIMIT,0);
        req.kind=TW_NETWORK_HTTPS;req.target_length=uint16_t(n);std::memcpy(req.target,p,n);req.read_limit=TW_PAYLOAD_MAX;
        if(!lua_isnoneornil(L,3)){p=luaL_checklstring(L,3,&n);if(n>TW_PAYLOAD_MAX)return number(L,TW_LIMIT,0);req.body.length=uint16_t(n);std::memcpy(req.body.bytes,p,n);}
        req.flags=lua_toboolean(L,4)?TW_REQUEST_BACKGROUND:0u;
        tw_http_headers headers{};
        if(!lua_isnoneornil(L,5)){
            if(!lua_istable(L,5))return number(L,TW_INVALID,0);
            lua_pushnil(L);
            while(lua_next(L,5)){
                if(lua_type(L,-2)!=LUA_TSTRING)return number(L,TW_INVALID,0);
                size_t name_len=0,value_len=0;
                const char* name=lua_tolstring(L,-2,&name_len);const char* value=nullptr;
                uint8_t source=TW_HTTP_HEADER_LITERAL;
                if(lua_type(L,-1)==LUA_TSTRING)value=lua_tolstring(L,-1,&value_len);
                else if(lua_istable(L,-1)){
                    source=TW_HTTP_HEADER_VAULT;
                    lua_pushliteral(L,"vault");lua_rawget(L,-2);
                    if(lua_type(L,-1)!=LUA_TSTRING)return number(L,TW_INVALID,0);
                    value=lua_tolstring(L,-1,&value_len);
                }
                if(!value||strlen(name)!=name_len||strlen(value)!=value_len)return number(L,TW_INVALID,0);
                auto rc=tw_http_header_add(&headers,source,name,value);
                if(rc!=TW_OK)return number(L,rc,0);
                if(source==TW_HTTP_HEADER_VAULT)lua_pop(L,1);
                lua_pop(L,1);
            }
        }
        tw_handle h{};auto rc=r.submit_request(o,req,s.now_,h,headers);return number(L,rc,token(h));
    }
    case MemAlloc:{
        if(!int_range(L,1,1,UINT32_MAX,v))return number(L,TW_INVALID,0);
        tw_handle h{};auto rc=r.memory.allocate(o,uint32_t(v),h);return number(L,rc,token(h));
    }
    case MemRead:{
        if(!int_range(L,2,0,UINT32_MAX,v)||!int_range(L,3,0,TW_PAYLOAD_MAX,w))return status(L,TW_INVALID);
        tw_payload out{};auto rc=r.memory.read(o,handle(L,1),uint32_t(v),uint16_t(w),out);
        lua_pushinteger(L,rc);if(rc!=TW_OK)return 1;
        lua_pushlstring(L,reinterpret_cast<const char*>(out.bytes),out.length);return 2;
    }
    case MemWrite:{
        if(!int_range(L,2,0,UINT32_MAX,v))return status(L,TW_INVALID);
        size_t n=0;auto* bytes=luaL_checklstring(L,3,&n);if(n>TW_PAYLOAD_MAX)return status(L,TW_LIMIT);
        tw_payload in{};in.length=uint16_t(n);std::memcpy(in.bytes,bytes,n);
        return status(L,r.memory.write(o,handle(L,1),uint32_t(v),in));
    }
    case MemFree:return status(L,r.memory.free(o,handle(L,1)));
    case MapsOpen:case MapsShow:case MapsNavigate:{
        tw_map_launch m{};m.prefer_trails=1;
        auto point=[&](int i,int j,int32_t& lat,int32_t& lon){double a=luaL_checknumber(L,i),b=luaL_checknumber(L,j);if(!std::isfinite(a)||!std::isfinite(b)||a<-90||a>90||b<-180||b>180)return false;lat=int32_t(std::llround(a*1e7));lon=int32_t(std::llround(b*1e7));return true;};
        if(op!=MapsOpen&&!point(1,2,m.latitude_e7,m.longitude_e7))return status(L,TW_INVALID);
        m.action=op==MapsOpen?TW_MAP_OPEN:op==MapsShow?TW_MAP_SHOW_LOCATION:lua_toboolean(L,4)?TW_MAP_NAVIGATE_OFFLINE:TW_MAP_NAVIGATE;
        if(op==MapsNavigate&&!lua_isnoneornil(L,3)){const char* profile=luaL_checkstring(L,3);const char* names[]={"hiking","walking","cycling","driving"};unsigned i=0;while(i<4&&std::strcmp(names[i],profile))++i;if(i==4)return status(L,TW_INVALID);m.profile=i;}
        return status(L,r.ui.open_maps(o,m));
    }
    case MapsQuery:{
        tw_map_query q{};lua_Integer k=0;if(!int_range(L,1,0,4,k))return number(L,TW_INVALID,0);q.kind=k;
        if(k<=1){size_t n;auto* p=luaL_checklstring(L,2,&n);if(n>=sizeof(q.query)||std::memchr(p,0,n))return number(L,TW_INVALID,0);std::memcpy(q.query,p,n);}
        else if(k==2){if(!int_range(L,2,1,UINT32_MAX,v))return number(L,TW_INVALID,0);q.saved_id=v;}
        else if(k==4){double a=luaL_checknumber(L,2),b=luaL_checknumber(L,3);if(!std::isfinite(a)||!std::isfinite(b)||std::fabs(a)>90||std::fabs(b)>180||!int_range(L,4,0,22,v))return number(L,TW_INVALID,0);q.point={int32_t(std::llround(a*1e7)),int32_t(std::llround(b*1e7))};q.zoom=v;}
        uint32_t ticket=0;auto rc=r.maps_start(o,q,ticket);return number(L,rc,ticket);
    }
    case MapsPoll:{
        if(!int_range(L,1,1,UINT32_MAX,v))return status(L,TW_INVALID);tw_payload p{};auto rc=r.maps_poll(o,uint32_t(v),p);
        lua_pushinteger(L,rc);if(rc!=TW_OK)return 1;lua_pushlstring(L,reinterpret_cast<const char*>(p.bytes),p.length);return 2;
    }
    case MapsCancel:if(!int_range(L,1,1,UINT32_MAX,v))return status(L,TW_INVALID);return status(L,r.maps_cancel(o,uint32_t(v)));
    case MapsMeasure:{
        if(!r.foreground(o))return status(L,TW_DENIED);
        double v[4];for(int i=0;i<4;++i){v[i]=luaL_checknumber(L,i+1);if(!std::isfinite(v[i])||std::fabs(v[i])>(i%2?180:90))return status(L,TW_INVALID);}
        tw_map_point a{int32_t(std::llround(v[0]*1e7)),int32_t(std::llround(v[1]*1e7))},b{int32_t(std::llround(v[2]*1e7)),int32_t(std::llround(v[3]*1e7))};tw_map_measurement m{};
        auto rc=sdk::measure_maps(r.owners,o,a,b,m);lua_pushinteger(L,rc);if(rc!=TW_OK)return 1;lua_pushnumber(L,m.distance_m);lua_pushnumber(L,m.bearing_deg);return 3;
    }
    case Encrypt:case Decrypt:{
        size_t kn=0,n=0;auto* key=luaL_checklstring(L,1,&kn);auto* data=luaL_checklstring(L,2,&n);
        if(kn!=16||n>TW_PAYLOAD_MAX)return status(L,TW_INVALID);
        tw_payload input{},output{};input.length=uint16_t(n);memcpy(input.bytes,data,n);
        auto rc=sdk::crypto_payload(r.owners,o,op==Decrypt,reinterpret_cast<const uint8_t*>(key),input,output);
        encryption::clear(input.bytes,sizeof(input.bytes));
        lua_pushinteger(L,rc);if(rc!=TW_OK)return 1;
        lua_pushlstring(L,reinterpret_cast<const char*>(output.bytes),output.length);
        encryption::clear(output.bytes,sizeof(output.bytes));return 2;
    }
    case Diagnostics:{
        tw_diagnostics_snapshot d{};auto rc=r.snapshots.diagnostics(o,s.now_,5000,d);
        lua_pushinteger(L,rc);if(rc!=TW_OK)return 1;
        lua_pushinteger(L,d.internal_free);lua_pushinteger(L,d.psram_free);lua_pushinteger(L,d.ui_max_gap_ms);return 4;
    }
    }
    return status(L,TW_INVALID);
}
int Vm::init(lua_State* L){
    auto& s=self(L);
    luaL_requiref(L,"_G",luaopen_base,1);lua_pop(L,1);
    // No protected script calls (would catch the instruction-budget error),
    // dynamic code, metatables, loaders, IO, coroutines or GC control.
    const char* deny[]={"dofile","loadfile","load","pcall","xpcall","collectgarbage","print","warn","getmetatable","setmetatable","rawset","rawget"};
    for(auto* name:deny){lua_pushnil(L);lua_setglobal(L,name);}
    luaL_requiref(L,"math",luaopen_math,1);lua_pop(L,1);
    lua_createtable(L,0,sizeof(names)/sizeof(names[0]));
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);++i){
        lua_pushinteger(L,i);lua_pushcclosure(L,sdk_call,1);lua_setfield(L,-2,names[i]);
    }
    lua_pushinteger(L,TW_OK);lua_setfield(L,-2,"OK");
    lua_pushinteger(L,TW_INVALID);lua_setfield(L,-2,"INVALID");
    lua_pushinteger(L,TW_LIMIT);lua_setfield(L,-2,"LIMIT");
    lua_pushinteger(L,TW_DENIED);lua_setfield(L,-2,"DENIED");
    lua_pushinteger(L,TW_UNAVAILABLE);lua_setfield(L,-2,"UNAVAILABLE");
    lua_pushinteger(L,TW_BUSY);lua_setfield(L,-2,"BUSY");
    lua_setglobal(L,"watch");
    if(luaL_loadbufferx(L,s.source_.data(),s.source_.size(),"@addon","t")!=LUA_OK)return lua_error(L);
    if(micros_now()>=s.deadline_)return luaL_error(L,"Lua startup budget exceeded");
    lua_call(L,0,0);
    lua_getglobal(L,s.headless_?"on_background_start":"on_start");
    if(lua_isnil(L,-1)){lua_pop(L,1);return s.headless_?luaL_error(L,"on_background_start required"):0;}
    if(!lua_isfunction(L,-1))return luaL_error(L,"on_start must be a function");
    lua_call(L,0,0);return 0;
}
int Vm::invoke(lua_State* L){
    auto& s=self(L);const auto& e=*s.event_;
    // Consume completion even if the tool has no callback, so request slots cannot leak.
    tw_request_result result{};auto rc=e.status;
    if(e.kind==TW_EVENT_STORAGE||e.kind==TW_EVENT_NETWORK) {
        auto take=s.transport_->runtime.requests.take_result(s.owner_,e.subject,result);
        rc=take==TW_OK?result.status:take;
    }
    lua_getglobal(L,"on_event");
    if(lua_isnil(L,-1)){lua_pop(L,1);return 0;}
    if(!lua_isfunction(L,-1))return luaL_error(L,"on_event must be a function");
    lua_pushstring(L,kind(e.kind));
    const ui::Node* node=nullptr;
    if(e.kind==TW_EVENT_CLICK||e.kind==TW_EVENT_CHANGE||e.kind==TW_EVENT_SUBMIT){
        for(size_t i=0;i<s.doc_->nodes.size();++i)if(sdk::same((*s.handles_)[i],e.subject)){node=&s.doc_->nodes[i];break;}
    }
    if(node)lua_pushlstring(L,node->id.data(),node->id.size());else lua_pushnil(L);
    lua_pushinteger(L,e.value);
    if((e.kind==TW_EVENT_STORAGE||e.kind==TW_EVENT_NETWORK)&&rc==TW_OK)lua_pushlstring(L,reinterpret_cast<const char*>(result.body.bytes),result.body.length);
    else if(node&&node->spec.kind!=TW_WIDGET_PASSWORD)lua_pushlstring(L,e.text.bytes,e.text.length);
    else lua_pushnil(L);
    lua_pushinteger(L,token(e.subject));lua_pushinteger(L,rc);
    lua_call(L,6,0);return 0;
}
bool Vm::run(int(*fn)(lua_State*)){
    // A protected entry covers every allocating Lua API and every script callback.
    // Text-only compiler is separately bounded by max_source.
    instructions_=12000;calls_=0;deadline_=micros_now()+(fn==init?30000:4000);
    lua_sethook(L_,hook,LUA_MASKCOUNT,100);
    lua_pushcfunction(L_,fn);
    int rc=lua_pcall(L_,0,0,0);
    lua_sethook(L_,nullptr,0,0);
    if(rc==LUA_OK&&micros_now()<=deadline_)return true;
    // Avoid converting arbitrary error objects (may allocate after OOM).
    // Never display script-provided text, which might contain private data.
    const char* msg=rc==LUA_ERRMEM?"Lua memory limit":rc==LUA_ERRSYNTAX?"Lua syntax error":rc==LUA_OK?"Lua elapsed-time limit":"Lua script error or budget exceeded";
    std::snprintf(error_.data(),error_.size(),"%s",msg);
    lua_settop(L_,0);return false;
}
bool Vm::start(std::string_view source,size_t quota,sdk::Transport& t,tw_owner o,
               const ui::Document& doc,const std::array<tw_handle,ui::max_nodes>& handles,uint64_t now,bool headless){
    if(L_||source.empty()||source.size()>max_source||quota<32*1024||quota>512*1024)return false;
    transport_=&t;owner_=o;doc_=&doc;handles_=&handles;quota_=quota;now_=now;source_=source;headless_=headless;
    L_=lua_newstate(allocate,this);
    if(!L_){std::snprintf(error_.data(),error_.size(),"Lua memory limit");return false;}
    *static_cast<Vm**>(lua_getextraspace(L_))=this;
    bool ok=run(init);source_={};return ok;
}
bool Vm::event(const tw_event& e,uint64_t now){
    if(!L_)return false;
    now_=now;event_=&e;bool ok=run(invoke);event_=nullptr;return ok;
}
void Vm::close(){if(L_){lua_close(L_);L_=nullptr;}source_={};event_=nullptr;}
}
