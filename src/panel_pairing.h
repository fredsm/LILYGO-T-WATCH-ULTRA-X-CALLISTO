#pragma once
#include <stdint.h>
#include <stddef.h>

// Only the local watch UI issues a ticket. Serialize issue, revoke and
// consumption with the HTTPS task. No dependencies on LVGL or storage.
class PanelPairing {
    char code[64]{};
    uint32_t issued=0;
    bool valid=false;
public:
    void revoke(){
        if(!valid)return;
        valid=false;
        volatile char* p=code;
        for(size_t i=0;i<sizeof(code);++i)p[i]=0;
    }
    void issue(const char* hex,uint32_t now){
        for(size_t i=0;i<sizeof(code);++i)code[i]=hex[i];
        issued=now;valid=true;
    }
    uint32_t remaining(uint32_t now){
        const uint32_t age=now-issued;
        if(valid&&age>=60000u)revoke();
        return valid?60000u-age:0;
    }
    bool consume(const char* candidate,size_t length,uint32_t now){
        if(!remaining(now)||length!=sizeof(code))return false;
        uint8_t diff=0;
        for(size_t i=0;i<sizeof(code);++i)diff|=uint8_t(code[i]^candidate[i]);
        if(diff)return false;
        revoke();
        return true;
    }
};
