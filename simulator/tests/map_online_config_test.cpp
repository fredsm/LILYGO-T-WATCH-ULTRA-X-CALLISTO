#include "../../src/map_online_config.h"
#include <cstdio>
#include <initializer_list>
#include "../../src/map_online_worker.h"
#include "../../src/map_source_loader.h"
#include <cstring>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
using namespace maps;
int main(){
    OnlineConfig c;CHECK(!load_online_config(c)&&c.mode==Connectivity::Offline);
    c.mode=Connectivity::Auto;CHECK(!valid_online_config(c));
    std::strcpy(c.url,"https://maps.example.org/tiles/{z}/{x}/{y}.png");
    std::strcpy(c.attribution,"Example map data");CHECK(valid_online_config(c));
    char url[320];CHECK(online_tile_url(c,{12,500,600},url,sizeof(url)));
    CHECK(!std::strcmp(url,"https://maps.example.org/tiles/12/500/600.png"));
    CHECK(!online_eligible(c,{12,500,600},false));CHECK(!online_tile_url(c,{12,4096,0},url,sizeof(url)));
    CHECK(!online_tile_url(c,{12,500,600},url,8));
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
    return 0;
}
