#pragma once
#include "transport.h"
namespace twatch::sdk {
// Worker-only. Default HTTPS policy denies all endpoints. No automatic mount
// formatting, connection provisioning, credential access or SD access.
class FirmwareIo final : public IoBackend {
public:
    explicit FirmwareIo(NetworkPolicy policy=nullptr):policy_(policy){}
    tw_request_result execute(const RequestJob&,const std::atomic<bool>&) override;
    static constexpr unsigned store_bytes=32768, store_records=64;
private:
    NetworkPolicy policy_;
    tw_request_result storage(const RequestJob&,const std::atomic<bool>&);
    tw_request_result https(const RequestJob&,const std::atomic<bool>&);
};
}
