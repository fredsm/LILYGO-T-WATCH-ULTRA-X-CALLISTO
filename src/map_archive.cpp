#include "map_archive.h"
#include "map_pmtiles_provider.h"
#include "map_catalog.h"
#include "storage_manager.h"
#include <cstdio>
#include <cstring>
namespace maps {
namespace {
constexpr unsigned max_parts=128;
constexpr uint64_t max_part=0xffff0000ULL;
bool part_path(const char* base,unsigned index,char* out,size_t size){
    const int n=snprintf(out,size,"%s.%03u",base,index);
    return n>0&&size_t(n)<size;
}
bool decimal(const char*& p,uint64_t& v){
    v=0;if(*p<'0'||*p>'9')return false;
    do{unsigned digit=unsigned(*p++-'0');if(v>(UINT64_MAX-digit)/10)return false;v=v*10+digit;}while(*p>='0'&&*p<='9');
    return true;
}
}
void Archive::close(){file_.close();size_=part_size_=0;count_=current_=0;split_=false;}
bool Archive::open_part(unsigned index){
    if(index>=count_)return false;
    char path[scope_path_capacity+16];if(!part_path(base_,index,path,sizeof(path)))return false;
    file_.close();file_=SD.open(path,FILE_READ);
    const uint64_t expected=index+1==count_?size_-uint64_t(index)*part_size_:part_size_;
    if(!file_||uint64_t(file_.size())!=expected){if(!file_&&detect_missing_)missing_=storage_path_missing(path);file_.close();return false;}
    current_=index;return true;
}
bool Archive::open(ArchiveValidation* validation){
    return open_named("region.pmtiles",validation);
}
bool Archive::open_named(const char* name,ArchiveValidation* validation){
    if(!valid_map_name(name))return false;
    char path[scope_path_capacity];std::snprintf(path,sizeof(path),"/map/%s",name);
    return open_path(path,validation);
}
bool Archive::open_path(const char* path,ArchiveValidation* validation){
    close();missing_=false;if(!valid_archive_read_path(path))return false;
    std::snprintf(base_,sizeof(base_),"%s",path);
    // The common path needs only one file open, not a separate FAT existence probe.
    file_=SD.open(base_,FILE_READ);
    if(file_){
        size_=file_.size();if(size_<127||size_>UINT32_MAX){close();return false;}
        return true;
    }
    if(!valid_archive_path(path)){if(detect_missing_)missing_=storage_path_missing(base_);return false;}
    if(SD.exists(base_))return false;
    char manifest_path[scope_path_capacity+16];std::snprintf(manifest_path,sizeof(manifest_path),"%s.parts",base_);
    auto manifest=SD.open(manifest_path,FILE_READ);
    if(!manifest){if(detect_missing_)missing_=storage_path_missing(base_)&&storage_path_missing(manifest_path);return false;}
    char buf[96];const size_t len=manifest.size();
    if(!len||len>=sizeof(buf)||manifest.read(reinterpret_cast<uint8_t*>(buf),len)!=len){manifest.close();return false;}
    manifest.close();buf[len]=0;
    if(std::memchr(buf,0,len)||std::strncmp(buf,"PMTSPLIT1\n",10))return false;
    const char* p=buf+10;uint64_t part=0,total=0;
    if(!decimal(p,part)||*p!='\n')return false;++p;
    if(!decimal(p,total)||(*p!='\n'&&*p!=0))return false;
    if(*p=='\n')++p;if(*p||part<127||part>max_part||total<127)return false;
    const uint64_t count=1+(total-1)/part;
    if(count>max_parts)return false;
    split_=true;size_=total;part_size_=part;count_=unsigned(count);
    // Validate every part once per immutable worker session. Subsequent
    // opens recheck manifest identity and every part actually accessed.
    const bool already=validation&&validation->valid&&validation->part_size==part&&validation->total==total&&!std::strcmp(validation->name,path);
    if(!already){
        if(validation)validation->valid=false;
        for(unsigned i=0;i<count_;++i)if(!open_part(i)){close();return false;}
    }
    if(!open_part(0)){if(validation)validation->valid=false;close();return false;}
    if(validation){*validation={part,total,true};std::snprintf(validation->name,sizeof(validation->name),"%s",path);}
    return true;
}
bool Archive::read(uint64_t offset,uint8_t* dest,size_t bytes){
    if(!file_||(!dest&&bytes)||offset>size_||uint64_t(bytes)>size_-offset)return false;
    while(bytes){
        const unsigned index=split_?unsigned(offset/part_size_):0;
        const uint64_t local=split_?offset%part_size_:offset;
        if(split_&&index!=current_&&!open_part(index))return false;
        // Seek once per contiguous part. Re-seeking every 4 KiB forces
        // the FAT driver to revisit the cluster chain for large tiles.
        const uint64_t length=file_.size();
        if(local>UINT32_MAX||local>=length||(file_.position()!=local&&!file_.seek(uint32_t(local))))return false;
        uint64_t remaining=length-local;
        while(bytes&&remaining){
            size_t chunk=bytes>4096?4096:bytes;
            if(remaining<chunk)chunk=size_t(remaining);
            const size_t got=file_.read(dest,chunk);
            if(!got||got>chunk)return false;
            offset+=got;dest+=got;bytes-=got;remaining-=got;
        }
    }return true;
}
}
