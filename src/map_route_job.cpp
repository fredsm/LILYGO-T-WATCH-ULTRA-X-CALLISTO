#include "map_route_job.h"
#include "map_native_route.h"
#include "map_delegated_route.h"
#include "storage_manager.h"
#include "vault_manager.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
namespace maps {
namespace {
enum class JobKind {None,Native,Delegated};
JobKind kind=JobKind::None;
std::atomic<bool> cancelled{false},done{false};
uint32_t generation=0,epoch=0;
CalculatedRoute* result=nullptr;
RoutingStatus status=RoutingStatus::Idle;
struct NativeJob {RoutingRequest request;char path[192];};
bool stop(void*){return cancelled.load()||generation!=storage_stats().media_generation||epoch!=vault::session_epoch();}
bool run(const char*,const void* payload,size_t n){
    if(n!=sizeof(NativeJob)||stop(nullptr)){status=RoutingStatus::Cancelled;return false;}
    StorageAccess access;if(!access){status=RoutingStatus::Unavailable;return true;}
    auto& job=*static_cast<const NativeJob*>(payload);
    status=calculate_native_route_file(job.path,job.request,*result,stop,nullptr);return true;
}
void complete(bool ok){if(!ok)status=RoutingStatus::Cancelled;done.store(true,std::memory_order_release);}
}
bool route_job_pending(){return kind!=JobKind::None;}
bool route_job_start_native(const char* path,const RoutingRequest& q){
    if(route_job_pending()||!valid_routing_graph_path(path)||!valid_routing_request(q))return false;
    auto stats=storage_stats();if(!stats.accepting)return false;
    result=allocate_calculated_route();if(!result)return false;
    auto* p=storage_allocate(sizeof(NativeJob)<1024?1024:sizeof(NativeJob));
    if(!p){std::free(result);result=nullptr;return false;}
    auto* job=new(p) NativeJob{};job->request=q;std::strcpy(job->path,path);
    generation=stats.media_generation;epoch=vault::session_epoch();cancelled.store(false);done.store(false);status=RoutingStatus::Working;kind=JobKind::Native;
    if(!storage_submit_owned_completion(path,job,sizeof(NativeJob),run,generation,complete)){kind=JobKind::None;std::free(result);result=nullptr;return false;}
    return true;
}
bool route_job_start_delegated(const RoutingRequest& q){
    if(route_job_pending())return false;
    DelegatedRouteConfig c;if(!load_delegated_route_config(c)||!delegated_route_start(c,q))return false;
    cancelled.store(false);epoch=vault::session_epoch();kind=JobKind::Delegated;return true;
}
void route_job_cancel(){if(!route_job_pending())return;cancelled.store(true);if(kind==JobKind::Delegated)delegated_route_cancel();}
bool route_job_poll(RoutingStatus& s,CalculatedRoute*& out){
    out=nullptr;
    if(kind==JobKind::None)return false;
    if(kind==JobKind::Delegated){
        if(cancelled.load()||epoch!=vault::session_epoch())delegated_route_cancel();
        if(!delegated_route_poll(s,out))return false;
        kind=JobKind::None;return true;
    }
    if(!done.load(std::memory_order_acquire))return false;
    s=stop(nullptr)?RoutingStatus::Cancelled:status;
    if(s==RoutingStatus::Ready)out=result;else std::free(result);
    result=nullptr;kind=JobKind::None;return true;
}
}
