#include "ble_builtin_signatures.h"
#include <cstring>
namespace {
// Direct classifiers migrated from the prior standalone tools, not a new
// configurable expression engine. Strictly bounded legacy AD structures.
struct Field {uint8_t type;const uint8_t* data;size_t len;};
struct Fields {
    const uint8_t* data;size_t left;
    bool next(Field& f){
        if(!data||left<2||!data[0]||size_t(data[0])+1>left)return false;
        size_t n=data[0];f.type=data[1];f.data=data+2;f.len=n-1;
        data+=n+1;left-=n+1;return true;
    }
};
const char* const serial_prefixes[]={
    "HC-03","HC-04","HC-05","HC-06","HC-07","HC-08","HC-42",
    "HM-1","HMSoft","SH-HC","CC41","BLE-CC41","AT-09","AT-05","AT-19",
    "BT05","BT-05","MLT-BT05","BT-HC","FBT06","FBT-06","JDY-","SPP-C",
    "Linvor","ZS-040","TB-04","RF-BM","DX-BT","KCX","FSC-BT","AC690","DSD TECH","Bolutek"
};
constexpr uint16_t meta_ids[]={0xFD5F,0xFEB7,0xFEB8,0x01AB,0x058E,0x0D53};
constexpr uint16_t blocked_ids[]={0xFD5A,0xFD69,0x004C,0x0006,0xFEF3};
uint16_t uuid(const uint8_t* p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
template<size_t N> bool includes(const uint16_t (&ids)[N],uint16_t id){
    for(auto v:ids)if(v==id)return true;return false;
}
bool valid(const uint8_t* p,size_t n){
    if(!p||!n||n>62)return false;
    while(n){
        size_t len=*p;
        if(!len){while(n--)if(*p++)return false;return true;}
        if(len+1>n)return false;
        n-=len+1;p+=len+1;
    }
    return true;
}
}
const char* ble_builtin_label(BleBuiltin id){
    switch(id){
        case BleBuiltin::FindMy:return "Apple Find My";
        case BleBuiltin::Meta:return "Meta devices";
        case BleBuiltin::Serial:return "BLE serial modules";
        case BleBuiltin::RemoteId:return "Drone Remote ID";
        case BleBuiltin::Hid:return "HID devices";
        default:return "";
    }
}
const char* ble_builtin_description(BleBuiltin id){
    switch(id){
        case BleBuiltin::FindMy:return "Tracker-style Find My advertisements";
        case BleBuiltin::Meta:return "6 Meta IDs; 5 exclusion IDs";
        case BleBuiltin::Serial:return "33 name prefixes; 2 service UUIDs";
        case BleBuiltin::RemoteId:return "Legacy BLE Open Drone ID";
        case BleBuiltin::Hid:return "HID service / solicitation UUID";
        default:return "";
    }
}
const uint8_t* ble_find_my_data(const uint8_t* adv,size_t len,size_t& length){
    length=0;if(!valid(adv,len))return nullptr;
    Fields fields{adv,len};Field f;
    while(fields.next(f))if(f.type==0xff&&f.len>=29&&uuid(f.data)==0x004c&&f.data[2]==0x12&&f.data[3]==0x19){length=f.len;return f.data;}
    return nullptr;
}
bool ble_serial_match(const uint8_t* adv,size_t len,char* name,size_t name_size){
    if(name&&name_size)name[0]=0;
    if(!valid(adv,len))return false;
    bool hit=false;Fields fields{adv,len};Field f;
    while(fields.next(f)){
        if(f.type==8||f.type==9){
            for(auto prefix:serial_prefixes){size_t n=strlen(prefix);if(n<=f.len&&!memcmp(f.data,prefix,n)){hit=true;break;}}
            if(name&&name_size&&!name[0]){
                size_t n=f.len<name_size-1?f.len:name_size-1;
                for(size_t j=0;j<n;++j)name[j]=f.data[j]>=32&&f.data[j]<127?char(f.data[j]):'.';
                name[n]=0;
            }
        }else if(f.type==2||f.type==3){
            for(size_t i=0;i+1<f.len;i+=2){auto u=uuid(f.data+i);if(u==0xffe0||u==0xfff0)hit=true;}
        }
    }
    return hit;
}
const uint8_t* ble_remote_id_data(const uint8_t* adv,size_t len,size_t& length){
    length=0;if(!valid(adv,len))return nullptr;
    Fields fields{adv,len};Field f;
    while(fields.next(f))if(f.type==0x16&&f.len>=3&&uuid(f.data)==0xfffa&&f.data[2]==0x0d){length=f.len-3;return f.data+3;}
    return nullptr;
}
uint32_t ble_builtin_matches(const uint8_t* adv,size_t len){
    if(!valid(adv,len))return 0;
    uint32_t mask=0;size_t n;
    if(ble_find_my_data(adv,len,n))mask|=ble_builtin_bit(BleBuiltin::FindMy);
    if(ble_serial_match(adv,len))mask|=ble_builtin_bit(BleBuiltin::Serial);
    if(ble_remote_id_data(adv,len,n))mask|=ble_builtin_bit(BleBuiltin::RemoteId);
    bool meta=false,blocked=false,hid=false;Fields fields{adv,len};Field f;
    while(fields.next(f)){
        const bool list=f.type==2||f.type==3;
        if(list||f.type==0xff||f.type==0x16){
            for(size_t i=0;i+1<f.len;i+=2){
                auto id=uuid(f.data+i);meta|=includes(meta_ids,id);blocked|=includes(blocked_ids,id);
                if(!list)break;
            }
        }
        if(list||f.type==0x14)for(size_t i=0;i+1<f.len;i+=2)hid|=uuid(f.data+i)==0x1812;
    }
    if(meta&&!blocked)mask|=ble_builtin_bit(BleBuiltin::Meta);
    if(hid)mask|=ble_builtin_bit(BleBuiltin::Hid);
    return mask;
}
