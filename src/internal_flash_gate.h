#pragma once
#include <atomic>
// Shared nonblocking admission for FFat mount/read/write/format transactions.
// No UI caller waits for a worker. SD and NVS are separate ownership domains.
class InternalFlashLease {
    static std::atomic_flag& gate(){static std::atomic_flag flag=ATOMIC_FLAG_INIT;return flag;}
    bool acquired_=!gate().test_and_set(std::memory_order_acquire);
public:
    InternalFlashLease()=default;
    ~InternalFlashLease(){if(acquired_)gate().clear(std::memory_order_release);}
    InternalFlashLease(const InternalFlashLease&)=delete;
    InternalFlashLease& operator=(const InternalFlashLease&)=delete;
    explicit operator bool()const{return acquired_;}
};
