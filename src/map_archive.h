#pragma once
#include <SD.h>
#include "map_scope.h"
#include <cstdint>
#include <cstddef>
namespace maps {
// A logical read-only archive over a normal file or a manifest of equal-size
// numbered parts. Caller holds StorageAccess throughout the object's lifetime.
constexpr const char* split_manifest="/map/region.pmtiles.parts";
struct ArchiveValidation {
    uint64_t part_size=0,total=0;
    bool valid=false;
    char name[scope_path_capacity]{};
};
class Archive {
    File file_;
    char base_[scope_path_capacity]{};
    uint64_t size_=0,part_size_=0;
    unsigned count_=0,current_=0;
    bool split_=false,missing_=false,detect_missing_=false;
    bool open_part(unsigned index);
public:
    explicit Archive(bool detect_missing=false):detect_missing_(detect_missing){}
    ~Archive(){close();}
    Archive(const Archive&)=delete;
    Archive& operator=(const Archive&)=delete;
    bool open(ArchiveValidation* validation=nullptr);
    bool open_named(const char* name,ArchiveValidation* validation=nullptr);
    bool open_path(const char* path,ArchiveValidation* validation=nullptr);
    bool is_split() const{return split_;}
    bool missing_source() const{return missing_;}
    unsigned part_count() const{return split_?count_:1;}
    void close();
    uint64_t size() const{return size_;}
    bool read(uint64_t offset,uint8_t* dest,size_t bytes);
};
}
