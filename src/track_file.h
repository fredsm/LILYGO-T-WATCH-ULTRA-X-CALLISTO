#pragma once
#include "track_format.h"
#include <SD.h>
namespace track_format {
enum class Read {Ready,End,Partial,Invalid,Io};
inline bool read_header(File& f,Header& h){uint8_t b[header_bytes];return f&&f.size()>=sizeof(b)&&f.seek(0)&&f.read(b,sizeof(b))==sizeof(b)&&decode(b,h);}
inline bool write_header(File& f,const Header& h){uint8_t b[header_bytes];if(!valid(h))return false;encode(h,b);return f.write(b,sizeof(b))==sizeof(b);}
inline Read read_block(File& f,Block& b,unsigned first,unsigned version=legacy_version){
    if(f.position()>f.size())return Read::Io;size_t left=f.size()-f.position();if(!left)return Read::End;if(left<block_header_bytes)return Read::Partial;
    if(f.read(b.header,block_header_bytes)!=block_header_bytes)return Read::Io;if(!block_header_valid(b,first))return Read::Invalid;
    size_t n=b.count()*sizeof(Record);if(left<block_header_bytes+n)return Read::Partial;
    if(f.read(reinterpret_cast<uint8_t*>(b.records),n)!=n)return Read::Io;return validate(b,first,version)?Read::Ready:Read::Invalid;
}
inline bool write_block(File& f,const Block& b){return f.write(b.header,block_header_bytes)==block_header_bytes&&f.write(reinterpret_cast<const uint8_t*>(b.records),b.count()*sizeof(Record))==b.count()*sizeof(Record);}
}
