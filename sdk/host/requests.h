#pragma once
#include "events.h"
#include <twatch/services.h>
#include <array>
#include <functional>
#include <string_view>

namespace twatch::sdk {
struct Authority { char host[254]{}; uint16_t port=443; };
bool private_path(std::string_view);
bool https_authority(std::string_view, Authority&);
bool https_origin(std::string_view, Authority&);
struct HttpHeader {uint8_t source=0;const char* name=nullptr;const char* value=nullptr;};
bool valid_http_header_value(std::string_view);
bool http_headers_parse(const tw_http_headers&,std::array<HttpHeader,TW_HTTP_HEADER_COUNT>&,size_t&);
// Host-provided, synchronous bounded policy. Default is deny; adapter
// must apply policy again before connect or redirect (v1: no redirects).
using NetworkPolicy = std::function<bool(const tw_identity&, const Authority&)>;
struct RequestJob { tw_identity identity{}; tw_handle handle{}; tw_request_spec spec{}; tw_http_headers headers{}; };

class Requests {
public:
    static constexpr unsigned capacity=4;
    Requests(const OwnerRegistry& owners, Resources& resources, Events& events,
             NetworkPolicy policy=nullptr)
        : owners_(owners), resources_(resources), events_(events), policy_(policy) {}
    tw_status submit(tw_owner, const tw_request_spec&, tw_handle&,const tw_http_headers& headers={});
    tw_status next(bool foreground_available, tw_owner foreground, uint64_t now, RequestJob&);
    // Completion is an ACK by the native worker, including after cancellation.
    // Buffers are values; no borrowed worker pointer survives the dispatch.
    tw_status complete(tw_owner, tw_handle, const tw_request_result&, uint64_t);
    tw_status cancel(tw_owner, tw_handle);
    bool cancelled(tw_owner, tw_handle) const;
    tw_status take_result(tw_owner, tw_handle, tw_request_result&);
    void notify();
    void stop(tw_owner);
    void stop_foreground(tw_owner);
    bool quiescent(tw_owner) const;
    bool has_background(tw_owner) const;
private:
    enum class State : uint8_t { Free, Queued, InFlight, Cancelling, Ready };
    struct Entry {
        State state=State::Free;
        tw_owner owner{};
        tw_handle handle{};
        uint64_t sequence=0, completion_ms=0;
        tw_request_spec spec{};
        tw_http_headers headers{};
        tw_request_result result{};
        bool notified=false;
    };
    const OwnerRegistry& owners_;
    Resources& resources_;
    Events& events_;
    NetworkPolicy policy_;
    std::array<Entry, capacity> entries_{};
    uint64_t seq_=0;
    Entry* find(tw_owner, tw_handle);
    const Entry* find(tw_owner, tw_handle) const;
    void drop(Entry&);
};
} // namespace twatch::sdk
