#include "map_provider.h"
#include <SD.h>
#include <cmath>
namespace maps {
namespace {
class LegacyPngProvider final : public Provider {
public:
    bool available() override {return SD.exists("/map");}
    Metadata metadata() override {
        Metadata meta;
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
        return meta;
    }
    bool tile_path(TileKey key,char* out,size_t size) override {
        return png_path(key,out,size);
    }
    bool tile_exists(const char* path) override {
        return path&&path[0]=='A'&&path[1]==':'&&SD.exists(path+2);
    }
};
}
Provider& legacy_png_provider(){static LegacyPngProvider provider;return provider;}
}
