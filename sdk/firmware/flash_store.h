#pragma once
#include "manager.h"
#include "internal_flash_gate.h"
namespace twatch::addons {
// Hold the existing flash admission gate across the entire transaction.
// Create/destroy in a storage worker, not in the UI callback.
class FlashStore final : public Store {
public:
    FlashStore();
    Result status() const {return status_;}
    Result read(const std::string&,size_t,Bytes&) override;
    Result write(const std::string&,const Bytes&) override;
    Result erase(const std::string&) override;
    Result list(std::vector<ObjectInfo>&) override;
    size_t free_bytes() override;
private:
    InternalFlashLease lease_;
    Result status_=Result::Unavailable;
};
}
