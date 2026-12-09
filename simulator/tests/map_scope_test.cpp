#include "../../src/map_scope.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstring>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
using namespace maps;
int main(){
    sim::hardware.sd_ready=true;storage_init(true);
    for(const char* p:{"/map/USA/NC/a.pmtiles","/map/USA/NC/Blue Ridge/b.pmtiles.parts","/map/USA/NC/Blue Ridge/b.pmtiles.000","/map/USA/NC/Blue Ridge/hike.gpx","/map/USA/NC/Blue Ridge/camp.geojson","/map/USA/SC/c.pmtiles","/map/World/world.pmtiles","/map/India/i.pmtiles","/map/12/1/2.png"}){
        auto file=SD.open(p,FILE_WRITE);CHECK(bool(file));file.close();
    }
    Scope s;CHECK(!load_scope(s));CHECK(s.basemap==BasemapPreference::Vector);
    CHECK(!valid_folder("/map/../secret"));CHECK(!valid_folder("/map2"));CHECK(!valid_folder("/map//USA"));
    CHECK(valid_folder("/map/USA/Blue Ridge"));CHECK(!in_folder("/map/USA2/x","/map/USA"));
    std::strcpy(s.primary,"/map/USA/NC");s.count=2;std::strcpy(s.additional[0],"/map/USA/NC/Blue Ridge");std::strcpy(s.additional[1],"/map/World");
    CHECK(save_scope(s));Scope copy;CHECK(load_scope(copy)&&copy.count==2&&!std::strcmp(copy.primary,s.primary));
    static ScopedCatalog cat;FolderPage page;
    {StorageAccess access;CHECK(bool(access));CHECK(list_folders("/map",0,page)&&page.count==3);
    CHECK(scan_scope(copy,cat)&&cat.count==5&&!cat.truncated);
    unsigned primary=0,archives=0;for(unsigned i=0;i<cat.count;++i){primary+=cat.layers[i].primary;archives+=cat.layers[i].kind==LayerKind::Archive;}
    CHECK(primary==4&&archives==3);
    std::strcpy(copy.primary,"/map/USA");copy.count=0;CHECK(scan_scope(copy,cat)&&cat.count==5);}
    return 0;
}
