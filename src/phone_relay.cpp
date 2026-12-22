#include "phone_relay.h"
#include "ble_smart_link_manager.h"
#include <Arduino.h>
#include <mutex>

namespace {std::mutex lock;phone_relay::Exchange exchange;}
uint32_t phone_relay_reserve(uint32_t gen,uint16_t limit){
    std::lock_guard<std::mutex> guard(lock);return exchange.reserve(gen,limit);
}
uint16_t phone_relay_limit(uint32_t t){
    std::lock_guard<std::mutex> guard(lock);return t&&exchange.token==t&&exchange.state!=phone_relay::State::Abort?exchange.limit:0;
}
bool phone_relay_submit(uint32_t t,phone_relay::Op op,const uint8_t* data,size_t n){
    std::lock_guard<std::mutex> guard(lock);return exchange.submit(t,op,data,n,millis());
}
int phone_relay_take(uint32_t t,uint8_t* out,size_t cap){
    std::lock_guard<std::mutex> guard(lock);return exchange.take(t,out,cap);
}
void phone_relay_release(uint32_t t){
    std::lock_guard<std::mutex> guard(lock);exchange.release(t);
}
void phone_relay_receive(const uint8_t* data,size_t n){
    std::lock_guard<std::mutex> guard(lock);exchange.receive(data,n);
}
bool phone_relay_busy(){std::lock_guard<std::mutex> guard(lock);return exchange.token!=0;}
void phone_relay_block(){std::lock_guard<std::mutex> guard(lock);if(exchange.token)exchange.state=phone_relay::State::Abort;}
void phone_relay_tick(uint32_t gen,bool permitted,uint32_t now){
    uint8_t frame[smart_link::max_frame_bytes];size_t n=0;uint16_t id=0;
    bool revoke=false;
    {
        std::lock_guard<std::mutex> guard(lock);
        if(exchange.generation!=gen)exchange.reset(gen,0);
        exchange.tick(now);
        if(exchange.token&&(!permitted||exchange.state==phone_relay::State::Abort)){
            // An uncertain remote socket is never reused; ACL teardown is cleanup.
            revoke=gen!=0;exchange.reset(gen,0);
        }else if(permitted){n=exchange.request(frame,sizeof(frame));id=exchange.id;}
    }
    if(revoke){smart_link_manager_yield();return;}
    if(n&&smart_link_manager_send(gen,frame,n)){
        std::lock_guard<std::mutex> guard(lock);exchange.sent(id);
    }
}
