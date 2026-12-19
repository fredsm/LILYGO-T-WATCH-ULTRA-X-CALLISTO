#include "nfc_ndef.h"
#include <cstring>

namespace nfc_ndef {
namespace {
bool valid(const Record& r){
    if(r.tnf>5 || r.type.size>255 || r.id.size>255 || r.payload.size>MaxMessage)return false;
    if((r.type.size&&!r.type.data)||(r.id.size&&!r.id.data)||(r.payload.size&&!r.payload.data))return false;
    if(r.tnf==0)return !r.type.size&&!r.id.size&&!r.payload.size;
    if(r.tnf==5)return !r.type.size;
    return r.type.size!=0;
}
bool parse(Bytes m,Visit visit,void* context){
    size_t pos=0;unsigned count=0;
    while(pos<m.size){
        if(++count>MaxRecords||m.size-pos<3)return false;
        const uint8_t flags=m.data[pos++],type_len=m.data[pos++];
        const bool first=(flags&0x80)!=0,last=(flags&0x40)!=0,short_record=(flags&0x10)!=0,has_id=(flags&8)!=0;
        if(first!=(count==1)||(flags&0x20))return false;
        uint32_t payload_len=0;
        const unsigned length_bytes=short_record?1:4;
        if(m.size-pos<length_bytes+unsigned(has_id))return false;
        for(unsigned i=0;i<length_bytes;++i)payload_len=(payload_len<<8)|m.data[pos++];
        const unsigned id_len=has_id?m.data[pos++]:0;
        if(type_len>m.size-pos)return false;
        Record r;r.tnf=flags&7;r.type={m.data+pos,type_len};pos+=type_len;
        if(id_len>m.size-pos)return false;
        r.id={m.data+pos,id_len};pos+=id_len;
        if(payload_len>m.size-pos)return false;
        r.payload={m.data+pos,payload_len};pos+=payload_len;
        if(!valid(r)||last!=(pos==m.size))return false;
        if(visit)visit(r,context);
    }
    return true;
}
}
bool walk(Bytes m,Visit visit,void* context){
    if(m.size>MaxMessage||(m.size&&!m.data)||!parse(m,nullptr,nullptr))return false;
    return !visit||parse(m,visit,context);
}
const char* uri_prefix(uint8_t code){
    // NFC URI RTD prefix table, kept in flash. Never interpret URI as an action.
    static const char* const prefixes[]={"","http://www.","https://www.","http://","https://","tel:","mailto:",
        "ftp://anonymous:anonymous@","ftp://ftp.","ftps://","sftp://","smb://","nfs://","ftp://","dav://","news:","telnet://",
        "imap:","rtsp://","urn:","pop:","sip:","sips:","tftp:","btspp://","btl2cap://","btgoep://","tcpobex://",
        "irdaobex://","file://","urn:epc:id:","urn:epc:tag:","urn:epc:pat:","urn:epc:raw:","urn:epc:","urn:nfc:"};
    return code<sizeof(prefixes)/sizeof(*prefixes)?prefixes[code]:nullptr;
}
bool text(const Record& r,Bytes& value){
    value={};
    if(!valid(r)||r.tnf!=1||r.type.size!=1||r.type.data[0]!='T'||!r.payload.size)return false;
    const uint8_t status=r.payload.data[0];
    const unsigned language=status&63;
    if((status&0xc0)||language>r.payload.size-1)return false; // UTF-8 only
    value={r.payload.data+1+language,r.payload.size-1-language};
    return true;
}
bool uri(const Record& r,const char*& prefix,Bytes& value){
    prefix=nullptr;value={};
    if(!valid(r)||r.tnf!=1||r.type.size!=1||r.type.data[0]!='U'||!r.payload.size)return false;
    prefix=uri_prefix(r.payload.data[0]);if(!prefix)return false;
    value={r.payload.data+1,r.payload.size-1};return true;
}
bool append(uint8_t* out,size_t capacity,size_t& used,const Record& r,bool first,bool last){
    if(!out||used>capacity||used>MaxMessage||first!=(used==0)||!valid(r))return false;
    const bool short_record=r.payload.size<=255,has_id=r.id.size!=0;
    const size_t needed=2+(short_record?1:4)+unsigned(has_id)+r.type.size+r.id.size+r.payload.size;
    if(needed>capacity-used||needed>MaxMessage-used)return false;
    auto* p=out+used;
    *p++=r.tnf|(first?0x80:0)|(last?0x40:0)|(short_record?0x10:0)|(has_id?8:0);
    *p++=uint8_t(r.type.size);
    if(!short_record){*p++=0;*p++=0;*p++=uint8_t(r.payload.size>>8);}
    *p++=uint8_t(r.payload.size);
    if(has_id)*p++=uint8_t(r.id.size);
    if(r.type.size){memcpy(p,r.type.data,r.type.size);p+=r.type.size;}
    if(r.id.size){memcpy(p,r.id.data,r.id.size);p+=r.id.size;}
    if(r.payload.size)memcpy(p,r.payload.data,r.payload.size);
    used+=needed;return true;
}
}
