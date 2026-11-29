#pragma once
#include "manager.h"
#include <atomic>
namespace twatch::addons {
// Worker-only discovery and download coordinator. Fetch must enforce TLS,
// redirect policy, time/size bounds and cancellation; it never receives keys.
class Fetch {
public:
    virtual ~Fetch()=default;
    virtual Result get(std::string_view url,size_t limit,Bytes&,const std::atomic<bool>& cancel)=0;
};
class Repository {
public:
    Repository(Manager& manager,Fetch& fetch):manager_(manager),fetch_(fetch){}
    Result refresh(std::string_view url,const std::atomic<bool>& cancel);
    Result install_direct(std::string_view url,bool quiescent,const std::atomic<bool>& cancel);
    Result install(const std::string& id,bool quiescent,const std::atomic<bool>& cancel);
private:
    Manager& manager_;
    Fetch& fetch_;
};
}
