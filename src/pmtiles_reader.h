#pragma once
#include <cstdint>
#include <cstddef>
namespace maps { namespace pmtiles {
constexpr size_t header_bytes=127;
constexpr uint64_t max_directory_bytes=512*1024;
constexpr unsigned max_entries=16384;
struct Range {uint64_t offset=0,length=0;};
struct Header {
    Range root,metadata,leaves,tiles;
    uint8_t internal_compression=0,tile_compression=0,tile_type=0,min_zoom=0,max_zoom=0,center_zoom=0;
    double center_lon=0,center_lat=0;
    double west=0,south=0,east=0,north=0;
    bool has_bounds=false;
};
struct Entry {uint64_t id=0,offset=0,length=0,run=0;};
enum class Status {Ok,Missing,Invalid,Unsupported,Retry};
bool parse_header(const uint8_t* data,size_t n,uint64_t archive_size,Header& out);
bool tile_id(int z,int x,int y,uint64_t& out);
bool tile_coordinates(uint64_t id,int& z,int& x,int& y);
bool directory_count(const uint8_t* data,size_t n,size_t& count);
bool decode_directory(const uint8_t* data,size_t n,Entry* entries,size_t capacity,size_t& count);
const Entry* find_entry(const Entry* entries,size_t count,uint64_t id);
bool within(Range range,uint64_t offset,uint64_t length,Range& out);
}}
