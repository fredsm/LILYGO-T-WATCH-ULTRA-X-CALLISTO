#include "idwallet.h"
#include "storage_manager.h"
#include "record_mirror.h"
#include <SD.h>
#include <Preferences.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace idwallet {
namespace {
constexpr char root[]="/IDWallet";
constexpr char index_path[]="/IDWallet/index.csv";
constexpr size_t field_limit=2048;
record_mirror::Store& store(){return record_mirror::wallet_store();}
std::atomic<bool> import_cancelled{false};
std::atomic<uint32_t> revision{0};
std::atomic_flag card_busy=ATOMIC_FLAG_INIT;
struct CardGuard {
    bool held=!card_busy.test_and_set(std::memory_order_acquire);
    ~CardGuard(){if(held)card_busy.clear(std::memory_order_release);}
    explicit operator bool()const{return held;}
};
using Row=std::vector<std::string>;
// RFC 4180 including escaped quotes and multiline fields. Reject malformed
// records instead of guessing at a sensitive flag or barcode value.
enum class Csv { Row, End, Error };
Csv row(File& f,Row& out){
    out.clear();std::string value;bool quoted=false,closed=false,started=false;size_t bytes=0;
    while(f.available()){
        int c=f.read();if(c<0||c==0||++bytes>12288)return Csv::Error;
        if(quoted){
            if(c=='"'){quoted=false;closed=true;}else value+=char(c);
        }else if(closed&&c=='"'){value+='"';quoted=true;closed=false;}
        else if(c==','||c=='\n'||c=='\r'){
            out.push_back(value);value.clear();started=false;closed=false;
            if(out.size()>32)return Csv::Error;
            if(c!=','){ // newline or CR
                if(c=='\r'&&f.available()){size_t p=f.position();if(f.read()!='\n')f.seek(p);}
                return Csv::Row;
            }
        }else if(closed)return Csv::Error;
        else if(c=='"'){if(started)return Csv::Error;quoted=true;started=true;}
        else{value+=char(c);started=true;}
        if(value.size()>field_limit)return Csv::Error;
    }
    if(quoted)return Csv::Error;
    if(out.empty()&&value.empty()&&!started&&!closed)return Csv::End;
    out.push_back(value);return Csv::Row;
}
std::string encode(const Row& r){
    std::string s;for(size_t i=0;i<r.size();++i){if(i)s+=',';s+='"';for(char c:r[i]){if(c=='"')s+='"';s+=c;}s+='"';}return s+"\n";
}
bool valid_id(const std::string& id){return id.size()==8&&std::all_of(id.begin(),id.end(),[](char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f');});}
bool valid_entry(const Entry& e){return valid_id(e.id)&&!e.name.empty()&&e.name.size()<=100&&e.color<=0xffffff;}
std::string prefix(const Entry& e){return std::string(root)+"/cards/"+e.id;}
std::string data_path(const Entry& e){return prefix(e)+".csv";}
bool folders(){return (store().exists(root)||store().mkdir(root))&&(store().exists("/IDWallet/cards")||store().mkdir("/IDWallet/cards"));}
bool replace(const std::string& path,const std::string& data){
    std::string tmp=path+".tmp",bak=path+".bak";
    // An interrupted transaction must be inspected, not silently recovered
    // from a potentially less restrictive old index.
    if(store().exists(bak.c_str()))return false;
    store().remove(tmp.c_str());
    auto f=store().open(tmp.c_str(),FILE_WRITE);
    bool ok=f&&f.write(reinterpret_cast<const uint8_t*>(data.data()),data.size())==data.size();f.flush();f.close();
    if(!ok){store().remove(tmp.c_str());return false;}
    bool had=store().exists(path.c_str());
    if(had&&!store().rename(path.c_str(),bak.c_str())){store().remove(tmp.c_str());return false;}
    if(!store().rename(tmp.c_str(),path.c_str())){if(had)store().rename(bak.c_str(),path.c_str());return false;}
    if(had)store().remove(bak.c_str());return true;
}
bool index_read(std::vector<Entry>& entries){
    entries.clear();
    if(store().exists("/IDWallet/index.csv.bak"))return false;
    // Reuse the durable initialization flag on existing watches. A missing
    // initialized index is damage, not permission to recreate it from SD.
    static bool initialized=false;
    if(!initialized){
        Preferences p;if(!p.begin("record_store",false))return false;
        initialized=p.getBool("wallet",false);p.end();
        if(!initialized){
            if(!store().exists(index_path)){
                if(!folders()||!replace(index_path,"id,name,sensitive,favorite,color\n"))return false;
                store().changed();
            }
            if(!p.begin("record_store",false))return false;
            initialized=p.putBool("wallet",true)!=0;p.end();
            if(!initialized)return false;
        }
    }
    if(!store().exists(index_path))return false;
    auto f=store().open(index_path,FILE_READ);Row r;
    if(!f||row(f,r)!=Csv::Row||r!=Row{"id","name","sensitive","favorite","color"})return false;
    Csv state;
    while((state=row(f,r))==Csv::Row){
        if(r.size()!=5||entries.size()>=max_cards||(r[2]!="0"&&r[2]!="1")||(r[3]!="0"&&r[3]!="1")||r[4].size()!=6)return false;
        char* end=nullptr;unsigned long color=strtoul(r[4].c_str(),&end,16);if(*end||color>0xffffff)return false;
        Entry e; e.id=r[0]; e.name=r[1]; e.sensitive=r[2]=="1"; e.favorite=r[3]=="1"; e.color=uint32_t(color);
        if(!valid_entry(e)||std::any_of(entries.begin(),entries.end(),[&](const Entry& x){return x.id==e.id;}))return false;
        entries.push_back(e);
    }
    return state==Csv::End;
}
bool index_write(const std::vector<Entry>& entries){
    std::string s="id,name,sensitive,favorite,color\n";
    for(auto& e:entries){char color[7];snprintf(color,sizeof(color),"%06lx",(unsigned long)e.color);s+=encode({e.id,e.name,e.sensitive?"1":"0",e.favorite?"1":"0",color});}
    revision.fetch_add(1);
    bool ok=replace(index_path,s);
    if(ok)store().changed();
    revision.fetch_add(1);
    return ok;
}
auto find(std::vector<Entry>& entries,const Entry& e)->std::vector<Entry>::iterator{return std::find_if(entries.begin(),entries.end(),[&](const Entry& x){return x.id==e.id;});}
bool detail_read(const Entry& e,Card& c){
    auto path=data_path(e);if(store().exists((path+".bak").c_str()))return false;
    auto f=store().open(path.c_str(),FILE_READ);Row r;
    if(!f||row(f,r)!=Csv::Row||r!=Row{"category","number","barcode","type","note","expiry","encoding"}||row(f,r)!=Csv::Row||r.size()!=7)return false;
    c={};c.entry=e;c.category=r[0];c.number=r[1];c.barcode=r[2];c.type=r[3];c.note=r[4];c.expiry=r[5];c.encoding=r[6];
    return row(f,r)==Csv::End;
}
bool detail_write(const Card& c){
    store().changed();return replace(data_path(c.entry),"category,number,barcode,type,note,expiry,encoding\n"+encode({c.category,c.number,c.barcode,c.type,c.note,c.expiry,c.encoding}));
}
bool card_valid(const Card& c){
    return !c.entry.name.empty()&&c.entry.name.size()<=100&&c.entry.color<=0xffffff&&c.category.size()<=100&&c.number.size()<=((c.type=="PDF_417"||c.type=="AZTEC"||c.type=="DATA_MATRIX")?2048u:512u)&&c.barcode.size()<=((c.type=="PDF_417"||c.type=="AZTEC"||c.type=="DATA_MATRIX")?2048u:512u)&&c.type.size()<=32&&c.note.size()<=2048&&c.expiry.size()<=100&&c.encoding.size()<=40;
}
bool unused_id(const Entry& e){
    auto p=data_path(e);if(store().exists(p.c_str())||store().exists((p+".bak").c_str())||store().exists((p+".tmp").c_str()))return false;
    for(auto side:{"front","back","logo"})for(auto ext:{".png",".jpg",".bmp"}){
        auto image=prefix(e)+"-"+side+ext;
        if(store().exists(image.c_str())||store().exists((image+".tmp").c_str()))return false;
    }
    return true;
}
bool add(Card& card,std::vector<Entry>& entries){
    if(entries.size()>=max_cards||!card_valid(card))return false;
    // Stable, locally allocated IDs. Never reuse an orphan's identifier.
    for(unsigned i=1;i<=100000;++i){char id[9];snprintf(id,sizeof(id),"%08x",i);card.entry.id=id;
        if(find(entries,card.entry)==entries.end()&&unused_id(card.entry))break;
        card.entry.id.clear();
    }
    if(card.entry.id.empty()||!detail_write(card))return false;
    entries.push_back(card.entry);
    if(!index_write(entries)){entries.pop_back();store().remove(data_path(card.entry).c_str());return false;}
    return true;
}
bool png_header(File& f){
    uint8_t h[24];if(f.read(h,sizeof(h))!=sizeof(h)||memcmp(h,"\x89PNG\r\n\x1a\n",8)||memcmp(h+12,"IHDR",4))return false;
    auto be=[](const uint8_t* b){return (uint32_t(b[0])<<24)|(uint32_t(b[1])<<16)|(uint32_t(b[2])<<8)|b[3];};
    uint32_t w=be(h+16),height=be(h+20);
    return w&&height&&w<=1600&&height<=1600&&w*height<=900000&&f.seek(0);
}
bool import_image(const Entry& entry,const std::string& source,const char* side){
    auto f=SD.open(source.c_str(),FILE_READ);
    if(!f||f.size()>512*1024||!png_header(f))return false;
    {auto total=FFat.totalBytes(),used=FFat.usedBytes();if(total<used||total-used<f.size()+256*1024)return false;}
    auto dest=prefix(entry)+"-"+side+".png",tmp=dest+".tmp";
    if(store().exists(dest.c_str()))return true;
    auto out=store().open(tmp.c_str(),FILE_WRITE);if(!out)return false;
    uint8_t buf[512];size_t remain=f.size();bool ok=true;
    while(remain){size_t n=std::min(remain,sizeof(buf));if(f.read(buf,n)!=n||out.write(buf,n)!=n){ok=false;break;}remain-=n;}
    out.flush();out.close();f.close();
    if(ok)ok=store().rename(tmp.c_str(),dest.c_str());if(!ok)store().remove(tmp.c_str());else store().changed();return ok;
}
int column(const Row& r,const char* name){for(size_t i=0;i<r.size();++i)if(r[i]==name)return int(i);return -1;}
std::string get(const Row& r,int index){return index>=0&&size_t(index)<r.size()?r[index]:"";}
bool managed_path(const std::string& p){
    if(p==index_path)return true;
    constexpr char pre[]="/IDWallet/cards/";
    if(p.compare(0,sizeof(pre)-1,pre)||p.size()<sizeof(pre)-1+8+4)return false;
    if(!valid_id(p.substr(sizeof(pre)-1,8)))return false;
    const auto rest=p.substr(sizeof(pre)-1+8);
    if(rest==".csv")return true;
    for(auto side:{"front","back","logo"})for(auto ext:{".png",".jpg",".bmp"})
        if(rest==std::string("-")+side+ext)return true;
    return false;
}
bool describe_store(record_mirror::Store&,record_mirror::Paths& paths){
    std::vector<Entry> entries;if(!index_read(entries))return false;
    for(const auto& e:entries){
        Card c;if(!detail_read(e,c)||!card_valid(c))return false;
        paths.push_back(data_path(e));
        for(auto side:{"front","back","logo"})for(auto ext:{".png",".jpg",".bmp"}){
            auto path=prefix(e)+"-"+side+ext;
            if(store().exists(path.c_str()))paths.push_back(path);
        }
    }
    if(store().exists(index_path))paths.push_back(index_path);
    return true;
}

}
void init_storage(){store().describe=describe_store;store().managed=managed_path;}
uint32_t index_revision(){return revision.load();}
bool list(std::vector<Entry>& entries){CardGuard guard;if(!guard)return false;record_mirror::Access lease(store());return lease&&folders()&&index_read(entries);}
bool read(const Entry& e,Card& c,bool verified){
    c={};CardGuard guard;if(!guard)return false;record_mirror::Access lease(store());std::vector<Entry> entries;if(!lease||!valid_id(e.id)||!index_read(entries))return false;
    auto it=find(entries,e);if(it==entries.end()||(it->sensitive&&!verified))return false;
    if(!detail_read(*it,c)){c={};return false;}return true;
}
bool save(Card& c,bool verified){
    CardGuard guard;if(!guard)return false;record_mirror::Access lease(store());std::vector<Entry> entries;if(!lease||!folders()||!index_read(entries)||!card_valid(c))return false;
    if(c.entry.id.empty())return add(c,entries);
    auto it=find(entries,c.entry);if(it==entries.end()||(it->sensitive&&!verified))return false;
    // Tighten permissions before writing new details. Relax only after writing
    // details with the old restriction still in place.
    bool tighten=!it->sensitive&&c.entry.sensitive;
    if(tighten){it->sensitive=true;if(!index_write(entries))return false;}
    if(!detail_write(c))return false;
    *it=c.entry;return index_write(entries);
}
bool remove(const Entry& e,bool verified){
    CardGuard guard;if(!guard)return false;record_mirror::Access lease(store());std::vector<Entry> entries;if(!lease||!index_read(entries))return false;
    auto it=find(entries,e);if(it==entries.end()||(it->sensitive&&!verified))return false;
    entries.erase(it);if(!index_write(entries))return false;
    store().remove(data_path(e).c_str());
    for(auto side:{"front","back","logo"})for(auto ext:{".png",".jpg",".bmp"})store().remove((prefix(e)+"-"+side+ext).c_str());
    return true;
}
std::string image_path(const Entry& e,const char* side,bool verified){
    CardGuard guard;if(!guard)return {};
    if(strcmp(side,"front")&&strcmp(side,"back")&&strcmp(side,"logo"))return {};
    record_mirror::Access lease(store());std::vector<Entry> entries;if(!lease||!index_read(entries))return {};
    auto it=find(entries,e);if(it==entries.end()||(it->sensitive&&!verified))return {};
    for(auto ext:{".png",".jpg",".bmp"}){
        auto p=prefix(e)+"-"+side+ext;auto f=store().open(p.c_str(),FILE_READ);
        if(f&&f.size()>0&&f.size()<=512*1024)return std::string("I:")+p;
    }
    return {};
}
static ImportResult import_impl(const char* path,bool cancellable=false,bool (*cancel)(void*)=nullptr,void* context=nullptr){
    CardGuard guard;ImportResult result;if(!guard)return result;std::vector<Entry> entries;
    auto cancelled=[&](){return (cancellable&&import_cancelled.load(std::memory_order_acquire))||(cancel&&cancel(context));};
    if(cancelled())return result;
    if(!folders()||!index_read(entries))return result;
    auto f=SD.open(path,FILE_READ);if(!f||f.size()>512*1024)return result;
    Row header,r;Csv state;
    // Catima v2 has version, groups, then cards, then group associations.
    while((state=row(f,header))==Csv::Row){
        if(cancelled())return result;
        if(!header.empty()&&header[0].compare(0,3,"\xef\xbb\xbf")==0)header[0].erase(0,3);
        if(column(header,"store")>=0&&column(header,"cardid")>=0)break;
    }
    if(state!=Csv::Row)return result;
    int name=column(header,"store"),number=column(header,"cardid"),barcode=column(header,"barcodeid"),type=column(header,"barcodetype"),note=column(header,"note"),color=column(header,"headercolor"),favorite=column(header,"starstatus"),expiry=column(header,"expiry"),encoding=column(header,"barcodeencoding"),source_id=column(header,"_id");
    while((state=row(f,r))==Csv::Row){
        if(cancelled())return result;
        if(r.size()==1&&r[0].empty())break;
        Card c;c.entry.name=get(r,name);c.number=get(r,number);c.barcode=get(r,barcode);c.type=get(r,type);if(c.type.empty())c.type="NONE";
        if(c.barcode.empty()&&c.type!="NONE")c.barcode=c.number;
        auto enc=get(r,encoding);if(!enc.empty())c.encoding=enc;
        c.note=get(r,note);c.expiry=get(r,expiry);c.entry.favorite=get(r,favorite)=="1";
        auto col=get(r,color);if(!col.empty()){char* end=nullptr;long long n=strtoll(col.c_str(),&end,10);if(!*end)c.entry.color=uint32_t(n)&0xffffff;}
        if(!card_valid(c)){++result.skipped;continue;}
        bool duplicate=false;
        for(const auto& e:entries)if(e.name==c.entry.name){
            // Do not read or reveal sensitive details during import.
            if(e.sensitive){duplicate=true;break;}Card existing;if(detail_read(e,existing)&&existing.number==c.number&&existing.barcode==c.barcode&&existing.type==c.type){duplicate=true;break;}
        }
        if(duplicate||entries.size()>=max_cards){++result.skipped;continue;}
        if(cancelled()||!add(c,entries))return result;
        ++result.added;
        auto id=get(r,source_id);
        if(!id.empty()&&id.size()<=10&&std::all_of(id.begin(),id.end(),[](char ch){return ch>='0'&&ch<='9';})){
            std::string dir=path;auto slash=dir.rfind('/');dir=slash==dir.npos?"":dir.substr(0,slash+1);
            for(unsigned i=0;i<3;++i){if(cancelled())return result;const char* catima_sides[]={"front","back","icon"};const char* wallet_sides[]={"front","back","logo"};
                auto source=dir+"card_"+id+"_"+catima_sides[i]+".png";
                if(SD.exists(source.c_str())&&!import_image(c.entry,source,wallet_sides[i]))++result.images_skipped;
            }
        }
    }
    result.ok=state!=Csv::Error&&!cancelled();return result;
}
ImportResult import_catima(const char* path,bool (*cancel)(void*),void* context){
    record_mirror::Access lease(store(),true);return lease?import_impl(path,false,cancel,context):ImportResult{};
}
namespace {
std::atomic<unsigned> import_state{0}; // idle, queued/running, completed
ImportResult last_import;
bool import_job(const char*,const void*,size_t){
    InternalFlashLease lease;if(!lease||!store().mount())return false;
    last_import=import_impl("/IDWallet/import/catima.csv",true);
    return last_import.ok;
}
void import_complete(bool success){
    if(!success)last_import.ok=false;
    import_state.store(2,std::memory_order_release);
}
}
bool import_request(){
    unsigned expected=0;
    if(!import_state.compare_exchange_strong(expected,1))return false;
    last_import={};import_cancelled.store(false,std::memory_order_release);
    auto generation=storage_stats().media_generation;
    if(!storage_submit_sensitive_maintenance_owned(storage_allocate(1),1,import_job,generation,import_complete)){
        import_state.store(0);return false;
    }
    return true;
}
bool import_running(){return import_state.load(std::memory_order_acquire)==1;}
void import_cancel(){if(import_running())import_cancelled.store(true,std::memory_order_release);}
bool import_take_result(ImportResult& r){
    if(import_state.load(std::memory_order_acquire)!=2)return false;
    r=last_import;import_state.store(0,std::memory_order_release);return true;
}
}

