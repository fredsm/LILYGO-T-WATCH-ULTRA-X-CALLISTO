#include "map_route_job.h"
#include "diagnostic_log.h"
#include <Arduino.h>
#include "map_native_route.h"
#include "map_route_store.h"
#include "map_delegated_route.h"
#include "storage_manager.h"
#include "vault_manager.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
namespace maps {
namespace {
enum class JobKind {None,Native,Delegated,Store};
JobKind kind=JobKind::None;
std::atomic<bool> cancelled{false},done{false};
uint32_t generation=0,epoch=0;
CalculatedRoute* result=nullptr;
NamedRouteList* list_result=nullptr;
RoutingStatus status=RoutingStatus::Idle;
struct NativeJob {RoutingRequest request;char path[192];};
RoutingRequest* fallback_request=nullptr;
void clear_fallback(){if(fallback_request){encryption::clear(fallback_request,sizeof(*fallback_request));std::free(fallback_request);fallback_request=nullptr;}}RouteStoreAction store_action=RouteStoreAction::Load;
bool stop(void*){return cancelled.load()||generation!=storage_stats().media_generation||epoch!=vault::session_epoch();}
bool run(const char*,const void* payload,size_t n){
    if(n!=sizeof(NativeJob)||stop(nullptr)){status=RoutingStatus::Cancelled;return false;}
    StorageAccess access;if(!access){status=RoutingStatus::Unavailable;return true;}
    auto& job=*static_cast<const NativeJob*>(payload);
    const uint32_t started=millis();
    status=job.path[0]?calculate_native_route_file(job.path,job.request,*result,stop,nullptr):calculate_discovered_route(job.request,*result,stop,nullptr);
    switch(status){
        case RoutingStatus::Ready: CALLISTO_LOG(ToolId::Map,Debug,MapRouteReady,millis()-started);break;
        case RoutingStatus::Limit: CALLISTO_LOG(ToolId::Map,Warning,MapRouteLimit,millis()-started);break;
        case RoutingStatus::Invalid: CALLISTO_LOG(ToolId::Map,Warning,MapRouteInvalid,millis()-started);break;
        case RoutingStatus::NoRoute:
        case RoutingStatus::Unavailable: CALLISTO_LOG(ToolId::Map,Info,MapRouteMissing,millis()-started);break;
        default:break;
    }
    return true;
}
struct NamedJob {char name[named_route_name_max+1]{},new_name[named_route_name_max+1]{};bool replace=false;};
bool store_run(const char*,const void*,size_t){
    if(stop(nullptr)){status=RoutingStatus::Cancelled;return false;}
    StorageAccess access;if(!access){status=RoutingStatus::Unavailable;return true;}
    if(store_action==RouteStoreAction::Load)status=load_last_route(*result);
    else if(store_action==RouteStoreAction::Save)status=save_last_route(*result)?RoutingStatus::Ready:RoutingStatus::Transport;
    else status=delete_last_route()?RoutingStatus::Ready:RoutingStatus::Transport;
    return true;
}
bool named_run(const char*,const void* data,size_t n){
    if(n!=sizeof(NamedJob)||stop(nullptr)){status=RoutingStatus::Cancelled;return false;}
    StorageAccess access;if(!access){status=RoutingStatus::Unavailable;return true;}
    const auto& j=*static_cast<const NamedJob*>(data);
    switch(store_action){
        case RouteStoreAction::Save:status=save_named_route(j.name,*result,j.replace);break;
        case RouteStoreAction::Load:status=load_named_route(j.name,*result);break;
        case RouteStoreAction::Delete:status=delete_named_route(j.name);break;
        case RouteStoreAction::List:status=list_named_routes(*list_result,stop,nullptr);break;
        case RouteStoreAction::Rename:status=rename_named_route(j.name,j.new_name);break;
    }
    return true;
}
void complete(bool ok){if(!ok)status=RoutingStatus::Cancelled;done.store(true,std::memory_order_release);}
}
bool route_job_pending(){return kind!=JobKind::None;}
static bool start_native(const char* path,const RoutingRequest& q){
    if(route_job_pending()||(path[0]&&!valid_routing_graph_path(path))||!valid_routing_request(q))return false;
    auto stats=storage_stats();if(!stats.accepting)return false;
    result=allocate_calculated_route();if(!result)return false;
    auto* p=storage_allocate(sizeof(NativeJob)<1024?1024:sizeof(NativeJob));
    if(!p){std::free(result);result=nullptr;return false;}
    auto* job=new(p) NativeJob{};job->request=q;std::strcpy(job->path,path);
    generation=stats.media_generation;epoch=vault::session_epoch();cancelled.store(false);done.store(false);status=RoutingStatus::Working;kind=JobKind::Native;
    if(!storage_submit_owned_completion(path[0]?path:routing_graph_root,job,sizeof(NativeJob),run,generation,complete)){kind=JobKind::None;std::free(result);result=nullptr;return false;}
    return true;
}
bool route_job_start_native(const char* path,const RoutingRequest& q){
    if(!path||!path[0]||route_job_pending())return false;
    clear_fallback();return start_native(path,q);
}
bool route_job_start_auto(const RoutingRequest& q,bool allow_delegated){
    if(route_job_pending()||!valid_routing_request(q))return false;
    clear_fallback();
    if(allow_delegated){
        auto* p=storage_allocate(sizeof(RoutingRequest)<1024?1024:sizeof(RoutingRequest));
        if(!p)return false;
        fallback_request=new(p) RoutingRequest(q);
    }
    if(start_native("",q))return true;
    clear_fallback();
    // No SD admission: explicitly authorized Auto may use configured provider.
    return allow_delegated&&route_job_start_delegated(q);
}
bool route_job_start_store(RouteStoreAction action,const CalculatedRoute* route){
    if(route_job_pending()||unsigned(action)>unsigned(RouteStoreAction::Delete)||(action==RouteStoreAction::Save&&!route))return false;
    auto stats=storage_stats();if(!stats.accepting)return false;
    result=action==RouteStoreAction::Delete?nullptr:allocate_calculated_route();
    if(action!=RouteStoreAction::Delete&&!result)return false;
    if(action==RouteStoreAction::Save)*result=*route;
    auto* payload=storage_allocate(1024);if(!payload){std::free(result);result=nullptr;return false;}
    generation=stats.media_generation;epoch=vault::session_epoch();cancelled.store(false);done.store(false);
    store_action=action;clear_fallback();kind=JobKind::Store;status=RoutingStatus::Working;
    if(!storage_submit_owned_completion(saved_route_path,payload,1,store_run,generation,complete)){kind=JobKind::None;std::free(result);result=nullptr;return false;}
    return true;
}
bool route_job_start_named(RouteStoreAction action,const char* name,const CalculatedRoute* route,const char* new_name,bool replace){
    if(route_job_pending()||unsigned(action)>unsigned(RouteStoreAction::Rename))return false;
    if(action!=RouteStoreAction::List&&!valid_named_route(name))return false;
    if(action==RouteStoreAction::Save&&!route)return false;
    if(action==RouteStoreAction::Rename&&(!valid_named_route(new_name)||!std::strcmp(name,new_name)))return false;
    if(replace&&action!=RouteStoreAction::Save)return false;
    auto stats=storage_stats();if(!stats.accepting)return false;
    auto* mem=storage_allocate(1024);if(!mem)return false;
    auto* j=new(mem) NamedJob{};
    if(action!=RouteStoreAction::List)std::strcpy(j->name,name);
    if(action==RouteStoreAction::Rename)std::strcpy(j->new_name,new_name);
    j->replace=replace;
    if(action==RouteStoreAction::Save||action==RouteStoreAction::Load){
        result=allocate_calculated_route();if(!result){std::free(j);return false;}
        if(action==RouteStoreAction::Save)*result=*route;
    }else if(action==RouteStoreAction::List){
        auto* p=storage_allocate(sizeof(NamedRouteList));
        if(!p){std::free(j);return false;}list_result=new(p) NamedRouteList{};
    }
    generation=stats.media_generation;epoch=vault::session_epoch();cancelled.store(false);done.store(false);
    store_action=action;clear_fallback();kind=JobKind::Store;status=RoutingStatus::Working;
    if(!storage_submit_owned_completion("/maps/routes",j,sizeof(*j),named_run,generation,complete)){
        kind=JobKind::None;std::free(result);result=nullptr;std::free(list_result);list_result=nullptr;return false;
    }
    return true;
}
bool route_job_start_delegated(const RoutingRequest& q){
    if(route_job_pending())return false;
    DelegatedRouteConfig c;if(!load_delegated_route_config(c)||!delegated_route_start(c,q))return false;
    cancelled.store(false);epoch=vault::session_epoch();kind=JobKind::Delegated;return true;
}
void route_job_cancel(){clear_fallback();if(!route_job_pending())return;cancelled.store(true);if(kind==JobKind::Delegated)delegated_route_cancel();}
bool route_job_poll(RoutingStatus& s,CalculatedRoute*& out){
    NamedRouteList* list=nullptr;bool ready=route_job_poll(s,out,list);
    std::free(list);return ready;
}
bool route_job_poll(RoutingStatus& s,CalculatedRoute*& out,NamedRouteList*& list){
    out=nullptr;list=nullptr;
    if(kind==JobKind::None)return false;
    if(kind==JobKind::Delegated){
        if(cancelled.load()||epoch!=vault::session_epoch())delegated_route_cancel();
        if(!delegated_route_poll(s,out))return false;
        kind=JobKind::None;return true;
    }
    if(!done.load(std::memory_order_acquire))return false;
    s=stop(nullptr)?RoutingStatus::Cancelled:status;
    const bool fallback=kind==JobKind::Native&&fallback_request&&(s==RoutingStatus::NoRoute||s==RoutingStatus::Unavailable||s==RoutingStatus::Limit);
    if(s==RoutingStatus::Ready&&(kind==JobKind::Native||(kind==JobKind::Store&&store_action==RouteStoreAction::Load)))out=result;else std::free(result);
    if(s==RoutingStatus::Ready&&kind==JobKind::Store&&store_action==RouteStoreAction::List)list=list_result;
    else std::free(list_result);
    list_result=nullptr;result=nullptr;kind=JobKind::None;
    bool started=fallback&&route_job_start_delegated(*fallback_request);
    clear_fallback();
    return !started;
}
}
