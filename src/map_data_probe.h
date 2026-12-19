#pragma once
#include "data_format.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstdlib>

namespace maps {
// Caller owns a valid File, SD access and a probe_limit-sized PSRAM buffer.
// Large GeoJSON commonly places its top-level type after the features array;
// inspect up to the existing 1 MiB geometry format limit in that case.
inline data_format::Type probe_data_file(File& file,uint8_t* buffer,bool& readable){
    using namespace data_format;
    readable=false;
    if(!file||file.isDirectory()||!buffer)return Type::Unknown;
    const size_t size=file.size(),n=size<probe_limit?size:probe_limit;
    if(file.read(buffer,n)!=n)return Type::Unknown;
    readable=true;auto type=identify(buffer,n);
    if(type!=Type::Unknown||size<=n||size>1024*1024)return type;
    const char* p=reinterpret_cast<const char*>(buffer);const char* end=p+n;
    if(n>=3&&buffer[0]==0xef&&buffer[1]==0xbb&&buffer[2]==0xbf)p+=3;
    space(p,end);if(p==end||*p!='{')return type;
    auto* full=static_cast<uint8_t*>(storage_allocate(size));
    if(!full){readable=false;return type;}
    std::memcpy(full,buffer,n);size_t used=n;
    while(used<size){
        const size_t chunk=size-used<4096?size-used:4096;
        const auto got=file.read(full+used,chunk);if(got!=chunk){readable=false;break;}used+=got;
    }
    if(readable)type=identify(full,size);
    std::free(full);return type;
}
}
