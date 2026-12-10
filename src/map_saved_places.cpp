#include "map_saved_places.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstring>
#include <cstdlib>
#include <new>
#include <ctime>
#include <algorithm>
namespace maps {
namespace {
constexpr char pending[]="/maps/savedplaces/places.tmp";
constexpr uint32_t magic=0x53504c31;
struct Header{uint32_t magic,version,record_size,count,revision,next_id,checksum;};
uint32_t hash(uint32_t h,const void* ptr,size_t n){auto* p=static_cast<const uint8_t*>(ptr);while(n--)h=(h^*p++)*16777619u;return h;}
uint32_t checksum_header(const Header& h){return hash(2166136261u,&h,offsetof(Header,checksum));}
bool text_valid(const char* p,size_t n,bool required=false){
    auto* end=static_cast<const char*>(std::memchr(p,0,n));if(!end||(required&&end==p))return false;
    for(;p<end;++p){unsigned char c=*p;if(c<32||c==127)return false;}return true;
}
uint32_t timestamp(){auto t=std::time(nullptr);return t>=1577836800&&uint64_t(t)<=UINT32_MAX?uint32_t(t):0;}
bool directory(const char* p){return SD.exists(p)||SD.mkdir(p);}
bool remove_if_present(const char* p){return !SD.exists(p)||SD.remove(p);}
bool valid_set(const SavedPlaces& db){
    if(db.count>saved_place_limit||!db.next_id)return false;
    uint32_t previous=0;for(unsigned i=0;i<db.count;++i){auto& p=db.items[i];if(!valid_saved_place(p)||p.id<=previous||p.id>=db.next_id)return false;previous=p.id;}return true;
}
// Sorted stable IDs make validation and lookup bounded. Read into caller
// snapshot only after header checks; failed read leaves count zero.
bool read_file(const char* path,SavedPlaces& db){
    db.count=0;db.revision=0;db.next_id=1;
    auto f=SD.open(path,FILE_READ);if(!f)return false;
    Header h{};bool ok=f.read(reinterpret_cast<uint8_t*>(&h),sizeof(h))==sizeof(h)&&h.magic==magic&&h.version==1&&h.record_size==sizeof(SavedPlace)&&h.count<=saved_place_limit&&h.revision&&h.next_id&&f.size()==sizeof(h)+size_t(h.count)*sizeof(SavedPlace);
    uint32_t sum=checksum_header(h),prev=0;
    for(unsigned i=0;ok&&i<h.count;++i){auto& p=db.items[i];ok=f.read(reinterpret_cast<uint8_t*>(&p),sizeof(p))==sizeof(p)&&valid_saved_place(p)&&p.id>prev&&p.id<h.next_id;prev=p.id;if(ok)sum=hash(sum,&p,sizeof(p));}
    f.close();if(!ok||sum!=h.checksum)return false;db.count=h.count;db.revision=h.revision;db.next_id=h.next_id;return true;
}
bool write_file(const char* path,const SavedPlaces& db,uint32_t revision){
    if(!remove_if_present(path))return false;
    Header h{magic,1,sizeof(SavedPlace),db.count,revision,db.next_id,0};h.checksum=checksum_header(h);
    for(unsigned i=0;i<db.count;++i)h.checksum=hash(h.checksum,&db.items[i],sizeof(SavedPlace));
    auto f=SD.open(path,FILE_WRITE);if(!f)return false;
    bool ok=f.write(reinterpret_cast<const uint8_t*>(&h),sizeof(h))==sizeof(h);
    for(unsigned i=0;ok&&i<db.count;++i)ok=f.write(reinterpret_cast<const uint8_t*>(&db.items[i]),sizeof(SavedPlace))==sizeof(SavedPlace);
    f.flush();ok=ok&&f.size()==sizeof(h)+size_t(db.count)*sizeof(SavedPlace);f.close();return ok;
}
unsigned char lower(unsigned char c){return c>='A'&&c<='Z'?c+32:c;}
bool matches(const char* text,const char* query,bool exact=false){
    if(!*query)return !exact||!*text;
    for(const char* p=text;*p;++p){const char* a=p;const char* b=query;while(*a&&*b&&lower(*a)==lower(*b)){++a;++b;}if(!*b&&(!exact||(!*a&&p==text)))return true;if(exact)break;}return false;
}
int rank(const SavedPlace& p,const char* q){
    if(!*q)return p.favorite?20:10;
    int score=matches(p.name,q,true)?100:matches(p.name,q)?70:matches(p.address,q)?50:matches(p.category,q)||matches(p.tags,q)?30:matches(p.notes,q)?10:0;
    return score?score+(p.favorite?5:0):0;
}
}
bool valid_saved_place(const SavedPlace& p){
    return p.id&&p.lat_e7>=-900000000&&p.lat_e7<=900000000&&p.lon_e7>=-1800000000&&p.lon_e7<=1800000000&&p.favorite<=1&&p.has_altitude<=1&&
        text_valid(p.name,sizeof(p.name),true)&&text_valid(p.address,sizeof(p.address))&&text_valid(p.category,sizeof(p.category))&&text_valid(p.tags,sizeof(p.tags))&&text_valid(p.notes,sizeof(p.notes));
}
GeographicLocation saved_location(const SavedPlace& p){GeographicLocation l;l.id=p.id;l.source=LocationSource::Saved;l.point={p.lat_e7,p.lon_e7,false};std::memcpy(l.name,p.name,sizeof(l.name));l.name[sizeof(l.name)-1]=0;return l;}
SavedPlaces* allocate_saved_places(){auto* mem=storage_allocate(sizeof(SavedPlaces));return mem?new(mem) SavedPlaces{}:nullptr;}
const SavedPlace* find_saved_place(const SavedPlaces& db,uint32_t id){
    if(db.count>saved_place_limit||!id)return nullptr;auto* end=db.items+db.count;auto* p=std::lower_bound(db.items,end,id,[](const SavedPlace& a,uint32_t b){return a.id<b;});return p!=end&&p->id==id?p:nullptr;
}
PlacesStatus put_saved_place(SavedPlaces& db,SavedPlace& p){
    if(!valid_set(db))return PlacesStatus::Invalid;SavedPlace candidate=p;bool insert=!p.id;
    if(insert){if(db.count==saved_place_limit||db.next_id==UINT32_MAX)return PlacesStatus::Limit;candidate.id=db.next_id;candidate.created=timestamp();}
    else{auto* old=find_saved_place(db,p.id);if(!old)return PlacesStatus::Invalid;candidate.created=old->created;}
    candidate.modified=timestamp();if(!valid_saved_place(candidate))return PlacesStatus::Invalid;
    if(insert){db.items[db.count++]=candidate;++db.next_id;}else{auto* old=find_saved_place(db,p.id);db.items[old-db.items]=candidate;}p=candidate;return PlacesStatus::Ready;
}
bool remove_saved_place(SavedPlaces& db,uint32_t id){
    auto* p=find_saved_place(db,id);if(!p)return false;size_t i=p-db.items;for(;i+1<db.count;++i)db.items[i]=db.items[i+1];db.items[--db.count]=SavedPlace{};return true;
}
PlacesStatus load_saved_places(SavedPlaces& db){
    db.count=0;db.revision=0;db.next_id=1;if(!storage_stats().accepting)return PlacesStatus::Unavailable;
    if(read_file(saved_places_path,db))return PlacesStatus::Ready;
    if(read_file(saved_places_backup,db))return PlacesStatus::Recovered;
    // A fully verified pending file can recover an interrupted first commit.
    if(read_file(pending,db))return PlacesStatus::Recovered;
    return SD.exists(saved_places_path)||SD.exists(saved_places_backup)||SD.exists(pending)?PlacesStatus::Corrupt:PlacesStatus::Empty;
}
PlacesStatus save_saved_places(SavedPlaces& db){
    if(!storage_stats().accepting)return PlacesStatus::Unavailable;
    if(!valid_set(db)||db.revision==UINT32_MAX)return PlacesStatus::Invalid;
    auto* check=allocate_saved_places();if(!check)return PlacesStatus::Limit;
    struct Cleanup{SavedPlaces* p;~Cleanup(){std::free(p);}} cleanup{check};
    auto status=load_saved_places(*check);
    if(status==PlacesStatus::Corrupt||status==PlacesStatus::Unavailable)return status;
    if(check->revision!=db.revision)return PlacesStatus::Conflict;
    if(!directory("/maps")||!directory(saved_places_root))return PlacesStatus::Io;
    // If pending is the sole valid copy, promote it before reusing temp.
    if(status==PlacesStatus::Recovered&&!read_file(saved_places_backup,*check)){
        if(!read_file(pending,*check)||!remove_if_present(saved_places_path)||!SD.rename(pending,saved_places_path))return PlacesStatus::Io;
        status=PlacesStatus::Ready;
    }
    const uint32_t revision=db.revision+1;
    if(!write_file(pending,db,revision)||!read_file(pending,*check)||check->revision!=revision)return PlacesStatus::Io;
    // Preserve previous known-good main. Never replace a good backup with
    // a corrupt main when recovering; recovery can proceed with backup alone.
    if(status==PlacesStatus::Ready){if(!remove_if_present(saved_places_backup)||!SD.rename(saved_places_path,saved_places_backup))return PlacesStatus::Io;}
    else if(!remove_if_present(saved_places_path))return PlacesStatus::Io;
    if(!SD.rename(pending,saved_places_path))return PlacesStatus::Io;
    db.revision=revision;return PlacesStatus::Ready;
}
unsigned search_saved_places(const SavedPlaces& db,const char* q,uint32_t* ids,unsigned cap){
    if(!q||!ids||!cap||db.count>saved_place_limit)return 0;
    unsigned count=0;for(unsigned i=0;i<db.count;++i){const auto& p=db.items[i];int score=rank(p,q);if(!score)continue;
        unsigned j=0;while(j<count){auto* old=find_saved_place(db,ids[j]);if(!old||rank(*old,q)<score)break;++j;}
        if(j>=cap)continue;if(count<cap)++count;for(unsigned k=count-1;k>j;--k)ids[k]=ids[k-1];ids[j]=p.id;
    }return count;
}
}
