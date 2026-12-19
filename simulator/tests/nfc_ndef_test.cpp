#include "../../src/nfc_snapshot.h"
#include "../../src/nfc_ndef.h"
#include <cstdio>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"NDEF check failed: %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace nfc_ndef;
struct View {unsigned count=0;Bytes last;};
static void count(const Record& r,void* ctx){auto& v=*static_cast<View*>(ctx);++v.count;v.last=r.payload;}
int main(){
    uint8_t output[MaxMessage]={};
    const uint8_t t='T',u='U',text_bytes[]={2,'e','n','a'},uri_bytes[]={4,'x'};
    const Record first{1,{&t,1},{},{text_bytes,sizeof(text_bytes)}};
    const Record last{1,{&u,1},{},{uri_bytes,sizeof(uri_bytes)}};
    size_t used=0;
    CHECK(append(output,sizeof(output),used,first,true,false));
    CHECK(append(output,sizeof(output),used,last,false,true));
    View v;CHECK(walk({output,used},count,&v)&&v.count==2&&v.last.size==2);
    Bytes data;const char* prefix=nullptr;
    CHECK(text(first,data)&&data.size==1&&*data.data=='a');
    CHECK(uri(last,prefix,data)&&!strcmp(prefix,"https://")&&data.size==1);
    for(size_t n=1;n<used;++n){View bad;CHECK(!walk({output,n},count,&bad)&&bad.count==0);}
    output[0]|=0x20;CHECK(!walk({output,used},nullptr,nullptr));output[0]&=~0x20;
    output[0]&=~0x80;CHECK(!walk({output,used},nullptr,nullptr));output[0]|=0x80;
    output[0]|=0x40;CHECK(!walk({output,used},nullptr,nullptr));output[0]&=~0x40;
    uint8_t long_data[300]={};used=0;
    Record binary{2,{&t,1},{&u,1},{long_data,sizeof(long_data)}};
    CHECK(append(output,sizeof(output),used,binary,true,true));
    CHECK(!(output[0]&0x10));v={};CHECK(walk({output,used},count,&v)&&v.count==1&&v.last.size==300);
    output[2]=0xff;CHECK(!walk({output,used},nullptr,nullptr));
    used=0;CHECK(!append(output,3,used,first,true,true)&&used==0);
    CHECK(walk({},nullptr,nullptr));CHECK(!walk({output,MaxMessage+1},nullptr,nullptr));
    // More than 32 records and unknown URI prefixes are rejected safely.
    used=0;Record empty{};
    for(unsigned i=0;i<=MaxRecords;++i)CHECK(append(output,sizeof(output),used,empty,i==0,i==MaxRecords));
    CHECK(!walk({output,used},nullptr,nullptr));CHECK(uri_prefix(255)==nullptr);
    NfcReadResult snap; snap.status=NfcReadStatus::Ok;snap.technology=NfcTechnology::A;
    snap.uid_length=4;snap.uid[0]=7;snap.memory_first=4;snap.memory_unit=4;snap.memory_length=16;
    for(unsigned i=0;i<16;++i)snap.memory[i]=uint8_t(i);
    uint8_t capture[nfc_snapshot::MaxBytes];size_t bytes=nfc_snapshot::encode(snap,capture,sizeof(capture));
    NfcReadResult restored;CHECK(bytes&&nfc_snapshot::decode(capture,bytes,restored)&&nfc_snapshot::comparable(snap,restored));
    CHECK(!memcmp(snap.memory,restored.memory,16));restored.uid[0]^=1;CHECK(!nfc_snapshot::comparable(snap,restored));
    CHECK(!nfc_snapshot::decode(capture,bytes-1,restored));capture[6]^=1;CHECK(!nfc_snapshot::decode(capture,bytes,restored));
    snap.technology=NfcTechnology::V;snap.uid_length=8;snap.memory_first=0;snap.memory_unit=8;
    bytes=nfc_snapshot::encode(snap,capture,sizeof(capture));CHECK(bytes&&nfc_snapshot::decode(capture,bytes,restored)&&nfc_snapshot::comparable(snap,restored));
    snap.memory_unit=0;CHECK(!nfc_snapshot::encode(snap,capture,sizeof(capture)));
    std::puts("Bounded NDEF and snapshot codecs verified");return 0;
}
