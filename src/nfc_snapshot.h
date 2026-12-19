#pragma once
#include "nfc_manager.h"
#include <cstring>
#include <cstddef>

namespace nfc_snapshot {
constexpr size_t Header=22,MaxBytes=Header+1008+4;
inline bool valid(const NfcReadResult& r){
    if(r.status!=NfcReadStatus::Ok||!r.uid_length||r.uid_length>10||!r.memory_unit||
       r.memory_length==0||r.memory_length>sizeof(r.memory)||r.memory_length%r.memory_unit)return false;
    if(r.technology==NfcTechnology::A)return r.memory_first==4&&r.memory_unit==4&&r.memory_length>=16&&r.memory_length%8==0;
    if(r.technology==NfcTechnology::V)return r.uid_length==8&&r.memory_first==0&&r.memory_unit<=32&&r.memory_length/r.memory_unit<=256;
    return false;
}
inline bool comparable(const NfcReadResult& a,const NfcReadResult& b){
    return valid(a)&&valid(b)&&a.technology==b.technology&&a.memory_unit==b.memory_unit&&a.memory_first==b.memory_first&&
        a.memory_length==b.memory_length&&a.uid_length==b.uid_length&&!memcmp(a.uid,b.uid,a.uid_length);
}
// Non-cryptographic corruption detection; authentication is supplied by Vault.
inline uint32_t checksum(const uint8_t* p,size_t n){uint32_t v=2166136261u;while(n--)v=(v^*p++)*16777619u;return v;}
inline size_t encode(const NfcReadResult& r,uint8_t* p,size_t cap){
    if(!valid(r)||!p||cap<Header+r.memory_length+4)return 0;
    memset(p,0,Header);memcpy(p,"CNS1",4);p[4]=uint8_t(r.technology);p[5]=r.uid_length;p[6]=r.memory_unit;p[7]=r.memory_first;
    p[8]=uint8_t(r.memory_length);p[9]=uint8_t(r.memory_length>>8);memcpy(p+10,r.uid,r.uid_length);
    memcpy(p+Header,r.memory,r.memory_length);size_t n=Header+r.memory_length;auto sum=checksum(p,n);
    for(unsigned i=0;i<4;++i)p[n+i]=uint8_t(sum>>(8*i));
    return n+4;
}
inline bool decode(const uint8_t* p,size_t n,NfcReadResult& r){
    r={};
    if(!p||n<Header+4||memcmp(p,"CNS1",4)||p[5]>10||p[20]||p[21])return false;
    size_t bytes=unsigned(p[8])|(unsigned(p[9])<<8);
    if(bytes>sizeof(r.memory)||n!=Header+bytes+4)return false;
    auto sum=checksum(p,n-4);for(unsigned i=0;i<4;++i)if(p[n-4+i]!=uint8_t(sum>>(8*i)))return false;
    r.technology=static_cast<NfcTechnology>(p[4]);r.nfca=r.technology==NfcTechnology::A;
    r.uid_length=p[5];r.memory_unit=p[6];r.memory_first=p[7];r.memory_length=bytes;
    memcpy(r.uid,p+10,r.uid_length);memcpy(r.memory,p+Header,bytes);r.status=NfcReadStatus::Ok;
    if(!valid(r)){r={};return false;}return true;
}
}
