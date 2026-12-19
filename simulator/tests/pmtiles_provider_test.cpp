#include "../../src/map_pmtiles_provider.h"
#include "../../src/map_archive.h"
#include "../../src/pmtiles_reader.h"
#include "../../src/map_catalog.h"
#include "../../src/map_scope.h"
#include "../../src/map_pack_manager.h"
#include <algorithm>
#include "../../src/map_attribution.h"
#include "../../src/map_vector_renderer.h"
#include "../../src/map_png_decoder.h"
#include "../../src/map_tile_loader.h"
#include "../../src/map_source_loader.h"
#include "../../src/storage_manager.h"
#include "SD.h"
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#define CHECK(e) do{if(!(e)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#e);return 1;}}while(0)
using namespace maps;
static const uint8_t png[]={
#include "../../src/sim/mock/map_tile.inc"
};
using Bytes=std::vector<uint8_t>;
static void put64(Bytes& b,size_t p,uint64_t v){for(unsigned i=0;i<8;++i)b[p+i]=uint8_t(v>>(8*i));}
static void var(Bytes& b,uint64_t v){while(v>=128){b.push_back(uint8_t(v)|128);v>>=7;}b.push_back(uint8_t(v));}
static uint32_t crc(const Bytes& b){uint32_t c=~0u;for(auto v:b){c^=v;for(int i=0;i<8;++i)c=(c>>1)^(0xedb88320u&(0u-(c&1)));}return ~c;}
static Bytes gzip(const Bytes& raw){
    // Independent RFC1952 fixture with an uncompressed DEFLATE block.
    Bytes b={31,139,8,0,0,0,0,0,0,255,1};
    unsigned n=raw.size();b.push_back(uint8_t(n));b.push_back(uint8_t(n>>8));
    b.push_back(uint8_t(~n));b.push_back(uint8_t((~n)>>8));b.insert(b.end(),raw.begin(),raw.end());
    uint32_t sum=crc(raw);for(unsigned i=0;i<4;++i)b.push_back(uint8_t(sum>>(8*i)));
    for(unsigned i=0;i<4;++i)b.push_back(uint8_t(n>>(8*i)));return b;
}
static Bytes directory(uint64_t id,uint64_t run,size_t length){
    Bytes b;var(b,1);var(b,id);var(b,run);var(b,length);var(b,1);return b;
}
static Bytes archive(bool compressed,bool leaf,const Bytes* vector=nullptr,uint64_t id=3,int zoom=1){
    Bytes tile=vector?*vector:Bytes(png,png+sizeof(png));if(compressed)tile=gzip(tile);
    Bytes entry=directory(id,1,tile.size());if(compressed)entry=gzip(entry);
    Bytes root=leaf?directory(id,0,entry.size()):directory(id,1,tile.size());
    if(compressed)root=gzip(root);
    Bytes b(127,0);std::memcpy(b.data(),"PMTiles",7);b[7]=3;
    put64(b,8,127);put64(b,16,root.size());
    put64(b,24,127+root.size());put64(b,32,2);
    put64(b,40,129+root.size());put64(b,48,leaf?entry.size():0);
    put64(b,56,129+root.size()+(leaf?entry.size():0));put64(b,64,tile.size());
    b[97]=compressed?2:1;b[98]=compressed?2:1;b[99]=vector?1:2;b[100]=b[101]=b[118]=uint8_t(zoom);
    b.insert(b.end(),root.begin(),root.end());b.push_back('{');b.push_back('}');
    if(leaf)b.insert(b.end(),entry.begin(),entry.end());b.insert(b.end(),tile.begin(),tile.end());return b;
}
static bool write(const char* p,const Bytes& data){auto f=SD.open(p,FILE_WRITE);if(!f)return false;bool ok=f.write(data.data(),data.size())==data.size();f.close();return ok;}
int main(){
    sim::hardware.sd_ready=true;storage_init(true);storage_sim_defer(true);
    // Legacy fixtures model an existing card; fresh cards no longer provision /map.
    CHECK(SD.exists("/map")||SD.mkdir("/map"));
    uint8_t* data=nullptr;size_t bytes=0;const TileKey key{1,1,1},missing{1,0,0};
    for(unsigned i=0;i<4;++i){
        auto pack=archive(i&1,i&2);cancel_tiles();CHECK(write(pmtiles_path,pack));
        StorageAccess access;CHECK(bool(access));
        auto meta=offline_metadata();CHECK(meta.zoom_levels==(1u<<1)&&meta.has_region);
        CHECK(read_pmtiles_tile(key,data,bytes)==TileStatus::Ready&&bytes==sizeof(png));
        CHECK(!std::memcmp(data,png,bytes));std::free(data);
        CHECK(read_pmtiles_tile(missing,data,bytes)==TileStatus::Missing&&!data);
    }
    {
        StorageAccess access;CHECK(bool(access));
        Bytes large(25601),out(17345);
        for(size_t i=0;i<large.size();++i)large[i]=uint8_t(i^(i>>8));
        CHECK(write(pmtiles_path,large));
        Archive contiguous;CHECK(contiguous.open());
        CHECK(contiguous.read(7109,out.data(),out.size()));
        CHECK(!std::memcmp(out.data(),large.data()+7109,out.size()));
        CHECK(!contiguous.read(large.size()-1,out.data(),2));
    }
    auto pack=archive(true,true);cancel_tiles();CHECK(write(pmtiles_path,pack));
    const uint32_t gen=storage_stats().media_generation;TileResult result;
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels);std::free(result.pixels);
    CHECK(write("/map/1/0/0.png",Bytes(png,png+sizeof(png))));
    CHECK(request_tile(missing,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels);std::free(result.pixels);
    pack[99]=1;cancel_tiles();CHECK(write(pmtiles_path,pack));
    {StorageAccess access;CHECK(read_pmtiles_tile(key,data,bytes)==TileStatus::Invalid);
    CHECK(read_offline_tile(missing,data,bytes)==TileStatus::Ready);std::free(data);}
    cancel_tiles();CHECK(SD.remove(pmtiles_path));
    pack=archive(true,true);
    const size_t part_size=127;
    const std::string manifest="PMTSPLIT1\n127\n"+std::to_string(pack.size())+"\n";
    CHECK(write(split_manifest,Bytes(manifest.begin(),manifest.end())));
    const unsigned parts=(pack.size()+part_size-1)/part_size;
    for(unsigned i=0;i<parts;++i){
        char path[64];std::snprintf(path,sizeof(path),"%s.%03u",pmtiles_path,i);
        size_t start=i*part_size,end=start+part_size;if(end>pack.size())end=pack.size();
        CHECK(write(path,Bytes(pack.begin()+start,pack.begin()+end)));
    }
    {StorageAccess access;CHECK(bool(access));Archive split;CHECK(split.open()&&split.size()==pack.size());
    Bytes across(31);CHECK(split.read(120,across.data(),across.size()));
    CHECK(!std::memcmp(across.data(),pack.data()+120,across.size()));
    CHECK(!split.read(pack.size()-1,across.data(),2));
    ArchiveValidation validation;Archive verified;CHECK(verified.open(&validation)&&validation.valid);
    verified.close();CHECK(verified.open(&validation)&&verified.read(120,across.data(),across.size()));
    CHECK(read_pmtiles_tile(key,data,bytes)==TileStatus::Ready&&bytes==sizeof(png));std::free(data);}
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels);std::free(result.pixels);
    cancel_tiles();CHECK(SD.remove("/map/region.pmtiles.001"));
    {StorageAccess access;CHECK(read_pmtiles_tile(key,data,bytes)==TileStatus::Invalid);
    CHECK(read_offline_tile(missing,data,bytes)==TileStatus::Ready);std::free(data);}
    cancel_tiles();CHECK(SD.remove(split_manifest));
    auto gz=gzip(Bytes{1,2,3});CHECK(inflate_gzip(gz.data(),gz.size(),100,data,bytes)==TileStatus::Ready&&bytes==3);
    std::free(data);gz[gz.size()-8]^=1;
    CHECK(inflate_gzip(gz.data(),gz.size(),100,data,bytes)==TileStatus::Invalid&&!data);
    CHECK(inflate_gzip(gz.data(),gz.size(),2,data,bytes)==TileStatus::Invalid&&!data);
    // Independent protobuf fixture: transportation layer, class=path,
    // line from (0,2048) to (4096,2048), extent 4096.
    Bytes geom;var(geom,9);var(geom,0);var(geom,4096);var(geom,10);var(geom,8192);var(geom,0);
    auto field=[](Bytes& b,unsigned number,const Bytes& payload){var(b,(number<<3)|2);var(b,payload.size());b.insert(b.end(),payload.begin(),payload.end());};
    Bytes feature;field(feature,2,Bytes{0,0});var(feature,24);var(feature,2);field(feature,4,geom);
    Bytes layer;field(layer,1,Bytes{'t','r','a','n','s','p','o','r','t','a','t','i','o','n'});field(layer,2,feature);
    field(layer,3,Bytes{'c','l','a','s','s'});Bytes value;field(value,1,Bytes{'p','a','t','h'});field(layer,4,value);
    var(layer,40);var(layer,4096);var(layer,120);var(layer,2);
    Bytes mvt;field(mvt,3,layer);
    uint16_t* pixels=nullptr;
    CHECK(render_vector(mvt.data(),mvt.size(),14,pixels)==TileStatus::Ready&&pixels);
    const uint16_t trail=uint16_t((157>>3)<<11|(100>>2)<<5|(57>>3));
    CHECK(pixels[128*256+128]==trail&&pixels[0]!=trail);
    // The standard, alternate divisible and general coordinate conversion
    // paths must rasterize the same normalized geometry identically.
    for(unsigned extent:{8192u,4000u}){
        Bytes g,f,l,t;var(g,9);var(g,0);var(g,extent);var(g,10);var(g,2*extent);var(g,0);
        field(f,2,Bytes{0,0});var(f,24);var(f,2);field(f,4,g);
        field(l,1,Bytes{'t','r','a','n','s','p','o','r','t','a','t','i','o','n'});field(l,2,f);
        field(l,3,Bytes{'c','l','a','s','s'});field(l,4,value);
        var(l,40);var(l,extent);var(l,120);var(l,2);field(t,3,l);
        uint16_t* alternate=nullptr;
        CHECK(render_vector(t.data(),t.size(),14,alternate)==TileStatus::Ready&&alternate);
        CHECK(!std::memcmp(pixels,alternate,256*256*sizeof(uint16_t)));std::free(alternate);
    }
    std::free(pixels);
    {
        set_vector_groups(AllVectorGroups&~Trails);
        CHECK(render_vector(mvt.data(),mvt.size(),14,pixels)==TileStatus::Ready);
        CHECK(pixels[128*256+128]==pixels[0]);std::free(pixels);

        // A single vector tile holds separate street and city name layers.
        // The name at value 17 also exercises a second attribute checkpoint.
        Bytes named;
        auto add_name=[&](const char* source,const char* text,bool city){
            Bytes l,f,g,t;
            field(l,1,Bytes(source,source+std::strlen(source)));
            if(city){var(g,9);var(g,4096);var(g,2048);}else g=geom;
            field(f,2,Bytes{0,17});var(f,24);var(f,city?1:2);field(f,4,g);field(l,2,f);
            field(l,3,Bytes{'n','a','m','e'});
            for(unsigned i=0;i<17;++i)field(l,4,Bytes{});
            field(t,1,Bytes(text,text+std::strlen(text)));field(l,4,t);
            var(l,120);var(l,2);field(named,3,l);
        };
        add_name("transportation_name","Main St",false);
        add_name("place","Town",true);
        auto ink=[](const uint16_t* p,unsigned row){
            for(unsigned y=row;y<row+14;++y)for(unsigned x=64;x<192;++x)
                if(p[y*256+x]!=p[0])return true;
            return false;
        };
        set_vector_groups(Places);
        CHECK(render_vector(named.data(),named.size(),14,pixels)==TileStatus::Ready);
        CHECK(ink(pixels,45)&&!ink(pixels,121));std::free(pixels);
        set_vector_groups(Streets);
        CHECK(render_vector(named.data(),named.size(),14,pixels)==TileStatus::Ready);
        CHECK(!ink(pixels,45)&&ink(pixels,121));std::free(pixels);
        CHECK(render_vector(named.data(),named.size(),11,pixels)==TileStatus::Ready);
        CHECK(!ink(pixels,121));std::free(pixels);
        set_vector_groups(AllVectorGroups);
    }
    CHECK(render_vector(mvt.data(),mvt.size()-1,14,pixels)==TileStatus::Invalid&&!pixels);
    {
        // One valid multipolygon with 8,196 vertical edges used to reject
        // the whole tile. Include a hole, clipped edges, and a road above it.
        Bytes rings;int last_x=0,last_y=0;
        auto vertex=[&](int x,int y){
            auto zig=[](int v){return unsigned(v<0?-2*v-1:2*v);};
            var(rings,zig(x-last_x));var(rings,zig(y-last_y));last_x=x;last_y=y;
        };
        auto square=[&](int x,int y,int size,bool hole=false){
            var(rings,9);vertex(x,y);var(rings,26);
            if(hole){vertex(x,y+size);vertex(x+size,y+size);vertex(x+size,y);}
            else{vertex(x+size,y);vertex(x+size,y+size);vertex(x,y+size);}
            var(rings,15);
        };
        for(int i=0;i<4096;++i)square(2*(i%128),4*(i/128),1);
        square(-8,160,272);square(32,180,20,true);
        Bytes water,polygon,dense;
        field(water,1,Bytes{'w','a','t','e','r'});
        var(polygon,24);var(polygon,3);field(polygon,4,rings);field(water,2,polygon);
        var(water,40);var(water,256);var(water,120);var(water,2);
        field(dense,3,water);field(dense,3,layer);
        CHECK(render_vector(dense.data(),dense.size(),9,pixels)==TileStatus::Ready&&pixels);
        CHECK(pixels[0]!=pixels[3]&&pixels[128*256+128]==trail);
        CHECK(pixels[190*256]==pixels[0]&&pixels[190*256+255]==pixels[0]);
        CHECK(pixels[190*256+40]==pixels[3]);std::free(pixels);
        set_vector_groups(AllVectorGroups&~Water);
        CHECK(render_vector(dense.data(),dense.size(),9,pixels)==TileStatus::Ready);
        CHECK(pixels[0]==pixels[3]&&pixels[128*256+128]==trail);std::free(pixels);
        set_vector_groups(AllVectorGroups);
    }
    pack=archive(true,true,&mvt);cancel_tiles();CHECK(write(pmtiles_path,pack));
    {StorageAccess access;CHECK(bool(access));TileEncoding encoding=TileEncoding::PNG;
    CHECK(read_pmtiles_tile(key,data,bytes,&encoding)==TileStatus::Ready&&encoding==TileEncoding::MVT&&bytes==mvt.size());std::free(data);}
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels&&result.pixels[128*256+128]==trail);std::free(result.pixels);
    auto before=pmtiles_cache_stats();CHECK(before.misses>=2&&before.bytes<=512*1024);
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels);std::free(result.pixels);
    auto after=pmtiles_cache_stats();CHECK(after.hits>=before.hits+2&&after.misses==before.misses);
    CHECK(after.header_hits>before.header_hits&&after.root_hits>before.root_hits&&after.leaf_hits>before.leaf_hits);
    cancel_tiles();CHECK(pmtiles_cache_stats().bytes==0);
    // Two sequential tiles share one archive lease. Tile IDs 3 and 4 map to
    // (1,1) and (1,0) at z1. Use a second payload to catch offset mistakes.
    {
        StorageAccess access;CHECK(bool(access));
        Bytes pair=archive(false,false,&mvt);
        Bytes root{2,3,1,1,1};var(root,mvt.size());var(root,3);var(root,1);var(root,0);
        pair.resize(127);put64(pair,16,root.size());put64(pair,24,127+root.size());
        put64(pair,40,129+root.size());put64(pair,56,129+root.size());put64(pair,64,mvt.size()+3);
        pair.insert(pair.end(),root.begin(),root.end());pair.push_back('{');pair.push_back('}');
        pair.insert(pair.end(),mvt.begin(),mvt.end());pair.insert(pair.end(),{4,5,6});
        CHECK(write(pmtiles_path,pair));begin_pmtiles_cache(gen,88);
        TileEncoding enc;TileKey neighbor{1,1,0};
        CHECK(read_pmtiles_tile(key,data,bytes,&enc,nullptr,&neighbor)==TileStatus::Ready);
        CHECK(bytes==mvt.size());std::free(data);
        CHECK(read_pmtiles_tile(neighbor,data,bytes,&enc)==TileStatus::Ready);
        CHECK(bytes==3&&data[0]==4&&data[2]==6);std::free(data);
        CHECK(pmtiles_cache_stats().opens==1&&pmtiles_cache_stats().paired==1);
        CHECK(read_pmtiles_tile(neighbor,data,bytes,&enc,nullptr,&key)==TileStatus::Ready);
        CHECK(bytes==3);std::free(data);
        CHECK(read_pmtiles_tile(key,data,bytes,&enc)==TileStatus::Ready);
        CHECK(bytes==mvt.size()&&!std::memcmp(data,mvt.data(),bytes));std::free(data);
        CHECK(pmtiles_cache_stats().opens==2&&pmtiles_cache_stats().paired==2);
        // A two-ID run uses one independently owned decoded payload.
        clear_pmtiles_cache();
        Bytes run{1,3,2};var(run,mvt.size());var(run,1);
        pair.resize(127);put64(pair,16,run.size());put64(pair,24,127+run.size());
        put64(pair,40,129+run.size());put64(pair,56,129+run.size());put64(pair,64,mvt.size());
        pair.insert(pair.end(),run.begin(),run.end());pair.push_back('{');pair.push_back('}');
        pair.insert(pair.end(),mvt.begin(),mvt.end());
        CHECK(write(pmtiles_path,pair));begin_pmtiles_cache(gen,88);
        CHECK(read_pmtiles_tile(key,data,bytes,&enc,nullptr,&neighbor)==TileStatus::Ready);
        CHECK(bytes==mvt.size());data[0]^=1;std::free(data);
        CHECK(read_pmtiles_tile(neighbor,data,bytes,&enc)==TileStatus::Ready);
        CHECK(bytes==mvt.size()&&!std::memcmp(data,mvt.data(),bytes));std::free(data);
        CHECK(pmtiles_cache_stats().opens==1&&pmtiles_cache_stats().paired==1);
        begin_pmtiles_cache(gen+1,88);CHECK(!pmtiles_cache_stats().opens&&!pmtiles_cache_stats().bytes);
        clear_pmtiles_cache();
    }
    // Malformed MVT payload falls back to a valid legacy tile after decode.
    Bytes invalid{255};pack=archive(false,false,&invalid);cancel_tiles();CHECK(write(pmtiles_path,pack));
    CHECK(write("/map/1/1/1.png",Bytes(png,png+sizeof(png))));
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels);std::free(result.pixels);
    cancel_tiles();
    const char json[]="{\"nested\":{\"attribution\":\"ignore\"},\"attribution\":\"<a href=\\\"https://example.org\\\">Map data</a> \\u00a9 Test\"}";
    char credit[192];CHECK(extract_attribution(reinterpret_cast<const uint8_t*>(json),sizeof(json)-1,credit,sizeof(credit)));
    CHECK(!std::strcmp(credit,"Map data (c) Test"));
    const char text[]="name: test\nattribution: Legacy source\n";
    CHECK(write("/map/attribution.txt",Bytes(text,text+sizeof(text)-1)));
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels&&!std::strcmp(result.attribution,"Legacy source"));std::free(result.pixels);
    cancel_tiles();
    // Two archives can have identical directory offsets but different payloads.
    CHECK(write("/map/Trail.pmtiles",archive(true,true,&mvt)));
    CHECK(write("/map/Raster.pmtiles",archive(true,true)));
    CHECK(write("/map/Broken.pmtiles",Bytes{1,2,3}));
    static Catalog catalog;
    {StorageAccess access;CHECK(scan_catalog(catalog));CHECK(catalog.count==4);
    CHECK(!std::strcmp(catalog.packs[0].name,"Broken.pmtiles")&&catalog.packs[0].state==PackState::Invalid);}
    CHECK(!select_map("../escape.pmtiles"));CHECK(select_map("Trail.pmtiles"));
    char active[map_name_capacity];selected_map(active,sizeof(active));CHECK(!std::strcmp(active,"Trail.pmtiles"));
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels[128*256+128]==trail);std::free(result.pixels);
    CHECK(request_tile(key,gen));CHECK(select_map("Raster.pmtiles"));
    CHECK(storage_sim_pump()&&!poll_tile(result)); // old selection cannot publish
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels[128*256+128]!=trail);std::free(result.pixels);
    CHECK(select_map(""));CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels);std::free(result.pixels);
    CHECK(select_map("region.pmtiles"));cancel_tiles();
    // Scoped vector-first, strict modes, malformed preferred tile fallback.
    CHECK(write("/map/USA/NC/Trail.pmtiles",archive(true,true,&mvt)));
    CHECK(write("/map/USA/NC/Raster.pmtiles",archive(true,true)));
    CHECK(write("/map/USA/NC/Broken.pmtiles",archive(false,false,&invalid)));
    Scope scope;std::strcpy(scope.primary,"/map/USA/NC");CHECK(save_scope(scope));
    static LayerRules rules;auto rule=layer_rule(rules,"/map/USA/NC/Broken.pmtiles");rule.priority=100;CHECK(set_layer_rule(rules,rule)&&save_layer_rules(rules));
    invalidate_scope_index();CHECK(request_scope_index(gen)&&storage_sim_pump());
    Metadata meta;CHECK(scope_index_metadata(meta,gen)&&meta.zoom_levels);
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels[128*256+128]==trail);std::free(result.pixels);
    auto hits=pmtiles_cache_stats().hits;
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels[128*256+128]==trail);std::free(result.pixels);
    CHECK(pmtiles_cache_stats().hits>hits&&pmtiles_cache_stats().bytes<=512*1024);
    CHECK(request_tile({2,3,3},gen,nullptr,true)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels&&last_tile_stats().parents==1);
    CHECK(std::strstr(result.attribution,"Lower detail"));std::free(result.pixels);
    CHECK(request_tile({5,31,31},gen,nullptr,true)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Missing&&!result.pixels);
    for(unsigned level=1;level<=3;++level){
        const unsigned scale=1u<<level;
        for(unsigned y=0;y<scale;++y)for(unsigned x=0;x<scale;++x){
            std::vector<uint16_t> grid(65536);
            for(unsigned i=0;i<grid.size();++i)grid[i]=uint16_t(i);
            expand_parent(grid.data(),{int(level),int(x),int(y)},level);
            for(unsigned i=0;i<grid.size();++i)
                CHECK(grid[i]==((256*y+i/256)/scale)*256+(256*x+i%256)/scale);
        }
    }
    scope.basemap=BasemapPreference::RasterOnly;CHECK(save_scope(scope));invalidate_scope_index();
    CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen));
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels[128*256+128]!=trail);std::free(result.pixels);
    rule=layer_rule(rules,"/map/USA/NC/Raster.pmtiles");rule.enabled=false;CHECK(set_layer_rule(rules,rule)&&save_layer_rules(rules));
    invalidate_scope_index();CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen));
    CHECK(!meta.zoom_levels);CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Missing&&!result.pixels);
    cancel_tiles();
    SD.mkdir("/map/inbox");SD.mkdir("/map/Imported");
    CHECK(write("/map/inbox/Test.pmtiles",archive(false,true)));
    PackOperation op;PackOutcome outcome;std::strcpy(op.source,"/map/inbox/Test.pmtiles");
    CHECK(manage_pack(op,outcome)&&outcome.details.compatible&&outcome.details.root_valid);
    CHECK(outcome.details.sampled==1&&outcome.details.passed==1);
    auto damaged=archive(true,true);damaged.back()^=1;
    CHECK(write(op.source,damaged)&&manage_pack(op,outcome));
    CHECK(outcome.details.root_valid&&outcome.details.sampled==1&&!outcome.details.passed);
    CHECK(write(op.source,archive(false,true)));
    op.action=PackAction::Import;std::strcpy(op.destination,"/map/Imported/Test.pmtiles");
    CHECK(manage_pack(op,outcome)&&outcome.changed&&!SD.exists(op.source)&&SD.exists(op.destination));
    CHECK(write(op.source,archive(false,true)));CHECK(!manage_pack(op,outcome)&&SD.exists(op.source));
    op.action=PackAction::Rename;std::strcpy(op.source,"/map/Imported/Test.pmtiles");std::strcpy(op.destination,"/map/Imported/Renamed.pmtiles");
    CHECK(manage_pack(op,outcome)&&SD.exists(op.destination));
    op.action=PackAction::Delete;std::strcpy(op.source,op.destination);
    CHECK(manage_pack(op,outcome)&&!SD.exists(op.source));
    const auto split=archive(false,true);const std::string split_base="/map/inbox/Split.pmtiles";
    std::string mf="PMTSPLIT1\n127\n"+std::to_string(split.size())+"\n";
    CHECK(write((split_base+".parts").c_str(),Bytes(mf.begin(),mf.end())));
    for(unsigned i=0;i<(split.size()+126)/127;++i){
        char suffix[8];std::snprintf(suffix,sizeof(suffix),".%03u",i);size_t start=i*127,end=std::min(split.size(),start+127);
        CHECK(write((split_base+suffix).c_str(),Bytes(split.begin()+start,split.begin()+end)));
    }
    op.action=PackAction::Import;std::strcpy(op.source,split_base.c_str());std::strcpy(op.destination,"/map/Imported/Split.pmtiles");
    CHECK(manage_pack(op,outcome)&&outcome.changed);
    op.action=PackAction::Inspect;std::strcpy(op.source,op.destination);CHECK(manage_pack(op,outcome)&&outcome.details.split&&outcome.details.root_valid);
    op.action=PackAction::Delete;CHECK(manage_pack(op,outcome)&&!SD.exists("/map/Imported/Split.pmtiles.parts"));
    // Bad exact payloads at the two regional handoffs. A bad intermediate
    // parent must not prevent a valid base two levels down from being used.
    CHECK(SD.mkdir("/map/Handoffs"));
    for(int z:{5,6,7,8,9,10}){
        int mid=1<<(z-1);uint64_t id=0;
        CHECK(pmtiles::tile_id(z,mid,mid,id));
        char path[64];std::snprintf(path,sizeof(path),"/map/Handoffs/z%d.pmtiles",z);
        CHECK(write(path,archive(false,false,(z==5||z==8)?&mvt:&invalid,id,z)));
    }
    Scope handoffs;std::strcpy(handoffs.primary,"/map/Handoffs");CHECK(save_scope(handoffs));
    invalidate_scope_index();CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen));
    for(int z:{6,7,9,10}){
        int mid=1<<(z-1);TileKey child{z,mid,mid};
        CHECK(request_tile(child,gen,nullptr,false)&&storage_sim_pump()&&poll_tile(result));
        CHECK(result.status==TileStatus::Invalid&&!result.pixels);
        CHECK(request_tile(child,gen,nullptr,true)&&storage_sim_pump()&&poll_tile(result));
        CHECK(result.status==TileStatus::Ready&&result.pixels);
        CHECK(std::strstr(result.attribution,z<8?"Lower detail (z5)":"Lower detail (z8)"));
        std::free(result.pixels);
    }
    // An offline-configured online provider must not suppress local
    // low-detail recovery at the regional handoffs.
    OnlineConfig unconfigured;source_configure(unconfigured,true);
    CHECK(source_can_prefetch_local());
    OnlineConfig provider;provider.mode=Connectivity::Offline;
    std::strcpy(provider.url,"https://tiles.example.org/{z}/{x}/{y}.png");
    std::strcpy(provider.attribution,"Test tiles");
    source_configure(provider,true);CHECK(!source_can_prefetch_local());
    for(int z:{6,7,9,10}){
        const int mid=1<<(z-1);TileKey child{z,mid,mid};
        CHECK(source_request(child,gen,true)&&storage_sim_pump());
        CHECK(!source_poll(result)&&source_pending());
        CHECK(storage_sim_pump()&&source_poll(result)&&result.status==TileStatus::Ready&&result.pixels);
        CHECK(std::strstr(result.attribution,z<8?"Lower detail (z5)":"Lower detail (z8)"));
        std::free(result.pixels);
    }
    // Release while an index is admitted, then reopen after it drains.
    source_release_configuration();invalidate_scope_index();
    CHECK(request_scope_index(gen));release_scope_index();
    CHECK(!request_scope_index(gen));CHECK(storage_sim_pump());
    scope_index_maintenance();CHECK(!scope_index_metadata(meta,gen));
    CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen));
    // Release while a tile still owns the old spatial index.
    CHECK(request_tile({6,32,32},gen));release_scope_index();
    CHECK(!request_scope_index(gen));CHECK(storage_sim_pump());
    scope_index_maintenance();CHECK(!tile_pending()&&!scope_index_metadata(meta,gen));
    CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen));
    CHECK(request_tile({5,16,16},gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Ready&&result.pixels);std::free(result.pixels);
    release_scope_index();scope_index_maintenance();
    // No basemap collections: a selected empty Tracks folder must be a
    // successful empty spatial index, without repairing the SD tree on open.
    Scope track_only;clear_collections(track_only);CHECK(set_collection(track_only,track_data_root,true));
    auto* track_rules=static_cast<LayerRules*>(storage_allocate(sizeof(LayerRules)));CHECK(track_rules);
    new(track_rules) LayerRules{};CHECK(save_map_settings(track_only,*track_rules));std::free(track_rules);
    CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen)&&!meta.zoom_levels);
    release_scope_index();scope_index_maintenance();
    // A file removed without a map-change notification must signal a rebuild,
    // not convert a missing archive into an invalid tile or repeat forever.
    constexpr char disappearing[]="/maps/mapsdata/vanishing.pmtiles";
    CHECK(write(disappearing,archive(true,true,&mvt)));
    Scope disappearing_scope;clear_collections(disappearing_scope);CHECK(set_collection(disappearing_scope,disappearing,true));
    static LayerRules clean_rules;CHECK(save_map_settings(disappearing_scope,clean_rules));
    CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen)&&meta.zoom_levels);
    CHECK(SD.remove(disappearing));
    CHECK(request_tile(key,gen)&&storage_sim_pump()&&poll_tile(result));
    CHECK(result.status==TileStatus::Missing&&!result.pixels&&consume_missing_scope_source());
    CHECK(!consume_missing_scope_source());invalidate_scope_index();
    CHECK(request_scope_index(gen)&&storage_sim_pump()&&scope_index_metadata(meta,gen)&&!meta.zoom_levels);
    CHECK(!consume_missing_scope_source());release_scope_index();scope_index_maintenance();
    storage_sim_defer(false);return 0;
}
