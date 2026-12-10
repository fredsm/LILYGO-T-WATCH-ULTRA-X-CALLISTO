#include "../../src/map_saved_places.h"
#include "../../src/map_places_io.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    sim::hardware.sd_ready=true;storage_init(true);StorageAccess lease;CHECK(bool(lease));
    auto* db=allocate_saved_places();auto* copy=allocate_saved_places();CHECK(db&&copy);
    CHECK(load_saved_places(*db)==PlacesStatus::Empty);
    SavedPlace home;std::strcpy(home.name,"Home");std::strcpy(home.address,"123 Example Street");home.favorite=1;home.lat_e7=355000000;home.lon_e7=-808000000;
    CHECK(put_saved_place(*db,home)==PlacesStatus::Ready&&home.id==1);
    SavedPlace trail;std::strcpy(trail.name,"Trail parking");std::strcpy(trail.tags,"Hiking");CHECK(put_saved_place(*db,trail)==PlacesStatus::Ready&&trail.id==2);
    auto loc=saved_location(home);CHECK(loc.source==LocationSource::Saved&&loc.point.lat_e7==home.lat_e7&&loc.id==home.id);
    uint32_t ids[8];CHECK(search_saved_places(*db,"HOME",ids,8)==1&&ids[0]==home.id);
    CHECK(search_saved_places(*db,"example street",ids,8)==1&&ids[0]==home.id);
    CHECK(search_saved_places(*db,"hiking",ids,8)==1&&ids[0]==trail.id);
    CHECK(search_saved_places(*db,"",ids,8)==2&&ids[0]==home.id);
    CHECK(save_saved_places(*db)==PlacesStatus::Ready&&db->revision==1);
    CHECK(load_saved_places(*copy)==PlacesStatus::Ready&&copy->count==2&&copy->revision==1);
    std::strcpy(home.name,"Home updated");CHECK(put_saved_place(*db,home)==PlacesStatus::Ready);
    CHECK(save_saved_places(*db)==PlacesStatus::Ready&&db->revision==2);
    CHECK(save_saved_places(*copy)==PlacesStatus::Conflict);
    CHECK(load_saved_places(*copy)==PlacesStatus::Ready&&std::strcmp(find_saved_place(*copy,1)->name,"Home updated")==0);
    CHECK(remove_saved_place(*db,2));SavedPlace third;std::strcpy(third.name,"Camp");CHECK(put_saved_place(*db,third)==PlacesStatus::Ready&&third.id==3);
    SavedPlace invalid;std::strcpy(invalid.name,"Invalid");invalid.lat_e7=900000001;CHECK(put_saved_place(*db,invalid)==PlacesStatus::Invalid);
    CHECK(save_saved_places(*db)==PlacesStatus::Ready);
    CHECK(SD.remove(saved_places_path));auto file=SD.open(saved_places_path,FILE_WRITE);CHECK(file);uint8_t zero=0;CHECK(file.write(&zero,1)==1);file.close();
    CHECK(load_saved_places(*copy)==PlacesStatus::Recovered&&copy->revision==2&&copy->count==2);
    CHECK(save_saved_places(*copy)==PlacesStatus::Ready&&copy->revision==3);
    CHECK(load_saved_places(*db)==PlacesStatus::Ready&&db->count==2);
    CHECK(export_saved_places(*db,PlacesFormat::CSV)==PlacesStatus::Ready);
    CHECK(export_saved_places(*db,PlacesFormat::CSV)==PlacesStatus::Conflict);
    CHECK(export_saved_places(*db,PlacesFormat::JSON)==PlacesStatus::Ready);
    CHECK(export_saved_places(*db,PlacesFormat::GPX)==PlacesStatus::Ready);
    CHECK(export_saved_places(*db,PlacesFormat::GeoJSON)==PlacesStatus::Ready);
    CHECK(export_saved_places(*db,PlacesFormat::KML)==PlacesStatus::Ready);
    CHECK(SD.rename("/maps/savedplaces/export/places.csv","/maps/savedplaces/import/places.csv"));
    unsigned added=99;CHECK(import_saved_places(*db,PlacesFormat::CSV,added)==PlacesStatus::Ready&&added==0);
    CHECK(SD.rename("/maps/savedplaces/export/places.json","/maps/savedplaces/import/places.json"));
    CHECK(import_saved_places(*db,PlacesFormat::JSON,added)==PlacesStatus::Ready&&added==0);
    CHECK(SD.rename("/maps/savedplaces/export/places.gpx","/maps/savedplaces/import/places.gpx"));
    CHECK(import_saved_places(*db,PlacesFormat::GPX,added)==PlacesStatus::Ready&&added==0);
    CHECK(SD.remove(saved_places_path)&&SD.remove(saved_places_backup));
    std::free(db);std::free(copy);return 0;
}
