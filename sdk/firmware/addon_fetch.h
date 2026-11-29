#pragma once
#include "repository.h"
namespace twatch::addons {
bool repository_redirect(std::string_view from,std::string_view to);
class FirmwareFetch final : public Fetch {
public:
    Result get(std::string_view url,size_t limit,Bytes&,const std::atomic<bool>& cancel) override;
#ifdef TWATCH_SIMULATOR
    // Test-only fixtures; no live network.
    void fixture(std::string url,Bytes data){url_=std::move(url);data_=std::move(data);}
private:
    std::string url_;Bytes data_;
#endif
};
}
