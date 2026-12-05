#include "nfc_type4.h"
#include <cstring>

namespace {
constexpr uint8_t aid[]={0xd2,0x76,0x00,0x00,0x85,0x01,0x01};
// Mapping 2.0, MLe/MLc 240, NDEF file E104, 256 bytes, read free/write never.
constexpr uint8_t cc[]={0x00,0x0f,0x20,0x00,0xf0,0x00,0xf0,0x04,0x06,0xe1,0x04,0x01,0x00,0x00,0xff};
size_t sw(uint8_t* out,size_t cap,uint16_t code){
    if(!out||cap<2)return 0;out[0]=code>>8;out[1]=code&255;return 2;
}
}
bool NfcType4::load(const NfcProfile& p){
    reset();loaded=false;memset(file,0,sizeof(file));if(!nfc_profile_valid(p))return false;
    const size_t len=strlen(p.payload);const bool text=p.kind==NfcPayloadKind::Text;
    const unsigned payload_len=len+(text?3:1),message_len=payload_len+4;
    if(message_len+2>sizeof(file)||payload_len>255)return false;
    file[0]=message_len>>8;file[1]=message_len&255;
    file[2]=0xd1;file[3]=1;file[4]=payload_len;file[5]=text?'T':'U';
    size_t off=6;
    if(text){file[off++]=2;file[off++]='e';file[off++]='n';}else file[off++]=0;
    memcpy(file+off,p.payload,len);loaded=true;return true;
}
void NfcType4::reset(){selected=false;selected_file=0;}
size_t NfcType4::exchange(const uint8_t* a,size_t n,uint8_t* out,size_t cap){
    if(!out||cap<2)return 0;
    if(!loaded)return sw(out,cap,0x6985);
    if(!a||n<4)return sw(out,cap,0x6700);
    if(a[0]!=0)return sw(out,cap,0x6e00);
    if(a[1]==0xa4){
        if(n<5)return sw(out,cap,0x6700);
        const unsigned lc=a[4];if((n!=5+lc&&n!=6+lc)||(n==6+lc&&a[n-1]!=0))return sw(out,cap,0x6700);
        if(a[2]==4&&(a[3]==0||a[3]==0x0c)){
            reset();
            if(lc!=sizeof(aid)||memcmp(a+5,aid,sizeof(aid)))return sw(out,cap,0x6a82);
            selected=true;return sw(out,cap,0x9000);
        }
        if(a[2]!=0||(a[3]!=0&&a[3]!=0x0c))return sw(out,cap,0x6a86);
        if(!selected)return sw(out,cap,0x6985);
        selected_file=0;if(lc!=2)return sw(out,cap,0x6700);
        uint16_t id=uint16_t(a[5])<<8|a[6];
        if(id!=0xe103&&id!=0xe104)return sw(out,cap,0x6a82);
        selected_file=id;return sw(out,cap,0x9000);
    }
    if(a[1]==0xb0){
        if(n!=5)return sw(out,cap,0x6700);
        if(!selected||!selected_file)return sw(out,cap,0x6986);
        if(a[2]&0x80)return sw(out,cap,0x6a86);
        unsigned offset=unsigned(a[2])*256+a[3],count=a[4]?a[4]:256;
        if(count>MaxRead)return sw(out,cap,0x6cf0);
        const uint8_t* data=selected_file==0xe103?cc:file;
        const unsigned size=selected_file==0xe103?sizeof(cc):sizeof(file);
        if(offset>=size)return sw(out,cap,0x6b00);
        const bool eof=count>size-offset;if(eof)count=size-offset;
        if(cap<count+2)return sw(out,cap,0x6700);
        memcpy(out,data+offset,count);return count+sw(out+count,cap-count,eof?0x6282:0x9000);
    }
    if(a[1]==0xd6||a[1]==0xd0)return sw(out,cap,0x6982); // always read-only
    return sw(out,cap,0x6d00);
}
