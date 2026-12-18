#include "map_search_builder.h"
#include "map_search_extract.h"
#include "map_search_index.h"
#include "map_archive.h"
#include "pmtiles_reader.h"
#include "map_png_decoder.h"
#include "storage_manager.h"
#include "crash_history.h"
#include "fault_recovery.h"
#include "tool_policy.h"
#include <Arduino.h>
#include <SD.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <new>
namespace maps {
namespace {
constexpr uint32_t seed=2166136261u,magic=0x32425347u,version=1;
constexpr unsigned run_size=1024,scan_batch=128,merge_batch=1024,read_batch=128;
constexpr const char* checkpoints[]={"/maps/index/search/.gsib0","/maps/index/search/.gsib1"};
constexpr const char* raw_path="/maps/index/search/.gsib-raw",*dir_path="/maps/index/search/.gsib-dir",*blob_path="/maps/index/search/.gsib-blob";
constexpr const char* sorted_paths[]={"/maps/index/search/.gsib-a","/maps/index/search/.gsib-b"};
constexpr const char* dict_path="/maps/index/search/.gsib-dict",*post_path="/maps/index/search/.gsib-post",*output_path="/maps/index/search/.gsib-out";
constexpr const char* work_paths[]={raw_path,dir_path,blob_path,sorted_paths[0],sorted_paths[1],dict_path,post_path,output_path};
using Phase=SearchBuildPhase;
struct State{
    uint32_t magic_value=magic,format=version,sequence=0;Phase phase=Phase::Extract;uint8_t side=0;uint16_t reserved=0;
    char source[scope_path_capacity]{};uint32_t identity=0;uint64_t size=0,cursor=0;
    uint32_t tile_skip=0,tiles=0,records=0,raw=0,blob=0,pos=0,width=run_size,left=0,right=0;
    uint32_t terms=0,term_first=0,term_count=0,copy=0;char key[search_token_bytes]{};
    uint32_t checksum=0;
};
// Intermediate records are fixed little-endian on ESP32 and supported desktop hosts.
struct Raw{char word[search_token_bytes];uint32_t id,crc;};static_assert(sizeof(Raw)==40,"GSI2 spool layout");
uint32_t hash(uint32_t h,const void* data,size_t n){auto* p=static_cast<const uint8_t*>(data);while(n--)h=(h^*p++)*16777619u;return h;}
void put32(uint8_t* p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=uint8_t(v>>(i*8));}
uint32_t hnum(uint32_t h,uint32_t v){uint8_t b[4];put32(b,v);return hash(h,b,4);}
uint32_t state_crc(const State& s){return hash(seed,&s,offsetof(State,checksum));}
uint64_t base(int z){return z==32?UINT64_MAX/3:((1ULL<<(2*z))-1)/3;}
void destination(const char* source,char* out,size_t n){std::snprintf(out,n,"/maps/index/search/watch-%08lx.gsi2",(unsigned long)hash(seed,source,std::strlen(source)));}
struct FileGuard {File f;~FileGuard(){f.close();}};
bool read_at(File& f,uint32_t off,void* p,size_t n){return uint64_t(off)+n<=f.size()&&f.seek(off)&&f.read(static_cast<uint8_t*>(p),n)==n;}
bool write_exact(File& f,const void* p,size_t n){return !n||f.write(static_cast<const uint8_t*>(p),n)==n;}
// Update an existing spool at a logical checkpoint offset. A torn append may
// leave an unused tail; it is overwritten on retry and never copied to output.
File update(const char* path,uint32_t offset){
    File f;if(SD.exists(path)){
#ifdef TWATCH_SIMULATOR
        f=SD.open(path,FILE_UPDATE);
#else
        f=SD.open(path,"r+");
#endif
    }else if(!offset)f=SD.open(path,FILE_WRITE);
    if(!f||f.size()<offset||!f.seek(offset)){f.close();return File{};}return f;
}
bool write_at(const char* path,uint32_t offset,const void* p,size_t n){FileGuard g;g.f=update(path,offset);if(!g.f||!write_exact(g.f,p,n))return false;g.f.flush();return g.f.size()>=uint64_t(offset)+n;}
bool state_valid(const State& s){return s.magic_value==magic&&s.format==version&&s.sequence&&s.checksum==state_crc(s)&&
    std::memchr(s.source,0,sizeof(s.source))&&valid_archive_path(s.source)&&s.phase>=Phase::Extract&&s.phase<=Phase::Publish&&s.side<=1&&
    !s.reserved&&s.size>=127&&s.cursor<=base(32)&&s.records<=search_record_limit&&s.raw<=search_posting_limit&&s.blob<=uint64_t(s.records)*search_max_record_bytes&&
    s.tiles<=5000000&&s.tile_skip<=262144&&s.pos<=s.raw&&s.width>=run_size&&s.width<=2*search_posting_limit&&s.left<=s.raw&&s.right<=s.raw&&
    s.terms<=search_token_limit&&s.term_first<=s.raw&&s.term_count<=s.raw-s.term_first&&std::memchr(s.key,0,sizeof(s.key));}
bool load_state(State& s){bool found=false;for(auto path:checkpoints){FileGuard g;g.f=SD.open(path,FILE_READ);State v{};if(g.f&&g.f.size()==sizeof(v)&&g.f.read(reinterpret_cast<uint8_t*>(&v),sizeof(v))==sizeof(v)&&state_valid(v)&&(!found||v.sequence>s.sequence)){s=v;found=true;}}return found;}
bool save_state(State& s){if(s.sequence==UINT32_MAX)return false;++s.sequence;s.checksum=state_crc(s);const char* path=checkpoints[s.sequence&1];FileGuard g;g.f=SD.open(path,FILE_WRITE);if(!g.f||!write_exact(g.f,&s,sizeof(s)))return false;g.f.flush();if(g.f.size()!=sizeof(s))return false;g.f.close();g.f=SD.open(path,FILE_READ);State verify{};return g.f&&g.f.read(reinterpret_cast<uint8_t*>(&verify),sizeof(verify))==sizeof(verify)&&state_valid(verify)&&verify.sequence==s.sequence;}
bool remove_if(const char* p){return !SD.exists(p)||SD.remove(p);}
bool cleanup(){for(auto p:work_paths)if(!remove_if(p))return false;return remove_if(checkpoints[0])&&remove_if(checkpoints[1]);}
bool reserved_exists(){for(auto p:work_paths)if(SD.exists(p))return true;return SD.exists(checkpoints[0])||SD.exists(checkpoints[1]);}
// Re-check header, root directory and head/tail samples of the archive. This
// guards common replacements; the original must remain immutable until done.
bool inspect(Archive& archive,pmtiles::Header& h,uint32_t& identity,bool* temporary=nullptr){uint8_t sample[127];if(!archive.read(0,sample,sizeof(sample))||!pmtiles::parse_header(sample,sizeof(sample),archive.size(),h)||h.tile_type!=1||h.internal_compression<1||h.internal_compression>2||h.tile_compression<1||h.tile_compression>2)return false;
    identity=hash(seed,sample,sizeof(sample));if(!archive.read(archive.size()-sizeof(sample),sample,sizeof(sample)))return false;identity=hash(identity,sample,sizeof(sample));
    // The same source fingerprint, streamed with a small PSRAM buffer.
    // Avoid allocating the entire root directory just to hash it.
    constexpr size_t chunk=4096;auto* root=static_cast<uint8_t*>(storage_allocate(chunk));if(!root){if(temporary)*temporary=true;return false;}
    bool ok=true;for(uint64_t pos=0;pos<h.root.length;){size_t n=size_t(std::min<uint64_t>(chunk,h.root.length-pos));if(!archive.read(h.root.offset+pos,root,n)){ok=false;break;}identity=hash(identity,root,n);pos+=n;}std::free(root);return ok;}
struct Bytes{uint8_t* p=nullptr;size_t size=0;~Bytes(){std::free(p);}};
TileStatus read_payload(Archive& a,pmtiles::Range range,uint8_t compression,size_t limit,Bytes& result){
    if(!range.length||range.length>limit)return TileStatus::Invalid;auto* raw=static_cast<uint8_t*>(storage_allocate(range.length));if(!raw)return TileStatus::Retry;
    if(!a.read(range.offset,raw,range.length)){std::free(raw);return TileStatus::Invalid;}
    if(compression==1){result.p=raw;result.size=range.length;return TileStatus::Ready;}
    auto st=inflate_gzip(raw,range.length,limit,result.p,result.size,true);std::free(raw);return st;
}
struct Located {uint64_t id=0;pmtiles::Range payload{};};
TileStatus previous_tile(Archive& a,const pmtiles::Header& h,pmtiles::Range where,uint64_t floor,uint64_t ceiling,uint64_t cursor,unsigned depth,Located& result){
    if(depth>4)return TileStatus::Invalid;
    while(cursor>floor){
        Bytes data;auto st=read_payload(a,where,h.internal_compression,pmtiles::max_directory_bytes,data);if(st!=TileStatus::Ready)return st;
        size_t n=0;if(!pmtiles::directory_count(data.p,data.size,n))return TileStatus::Invalid;
        auto* entries=static_cast<pmtiles::Entry*>(storage_allocate(n*sizeof(pmtiles::Entry)));if(!entries)return TileStatus::Retry;
        size_t count=0;bool good=pmtiles::decode_directory(data.p,data.size,entries,n,count);pmtiles::Entry chosen{};uint64_t end=0;bool found=false;
        if(good)for(size_t i=0;i<count;++i){auto e=entries[i];uint64_t upper=i+1<count?entries[i+1].id:ceiling;if(e.id<floor||e.id>=ceiling||upper>ceiling||e.run>upper-e.id){good=false;break;}if(e.id<cursor){chosen=e;end=upper;found=true;}}
        std::free(entries);std::free(data.p);data.p=nullptr;if(!good)return TileStatus::Invalid;if(!found)return TileStatus::Missing;
        if(chosen.run){result.id=std::min(cursor,chosen.id+chosen.run)-1;return pmtiles::within(h.tiles,chosen.offset,chosen.length,result.payload)?TileStatus::Ready:TileStatus::Invalid;}
        pmtiles::Range child{};if(!pmtiles::within(h.leaves,chosen.offset,chosen.length,child))return TileStatus::Invalid;
        st=previous_tile(a,h,child,chosen.id,end,std::min(cursor,end),depth+1,result);if(st!=TileStatus::Missing)return st;cursor=chosen.id;
    }return TileStatus::Missing;
}
unsigned char lower(unsigned char c){return c>='A'&&c<='Z'?c+32:c;}
bool word(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c>=128;}
bool token_ok(const char* key){auto* end=static_cast<const char*>(std::memchr(key,0,search_token_bytes));if(!end||end==key)return false;for(auto* p=key;p<end;++p)if(!word(*p)||lower(*p)!=uint8_t(*p))return false;for(auto* p=end;p<key+search_token_bytes;++p)if(*p)return false;return true;}
bool raw_ok(const Raw& r,uint32_t records){return r.id<records&&token_ok(r.word)&&r.crc==hnum(hash(seed,r.word,sizeof(r.word)),r.id);}
bool less_raw(const Raw& a,const Raw& b){int c=std::memcmp(a.word,b.word,sizeof(a.word));return c<0||(!c&&a.id<b.id);}
struct Writer{State& s;FileGuard records,directory,posts;char (*words)[search_token_bytes]=nullptr;SearchHit* recent=nullptr;unsigned recent_count=0,seen=0,done=0;bool limited=false;const char* failure=nullptr;
    explicit Writer(State& state):s(state){}~Writer(){std::free(words);std::free(recent);}
    bool open(){records.f=update(blob_path,s.blob);directory.f=update(dir_path,s.records*search_directory_bytes);posts.f=update(raw_path,s.raw*sizeof(Raw));words=static_cast<char(*)[search_token_bytes]>(storage_allocate(112*search_token_bytes));recent=static_cast<SearchHit*>(storage_allocate(scan_batch*sizeof(SearchHit)));return records.f&&directory.f&&posts.f&&words&&recent;}
    bool flush(){records.f.flush();directory.f.flush();posts.f.flush();return records.f.size()>=s.blob&&directory.f.size()>=uint64_t(s.records)*search_directory_bytes&&posts.f.size()>=uint64_t(s.raw)*sizeof(Raw);}
};
int grid(SearchKind k){return k==SearchKind::Street||k==SearchKind::Trail?200:k==SearchKind::Place?1000:k==SearchKind::Address?20000:10000;}
int64_t bin(int32_t v,int scale){int64_t n=int64_t(v)*scale;return(n+(n>=0?5000000:-5000000))/10000000;}
bool duplicate(const SearchHit& a,const SearchHit& b){int g=grid(a.kind);return a.kind==b.kind&&!std::strcmp(a.location.name,b.location.name)&&!std::strcmp(a.address,b.address)&&bin(a.location.point.lat_e7,g)==bin(b.location.point.lat_e7,g)&&bin(a.location.point.lon_e7,g)==bin(b.location.point.lon_e7,g);}
bool append_hit(const SearchHit& hit,void* arg){auto& w=*static_cast<Writer*>(arg);if(w.seen++<w.s.tile_skip)return true;if(w.done>=scan_batch){w.limited=true;return false;}++w.done;
    for(unsigned i=0;i<w.recent_count;++i)if(duplicate(w.recent[i],hit))return true;
    unsigned count=0;const char* fields[]={hit.location.name,hit.address,hit.category};
    for(auto p:fields)while(*p){while(*p&&!word(*p))++p;if(!*p)break;char key[search_token_bytes]{};unsigned n=0;while(*p&&word(*p)){if(n<search_token_bytes-1)key[n++]=char(lower(*p));++p;}bool dupe=false;for(unsigned i=0;i<count;++i)if(!std::strcmp(key,w.words[i])){dupe=true;break;}if(!dupe){if(count==112){w.failure="Search record token capacity exceeded; checkpoint retained.";return false;}std::memcpy(w.words[count++],key,sizeof(key));}}
    if(!count)return true;auto& s=w.s;if(s.records>=search_record_limit||count>search_posting_limit-s.raw){w.failure="Search index capacity reached; use a smaller region.";return false;}
    uint8_t record[search_max_record_bytes]{},d[search_directory_bytes]{};put32(record,uint32_t(hit.location.point.lat_e7));put32(record+4,uint32_t(hit.location.point.lon_e7));record[8]=uint8_t(hit.kind);size_t n=12;
    for(unsigned i=0;i<3;++i){size_t len=std::strlen(fields[i]);record[9+i]=uint8_t(len);std::memcpy(record+n,fields[i],len);n+=len;}
    put32(d,s.blob);put32(d+4,n);put32(d+8,hash(hnum(hash(seed,d,8),s.records),record,n));
    if(!write_exact(w.records.f,record,n)||!write_exact(w.directory.f,d,sizeof(d))){w.failure="SD spool write failed; check available space. Checkpoint retained.";return false;}
    for(unsigned i=0;i<count;++i){Raw p{};std::memcpy(p.word,w.words[i],sizeof(p.word));p.id=s.records;p.crc=hnum(hash(seed,p.word,sizeof(p.word)),p.id);if(!write_exact(w.posts.f,&p,sizeof(p))){w.failure="SD spool write failed; check available space. Checkpoint retained.";return false;}}
    s.blob+=n;s.raw+=count;++s.records;new(w.recent+w.recent_count++) SearchHit(hit);return true;
}
TileStatus extract_step(State& s,ArchiveValidation& source_validation,const char*& failure){Archive a;pmtiles::Header h{};uint32_t identity=0;bool temporary=false;
    failure="Source unreadable or changed; checkpoint retained.";if(!a.open_path(s.source,&source_validation)||!inspect(a,h,identity,&temporary)||a.size()!=s.size||identity!=s.identity)return temporary?TileStatus::Retry:TileStatus::Invalid;
    failure="PMTiles directory invalid or exceeds builder limits; checkpoint retained.";
    Located tile{};auto st=previous_tile(a,h,h.root,base(h.min_zoom),base(h.max_zoom+1),s.cursor,1,tile);
    if(st==TileStatus::Missing){s.phase=Phase::Sort;s.pos=0;return TileStatus::Ready;}if(st!=TileStatus::Ready)return st;
    if(s.tiles>=5000000){failure="5 million tile limit reached; use a smaller region.";return TileStatus::Invalid;}
    failure="Tile unreadable or exceeds decoder limit; checkpoint retained.";
    Bytes bytes;st=read_payload(a,tile.payload,h.tile_compression,max_png_bytes,bytes);if(st!=TileStatus::Ready)return st;a.close();
    if(!bytes.size){s.tile_skip=0;s.cursor=tile.id;++s.tiles;return TileStatus::Ready;}
    int z,x,y;if(!pmtiles::tile_coordinates(tile.id,z,x,y))return TileStatus::Invalid;
    Writer writer(s);if(!writer.open())return TileStatus::Retry;
    bool ok=extract_search_tile(bytes.p,bytes.size,{z,x,y},append_hit,&writer);
    if(writer.failure){failure=writer.failure;return TileStatus::Invalid;}
    if(!ok&&!writer.limited){failure="Vector tile extraction failed; checkpoint retained.";return TileStatus::Invalid;}
    if(!writer.flush()){failure="SD spool verification failed; checkpoint retained.";return TileStatus::Invalid;}
    if(writer.limited){s.tile_skip+=writer.done;s.cursor=tile.id+1;}else{s.tile_skip=0;s.cursor=tile.id;++s.tiles;}return TileStatus::Ready;
}
struct RawBuffer{Raw* p=nullptr;explicit RawBuffer(unsigned n):p(static_cast<Raw*>(storage_allocate(n*sizeof(Raw)))){}~RawBuffer(){std::free(p);}};
bool sort_step(State& s){if(s.pos==s.raw){s.pos=0;s.side=0;s.left=s.right=0;s.phase=s.raw>run_size?Phase::Merge:Phase::Encode;return true;}
    unsigned n=std::min<uint32_t>(run_size,s.raw-s.pos);RawBuffer b(n);FileGuard in;in.f=SD.open(raw_path,FILE_READ);if(!b.p||!in.f||!read_at(in.f,s.pos*sizeof(Raw),b.p,n*sizeof(Raw)))return false;
    for(unsigned i=0;i<n;++i)if(!raw_ok(b.p[i],s.records))return false;std::sort(b.p,b.p+n,less_raw);if(!write_at(sorted_paths[0],s.pos*sizeof(Raw),b.p,n*sizeof(Raw)))return false;s.pos+=n;return true;
}
struct Cursor{File& file;Raw* buffer;uint32_t at=0,count=0;bool get(uint32_t index,uint32_t end,Raw& out){if(index>=end)return false;if(!count||index<at||index>=at+count){at=index;count=std::min<uint32_t>(read_batch,end-index);if(!read_at(file,at*sizeof(Raw),buffer,count*sizeof(Raw)))return false;}out=buffer[index-at];return true;}};
bool merge_step(State& s){if(s.pos==s.raw){s.pos=0;s.left=s.right=0;s.side^=1;s.width*=2;if(s.width>=s.raw)s.phase=Phase::Encode;return true;}
    uint32_t pair=(s.pos/(2*s.width))*(2*s.width),mid=std::min(pair+s.width,s.raw),end=std::min(pair+2*s.width,s.raw);
    if(s.pos==pair){s.left=pair;s.right=mid;}if(s.left<pair||s.left>mid||s.right<mid||s.right>end||s.left-pair+s.right-mid!=s.pos-pair)return false;
    RawBuffer a(read_batch),b(read_batch),out(merge_batch);FileGuard input;input.f=SD.open(sorted_paths[s.side],FILE_READ);if(!a.p||!b.p||!out.p||!input.f)return false;
    Cursor l{input.f,a.p},r{input.f,b.p};unsigned n=0;while(n<merge_batch&&(s.left<mid||s.right<end)){Raw x{},y{};bool has_l=s.left<mid,has_r=s.right<end;if((has_l&&!l.get(s.left,mid,x))||(has_r&&!r.get(s.right,end,y)))return false;if(has_l&&(!has_r||!less_raw(y,x))){out.p[n++]=x;++s.left;}else{out.p[n++]=y;++s.right;}}
    if(!n||!write_at(sorted_paths[s.side^1],s.pos*sizeof(Raw),out.p,n*sizeof(Raw)))return false;s.pos+=n;return true;
}
bool finish_term(State& s,File& dict){if(!s.term_count)return true;if(s.terms>=search_token_limit)return false;uint8_t entry[search_token_entry_bytes]{};std::memcpy(entry,s.key,search_token_bytes);put32(entry+32,s.term_first);put32(entry+36,s.term_count);put32(entry+40,hnum(hash(seed,entry,40),s.terms));if(!write_exact(dict,entry,sizeof(entry)))return false;++s.terms;s.term_count=0;return true;}
bool encode_step(State& s){FileGuard dict,posts;dict.f=update(dict_path,s.terms*search_token_entry_bytes);posts.f=update(post_path,s.pos*search_posting_bytes);if(!dict.f||!posts.f)return false;unsigned n=std::min<uint32_t>(run_size,s.raw-s.pos);
    if(n){RawBuffer b(n);FileGuard in;in.f=SD.open(sorted_paths[s.side],FILE_READ);if(!b.p||!in.f||!read_at(in.f,s.pos*sizeof(Raw),b.p,n*sizeof(Raw)))return false;
        for(unsigned i=0;i<n;++i){const auto& r=b.p[i];if(!raw_ok(r,s.records))return false;if(!s.term_count||std::strcmp(s.key,r.word)){if(s.term_count&&std::strcmp(s.key,r.word)>=0)return false;if(!finish_term(s,dict.f))return false;std::memcpy(s.key,r.word,sizeof(s.key));s.term_first=s.pos;}
            uint8_t p[search_posting_bytes];put32(p,r.id);put32(p+4,hnum(hnum(hash(seed,p,4),s.terms),s.pos));if(!write_exact(posts.f,p,sizeof(p)))return false;++s.pos;++s.term_count;}}
    if(s.pos==s.raw){if(!finish_term(s,dict.f))return false;s.phase=Phase::Assemble;s.copy=0;}
    dict.f.flush();posts.f.flush();return dict.f.size()>=uint64_t(s.terms)*search_token_entry_bytes&&posts.f.size()>=uint64_t(s.pos)*search_posting_bytes;
}
bool layout(const State& s,uint32_t (&off)[5]){uint64_t n=search_header_bytes;off[0]=n;uint64_t lens[]={uint64_t(s.terms)*search_token_entry_bytes,uint64_t(s.raw)*search_posting_bytes,uint64_t(s.records)*search_directory_bytes,s.blob};for(unsigned i=0;i<4;++i){n+=lens[i];if(n>UINT32_MAX)return false;off[i+1]=uint32_t(n);}return true;}
bool assemble_step(State& s){uint32_t off[5];if(!layout(s,off)||s.copy>off[4])return false;if(s.copy==off[4]){FileGuard f;f.f=SD.open(output_path,FILE_READ);if(!f.f||f.f.size()!=off[4])return false;s.phase=Phase::Publish;return true;}
    if(!s.copy){uint8_t header[search_header_bytes]{};std::memcpy(header,"GSI2",4);put32(header+4,2);put32(header+8,off[4]);put32(header+12,s.records);put32(header+16,s.terms);put32(header+20,s.raw);for(unsigned i=0;i<4;++i)put32(header+24+4*i,off[i]);put32(header+60,hash(seed,header,60));if(!write_at(output_path,0,header,sizeof(header)))return false;s.copy=sizeof(header);return true;}
    constexpr const char* paths[]={dict_path,post_path,dir_path,blob_path};unsigned section=0;while(section<4&&s.copy>=off[section+1])++section;if(section==4)return false;unsigned n=std::min<uint32_t>(32768,off[section+1]-s.copy);auto* buffer=static_cast<uint8_t*>(storage_allocate(n));if(!buffer)return false;FileGuard in;in.f=SD.open(paths[section],FILE_READ);bool ok=in.f&&read_at(in.f,s.copy-off[section],buffer,n)&&write_at(output_path,s.copy,buffer,n);std::free(buffer);if(ok)s.copy+=n;return ok;
}
// UI holds only a bounded progress snapshot; worker writes result before completion.
enum class Action:uint8_t{Start,Resume,Step,Discard};struct Job{Action action;uint32_t revision;char source[scope_path_capacity];};
// The last published status is retained for the UI in PSRAM only after an
// explicit request. Worker scratch exists only while a build is active or
// an accepted job is draining. The UI owns both allocations and never frees
// the worker context before the completion's release/acquire handshake.
struct BuildWorkspace {SearchBuildProgress result{};ArchiveValidation source_validation{};bool retryable=false;};
SearchBuildProgress* visible=nullptr;
BuildWorkspace* workspace=nullptr;
std::atomic<bool> done{false};bool pending=false,running=false,pause_requested=false;uint32_t generation=0,revision=0;
uint32_t retry_at=0;unsigned retries=0;
void release_workspace(){std::free(workspace);workspace=nullptr;}
void release_visible(){std::free(visible);visible=nullptr;}
void report(const State& s,const char* message=""){auto& result=workspace->result;result={};result.phase=s.phase;result.tiles=s.tiles;result.records=s.records;result.postings=s.raw;std::snprintf(result.source,sizeof(result.source),"%s",s.source);if(s.source[0])destination(s.source,result.output,sizeof(result.output));std::snprintf(result.message,sizeof(result.message),"%s",message);if(s.phase==Phase::Sort||s.phase==Phase::Merge||s.phase==Phase::Encode){result.processed=s.pos;result.total=s.raw;}else if(s.phase==Phase::Assemble){uint32_t off[5];if(layout(s,off)){result.total=off[4];result.processed=s.copy;}}}
bool fail(const State& s,const char* msg){report(s,msg);workspace->result.phase=Phase::Failed;return false;}
bool work(const char*,const void* data,size_t n){if(n!=sizeof(Job)||!workspace)return false;auto& result=workspace->result;auto& source_validation=workspace->source_validation;auto& job=*static_cast<const Job*>(data);crash_mark(CrashLane::Storage,"tool:gps/map","Map search builder","Search index step");StorageAccess lease;if(!lease)return false;State s{};bool exists=load_state(s);if(job.action!=Action::Discard&&job.revision!=map_source_revision()){report(s,"Map files changed; resume explicitly.");result.phase=Phase::Paused;return true;}
    if(job.action==Action::Discard){if(!exists)return fail(s,"No valid checkpoint; existing files retained.");if(!cleanup())return fail(s,"Unable to discard staged files.");result={};return true;}
    if(job.action==Action::Start){source_validation={};if(exists||reserved_exists())return fail(s,"Resume or discard existing build first.");std::snprintf(s.source,sizeof(s.source),"%s",job.source);char path[64];destination(s.source,path,sizeof(path));if(SD.exists(path))return fail(s,"Output already exists; no overwrite.");Archive a;pmtiles::Header h{};if(!a.open_path(s.source,&source_validation)||!inspect(a,h,s.identity))return fail(s,"Unsupported or unreadable vector archive.");s.size=a.size();s.cursor=base(h.max_zoom+1);a.close();if(!save_state(s))return fail(s,"Cannot save build checkpoint.");report(s);return true;}
    if(!exists)return fail(s,"No valid build checkpoint.");if(job.action==Action::Resume){source_validation={};Archive a;pmtiles::Header h{};uint32_t id=0;if(!a.open_path(s.source,&source_validation)||a.size()!=s.size||!inspect(a,h,id)||id!=s.identity)return fail(s,"Source changed; discard build and retry.");report(s);return true;}
    bool ok=false;switch(s.phase){case Phase::Extract:{const char* failure=nullptr;auto st=extract_step(s,source_validation,failure);if(st==TileStatus::Retry){report(s,"Memory or decoder busy; retrying.");workspace->retryable=true;return true;}if(st!=TileStatus::Ready)return fail(s,failure);ok=true;break;}case Phase::Sort:ok=sort_step(s);break;case Phase::Merge:ok=merge_step(s);break;case Phase::Encode:ok=encode_step(s);break;case Phase::Assemble:ok=assemble_step(s);break;case Phase::Publish:{uint32_t off[5];uint8_t header[search_header_bytes]{};{FileGuard f;f.f=SD.open(output_path,FILE_READ);if(!layout(s,off)||!f.f||f.f.size()!=off[4]||!read_at(f.f,0,header,sizeof(header))||std::memcmp(header,"GSI2",4))return fail(s,"Staged index unavailable or damaged.");uint8_t crc[4];put32(crc,hash(seed,header,60));if(std::memcmp(crc,header+60,4))return fail(s,"Staged header checksum mismatch.");}char path[64];destination(s.source,path,sizeof(path));if(SD.exists(path)||!SD.rename(output_path,path))return fail(s,"Publish blocked; existing index retained.");report(s,"Search index built.");result.phase=Phase::Complete;if(!cleanup())std::snprintf(result.message,sizeof(result.message),"Index published; discard remaining checkpoint.");return true;}default:break;}
    if(!ok){const char* msg=s.phase==Phase::Sort?"Token sort failed; checkpoint retained.":s.phase==Phase::Merge?"Token merge failed; checkpoint retained.":s.phase==Phase::Encode?"Index encoding failed (check limits and SD space); checkpoint retained.":"Index assembly failed; checkpoint retained.";return fail(s,msg);}if(!save_state(s))return fail(s,"Checkpoint write failed; prior checkpoint retained.");report(s);return true;
}
void complete(bool ok){auto& result=workspace->result;if(!ok&&result.phase!=Phase::Failed){result.phase=Phase::Paused;std::snprintf(result.message,sizeof(result.message),"Storage job interrupted; resume explicitly.");}done.store(true,std::memory_order_release);}
bool submit(Action action,const char* source=nullptr){auto* job=static_cast<Job*>(storage_allocate(sizeof(Job)));if(!job)return false;new(job) Job{};job->action=action;job->revision=revision;if(source)std::snprintf(job->source,sizeof(job->source),"%s",source);workspace->result=*visible;workspace->retryable=false;done.store(false,std::memory_order_relaxed);pending=true;
    if(!storage_submit_owned_completion(search_index_root,job,sizeof(Job),work,generation,complete,StoragePriority::Background)){pending=false;return false;}return true;}
bool begin(Action a,const char* path=nullptr){
    if(pending||running||!tool_policy_enabled("tool:gps/map")||!recovery_operation_allowed(RecoveryOperation::MapSearchIndex))return false;auto storage=storage_stats();
    if(!storage.accepting||storage.usb_handover_pending||storage.upload_reserved)return false;
    const bool new_visible=!visible;
    if(new_visible){auto* p=storage_allocate(sizeof(SearchBuildProgress));if(!p)return false;visible=new(p) SearchBuildProgress{};}
    auto* p=storage_allocate(sizeof(BuildWorkspace));
    if(!p){if(new_visible)release_visible();return false;}
    workspace=new(p) BuildWorkspace{};
    generation=storage.media_generation;revision=map_source_revision();pause_requested=false;running=a!=Action::Discard;retries=0;retry_at=0;
    if(!submit(a,path)){running=false;release_workspace();if(new_visible)release_visible();return false;}
    return true;
}
}
bool search_build_start(const char* path){return path&&valid_archive_path(path)&&begin(Action::Start,path);}
bool search_build_resume(){return begin(Action::Resume);}
bool search_build_discard(){return begin(Action::Discard);}
void search_build_pause(){
    pause_requested=true;running=false;
    if(!pending){
        if(visible&&visible->phase>=Phase::Extract&&visible->phase<=Phase::Publish)visible->phase=Phase::Paused;
        release_workspace();
    }
}
bool search_build_running(){return running||pending;}
SearchBuildProgress search_build_progress(){return visible?*visible:SearchBuildProgress{};}
const char* search_build_phase_name(SearchBuildPhase p){const char* names[]={"Idle","Extracting tiles","Sorting tokens","Merging runs","Encoding index","Assembling index","Publishing","Complete","Paused","Failed"};return unsigned(p)<sizeof(names)/sizeof(names[0])?names[unsigned(p)]:"Unknown";}
void search_build_tick(){
    if(pending){
        if(!done.load(std::memory_order_acquire))return;
        pending=false;*visible=workspace->result;
        if(visible->phase==Phase::Complete||visible->phase==Phase::Idle||visible->phase==Phase::Paused||visible->phase==Phase::Failed)running=false;
        if(workspace->retryable&&running){
            if(++retries>10){search_build_pause();std::snprintf(visible->message,sizeof(visible->message),"Memory or decoder still busy; resume explicitly.");return;}
            retry_at=millis()+std::min(30000u,1000u*retries);
        }else{retries=0;retry_at=0;}
    }
    if(!visible)return;
    if(pause_requested&&visible->phase>=Phase::Extract&&visible->phase<=Phase::Publish){visible->phase=Phase::Paused;running=false;}
    if(!running){release_workspace();if(visible->phase==Phase::Idle)release_visible();return;}
    auto storage=storage_stats();
    if(storage.media_generation!=generation||storage.usb_handover_pending||map_source_revision()!=revision||!storage.media||storage.usb_owned){
        search_build_pause();std::snprintf(visible->message,sizeof(visible->message),"Media or map source changed; resume explicitly.");return;
    }
    // Temporary exclusive maintenance/upload does not invalidate the
    // checkpoint. Wait for it to finish without cancelling the build.
    if(storage.state==StorageState::Maintenance||storage.upload_reserved)return;
    if(!storage.accepting){search_build_pause();std::snprintf(visible->message,sizeof(visible->message),"Storage suspended or ejecting; resume explicitly.");return;}
    if(storage.upload_reserved||storage.pending||storage.active)return; // leave interactive and Panel work priority
    if(retry_at&&int32_t(millis()-retry_at)<0)return;
    if(!submit(Action::Step)){
        if(++retries>10){search_build_pause();std::snprintf(visible->message,sizeof(visible->message),"SD queue or memory still busy; resume explicitly.");return;}
        retry_at=millis()+std::min(30000u,1000u*retries);
        std::snprintf(visible->message,sizeof(visible->message),"SD queue or memory busy; retrying.");
    }
}
}
