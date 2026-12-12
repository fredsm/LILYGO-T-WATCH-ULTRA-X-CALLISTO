#include "map_provider.h"
#include <SD.h>
#include "storage_manager.h"
#include <cstdlib>
#include <cmath>
#include <cstring>
namespace maps {
namespace {
class LegacyPngProvider final : public Provider {
public:
    bool available() override {return SD.exists("/map");}
    Metadata metadata() override {
        Metadata meta;
    if(!SD.exists("/map"))return meta;
    for(int z=0;z<=18;z++){
        char path[24];snprintf(path,sizeof(path),"/map/%d",z);
        if(SD.exists(path))meta.zoom_levels|=1u<<z;
    }
    if(meta.zoom_levels){
        for(int z=0;z<=18;z++)if(meta.zoom_levels&(1u<<z)){meta.min_zoom=z;break;}
        for(int z=18;z>=0;z--)if(meta.zoom_levels&(1u<<z)){meta.max_zoom=z;break;}
    }else{meta.min_zoom=0;meta.max_zoom=18;}
    auto f=SD.open("/map/center.txt",FILE_READ);
    if(f){
        char buf[64];size_t n=0;
        while(f.available()&&n<sizeof(buf)-1){int c=f.read();if(c<0||c=='\n')break;buf[n++]=char(c);}
        buf[n]=0;f.close();double lat,lon;
        if(sscanf(buf,"%lf,%lf",&lat,&lon)==2&&std::isfinite(lat)&&std::isfinite(lon)&&std::fabs(lat)<=map_geometry::max_lat&&std::fabs(lon)<=180){meta.region={lat,lon};meta.has_region=true;}
    }
        auto credit=SD.open("/map/attribution.txt",FILE_READ);
        if(credit){
            char line[256];unsigned lines=0;
            while(credit.available()&&lines++<64){
                size_t n=0;while(credit.available()){int c=credit.read();if(c<0||c=='\n')break;if(n<sizeof(line)-1)line[n++]=char(c);}
                line[n]=0;if(!std::strncmp(line,"attribution: ",13)){std::snprintf(meta.attribution,sizeof(meta.attribution),"%s",line+13);break;}
            }credit.close();
        }
        return meta;
    }
    bool tile_path(TileKey key,char* out,size_t size) override {
        return png_path(key,out,size);
    }
    TileStatus read_tile(TileKey key,uint8_t*& data,size_t& bytes) override {
        data=nullptr;bytes=0;
        char path[80];if(!png_path(key,path,sizeof(path)))return TileStatus::Invalid;
        auto file=SD.open(path+2,FILE_READ);
        if(!file)return TileStatus::Missing;
        const size_t size=file.size();
        if(size<33||size>max_png_bytes){file.close();return TileStatus::Invalid;}
        auto* buf=static_cast<uint8_t*>(storage_allocate(size<1024?1024:size));
        if(!buf){file.close();return TileStatus::Retry;}
        size_t offset=0;
        while(offset<size){
            const size_t step=size-offset>4096?4096:size-offset;
            const size_t got=file.read(buf+offset,step);
            if(got==0||got>step){file.close();free(buf);return TileStatus::Retry;}
            offset+=got;
        }
        file.close();data=buf;bytes=size;return TileStatus::Ready;
    }
    bool tile_exists(const char* path) override {
        return path&&path[0]=='A'&&path[1]==':'&&SD.exists(path+2);
    }
};
}
Provider& legacy_png_provider(){static LegacyPngProvider provider;return provider;}
}
