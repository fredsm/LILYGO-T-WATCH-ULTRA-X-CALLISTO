#pragma once
#include "memory_manager.h"
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <type_traits>

// Task-to-task only, not ISR. Native FreeRTOS queue synchronization, an
// internal control block, PSRAM payload storage, and a reference gate so
// close cannot delete a queue while a callback is inside send/receive.
// Only the UI/lifecycle owner opens or closes; producers never allocate.
template<class T> class ToolQueue {
    static_assert(std::is_trivially_copyable<T>::value,"mailbox payload must be copyable");
public:
    bool open(size_t capacity,MemoryOwner owner){
        if(bool(*this))return true;
        if(!capacity||capacity>SIZE_MAX/sizeof(T))return false;
        const size_t bytes=capacity*sizeof(T);
        auto* p=static_cast<uint8_t*>(tw_memory::allocate(owner,bytes));
        if(!p)return false;
        queue_=xQueueCreateStatic(capacity,sizeof(T),p,&control_);
        if(!queue_){tw_memory::release(owner,p,bytes);return false;}
        data_=p;bytes_=bytes;owner_=owner;
        state_.store(Open,std::memory_order_release);
        return true;
    }
    void close(){
        const auto previous=state_.fetch_and(~Open,std::memory_order_acq_rel);
        if(!(previous&Open))return;
        while(state_.load(std::memory_order_acquire))vTaskDelay(1);
        vQueueDelete(queue_);queue_=nullptr;
        tw_memory::release(owner_,data_,bytes_);data_=nullptr;bytes_=0;
    }
    bool send(const T& value){
        if(!acquire())return false;
        bool ok=xQueueSend(queue_,&value,0)==pdTRUE;release();return ok;
    }
    bool receive(T& value){
        if(!acquire())return false;
        bool ok=xQueueReceive(queue_,&value,0)==pdTRUE;release();return ok;
    }
    void reset(){if(acquire()){xQueueReset(queue_);release();}}
    explicit operator bool()const{return state_.load(std::memory_order_acquire)&Open;}
private:
    static constexpr uint32_t Open=uint32_t(1)<<31;
    bool acquire(){
        auto s=state_.load(std::memory_order_acquire);
        while(s&Open)if(state_.compare_exchange_weak(s,s+1,std::memory_order_acq_rel))return true;
        return false;
    }
    void release(){state_.fetch_sub(1,std::memory_order_release);}
    std::atomic<uint32_t> state_{0};
    StaticQueue_t control_{};
    QueueHandle_t queue_=nullptr;uint8_t* data_=nullptr;size_t bytes_=0;
    MemoryOwner owner_=MemoryOwner::Other;
};
