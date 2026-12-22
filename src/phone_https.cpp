#ifndef TWATCH_SIMULATOR
#include "phone_https.h"
#include "phone_http_response.h"
#include "phone_relay.h"
#include "network_access.h"
#include "memory_manager.h"
#include "radio_manager.h"
#include "tls_policy.h"
#include <Arduino.h>
#include <esp_timer.h>
#include <esp_system.h>
#include <mbedtls/ssl.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstdio>
#include <cstring>

namespace {
struct Relay {
    uint32_t token;int64_t deadline;uint16_t limit;bool opened=false;
    bool allowed()const{return network_access_enabled()&&radio_mode_allows(RadioKind::Bluetooth)&&
        !radio_manager_stats().suspended&&phone_relay_limit(token)&&esp_timer_get_time()<deadline;}
    int rpc(phone_relay::Op op,const uint8_t* data,size_t n,uint8_t* reply,size_t cap){
        if(!allowed()||!phone_relay_submit(token,op,data,n))return -1;
        while(allowed()){
            int result=phone_relay_take(token,reply,cap);
            if(result)return result;
            vTaskDelay(1);
        }
        return -1;
    }
    ~Relay(){
        if(opened){uint8_t reply[1];rpc(phone_relay::Op::Close,nullptr,0,reply,sizeof(reply));}
        phone_relay_release(token);
    }
};
int send_bytes(void* context,const unsigned char* data,size_t n){
    auto& r=*static_cast<Relay*>(context);
    if(n>r.limit-phone_gateway::header_bytes)n=r.limit-phone_gateway::header_bytes;
    uint8_t reply[1];
    return r.rpc(phone_relay::Op::Write,data,n,reply,sizeof(reply))==1&&reply[0]==0?int(n):MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}
int receive_bytes(void* context,unsigned char* data,size_t n){
    auto& r=*static_cast<Relay*>(context);
    if(n>r.limit-phone_gateway::header_bytes-1)n=r.limit-phone_gateway::header_bytes-1;
    if(!n)return 0;
    uint8_t req[2],reply[smart_link::max_frame_bytes];smart_link::put16(req,uint16_t(n));
    while(r.allowed()){
        int count=r.rpc(phone_relay::Op::Read,req,sizeof(req),reply,sizeof(reply));
        if(count<=0)return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        if(reply[0]==phone_relay::eof)return 0;
        if(reply[0]!=0||size_t(count-1)>n)return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        if(count>1){std::memcpy(data,reply+1,size_t(count-1));return count-1;}
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}
int rng(void*,unsigned char* out,size_t n){esp_fill_random(out,n);return 0;}
struct Tls {
    mbedtls_ssl_context ssl;mbedtls_ssl_config config;
    Tls(){mbedtls_ssl_init(&ssl);mbedtls_ssl_config_init(&config);}
    ~Tls(){mbedtls_ssl_free(&ssl);mbedtls_ssl_config_free(&config);}
};
}
PhoneHttpsResult phone_https_get(uint32_t token,const char* host,const char* path,char* body,size_t cap,int& status){
    using R=PhoneHttpsResult;
    Relay relay{token,esp_timer_get_time()+90000000,phone_relay_limit(token)};
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    if(!relay.allowed()||relay.limit<phone_relay::min_frame||!phone_relay::public_host(host)||
       !path||path[0]!='/'||std::strchr(path,'\r')||std::strchr(path,'\n'))return R::Transport;
    // The pinned ESP-IDF TLS implementation allocates record buffers in
    // internal RAM; avoid starting a handshake when BLE has left too little.
    constexpr size_t record_reserve=17*1024;
    if(tw_memory::largest_internal()<record_reserve||
       heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)<40*1024)return R::Transport;
    Tls tls;
    if(mbedtls_ssl_config_defaults(&tls.config,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)||
       esp_crt_bundle_attach(&tls.config)!=ESP_OK)return R::Trust;
    mbedtls_ssl_conf_authmode(&tls.config,MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_rng(&tls.config,rng,nullptr);
    if(mbedtls_ssl_setup(&tls.ssl,&tls.config)||mbedtls_ssl_set_hostname(&tls.ssl,host))return R::Trust;
    uint8_t reply[1];
    if(relay.rpc(phone_relay::Op::Open,reinterpret_cast<const uint8_t*>(host),std::strlen(host),reply,sizeof(reply))!=1||reply[0])return R::Transport;
    relay.opened=true;
    mbedtls_ssl_set_bio(&tls.ssl,&relay,send_bytes,receive_bytes,nullptr);
    if(mbedtls_ssl_handshake(&tls.ssl)||mbedtls_ssl_get_verify_result(&tls.ssl)!=0)return R::Trust;
    char request[640];
    int size=snprintf(request,sizeof(request),"GET %s HTTP/1.0\r\nHost: %s\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",path,host);
    if(size<=0||size>=int(sizeof(request)))return R::Invalid;
    for(int pos=0;pos<size;){
        int n=mbedtls_ssl_write(&tls.ssl,reinterpret_cast<const unsigned char*>(request+pos),size-pos);
        if(n<=0)return R::Transport;pos+=n;
    }
    uint8_t buffer[512];int pos=0,end=0;
    auto read=[&]()->int{
        if(!relay.allowed())return -1;
        if(pos==end){
            int n=mbedtls_ssl_read(&tls.ssl,buffer,sizeof(buffer));
            if(n==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)return -2;
            if(n<=0)return -1;
            pos=0;end=n;
        }
        return buffer[pos++];
    };
    auto result=phone_http_response(read,body,cap,status);
    if(!relay.allowed())return R::Transport;
    return result;
#else
    (void)host;(void)path;(void)body;(void)cap;(void)status;return R::Trust;
#endif
}
#endif
