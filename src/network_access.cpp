#include "network_access.h"
#include "memory_manager.h"
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#ifdef TWATCH_SIMULATOR
#include <mutex>
#else
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif
namespace {
std::atomic<bool> enabled{false};
NetworkActivity* history=nullptr;
size_t next=0,used=0;
#ifdef TWATCH_SIMULATOR
std::mutex mutex;
struct Guard{std::lock_guard<std::mutex> lock{mutex};};
#else
portMUX_TYPE mutex=portMUX_INITIALIZER_UNLOCKED;
struct Guard{Guard(){portENTER_CRITICAL(&mutex);}~Guard(){portEXIT_CRITICAL(&mutex);}};
#endif
void copy(char* out,size_t capacity,const char* in){
    size_t n=0;if(in)while(n+1<capacity&&in[n]){unsigned char c=in[n];out[n++]=(c>=32&&c<127)?char(c):'?';}out[n]=0;
}
void record(const char* tool,const char* dest,const char* protocol,bool local,bool allow){
    NetworkActivity e{};e.uptime_ms=millis();auto now=time(nullptr);e.epoch=now>=1577836800?uint32_t(now):0;e.count=1;e.local=local;e.allowed=allow;
    copy(e.tool,sizeof(e.tool),tool);copy(e.destination,sizeof(e.destination),dest);copy(e.protocol,sizeof(e.protocol),protocol);
    Guard guard;if(!history)return;
    // Repeated packets/requests coalesce for a short window, preserving a bounded log.
    for(size_t i=0;i<used;++i){auto& old=history[(next+NETWORK_ACTIVITY_CAPACITY-1-i)%NETWORK_ACTIVITY_CAPACITY];
        if(uint32_t(e.uptime_ms-old.uptime_ms)<10000&&old.allowed==allow&&old.local==local&&
            !strcmp(old.tool,e.tool)&&!strcmp(old.destination,e.destination)&&!strcmp(old.protocol,e.protocol)){
            if(old.count!=UINT32_MAX)++old.count;return;
        }
    }
    history[next]=e;next=(next+1)%NETWORK_ACTIVITY_CAPACITY;if(used<NETWORK_ACTIVITY_CAPACITY)++used;
}
// Plain application protocols are local only, independent of Internet mode.
bool local_application(const char* proto){return proto&&(!strcmp(proto,"HTTP")||!strcmp(proto,"RTSP"));}
bool admit(const char* tool,const char* host,const char* proto,bool local){bool allow=local||(!local_application(proto)&&enabled.load());record(tool,host,proto,local,allow);return allow;}
bool parse4(const char* s,uint32_t& val){
    if(!s||!*s)return false;val=0;
    for(unsigned i=0;i<4;++i){unsigned n=0,digits=0;while(*s>='0'&&*s<='9'){if(++digits>3)return false;n=n*10+unsigned(*s++-'0');if(n>255)return false;}
        if(!digits||(digits>1&&s[-int(digits)]=='0'))return false;val=(val<<8)|n;if(i<3){if(*s++!='.')return false;}else if(*s)return false;}
    return true;
}
// Portable literal parser: the simulator and firmware apply the same IPv6 rule.
bool parse6(const char* p,uint8_t out[16]){
    uint16_t words[8]={};unsigned n=0;int gap=-1;
    if(!p||!*p)return false;
    if(*p==':'){if(p[1]!=':')return false;gap=0;p+=2;}
    while(*p){
        if(n>=8)return false;
        const char* end=p+strcspn(p,":");
        if(memchr(p,'.',end-p)){
            uint32_t ip;if(*end||n>6||!parse4(p,ip))return false;
            words[n++]=uint16_t(ip>>16);words[n++]=uint16_t(ip);p=end;break;
        }
        unsigned value=0,digits=0;
        while(*p&&*p!=':'){
            unsigned char c=*p++;unsigned digit=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:16;
            if(digit>15||++digits>4)return false;value=value*16+digit;
        }
        if(!digits)return false;words[n++]=uint16_t(value);
        if(!*p)break;++p;
        if(*p==':'){if(gap>=0)return false;gap=int(n);++p;}else if(!*p)return false;
    }
    if(gap<0){if(n!=8)return false;}
    else {
        if(n>=8)return false;
        unsigned zeros=8-n;
        for(int i=int(n)-1;i>=gap;--i)words[i+zeros]=words[i];
        for(unsigned i=unsigned(gap);i<unsigned(gap)+zeros;++i)words[i]=0;
    }
    for(unsigned i=0;i<8;++i){out[i*2]=uint8_t(words[i]>>8);out[i*2+1]=uint8_t(words[i]);}return true;
}
uint32_t canonical(IPAddress ip){return (uint32_t(ip[0])<<24)|(uint32_t(ip[1])<<16)|(uint32_t(ip[2])<<8)|ip[3];}
void subnet(uint32_t& own,uint32_t& mask){own=mask=0;if(WiFi.status()==WL_CONNECTED){own=canonical(WiFi.localIP());mask=canonical(WiFi.subnetMask());}}
}
void network_access_load(){
    Preferences p;bool on=false;if(p.begin("net_access",true)){on=p.getBool("internet",false);p.end();}enabled.store(on);
    // Allocate only from PSRAM, never consume radio SRAM. Policy remains active if logging fails.
    if(!history){auto* table=static_cast<NetworkActivity*>(tw_memory::allocate(MemoryOwner::WiFi,NETWORK_ACTIVITY_CAPACITY*sizeof(NetworkActivity)));Guard g;history=table;}
}
bool network_access_enabled(){return enabled.load();}
bool network_access_set_enabled(bool on){
    if(on==enabled.load())return true;
    Preferences p;if(!p.begin("net_access",false))return false;
    bool ok=p.putBool("internet",on)>0;p.end();if(ok)enabled.store(on);return ok;
}
bool network_access_log_available(){Guard g;return history!=nullptr;}
size_t network_activity_count(){Guard g;return used;}
bool network_activity_read(size_t i,NetworkActivity& e){Guard g;if(!history||i>=used)return false;e=history[(next+NETWORK_ACTIVITY_CAPACITY-1-i)%NETWORK_ACTIVITY_CAPACITY];return true;}
void network_activity_clear(){Guard g;next=used=0;}
void network_activity_format_time(const NetworkActivity& entry,char* out,size_t capacity){
    if(!out||!capacity)return;
    if(entry.epoch){
        // Only time-of-day is displayed; UTC is independent of local timezone.
        // Avoid gmtime_r/gmtime_s, whose availability differs across toolchains.
        const uint32_t seconds=entry.epoch%86400u;
        snprintf(out,capacity,"%02u:%02u:%02u UTC",unsigned(seconds/3600u),unsigned((seconds/60u)%60u),unsigned(seconds%60u));
    }else snprintf(out,capacity,"+%lus",(unsigned long)(entry.uptime_ms/1000u));
}
bool network_ipv4_local(uint32_t ip,uint32_t own,uint32_t mask){
    if(ip==0)return false;
    if(ip==0xffffffffu||(ip&0xff000000u)==0x0a000000u||(ip&0xfff00000u)==0xac100000u||
       (ip&0xffff0000u)==0xc0a80000u||(ip&0xffff0000u)==0xa9fe0000u||(ip&0xff000000u)==0x7f000000u||
       (ip&0xffffff00u)==0xe0000000u||(ip&0xff000000u)==0xef000000u)return true;
    return own&&mask&&((ip&mask)==(own&mask));
}
bool network_ipv6_local(const uint8_t ip[16]){
    if(!ip)return false;
    if((ip[0]&0xfe)==0xfc||(ip[0]==0xfe&&(ip[1]&0xc0)==0x80)||(ip[0]==0xff&&(ip[1]&0x0f)==2))return true;
    bool zero=true;for(unsigned i=0;i<15;++i)if(ip[i])zero=false;
    if(zero&&ip[15]==1)return true;
    // IPv4-mapped IPv6 addresses retain IPv4 policy, never treat them as local by default.
    bool mapped=ip[10]==0xff&&ip[11]==0xff;for(unsigned i=0;i<10;++i)if(ip[i])mapped=false;
    return mapped&&network_ipv4_local((uint32_t(ip[12])<<24)|(uint32_t(ip[13])<<16)|(uint32_t(ip[14])<<8)|ip[15]);
}
bool network_access_check_ip4(const char* tool,uint32_t ip,const char* proto,uint32_t own,uint32_t mask){
    char host[16];snprintf(host,sizeof(host),"%u.%u.%u.%u",unsigned(ip>>24),unsigned((ip>>16)&255),unsigned((ip>>8)&255),unsigned(ip&255));
    return admit(tool,host,proto,network_ipv4_local(ip,own,mask));
}
bool network_access_check_ip6(const char* tool,const uint8_t ip[16],const char* proto){
    if(!ip)return false;
    char host[40];snprintf(host,sizeof(host),"%x:%x:%x:%x:%x:%x:%x:%x",unsigned(ip[0])*256+ip[1],unsigned(ip[2])*256+ip[3],unsigned(ip[4])*256+ip[5],unsigned(ip[6])*256+ip[7],unsigned(ip[8])*256+ip[9],unsigned(ip[10])*256+ip[11],unsigned(ip[12])*256+ip[13],unsigned(ip[14])*256+ip[15]);
    return admit(tool,host,proto,network_ipv6_local(ip));
}
bool network_access_check_packet(uint16_t type,const uint8_t* h,size_t n,uint32_t own,uint32_t mask){
    auto protocol=[](unsigned p){switch(p){case 6:return "TCP";case 17:return "UDP";case 1:case 58:return "ICMP";default:return "IP";}};
    if(type==0x0800){
        if(!h||n<20||(h[0]>>4)!=4||(h[0]&15)<5)return false;
        uint32_t dest=(uint32_t(h[16])<<24)|(uint32_t(h[17])<<16)|(uint32_t(h[18])<<8)|h[19];
        return network_access_check_ip4("IP stack",dest,protocol(h[9]),own,mask);
    }
    if(type==0x86dd){if(!h||n<40||(h[0]>>4)!=6)return false;return network_access_check_ip6("IP stack",h+24,protocol(h[6]));}
    return true; // link-layer control, e.g. ARP
}
bool network_access_external(const char* tool,const char* host,const char* proto){return admit(tool,host,proto,false);}
bool network_access_host(const char* tool,const char* host,const char* proto){
    if(!host||!*host||strlen(host)>253||strpbrk(host,"@/?#\\% \r\n\t"))return false;
    uint32_t ip,own,mask;subnet(own,mask);
    if(parse4(host,ip))return admit(tool,host,proto,network_ipv4_local(ip,own,mask));
    if(strchr(host,':')){uint8_t v6[16];if(!parse6(host,v6))return false;return admit(tool,host,proto,network_ipv6_local(v6));}
    // DNS names cannot authorize a plaintext connection: a second resolution
    // could point it at a public address. Use numeric LAN IPs, or verified HTTPS.
    if(local_application(proto))return admit(tool,host,proto,false);
    if(enabled.load())return admit(tool,host,proto,false);
    // Only use a local DNS resolver in restricted mode. The egress hook also
    // checks every DNS packet, including retries, and the eventual connection IP.
#ifndef TWATCH_SIMULATOR
    auto dns=canonical(WiFi.dnsIP(0));
    if(network_ipv4_local(dns,own,mask)){
        IPAddress resolved;if(WiFi.hostByName(host,resolved))return admit(tool,host,proto,network_ipv4_local(canonical(resolved),own,mask));
    }
#endif
    return admit(tool,host,proto,false);
}
bool network_access_url(const char* tool,const char* url){
    if(!url)return false;
    for(const char* q=url;*q;++q)if(static_cast<unsigned char>(*q)<=32||static_cast<unsigned char>(*q)>=127||*q=='\\'||*q=='#')return false;
    bool secure=!strncmp(url,"https://",8);const char* p=secure?url+8:!strncmp(url,"http://",7)?url+7:nullptr;
    if(!p)return false;const char* proto=secure?"HTTPS":"HTTP";
    const char* end=p+strcspn(p,"/?");if(end==p||memchr(p,'@',end-p))return false;
    const char* first=p;const char* last=end;const char* port=nullptr;
    if(*first=='['){
        ++first;last=static_cast<const char*>(memchr(first,']',end-first));
        if(!last)return false;
        if(last+1!=end){if(last[1]!=':')return false;port=last+2;}
        uint8_t v6[16];char literal[64];size_t n=last-first;
        if(!n||n>=sizeof(literal))return false;memcpy(literal,first,n);literal[n]=0;
        if(!parse6(literal,v6))return false;
    }else{
        auto* colon=static_cast<const char*>(memchr(first,':',end-first));
        if(colon){last=colon;port=colon+1;}
    }
    if(port){
        unsigned value=0;unsigned digits=0;
        for(auto* q=port;q<end;++q){if(*q<'0'||*q>'9'||++digits>5)return false;value=value*10+unsigned(*q-'0');}
        if(!digits||value==0||value>65535)return false;
    }
    char host[254];size_t n=last-first;if(!n||n>=sizeof(host))return false;memcpy(host,first,n);host[n]=0;
    return network_access_host(tool,host,proto);
}
