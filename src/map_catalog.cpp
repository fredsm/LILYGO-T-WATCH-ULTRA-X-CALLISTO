#include "map_catalog.h"
#include "map_archive.h"
#include "pmtiles_reader.h"
#include "map_geometry.h"
#include "flash_preferences.h"
#include <SD.h>
#include <cstring>
#include <cstdio>
#include <algorithm>
namespace maps {
namespace {
constexpr const char* suffix=".pmtiles";
bool ends(const char* s,const char* tail){size_t n=std::strlen(s),m=std::strlen(tail);return n>=m&&!std::strcmp(s+n-m,tail);}
void inspect(Pack& p){
    Archive a;if(!a.open_named(p.name))return;
    p.bytes=a.size();p.split=a.is_split();
    uint8_t buf[pmtiles::header_bytes];pmtiles::Header h;
    if(!a.read(0,buf,sizeof(buf))||!pmtiles::parse_header(buf,sizeof(buf),a.size(),h))return;
    p.min_zoom=h.min_zoom;p.max_zoom=h.max_zoom;p.tile_type=h.tile_type;
    p.center_lat=h.center_lat;p.center_lon=h.center_lon;
    p.has_center=h.center_lat>=-map_geometry::max_lat&&h.center_lat<=map_geometry::max_lat&&h.center_lon>=-180&&h.center_lon<=180;
    p.state=(h.tile_type==1||h.tile_type==2)&&(h.internal_compression==1||h.internal_compression==2)&&(h.tile_compression==1||h.tile_compression==2)&&h.min_zoom<=18?PackState::Valid:PackState::Unsupported;
}
void add(Catalog& out,const char* filename){
    char name[map_name_capacity];
    size_t n=std::strlen(filename);
    if(ends(filename,".pmtiles.parts"))n-=6;
    if(n>=sizeof(name))return;
    std::memcpy(name,filename,n);name[n]=0;if(!valid_map_name(name))return;
    for(unsigned i=0;i<out.count;++i)if(!std::strcmp(out.packs[i].name,name))return;
    if(out.count==catalog_limit){out.truncated=true;return;}
    auto& p=out.packs[out.count++];p=Pack{};std::snprintf(p.name,sizeof(p.name),"%s",name);inspect(p);
}
}
bool valid_map_name(const char* name){
    if(!name)return false;size_t n=std::strlen(name);
    if(n<=8||n>=map_name_capacity||name[0]=='.'||!ends(name,suffix))return false;
    for(size_t i=0;i<n;++i){unsigned c=static_cast<unsigned char>(name[i]);if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c==' '||c=='_'||c=='-'||c=='.'))return false;}
    return true;
}
bool scan_catalog(Catalog& out){
    out.count=0;out.truncated=false;
#ifdef TWATCH_SIMULATOR
    if(!sim::hardware.sd_ready)return false;
    for(const auto& f:sim_sd_files)if(f.first.compare(0,5,"/map/")==0&&f.first.find('/',5)==std::string::npos)add(out,f.first.c_str()+5);
#else
    auto dir=SD.open("/map",FILE_READ);if(!dir||!dir.isDirectory())return false;
    for(auto f=dir.openNextFile();f;f=dir.openNextFile()){
        if(!f.isDirectory()){const char* n=f.name();const char* slash=std::strrchr(n,'/');add(out,slash?slash+1:n);}f.close();
    }dir.close();
#endif
    std::sort(out.packs,out.packs+out.count,[](const Pack& a,const Pack& b){return std::strcmp(a.name,b.name)<0;});return true;
}
void selected_map(char* out,size_t cap){
    if(!out||!cap)return;std::snprintf(out,cap,"region.pmtiles");
    FlashPreferences p;if(!p.begin("map-catalog",true))return;
    if(p.isKey("active")){
        char name[map_name_capacity]{};size_t n=p.getBytesLength("active");
        if(n>0&&n<=sizeof(name)&&p.getBytes("active",name,sizeof(name))==n&&name[n-1]==0&&std::strlen(name)==n-1&&(!name[0]||valid_map_name(name)))std::snprintf(out,cap,"%s",name);
    }p.end();
}
bool select_map(const char* name){
    if(!name||(*name&&!valid_map_name(name)))return false;
    FlashPreferences p;if(!p.begin("map-catalog",false))return false;
    const size_t n=std::strlen(name)+1;bool ok=p.putBytes("active",name,n)==n;p.end();return ok;
}
}
