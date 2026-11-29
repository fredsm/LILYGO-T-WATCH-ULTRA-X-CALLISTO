#include "engine.h"
namespace twatch::addons::native {
namespace { constexpr uint64_t callback_target_ms=10; }
tw_status Engine::start(std::string_view package,std::string_view tool,tw_permissions requested,tw_permissions granted){
    if(active())return TW_BUSY;
    status_=TW_OK;started_=false;stopped_=false;max_ms_=0;
    if(!clock_){backend_.unload();return status_=TW_INVALID;}
    auto rc=api_.bind();
    if(rc!=TW_OK){backend_.unload();return status_=rc;}
    rc=transport_.runtime.owners.activate(package,tool,requested,granted,owner_);
    if(rc==TW_OK){
        rc=transport_.start(owner_,true);
        if(rc!=TW_OK){transport_.runtime.begin_stop(owner_);transport_.runtime.finish_stop(owner_,true);owner_={};}
    }
    if(rc!=TW_OK){api_.unbind();backend_.unload();status_=rc;}
    return rc;
}
void Engine::fail(tw_status rc){if(status_==TW_OK)status_=rc;transport_.request_exit();}
tw_status Engine::callback(uint32_t op,const tw_event* event){
    tw_native_frame frame{};
    frame.magic=TW_NATIVE_MAGIC;frame.byte_size=sizeof(frame);frame.operation=op;frame.owner=owner_;frame.result=TW_NATIVE_UNSET;
    if(op!=TW_NATIVE_STOP){
        auto rc=api_.enter(owner_);if(rc!=TW_OK)return rc;
        frame.api=api_.table();
        if(event)frame.event=*event;
    }
    auto start=clock_();
    auto rc=backend_.call(frame); // cannot preempt trusted machine code.
    auto end=clock_();api_.leave();
    if(end>=start&&end-start>max_ms_)max_ms_=end-start;
    if(end>=start&&end-start>callback_target_ms)return TW_LIMIT;
    if(rc!=TW_OK)return rc;
    if(frame.result>TW_OK||frame.result<TW_NOT_FOUND)return TW_INVALID;
    return frame.result;
}
void Engine::tick(uint64_t now){
    if(!active())return;
    transport_.dispatch(now);
    auto rc=transport_.runtime.owners.authorize(owner_,0);
    if(rc==TW_CANCELLED){
        // All normal SDK calls now deny. STOP only runs after prior callback
        // returned; native code cannot be force-killed or unloaded live.
        if(!stopped_){stopped_=true;if(started_){auto stop=callback(TW_NATIVE_STOP);if(stop!=TW_OK&&status_==TW_OK)status_=stop;}}
        if(transport_.retire(owner_,true)==TW_OK){api_.unbind();backend_.unload();owner_={};}
        return;
    }
    if(rc!=TW_OK){fail(rc);return;}
    if(!transport_.callbacks_allowed())return;
    const bool fg=transport_.runtime.foreground(owner_);
    if(!fg&&(!started_||transport_.runtime.owners.authorize(owner_,TW_PERM_BACKGROUND)!=TW_OK))return;
    if(!started_){started_=true;rc=callback(TW_NATIVE_START);if(rc!=TW_OK)fail(rc);return;}
    if(fg&&transport_.runtime.ui.pending()>=sdk::Ui::queue_capacity-1)return;
    tw_event event{};if(transport_.runtime.take_event(owner_,event)!=TW_OK)return;
    rc=callback(TW_NATIVE_EVENT,&event);if(rc!=TW_OK)fail(rc);
}
}
