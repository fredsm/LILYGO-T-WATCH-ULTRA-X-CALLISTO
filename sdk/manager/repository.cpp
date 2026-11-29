#include "repository.h"
namespace twatch::addons {
Result Repository::refresh(std::string_view url,const std::atomic<bool>& cancel){
    if(!manager_.ready())return Result::Unavailable;
    if(!https_url(url))return Result::Invalid;
    if(cancel.load())return Result::Cancelled;
    Bytes data;auto rc=fetch_.get(url,max_catalog,data,cancel);
    if(rc!=Result::Ok)return rc;
    if(cancel.load())return Result::Cancelled;
    if(data.size()>max_catalog)return Result::Limit;
    return manager_.refresh(data);
}
Result Repository::install_direct(std::string_view url,bool quiescent,const std::atomic<bool>& cancel){
    if(!manager_.ready())return Result::Unavailable;
    if(!quiescent)return Result::Busy;
    if(!https_url(url))return Result::Invalid;
    if(cancel.load())return Result::Cancelled;
    Bytes data;auto rc=fetch_.get(url,max_archive,data,cancel);
    if(rc!=Result::Ok)return rc;
    if(cancel.load())return Result::Cancelled;
    if(data.size()>max_archive)return Result::Limit;
    return manager_.install_direct(data,true);
}
Result Repository::install(const std::string& id,bool quiescent,const std::atomic<bool>& cancel){
    if(!manager_.ready())return Result::Unavailable;
    if(!quiescent)return Result::Busy;
    auto* remote=manager_.remote(id);if(!remote)return Result::NotFound;
    switch(manager_.availability(*remote)){
        case Availability::Current:return Result::Ok;
        case Availability::Conflict:return Result::Conflict;
        case Availability::Older:return Result::Rollback;
        case Availability::Incompatible:return Result::Incompatible;
        case Availability::Unlisted:return Result::NotFound;
        default:break;
    }
    if(cancel.load())return Result::Cancelled;
    Bytes data;auto rc=fetch_.get(remote->url,remote->bytes,data,cancel);
    if(rc!=Result::Ok)return rc;
    if(cancel.load())return Result::Cancelled;
    if(data.size()!=remote->bytes)return Result::Invalid;
    return manager_.install(id,data,true);
}
}
