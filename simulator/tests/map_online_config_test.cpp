#include "../../src/map_download.h"
#include "../../src/map_remote_archive.h"
#include "../../src/map_online_config.h"
#include "../../src/gps_aga.h"
#include <cstdio>
#include <initializer_list>
#include "../../src/map_online_worker.h"
#include "../../src/map_source_loader.h"
#include "../../src/map_online_cache.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <Preferences.h>
#include <FFat.h>
#include "../../src/network_access.h"
#include "../../src/radio_manager.h"
#include <cstdlib>
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    gps_aga::Config assistance;assistance.enabled=1;
    CHECK(gps_aga::configuration_error(assistance));
    std::strcpy(assistance.url,"https://assistnow.services.u-blox.com/GetAssistNowData.ashx");
    CHECK(gps_aga::configuration_error(assistance)); // missing Vault reference
    std::strcpy(assistance.auth.reference,"gps-aga-ublox");
    CHECK(!gps_aga::configuration_error(assistance));
    CHECK(gps_aga::save(assistance)&&gps_aga::save(assistance));
    CHECK(!std::strcmp(gps_aga::config().auth.reference,"gps-aga-ublox"));
    assistance.automatic=1;sim_preferences_fail_gps_aga_settings=true;
    CHECK(gps_aga::save(assistance)&&gps_aga::config().automatic);
    sim_preferences_fail_gps_aga_settings=false;
    assistance.automatic=0;sim_ffat_fail_write=true;
    CHECK(!gps_aga::save(assistance)&&std::strstr(gps_aga::save_status(),"Internal flash")&&gps_aga::config().automatic);
    std::strcpy(assistance.auth.reference,"not-a-reference=");
    CHECK(!gps_aga::save(assistance)&&std::strstr(gps_aga::save_status(),"Vault reference"));
    std::strcpy(assistance.auth.reference,"gps-aga-ublox");
    std::strcpy(assistance.url,"https://assistnow.services.u-blox.com");
    CHECK(gps_aga::configuration_error(assistance));
    std::strcpy(assistance.url,"https://assistnow.services.u-blox.com/GetAssistNowData.ashx?data=uporb_3");
    CHECK(gps_aga::configuration_error(assistance));
    CHECK(gps_aga::save(gps_aga::Config{}));
    MapAuth auth;CHECK(valid_map_auth(auth)&&!map_auth_active(auth));
    std::strcpy(auth.reference,"maps-provider-homeserver");CHECK(valid_map_auth(auth)&&map_auth_active(auth));
    MapAuth other_auth=auth;CHECK(map_auth_equal(auth,other_auth));std::strcpy(other_auth.reference,"bad reference");CHECK(!valid_map_auth(other_auth)&&!map_auth_equal(auth,other_auth));
    char origin[129];CHECK(map_auth_origin("https://maps.example.org/tiles/1/0/0.png",origin,sizeof(origin))&&!std::strcmp(origin,"https://maps.example.org"));
    CHECK(!map_auth_origin("https://maps.example.org@evil.example.org/tile",origin,sizeof(origin)));
    CHECK(!map_auth_origin("http://maps.example.org/tile",origin,sizeof(origin)));
    CHECK(map_auth_header_name("Authorization")&&map_auth_header_name("X-API-Key"));
    for(const char* name:{"hOsT","Range","IF-MATCH","Cookie","Content-Length","Transfer-Encoding","Accept-Encoding","X Bad","X\r\nInjected"})CHECK(!map_auth_header_name(name));
    CHECK(map_auth_header_value("Bearer sample-token")&&!map_auth_header_value("value\r\nX: injected"));
    uint64_t total=0;CHECK(parse_map_content_range("bytes 0-126/999",0,127,total)&&total==999);
    CHECK(!parse_map_content_range("bytes 0-127/999",0,127,total));CHECK(!parse_map_content_range("bytes 0-126/*",0,127,total));
    DownloadRequest request;std::strcpy(request.url,"https://maps.example.org/nc.pmtiles");std::strcpy(request.destination,"/maps/mapsdata/NC/nc.pmtiles");
    CHECK(valid_download_request(request));std::strcpy(request.destination,"/maps/mapsdata/../nc.pmtiles");CHECK(!valid_download_request(request));
    std::strcpy(request.destination,"/maps/inbox/nc.pmtiles");CHECK(!valid_download_request(request));
    CHECK(parse_map_content_range("bytes 4294967296-4294967422/8589934592",4294967296ULL,127,total)&&total==8589934592ULL);
    CHECK(!parse_map_content_range("bytes 0-126/127",UINT64_MAX,127,total));
    CacheFreshness fresh;cache_control(fresh,"Cache-Control","public, max-age=3600");cache_control(fresh,"Age","120");CHECK(cache_remaining(fresh)==3480);
    cache_control(fresh,"Cache-Control","no-store");CHECK(!cache_remaining(fresh));
    fresh=CacheFreshness{};cache_control(fresh,"Cache-Control","max-age=0");CHECK(!cache_remaining(fresh));
    CHECK(cache_fresh(1000,60,1059)&&!cache_fresh(1000,60,1060)&&!cache_fresh(1000,60,999)&&!cache_fresh(0,60,1059));
    OnlineConfig c;CHECK(!load_online_config(c)&&c.mode==Connectivity::Offline);
    c.mode=Connectivity::Auto;CHECK(!valid_online_config(c));
    std::strcpy(c.url,"https://maps.example.org/tiles/{z}/{x}/{y}.png");
    std::strcpy(c.attribution,"Example map data");CHECK(valid_online_config(c));
    char url[320];CHECK(online_tile_url(c,{12,500,600},url,sizeof(url)));
    CHECK(!std::strcmp(url,"https://maps.example.org/tiles/12/500/600.png"));
    CHECK(!online_eligible(c,{12,500,600},false));CHECK(!online_tile_url(c,{12,4096,0},url,sizeof(url)));
    CHECK(!online_tile_url(c,{12,500,600},url,8));
    c.auth=auth;CHECK(save_online_config(c));OnlineConfig auth_copy;CHECK(load_online_config(auth_copy)&&map_auth_equal(auth_copy.auth,auth));c.auth=MapAuth{};
    CHECK(save_online_config(c));OnlineConfig copy;CHECK(load_online_config(copy)&&copy.mode==Connectivity::Auto);
    for(const char* invalid:{"http://example.org/{z}/{x}/{y}","https://user@example.org/{z}/{x}/{y}","https://example.org/{z}/{x}/{x}","https://example.org/{z}/{x}/{y}?token=secret","https://example.org/{z}/{x}/{y}/{a}"}){
        std::strcpy(c.url,invalid);CHECK(!valid_online_config(c));
    }
    copy.mode=Connectivity::Offline;CHECK(!online_tile_url(copy,{1,0,0},url,sizeof(url)));
    CHECK(online_http_status(200,128)==TileStatus::Ready);
    CHECK(online_http_status(200,0)==TileStatus::Invalid);
    CHECK(online_http_status(200,512*1024+1)==TileStatus::Invalid);
    CHECK(online_http_status(302,128)==TileStatus::Invalid);
    CHECK(online_http_status(404,0)==TileStatus::Missing);
    CHECK(online_http_status(429,0)==TileStatus::Retry);
    CHECK(online_http_status(503,0)==TileStatus::Retry);
    CHECK(!online_request(copy,{1,0,0},1,true));
    CHECK(first_source(Connectivity::Offline,true,true)==TileSource::Offline);
    CHECK(first_source(Connectivity::Offline,false,true)==TileSource::None);
    CHECK(first_source(Connectivity::Auto,true,true)==TileSource::Offline);
    CHECK(first_source(Connectivity::Auto,false,true)==TileSource::Online);
    CHECK(first_source(Connectivity::Online,true,true)==TileSource::Online);
    CHECK(first_source(Connectivity::Online,true,false)==TileSource::Offline);
    CHECK(fallback_source(TileSource::Online,true,true)==TileSource::Offline);
    CHECK(fallback_source(TileSource::Offline,true,true)==TileSource::Online);
    CHECK(!online_zoom_mask(copy,true));
    copy.mode=Connectivity::Auto;CHECK(online_zoom_mask(copy,true)==((1u<<19)-1));
    CHECK(!online_zoom_mask(copy,false));
    OnlineConfig second=copy;second.type=OnlineType::MVT;second.min_zoom=10;second.max_zoom=12;
    std::strcpy(second.url,"https://maps.example.org/vector/{z}/{x}/{y}.pbf");
    second.role=SourceRole::VectorOverlay;second.priority=80;second.group=2;second.opacity=60;second.order=3;
    CHECK(online_source_role(second)==SourceRole::VectorOverlay&&online_source_allowed(second,false,true)&&!online_source_allowed(second,true,false));
    CHECK(online_source_precedes(second,1,copy,0,SourceRole::Base));
    auto bad_role=second;bad_role.role=SourceRole::RasterOverlay;CHECK(!valid_online_config(bad_role));
    CHECK(save_online_provider(1,second));OnlineConfig saved_second;CHECK(load_online_provider(1,saved_second)&&saved_second.type==OnlineType::MVT&&saved_second.role==SourceRole::VectorOverlay&&saved_second.group==2&&saved_second.opacity==60&&saved_second.priority==80&&saved_second.order==3);
    CHECK(providers_zoom_mask(copy,saved_second,false,true)==((1u<<10)|(1u<<11)|(1u<<12)));
    second.type=OnlineType::PMTiles;std::strcpy(second.url,"https://maps.example.org/world.pmtiles");CHECK(valid_online_config(second));
    CHECK(online_tile_url(second,{10,1,1},url,sizeof(url))&&!std::strcmp(url,second.url));
    sim::hardware.sd_ready=true;storage_init(true);storage_sim_defer(true);
    static const uint8_t png[]={
#include "../../src/sim/mock/map_tile.inc"
    };
    TileKey k{1,0,0};uint8_t* data=nullptr;size_t bytes=0;
    CHECK(!online_cache_write(copy,k,png,sizeof(png)));
    copy.cache_enabled=1;CHECK(save_online_config(copy));OnlineConfig restored;CHECK(load_online_config(restored)&&restored.cache_enabled);
    {StorageAccess lease;CHECK(bool(lease));
    CHECK(online_cache_write(copy,k,png,sizeof(png)));
    auto private_config=copy;private_config.auth=auth;CHECK(!online_cache_write(private_config,k,png,sizeof(png)));CHECK(online_cache_read(private_config,k,data,bytes)==TileStatus::Missing&&!data);
    auto vector=copy;vector.type=OnlineType::MVT;
    const uint8_t mvt[]={0x1a,23,0x0a,4,'r','o','a','d',0x12,10,0x18,2,0x22,6,9,20,40,10,6,3,0x28,0x80,0x20,0x78,2};
    CHECK(online_cache_write(vector,k,mvt,sizeof(mvt)));
    CHECK(online_cache_read(vector,k,data,bytes)==TileStatus::Ready&&bytes==sizeof(mvt)&&!std::memcmp(data,mvt,bytes));
    uint16_t* rendered=nullptr;CHECK(decode_online_vector(data,bytes,k.z,rendered)==TileStatus::Ready&&rendered);std::free(rendered);std::free(data);
    CHECK(!online_cache_write(vector,k,mvt,sizeof(mvt),0));
    CHECK(online_cache_read(copy,k,data,bytes)==TileStatus::Ready&&bytes==sizeof(png)&&!std::memcmp(data,png,bytes));std::free(data);
    auto other=copy;std::strcpy(other.url,"https://other.example.org/{z}/{x}/{y}.png");
    CHECK(online_cache_read(other,k,data,bytes)==TileStatus::Missing&&!data);
    other=copy;std::strcpy(other.attribution,"Different attribution");
    CHECK(online_cache_read(other,k,data,bytes)==TileStatus::Missing);
    CHECK(online_cache_read(copy,{1,1,0},data,bytes)==TileStatus::Missing);
    CHECK(!online_cache_write(copy,k,png,max_png_bytes+1));
    }
    copy.mode=Connectivity::Offline;source_configure(copy,true);
    const auto gen=storage_stats().media_generation;TileResult tile;
    CHECK(source_request(k,gen,false)&&storage_sim_pump()&&source_poll(tile));
    CHECK(tile.status==TileStatus::Ready&&tile.pixels&&!std::strcmp(tile.attribution,copy.attribution));std::free(tile.pixels);
    source_configure(copy,false);CHECK(source_request(k,gen,false)&&source_poll(tile)&&tile.status==TileStatus::Missing&&!tile.pixels);
    source_configure(copy,true);CHECK(source_request(k,gen,false));source_cancel();CHECK(storage_sim_pump());CHECK(!source_poll(tile)&&!source_pending());
    {StorageAccess lease;CHECK(bool(lease));CHECK(online_cache_clear());CHECK(online_cache_read(copy,k,data,bytes)==TileStatus::Missing);}
    CHECK(!online_session_expired(2499,0,0,1));
    CHECK(online_session_expired(2500,0,0,1));
    CHECK(online_session_expired(45000,0,44999,1));
    CHECK(online_session_expired(100,0,99,12));
    CHECK(!online_session_expired(10,UINT32_MAX-100,UINT32_MAX-100,1));
    CHECK(online_session_expired(2500,UINT32_MAX-100,UINT32_MAX-100,1));
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Auto);
    CHECK(network_access_set_enabled(true));
    copy.mode=Connectivity::Online;copy.cache_enabled=0;
    online_sim_defer(true);source_configure(copy,true);
    CHECK(source_request(k,gen,false)&&online_pending());
    CHECK(!source_request({1,1,1},gen,false));
    CHECK(online_sim_complete(TileStatus::Ready,png,sizeof(png),200));
    CHECK(source_poll(tile)&&tile.status==TileStatus::Ready&&tile.pixels);std::free(tile.pixels);
    CHECK(source_request(k,gen,false));source_cancel(false);
    CHECK(online_sim_complete(TileStatus::Ready,png,sizeof(png),200));CHECK(!source_poll(tile)&&!source_pending());
    CHECK(source_request(k,gen,false));CHECK(network_access_set_enabled(false));
    CHECK(online_sim_complete(TileStatus::Ready,png,sizeof(png),200));
    CHECK(source_poll(tile)&&tile.status==TileStatus::Retry&&!tile.pixels);
    CHECK(!online_request(copy,k,10,true));
    CHECK(network_access_set_enabled(true));
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Off);
    CHECK(!online_request(copy,k,11,true));
    radio_set_mode_policy(RadioKind::Wifi,RadioMode::Auto);
    source_configure(copy,true);
    CHECK(source_request(k,gen,false)&&online_pending());
    storage_media_removed();
    CHECK(online_sim_complete(TileStatus::Ready,png,sizeof(png),200));
    CHECK(!source_poll(tile)&&!source_pending());
    const auto no_sd_gen=storage_stats().media_generation;
    CHECK(source_request(k,no_sd_gen,false)&&online_pending());
    CHECK(online_sim_complete(TileStatus::Ready,png,sizeof(png),200));
    CHECK(source_poll(tile)&&tile.status==TileStatus::Ready&&tile.pixels);std::free(tile.pixels);
    source_cancel();online_sim_defer(false);storage_sim_defer(false);return 0;
}
