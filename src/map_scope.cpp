#include <atomic>
#include <cctype>
#include "map_scope.h"
#include "waypoint_groups.h"
#include "car_history.h"
#include "map_profile_config.h"
#include "map_archive.h"
#include "pmtiles_reader.h"
#include "storage_manager.h"
#include "crash_history.h"
#include "diagnostic_log.h"
#include "tool_policy.h"
#include "data_format.h"
#include "map_data_probe.h"
#include "map_overlay.h"
#include <cstdlib>
#include <new>
#include <SD.h>
#include "flash_preferences.h"
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <initializer_list>
#include <string>
namespace maps {
namespace {
bool segment(const char* p,size_t n){
    if(!n||n>=80||(n==1&&p[0]=='.')||(n==2&&p[0]=='.'&&p[1]=='.'))return false;
    for(size_t i=0;i<n;++i){unsigned c=static_cast<unsigned char>(p[i]);if(c<32||c==127||c=='\\'||c==':'||c=='*'||c=='?'||c=='"'||c=='<'||c=='>'||c=='|')return false;}
    return p[n-1]!='.'&&p[n-1]!=' ';
}
bool ends(const char* p,const char* s){size_t n=std::strlen(p),m=std::strlen(s);return n>=m&&!std::strcmp(p+n-m,s);}
bool numeric_zoom(const char* name){if(!*name)return false;unsigned z=0;for(;*name;++name){if(*name<'0'||*name>'9')return false;z=z*10+unsigned(*name-'0');if(z>18)return false;}return true;}
bool join(const char* parent,const char* name,char* out){const int n=std::snprintf(out,scope_path_capacity,"%s/%s",parent,name);return n>0&&size_t(n)<scope_path_capacity;}
template<typename F> bool children(const char* folder,F& fn){
    return storage_visit_directory(folder,[](const char* name,bool directory,void* context){
        return (*static_cast<F*>(context))(name,directory);
    },&fn);
}
// Hidden journals, transaction files and physical split chunks are not
// logical datasets. Everything else can be inspected, regardless of suffix.
bool logical_file(const char* name){
    if(!name||!*name||*name=='.'||ends(name,".secure-old")||ends(name,".secure-part")||ends(name,".part")||ends(name,".tmp"))return false;
    const char* ext=std::strrchr(name,'.');
    if(ext&&ext-name>=8&&!std::memcmp(ext-8,".pmtiles",8)&&std::strlen(ext)==4&&std::isdigit(static_cast<unsigned char>(ext[1]))&&std::isdigit(static_cast<unsigned char>(ext[2]))&&std::isdigit(static_cast<unsigned char>(ext[3])))return false;
    return true;
}
void add_layer(ScopedCatalog& out,const char* path,bool primary){
    if(!logical_file(std::strrchr(path,'/')+1))return;
    char normalized[scope_path_capacity];size_t n=std::strlen(path);
    if(ends(path,".pmtiles.parts"))n-=6;
    std::memcpy(normalized,path,n);normalized[n]=0;
    for(unsigned i=0;i<out.count;++i)if(!std::strcmp(out.layers[i].path,normalized)){out.layers[i].primary|=primary;return;}
    if(out.count==scoped_limit){out.truncated=true;return;}
    auto& item=out.layers[out.count++];item=ScopedLayer{};std::memcpy(item.path,normalized,n+1);item.kind=LayerKind::Unknown;item.primary=primary;
}
void mark_skipped(ScopedLayer& item,FileIssue issue){
    item.issue=issue;
    CALLISTO_LOG(ToolId::Map,Warning,MapFileSkipped,0,uint8_t(issue));
}
// Called after directory enumeration has closed all directory handles.
void inspect_layer(ScopedLayer& item,uint8_t* probe,bool headers){
    using data_format::Type;
    Type type=Type::Unknown;
    auto f=SD.open(item.path,FILE_READ);
    if(f){
        bool readable=false;type=probe_data_file(f,probe,readable);f.close();
        if(!readable){mark_skipped(item,FileIssue::Unavailable);return;}
    }else if(valid_archive_path(item.path)){
        // A virtual archive is identified by the manifest AND actual PMTiles
        // header, never by the .parts filename alone.
        char manifest[scope_path_capacity+8];std::snprintf(manifest,sizeof(manifest),"%s.parts",item.path);
        auto m=SD.open(manifest,FILE_READ);
        if(!m){mark_skipped(item,FileIssue::Unavailable);return;}
        size_t n=std::min<size_t>(data_format::probe_limit,m.size());
        if(m.read(probe,n)==n)type=data_format::identify(probe,n);m.close();
        if(type!=Type::SplitArchive){mark_skipped(item,FileIssue::InvalidData);return;}
    }else{mark_skipped(item,FileIssue::Unavailable);return;}
    if(in_folder(item.path,track_data_root)&&type!=Type::GPX&&type!=Type::NativeTrack){mark_skipped(item,type==Type::Unknown?FileIssue::UnknownFormat:FileIssue::WrongLocation);return;}
    if(type==Type::PMTiles||type==Type::SplitArchive){
        if(!valid_archive_read_path(item.path)){mark_skipped(item,FileIssue::WrongLocation);return;}
        item.kind=LayerKind::Archive;
        if(headers||type==Type::SplitArchive){
            Archive archive;uint8_t raw[pmtiles::header_bytes];pmtiles::Header h;
            if(!archive.open_path(item.path)||!archive.read(0,raw,sizeof(raw))||!pmtiles::parse_header(raw,sizeof(raw),archive.size(),h)){
                mark_skipped(item,FileIssue::InvalidData);return;}
            item.tile_type=h.tile_type;
            if((h.tile_type!=1&&h.tile_type!=2)||(h.internal_compression!=1&&h.internal_compression!=2)||(h.tile_compression!=1&&h.tile_compression!=2))mark_skipped(item,FileIssue::Unsupported);
        }
        return;
    }
    switch(type){
        case Type::GPX:item.kind=LayerKind::GPX;break;
        case Type::NativeTrack:if(in_folder(item.path,track_data_root))item.kind=LayerKind::NativeTrack;else mark_skipped(item,FileIssue::WrongLocation);break;
        case Type::GeoJSON:item.kind=LayerKind::GeoJSON;break;
        case Type::KML:item.kind=LayerKind::KML;break;
        // Protected GPS readers alone may authenticate/read their datasets.
        // Never bypass a tool's sealed policy by loading a moved CSV directly.
        case Type::Waypoints:case Type::CarHistory:case Type::Protected:mark_skipped(item,FileIssue::WrongLocation);break;
        default:mark_skipped(item,FileIssue::UnknownFormat);break;
    }
}
// Pending paths use small, lazy PSRAM chunks, not the SD worker stack. At
// most 2048 folders are admitted across a scope. Only one directory is open;
// archive header reads happen after enumeration finishes.
struct PendingFolder {char path[scope_path_capacity];unsigned depth;};
struct FolderChunk {FolderChunk* previous;unsigned count;PendingFolder items[16];};
struct FolderStack {
    FolderChunk* top=nullptr;
    ~FolderStack(){while(top){auto* old=top;top=top->previous;std::free(old);}}
    bool push(const char* path,unsigned depth){
        if(!top||top->count==16){auto* mem=storage_allocate(sizeof(FolderChunk));if(!mem)return false;auto* chunk=new(mem) FolderChunk;chunk->previous=top;chunk->count=0;top=chunk;}
        auto& item=top->items[top->count++];std::strcpy(item.path,path);item.depth=depth;return true;
    }
    bool pop(PendingFolder& item){
        if(!top||!top->count)return false;
        const auto& entry=top->items[--top->count];std::strcpy(item.path,entry.path);item.depth=entry.depth;
        // Retain one small empty block for the next directory; free extra
        // blocks as the pending stack drains.
        if(!top->count&&top->previous){auto* old=top;top=top->previous;std::free(old);}return true;
    }
};
bool walk(const char* folder,bool primary,ScopedCatalog& out,unsigned& scheduled,unsigned& entries,IndexContinue keep_going){
    if(keep_going&&!keep_going())return false;
    if(scheduled>=2048||entries>=32768){out.truncated=true;return true;}
    FolderStack stack;if(!stack.push(folder,0)){out.truncated=true;return false;}++scheduled;
    PendingFolder current;
    while(stack.pop(current)){
        if(keep_going&&!keep_going())return false;
        if(entries>=32768){out.truncated=true;return true;}
        bool allocation_failed=false;
        auto visit=[&](const char* name,bool dir){
        if(keep_going&&!keep_going())return false;
        if(entries>=32768){out.truncated=true;return false;}++entries;
        if(!name||*name=='.'||!segment(name,std::strlen(name)))return true;
        char path[scope_path_capacity];if(!join(current.path,name,path)){out.truncated=true;return true;}
        if(dir){
            // Recordings are opt-in even if the entire map data root is selected.
            if(!std::strcmp(path,track_data_root)||!std::strcmp(path,waypoint_group_root)||!std::strcmp(path,car_history_root))return true;
            // The existing root XYZ tree is not a set of map folders.
            if(!std::strcmp(current.path,"/map")&&(numeric_zoom(name)||!std::strcmp(name,"inbox")))return true;
            if(current.depth>=8||scheduled>=2048){out.truncated=true;return true;}
            if(!stack.push(path,current.depth+1)){out.truncated=true;allocation_failed=true;return false;}++scheduled;
        }else add_layer(out,path,primary);
        return true;
        };
        crash_stage(CrashLane::Storage,"Enumerate collection directory");
        if(!children(current.path,visit)){
            if(storage_path_missing(current.path))out.missing=true;
            else return false; // An unreadable directory is not an empty one.
        }
        if(allocation_failed)return false;
    }
    return !keep_going||keep_going();
}
}
const char* map_folder_root(const char* path){
    if(in_folder(path,map_data_root))return map_data_root;
    if(in_folder(path,map_inbox_root))return map_inbox_root;
    if(in_folder(path,legacy_map_root))return legacy_map_root;
    return nullptr;
}
bool map_inbox_path(const char* path){return in_folder(path,map_inbox_root)||in_folder(path,"/map/inbox");}
bool map_data_path(const char* path){return valid_folder(path)&&!map_inbox_path(path);}
bool valid_folder(const char* path){
    const char* root=map_folder_root(path);if(!root||std::strlen(path)>=scope_path_capacity)return false;
    const char* p=path+std::strlen(root);
    while(*p){++p;const char* end=std::strchr(p,'/');size_t len=end?size_t(end-p):std::strlen(p);if(!segment(p,len))return false;p+=len;}
    return true;
}
bool valid_archive_path(const char* path){
    return valid_folder(path)&&std::strcmp(path,map_folder_root(path))&&ends(path,".pmtiles")&&std::strlen(std::strrchr(path,'/')+1)>8;
}
bool valid_archive_read_path(const char* path){
    return valid_folder(path)&&std::strcmp(path,map_folder_root(path))&&
        !in_folder(path,waypoint_group_root)&&!in_folder(path,car_history_root)&&!in_folder(path,track_data_root);
}
bool in_folder(const char* path,const char* folder){if(!path||!folder)return false;size_t n=std::strlen(folder);return !std::strncmp(path,folder,n)&&(path[n]==0||path[n]=='/');}
bool valid_scope(const Scope& s){
    if((s.version!=1&&s.version!=2)||s.count>additional_limit||unsigned(s.basemap)>unsigned(BasemapPreference::Hybrid)||unsigned(s.overlap)>unsigned(OverlapPreference::Coverage))return false;
    if(!std::memchr(s.primary,0,sizeof(s.primary)))return false;
    if(s.version==2&&!s.primary[0])return s.count==0;
    if(!valid_folder(s.primary)||(s.version==2&&!map_data_path(s.primary)))return false;
    for(unsigned i=0;i<s.count;++i){
        if(!std::memchr(s.additional[i],0,sizeof(s.additional[i]))||!valid_folder(s.additional[i])||(s.version==2&&!map_data_path(s.additional[i]))||!std::strcmp(s.primary,s.additional[i]))return false;
        for(unsigned j=0;j<i;++j)if(!std::strcmp(s.additional[i],s.additional[j]))return false;
    }return true;
}
unsigned collection_count(const Scope& s){return s.primary[0]?1+s.count:0;}
const char* collection_path(const Scope& s,unsigned i){return i<collection_count(s)?(i?s.additional[i-1]:s.primary):nullptr;}
bool collection_selected(const Scope& s,const char* path){
    if(!path)return false;for(unsigned i=0;i<collection_count(s);++i)if(!std::strcmp(collection_path(s,i),path))return true;return false;
}
bool collection_path_covers(const char* selection,const char* path){
    if(!in_folder(path,selection))return false;
    for(const char* root:{track_data_root,waypoint_group_root,car_history_root})
        if(in_folder(path,root)&&!in_folder(selection,root))return false;
    return true;
}
bool collection_covers(const Scope& s,const char* path){
    for(unsigned i=0;i<collection_count(s);++i)if(collection_path_covers(collection_path(s,i),path))return true;
    return false;
}
void clear_collections(Scope& s){s.version=2;s.count=0;std::memset(s.primary,0,sizeof(s.primary));std::memset(s.additional,0,sizeof(s.additional));if(s.overlap==OverlapPreference::Primary)s.overlap=OverlapPreference::Coverage;}
bool remove_collections_under(Scope& s,const char* root){
    if(!root||!valid_scope(s))return false;
    const unsigned n=collection_count(s);unsigned kept=0;
    for(unsigned i=0;i<n;++i){
        const char* path=i?s.additional[i-1]:s.primary;
        if(in_folder(path,root))continue;
        char* dest=kept?s.additional[kept-1]:s.primary;
        if(dest!=path)std::memcpy(dest,path,scope_path_capacity);
        ++kept;
    }
    if(kept==n)return false;
    if(!kept)clear_collections(s);
    else {s.count=kept-1;for(unsigned i=s.count;i<additional_limit;++i)std::memset(s.additional[i],0,scope_path_capacity);}
    return true;
}
bool set_collection(Scope& s,const char* path,bool enabled){
    if(!map_data_path(path)||!valid_scope(s))return false;
    unsigned n=collection_count(s),i=0;while(i<n&&std::strcmp(collection_path(s,i),path))++i;
    if(enabled&&i==n&&n>=collection_limit)return false;
    if(s.version==1){for(unsigned j=0;j<n;++j)if(!map_data_path(collection_path(s,j)))return false;s.version=2;if(s.overlap==OverlapPreference::Primary)s.overlap=OverlapPreference::Coverage;}
    if(enabled){if(i==n){if(!n)std::snprintf(s.primary,sizeof(s.primary),"%s",path);else std::snprintf(s.additional[s.count++],scope_path_capacity,"%s",path);}return true;}
    if(i==n)return true;
    if(!i){if(s.count)std::memcpy(s.primary,s.additional[0],scope_path_capacity);else{s.primary[0]=0;return true;}}
    if(s.count){unsigned j=i?i-1:0;for(;j+1<s.count;++j)std::memcpy(s.additional[j],s.additional[j+1],scope_path_capacity);std::memset(s.additional[--s.count],0,scope_path_capacity);}
    return true;
}
namespace {
struct SettingsHeader {uint32_t magic=0x4d415031;uint32_t size=0;uint32_t checksum=0;Scope scope;char name[profile_name_capacity]{};};
uint32_t checksum(const uint8_t* p,size_t n){uint32_t h=2166136261u;for(size_t i=0;i<n;++i)h=(h^p[i])*16777619u;return h;}
// Store only selected paths, not the fixed-size scope and entire provider
// configuration. Bind to the underlying settings snapshot so a later full
// profile commit supersedes an older selection atomically.
enum class CollectionBase:uint8_t { Empty,Legacy,Combined };
struct CollectionHeader {
    uint32_t magic,base,checksum;
    uint8_t kind,version,basemap,overlap,count,reserved[3];
};
constexpr uint32_t collections_magic=0x434f4c31;
constexpr size_t collections_max=sizeof(CollectionHeader)+collection_limit*scope_path_capacity;
uint8_t* read_collections(FlashPreferences& p,size_t& n){
    n=p.getBytesLength("collections");
    if(n<sizeof(CollectionHeader)||n>collections_max)return nullptr;
    auto* bytes=static_cast<uint8_t*>(storage_allocate(n));if(!bytes)return nullptr;
    if(p.getBytes("collections",bytes,n)!=n){std::free(bytes);return nullptr;}
    auto& h=*reinterpret_cast<CollectionHeader*>(bytes);auto expected=h.checksum;h.checksum=0;
    const bool valid=h.magic==collections_magic&&h.kind<=uint8_t(CollectionBase::Combined)&&h.count<=collection_limit&&checksum(bytes,n)==expected;
    h.checksum=expected;if(!valid){std::free(bytes);return nullptr;}return bytes;
}
bool restore_collections(FlashPreferences& p,CollectionBase kind,uint32_t base,Scope& out,bool* invalid=nullptr){
    if(invalid)*invalid=false;
    size_t n=0;auto* bytes=read_collections(p,n);if(!bytes){if(invalid)*invalid=p.isKey("collections")||!p.good();return false;}
    const auto& h=*reinterpret_cast<const CollectionHeader*>(bytes);
    if(h.kind!=uint8_t(kind)||h.base!=base){std::free(bytes);return false;}
    auto* tmp=static_cast<Scope*>(storage_allocate(sizeof(Scope)));if(!tmp){if(invalid)*invalid=true;std::free(bytes);return false;}
    new(tmp) Scope;clear_collections(*tmp);tmp->version=h.version;tmp->basemap=BasemapPreference(h.basemap);tmp->overlap=OverlapPreference(h.overlap);
    size_t pos=sizeof(h);bool ok=true;
    for(unsigned i=0;i<h.count;++i){
        if(pos>=n){ok=false;break;}
        auto* end=static_cast<const uint8_t*>(std::memchr(bytes+pos,0,n-pos));
        if(!end||size_t(end-(bytes+pos))>=scope_path_capacity||end==bytes+pos){ok=false;break;}
        size_t len=size_t(end-(bytes+pos))+1;
        std::memcpy(i?tmp->additional[i-1]:tmp->primary,bytes+pos,len);pos+=len;
    }
    tmp->count=h.count?h.count-1:0;
    ok=ok&&pos==n&&valid_scope(*tmp);if(ok)out=*tmp;else if(invalid)*invalid=true;
    std::free(tmp);std::free(bytes);return ok;
}
bool read_record(const char* key,Scope* scope,LayerRules* rules,char* name,size_t cap,MapProfileConfig* config=nullptr,bool* extended=nullptr,uint32_t* identity=nullptr);
bool write_record(const char* key,const char* name,const Scope& scope,const LayerRules& rules,const MapProfileConfig* config=nullptr);
}
bool load_scope(Scope& s){
    if(read_record("settings",&s,nullptr,nullptr,0))return true;
    // Reset in place instead of assigning a 1.5 KiB aggregate temporary on
    // the UI or storage stack when a legacy/unconfigured record is read.
    auto reset=[&]{s.version=1;s.count=0;s.basemap=BasemapPreference::Vector;s.overlap=OverlapPreference::Priority;
        std::memset(s.primary,0,sizeof(s.primary));std::strcpy(s.primary,legacy_map_root);std::memset(s.additional,0,sizeof(s.additional));};
    reset();FlashPreferences p;if(!p.begin("map-catalog",true))return false;
    if(p.isKey("settings")||!p.good())return false; // never silently fall back from a damaged active profile
    bool ok=p.getBytesLength("scope")==sizeof(s)&&p.getBytes("scope",&s,sizeof(s))==sizeof(s)&&valid_scope(s);
    const bool legacy=p.isKey("scope");
    if(ok){bool invalid=false;restore_collections(p,CollectionBase::Legacy,checksum(reinterpret_cast<const uint8_t*>(&s),sizeof(s)),s,&invalid);if(invalid)ok=false;}
    else {reset();if(!legacy&&!p.isKey("settings"))ok=restore_collections(p,CollectionBase::Empty,0,s);}
    p.end();return ok;
}
bool save_scope(const Scope& s){
    if(!valid_scope(s))return false;FlashPreferences p;if(!p.begin("map-catalog",false))return false;
    bool ok=p.putBytes("scope",&s,sizeof(s))==sizeof(s);if(ok&&!p.isKey("settings")&&p.isKey("collections"))p.remove("collections");p.end();return ok;
}
namespace {
struct LegacyRule {char path[scope_path_capacity];uint8_t priority;bool enabled;};
bool valid_rule(const LayerRule& r){return std::memchr(r.path,0,sizeof(r.path))&&map_data_path(r.path)&&std::strcmp(r.path,map_folder_root(r.path))&&r.priority<=100&&unsigned(r.role)<=unsigned(SourceRole::RasterOverlay)&&r.group<=4&&r.opacity<=100&&r.min_zoom<=r.max_zoom&&r.max_zoom<=18;}
bool valid_rules(const LayerRules& r){if(r.version!=2||r.count>scoped_limit)return false;for(unsigned i=0;i<r.count;++i){if(!valid_rule(r.items[i]))return false;for(unsigned j=0;j<i;++j)if(!std::strcmp(r.items[i].path,r.items[j].path))return false;}return true;}
bool decode_rules(const uint8_t* bytes,size_t n,LayerRules* out){
    if(n<2||bytes[1]>scoped_limit)return false;
    const unsigned count=bytes[1];const bool old=bytes[0]==1;
    if((!old&&bytes[0]!=2)||n!=2+count*(old?sizeof(LegacyRule):sizeof(LayerRule)))return false;
    for(unsigned i=0;i<count;++i){
        LayerRule rule{};
        if(old){LegacyRule legacy{};std::memcpy(&legacy,bytes+2+i*sizeof(legacy),sizeof(legacy));std::memcpy(rule.path,legacy.path,sizeof(rule.path));rule.priority=legacy.priority;rule.enabled=legacy.enabled;}
        else std::memcpy(&rule,bytes+2+i*sizeof(rule),sizeof(rule));
        if(!valid_rule(rule))return false;
        for(unsigned j=0;j<i;++j){const auto* prev=bytes+2+j*(old?sizeof(LegacyRule):sizeof(LayerRule));if(!std::strcmp(reinterpret_cast<const char*>(prev),rule.path))return false;}
        if(out)out->items[i]=rule;
    }
    if(out){out->version=2;out->count=count;}return true;
}
}
bool load_layer_rules(LayerRules& r){
    if(read_record("settings",nullptr,&r,nullptr,0))return true;
    r.count=0;r.version=2;FlashPreferences p;if(!p.begin("map-catalog",true))return false;
    const size_t n=p.getBytesLength("rules");auto* buf=n>=2&&n<=sizeof(r)?static_cast<uint8_t*>(storage_allocate(n)):nullptr;
    bool ok=buf&&p.getBytes("rules",buf,n)==n&&decode_rules(buf,n,&r);
    std::free(buf);p.end();if(!ok)r.count=0;return ok;
}
bool save_layer_rules(const LayerRules& r){
    if(!valid_rules(r))return false;FlashPreferences p;if(!p.begin("map-catalog",false))return false;
    size_t n=offsetof(LayerRules,items)+size_t(r.count)*sizeof(LayerRule);
    bool ok=p.putBytes("rules",&r,n)==n;p.end();return ok;
}
namespace {
bool valid_profile_name(const char* n){
    if(!n||!*n||std::strlen(n)>=profile_name_capacity)return false;
    for(;*n;++n)if(static_cast<unsigned char>(*n)<32||static_cast<unsigned char>(*n)==127)return false;
    return true;
}
bool read_record(const char* key,Scope* scope,LayerRules* rules,char* name,size_t cap,MapProfileConfig* config,bool* extended,uint32_t* identity){
    if(extended)*extended=false;
    FlashPreferences p;if(!p.begin("map-catalog",true))return false;
    const size_t n=p.getBytesLength(key);
    const size_t min=sizeof(SettingsHeader)+offsetof(LayerRules,items);
    if(n<min||n>sizeof(SettingsHeader)+sizeof(LayerRules)+sizeof(MapProfileConfig)){p.end();return false;}
    auto* buf=static_cast<uint8_t*>(storage_allocate(n));if(!buf){p.end();return false;}
    bool ok=p.getBytes(key,buf,n)==n;p.end();
    if(!ok){std::free(buf);return false;}
    auto* h=reinterpret_cast<SettingsHeader*>(buf);
    auto* r=buf+sizeof(SettingsHeader);
    size_t rule_size=n-sizeof(SettingsHeader);bool old_full=h->magic==0x4d415032,full=old_full||h->magic==0x4d415033;
    // MAP2 ended after graph[]. Preserve its native alignment and original
    // checksum while defaulting the appended Search Provider to offline.
    constexpr size_t align=alignof(MapProfileConfig);
    constexpr size_t old_size=(offsetof(MapProfileConfig,remote_search)+align-1)&~(align-1);
    const size_t config_size=old_full?old_size:sizeof(MapProfileConfig);
    MapProfileConfig* extra=nullptr;
    if(ok&&full){if(rule_size<config_size+2)ok=false;else{
        rule_size-=config_size;extra=static_cast<MapProfileConfig*>(storage_allocate(sizeof(MapProfileConfig)));
        if(!extra)ok=false;else{
            new(extra) MapProfileConfig{};std::memcpy(extra,r+rule_size,config_size);
            if(old_full){if(extra->version!=1)ok=false;extra->version=2;extra->remote_search=RemoteSearchConfig{};}
            if(extra->routing.version==1){extra->routing.version=2;extra->routing.protocol=RouteProtocol::Callisto;}
            if(!valid_profile_config(*extra))ok=false;
        }
    }}
    if(ok){
        const uint32_t expected=h->checksum;h->checksum=0;
        ok=(full||h->magic==0x4d415031)&&h->size==n&&checksum(buf,n)==expected&&valid_scope(h->scope)&&
            decode_rules(r,rule_size,nullptr)&&std::memchr(h->name,0,sizeof(h->name));
        if(ok&&identity)*identity=expected;
        if(ok&&scope&&!std::strcmp(key,"settings")){
            FlashPreferences selected;if(selected.begin("map-catalog",true)){
                bool invalid=false;restore_collections(selected,CollectionBase::Combined,expected,h->scope,&invalid);selected.end();if(invalid)ok=false;
            }else ok=false;
        }
    }
    if(ok){if(scope)*scope=h->scope;if(rules)decode_rules(r,rule_size,rules);if(extended)*extended=full;if(config&&full)*config=*extra;
        if(name&&cap)std::snprintf(name,cap,"%s",h->name);}
    std::free(extra);std::free(buf);return ok;
}
bool write_record(const char* key,const char* name,const Scope& scope,const LayerRules& rules,const MapProfileConfig* config){
    if(!valid_scope(scope)||!valid_rules(rules)||(config&&!valid_profile_config(*config)))return false;
    const size_t rule_bytes=offsetof(LayerRules,items)+size_t(rules.count)*sizeof(LayerRule),n=sizeof(SettingsHeader)+rule_bytes+(config?sizeof(*config):0);
    auto* buf=static_cast<uint8_t*>(storage_allocate(n));if(!buf)return false;
    std::memset(buf,0,n);auto* h=new(buf) SettingsHeader{};h->scope=scope;h->size=n;
    if(name)std::snprintf(h->name,sizeof(h->name),"%s",name);
    std::memcpy(buf+sizeof(SettingsHeader),&rules,rule_bytes);if(config){h->magic=0x4d415033;std::memcpy(buf+sizeof(SettingsHeader)+rule_bytes,config,sizeof(*config));}h->checksum=checksum(buf,n);
    FlashPreferences p;bool ok=p.begin("map-catalog",false);
    if(ok){
        if(!std::strcmp(key,"settings")){
            // A full update may deliberately restore the old base scope.
            // Change the otherwise-unused active-record name if its checksum
            // would match a pending compact override; the old override then
            // becomes invalid at the same instant as the new full commit.
            size_t len=0;auto* old=read_collections(p,len);
            if(old){
                auto& binding=*reinterpret_cast<CollectionHeader*>(old);
                if(binding.kind==uint8_t(CollectionBase::Combined)&&h->checksum==binding.base){
                    std::snprintf(h->name,sizeof(h->name),"active-%08lx",static_cast<unsigned long>(binding.base));
                    h->checksum=0;h->checksum=checksum(buf,n);
                    if(h->checksum==binding.base){h->name[0]='!';h->checksum=0;h->checksum=checksum(buf,n);}
                }
                std::free(old);
            }
        }
        ok=p.putBytes(key,buf,n)==n;
        // Stale overrides are already ignored by binding, even if cleanup fails.
        if(ok&&!std::strcmp(key,"settings")&&p.isKey("collections"))p.remove("collections");
        p.end();
    }
    std::free(buf);return ok;
}
void profile_key(unsigned slot,char* key){std::snprintf(key,12,"profile%u",slot);}
}
bool load_map_settings(Scope& scope,LayerRules& rules){
    if(read_record("settings",&scope,&rules,nullptr,0))return true;
    FlashPreferences p;if(!p.begin("map-catalog",true)||p.isKey("settings"))return false;
    const bool scope_present=p.isKey("scope")||p.isKey("collections");const bool rules_present=p.isKey("rules");if(!p.good())return false;
    const bool scope_ok=load_scope(scope),rules_ok=load_layer_rules(rules);
    if((scope_present&&!scope_ok)||(rules_present&&!rules_ok))return false;
    if(!scope_ok)clear_collections(scope);return true;
}
bool save_map_collections(const Scope& scope){
    if(!valid_scope(scope))return false;
    FlashPreferences p;if(!p.begin("map-catalog",false))return false;
    CollectionBase kind=CollectionBase::Empty;uint32_t base=0;
    if(p.isKey("settings")){
        if(!read_record("settings",nullptr,nullptr,nullptr,0,nullptr,nullptr,&base)){p.end();return false;}
        kind=CollectionBase::Combined;
    }else if(p.isKey("scope")){
        auto* old=static_cast<Scope*>(storage_allocate(sizeof(Scope)));if(!old){p.end();return false;}
        bool ok=p.getBytesLength("scope")==sizeof(Scope)&&p.getBytes("scope",old,sizeof(Scope))==sizeof(Scope)&&valid_scope(*old);
        if(ok)base=checksum(reinterpret_cast<const uint8_t*>(old),sizeof(Scope));std::free(old);
        if(!ok){p.end();return false;}kind=CollectionBase::Legacy;
    }
    size_t n=sizeof(CollectionHeader);for(unsigned i=0;i<collection_count(scope);++i)n+=std::strlen(collection_path(scope,i))+1;
    auto* bytes=static_cast<uint8_t*>(storage_allocate(n));if(!bytes){p.end();return false;}
    std::memset(bytes,0,n);auto* h=new(bytes) CollectionHeader{};
    h->magic=collections_magic;h->base=base;h->kind=uint8_t(kind);h->version=scope.version;
    h->basemap=uint8_t(scope.basemap);h->overlap=uint8_t(scope.overlap);h->count=collection_count(scope);
    size_t pos=sizeof(*h);for(unsigned i=0;i<h->count;++i){auto* path=collection_path(scope,i);size_t len=std::strlen(path)+1;std::memcpy(bytes+pos,path,len);pos+=len;}
    h->checksum=checksum(bytes,n);
    size_t previous_size=0;auto* previous=read_collections(p,previous_size);
    const bool unchanged=previous&&previous_size==n&&!std::memcmp(previous,bytes,n);
    std::free(previous);bool ok=unchanged||p.putBytes("collections",bytes,n)==n;
    std::free(bytes);p.end();return ok;
}
bool recover_map_collections(bool all,bool waypoint_groups){
    Scope scope;
    if(!load_scope(scope))return false;
    const char* root=waypoint_groups?waypoint_group_root:track_data_root;
    if(all)clear_collections(scope);else if(!remove_collections_under(scope,root))return true;
    if(!save_map_collections(scope))return false;
    notify_map_change(map_data_root);return true;
}
bool save_map_settings(const Scope& scope,const LayerRules& rules){
    // The provider configuration is too large for a low-water UI stack.
    auto* config=static_cast<MapProfileConfig*>(storage_allocate(sizeof(MapProfileConfig)));if(!config)return false;
    new(config) MapProfileConfig{};bool full=false;
    bool readable=read_record("settings",nullptr,nullptr,nullptr,0,config,&full);
    // Never discard an existing profile simply because it could not be read.
    FlashPreferences p;bool known=p.begin("map-catalog",true);const bool exists=known&&p.isKey("settings");p.end();
    bool ok=known&&p.good()&&(!exists||readable)&&write_record("settings",nullptr,scope,rules,full?config:nullptr);
    std::free(config);return ok;
}
bool valid_profile_config(const MapProfileConfig& c){
    if(c.version!=2||!valid_online_config(c.online)||!valid_delegated_route_config(c.routing)||!valid_remote_search_config(c.remote_search)||c.engine>2||c.travel>3)return false;
    const uint8_t flags[]={c.avoid,c.trails,c.fallback,c.auto_recalc,c.zoom,c.coords,c.level,c.search,c.dest,c.recenter,c.doubletap,c.follow};
    for(auto f:flags)if(f>1)return false;
    if(!std::memchr(c.graph,0,sizeof(c.graph))||!in_folder(c.graph,"/maps/index/routing")||std::strstr(c.graph,".."))return false;
    if(!valid_map_auth(c.download.auth)||!std::memchr(c.download.url,0,sizeof(c.download.url))||!std::memchr(c.download.destination,0,sizeof(c.download.destination)))return false;
    return (!c.download.url[0]&&!c.download.destination[0]&&!map_auth_active(c.download.auth))||valid_download_request(c.download);
}
bool load_active_profile_config(MapProfileConfig& c){bool full=false;return read_record("settings",nullptr,nullptr,nullptr,0,&c,&full)&&full;}
bool map_active_config_fallback_allowed(){
    FlashPreferences p;if(!p.begin("map-catalog",true))return false;const bool exists=p.isKey("settings");if(!p.good())return false;
    if(!exists)return true;bool full=false;return read_record("settings",nullptr,nullptr,nullptr,0,nullptr,&full)&&!full;
}
bool apply_full_map_profile(const Scope& s,const LayerRules& r,const MapProfileConfig& c){return write_record("settings",nullptr,s,r,&c);}
bool save_active_profile_config(const MapProfileConfig& c){
    auto* r=static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));if(!r)return false;new(r) LayerRules{};
    auto scope=map_config_scratch<Scope>();if(!scope){std::free(r);return false;}
    // A failed/corrupt combined record must not be overwritten with empty
    // collections when saving download or provider settings.
    FlashPreferences p;if(!p.begin("map-catalog",false)){std::free(r);return false;}
    const bool exists=p.isKey("settings");p.end();
    if(exists){
        if(!read_record("settings",scope.get(),r,nullptr,0)){std::free(r);return false;}
    }else if(!load_map_settings(*scope,*r)){std::free(r);return false;}
    bool ok=apply_full_map_profile(*scope,*r,c);std::free(r);return ok;
}
bool load_full_map_profile(unsigned slot,char* name,Scope& s,LayerRules& r,MapProfileConfig& c,bool& legacy){
    if(slot>=profile_limit)return false;char key[12];profile_key(slot,key);bool full=false;
    bool ok=read_record(key,&s,&r,name,profile_name_capacity,&c,&full);legacy=!full;return ok;
}
bool save_full_map_profile(unsigned slot,const char* name,const Scope& s,const LayerRules& r,const MapProfileConfig& c){
    if(slot>=profile_limit||!valid_profile_name(name))return false;char key[12];profile_key(slot,key);return write_record(key,name,s,r,&c);
}
bool rename_full_map_profile(unsigned slot,const char* name){
    auto* r=static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));if(!r)return false;new(r) LayerRules{};
    auto s=map_config_scratch<Scope>();auto c=map_config_scratch<MapProfileConfig>();bool legacy=false;char old[profile_name_capacity]{};
    bool ok=s&&c&&load_full_map_profile(slot,old,*s,*r,*c,legacy)&&(legacy?save_map_profile(slot,name,*s,*r):save_full_map_profile(slot,name,*s,*r,*c));std::free(r);return ok;
}
bool save_map_profile(unsigned slot,const char* name,const Scope& scope,const LayerRules& rules){
    if(slot>=profile_limit||!valid_profile_name(name))return false;char key[12];profile_key(slot,key);return write_record(key,name,scope,rules);
}
bool load_map_profile(unsigned slot,char* name,Scope& scope,LayerRules& rules){
    if(slot>=profile_limit)return false;char key[12];profile_key(slot,key);return read_record(key,&scope,&rules,name,profile_name_capacity);
}
bool map_profile_name(unsigned slot,char* name,size_t capacity){
    if(slot>=profile_limit)return false;char key[12];profile_key(slot,key);return read_record(key,nullptr,nullptr,name,capacity);
}
bool delete_map_profile(unsigned slot){
    if(slot>=profile_limit)return false;char key[12];profile_key(slot,key);FlashPreferences p;if(!p.begin("map-catalog",false))return false;bool ok=p.remove(key);p.end();return ok;
}
const char* source_role_name(SourceRole role){switch(role){case SourceRole::Base:return "Basemap";case SourceRole::VectorOverlay:return "Vector overlay";case SourceRole::RasterOverlay:return "Raster overlay";default:return "Automatic";}}
SourceRole effective_role(SourceRole role,uint8_t tile_type){
    if(role==SourceRole::VectorOverlay&&tile_type==1)return role;
    if(role==SourceRole::RasterOverlay&&tile_type==2)return role;
    return SourceRole::Base;
}
bool default_layer_rule(const LayerRule& r){return r.enabled&&!r.priority&&r.role==SourceRole::Auto&&!r.group&&r.opacity==100&&!r.order&&!r.min_zoom&&r.max_zoom==18;}
LayerRule layer_rule(const LayerRules& r,const char* path){
    for(unsigned i=0;i<r.count;++i)if(!std::strcmp(r.items[i].path,path))return r.items[i];
    LayerRule result;std::snprintf(result.path,sizeof(result.path),"%s",path);return result;
}
bool set_layer_rule(LayerRules& r,const LayerRule& rule){
    if(!valid_rule(rule))return false;
    unsigned i=0;while(i<r.count&&std::strcmp(r.items[i].path,rule.path))++i;
    if(default_layer_rule(rule)){if(i<r.count){for(unsigned j=i+1;j<r.count;++j)r.items[j-1]=r.items[j];--r.count;}return true;}
    if(i==r.count){if(r.count==scoped_limit)return false;++r.count;}r.items[i]=rule;return true;
}
bool list_folders(const char* folder,unsigned page,FolderPage& out){
    out.count=0;out.more=false;std::memset(out.names,0,sizeof(out.names));std::memset(out.files,0,sizeof(out.files));if(!valid_folder(folder)||page>1024)return false;
    if(!std::strcmp(folder,car_history_root))return car_history::list_folders(page,out);
    if(!std::strcmp(folder,waypoint_group_root)){
        auto* groups=waypoints::allocate_page();if(!groups)return false;bool ok=true;
        for(unsigned half=0;half<2;++half){if(waypoints::list(page*2+half,*groups,false)!=vault::Result::Ok){ok=false;break;}
            for(unsigned i=0;i<groups->count;++i){out.files[out.count]=true;std::snprintf(out.names[out.count++],80,"%s.csv",groups->names[i]);}out.more=groups->more;if(!groups->more)break;}
        waypoints::release_page(groups);return ok;
    }
    unsigned skip=page*folder_page_limit;
    auto add=[&](const char* name,bool dir){
        if(!name||*name=='.'||(!dir&&!logical_file(name))||!segment(name,std::strlen(name))||(!std::strcmp(folder,"/map")&&(numeric_zoom(name)||!std::strcmp(name,"inbox"))))return true;
        if(!dir&&ends(name,".pmtiles.parts")){
            char logical[scope_path_capacity];if(!join(folder,name,logical))return true;
            logical[std::strlen(logical)-6]=0;
            if(SD.exists(logical))return true;
        }
        if(skip){--skip;return true;}if(out.count==folder_page_limit){out.more=true;return false;}
        out.files[out.count]=!dir;std::snprintf(out.names[out.count],80,"%s",name);
        if(!dir&&ends(name,".pmtiles.parts"))out.names[out.count][std::strlen(name)-6]=0;
        ++out.count;
        return true;
    };
    return children(folder,add)||out.count>0;
}
bool scan_scope(const Scope& scope,ScopedCatalog& out,bool inspect_headers,IndexContinue keep_going){
    out.count=0;out.truncated=false;out.missing=false;if(!valid_scope(scope))return false;
    unsigned scheduled=0,entries=0;bool complete=true;
    auto selected=[&](const char* path,bool primary){
        if(!complete||(keep_going&&!keep_going())){complete=false;return;}
        if(in_folder(path,waypoint_group_root)||in_folder(path,car_history_root))return; // Secure waypoint groups have their own bounded cache.
        auto file=SD.open(path,FILE_READ);bool regular=file&&!file.isDirectory();file.close();
        bool virtual_archive=false;
        if(!regular&&valid_archive_path(path)){char manifest[scope_path_capacity+8];std::snprintf(manifest,sizeof(manifest),"%s.parts",path);virtual_archive=SD.exists(manifest);}
        if(regular||virtual_archive)add_layer(out,path,primary);
        else if(!walk(path,primary,out,scheduled,entries,keep_going))complete=false;
    };
    if(scope.primary[0])selected(scope.primary,scope.version==1);
    for(unsigned i=0;i<scope.count;++i){
        if(scope.primary[0]&&collection_path_covers(scope.primary,scope.additional[i]))continue;
        bool covered=false;for(unsigned j=0;j<scope.count;++j)if(i!=j&&collection_path_covers(scope.additional[j],scope.additional[i]))covered=true;
        if(!covered)selected(scope.additional[i],false);
    }
    if(keep_going&&!keep_going())return false;
    std::sort(out.layers,out.layers+out.count,[](const ScopedLayer& a,const ScopedLayer& b){return std::strcmp(a.path,b.path)<0;});
    auto* probe=out.count?static_cast<uint8_t*>(storage_allocate(data_format::probe_limit)):nullptr;
    if(out.count&&!probe){for(unsigned i=0;i<out.count;++i)mark_skipped(out.layers[i],FileIssue::Unavailable);return false;}
    for(unsigned i=0;i<out.count;++i){
        if(keep_going&&!keep_going()){std::free(probe);return false;}
        inspect_layer(out.layers[i],probe,inspect_headers);
    }
    std::free(probe);
    // Confirmed absent selections are a successful (possibly empty) scan.
    return complete&&(!keep_going||keep_going());
}
const char* file_issue_name(FileIssue issue){
    switch(issue){
        case FileIssue::UnknownFormat:return "Skipped: unrecognized format or version";
        case FileIssue::InvalidData:return "Skipped: invalid or damaged data";
        case FileIssue::Unavailable:return "Skipped: unavailable (SD, Vault or memory)";
        case FileIssue::WrongLocation:return "Skipped: dataset location or name not authorized";
        case FileIssue::Unsupported:return "Skipped: unsupported format or archive name";
        default:return "";
    }
}
bool scan_managed_collections(const Scope& scope,ScopedCatalog& out){
    if(!valid_scope(scope))return false;
    if(!scan_scope(scope,out))out.missing=true;
    GpxData* geometry=nullptr;RoutePoint* points=nullptr;
    for(unsigned i=0;i<out.count;++i){
        auto& item=out.layers[i];
        if(item.issue!=FileIssue::None||(item.kind!=LayerKind::GPX&&item.kind!=LayerKind::NativeTrack&&item.kind!=LayerKind::GeoJSON&&item.kind!=LayerKind::KML))continue;
        if(!geometry){auto* mem=storage_allocate(sizeof(GpxData));if(mem)geometry=new(mem) GpxData{};}
        if(!points)points=static_cast<RoutePoint*>(storage_allocate(route_point_limit*sizeof(RoutePoint)));
        if(!geometry||!points){mark_skipped(item,FileIssue::Unavailable);continue;}
        geometry->points=points;geometry->capacity=route_point_limit;
        auto status=load_overlay(item.path,*geometry);
        if(status!=GpxStatus::Ready)mark_skipped(item,status==GpxStatus::Unavailable?FileIssue::Unavailable:status==GpxStatus::Limit?FileIssue::Unsupported:FileIssue::InvalidData);
    }
    std::free(points);std::free(geometry);
    for(const char* root:{waypoint_group_root,car_history_root}){
        bool selected=false;for(unsigned i=0;i<collection_count(scope);++i)selected|=in_folder(collection_path(scope,i),root);
        if(!selected)continue;
        if(!tool_policy_enabled(!std::strcmp(root,waypoint_group_root)?"tool:gps/waypoints":"tool:gps/car")){out.missing=true;continue;}
        auto* page=static_cast<FolderPage*>(storage_allocate(sizeof(FolderPage)));if(!page)return false;
        for(unsigned offset=0;offset<32;++offset){
            if(!list_folders(root,offset,*page)){out.missing=true;break;}
            for(unsigned i=0;i<page->count;++i){char path[scope_path_capacity];if(!join(root,page->names[i],path)||!collection_covers(scope,path))continue;
                if(out.count==scoped_limit){out.truncated=true;break;}
                auto& row=out.layers[out.count++];row=ScopedLayer{};std::strcpy(row.path,path);row.kind=LayerKind::Unknown;
                vault::Result result=vault::Result::Invalid;
                if(!std::strcmp(root,waypoint_group_root)){
                    char group[waypoint_group_name_capacity];auto* data=waypoints::allocate();
                    if(data&&waypoints::from_path(path,group,sizeof(group)))result=waypoints::read(group,*data);
                    else if(!data)result=vault::Result::Limit;
                    waypoints::release(data);
                    if(result==vault::Result::Ok)row.kind=LayerKind::WaypointGroup;
                }else{
                    result=car_history::inspect_file(path);
                    if(result==vault::Result::Ok)row.kind=LayerKind::CarHistory;
                }
                if(result!=vault::Result::Ok)mark_skipped(row,result==vault::Result::Invalid?FileIssue::InvalidData:FileIssue::Unavailable);
            }
            if(!page->more||out.truncated)break;
            if(offset==31)out.truncated=true;
        }
        std::free(page);
        // Report noncanonical names without opening them or bypassing the
        // dataset-specific authorization boundary. Internal recovery files
        // are not independent data files.
        auto visit=[&](const char* name,bool directory){
            if(directory||!logical_file(name)||!segment(name,std::strlen(name)))return true;
            char path[scope_path_capacity];if(!join(root,name,path)||!collection_covers(scope,path))return true;
            char group[waypoint_group_name_capacity];
            if((!std::strcmp(root,waypoint_group_root)&&waypoints::from_path(path,group,sizeof(group)))||
                (std::strcmp(root,waypoint_group_root)&&car_history::valid_path(path)))return true;
            if(out.count==scoped_limit){out.truncated=true;return false;}
            auto& row=out.layers[out.count++];row=ScopedLayer{};row.kind=LayerKind::Unknown;std::strcpy(row.path,path);
            mark_skipped(row,FileIssue::WrongLocation);return true;
        };
        children(root,visit);
    }
    return true;
}
}

namespace maps {
static std::atomic<bool> map_dirty{false};
static std::atomic<uint32_t> map_revision{0};
void notify_map_change(const char* path){
    if(!path)return;
    auto under=[path](const char* root,bool subtree){
        size_t i=0;
        for(;root[i];++i)if(std::tolower(static_cast<unsigned char>(path[i]))!=root[i])return false;
        return !path[i]||(subtree&&path[i]=='/');
    };
    if(under(map_data_root,true)||under(legacy_map_root,true)||under("/maps",false)){map_dirty.store(true);map_revision.fetch_add(1); }
}
bool consume_map_change(){return map_dirty.exchange(false);}
uint32_t map_source_revision(){return map_revision.load();}
}
