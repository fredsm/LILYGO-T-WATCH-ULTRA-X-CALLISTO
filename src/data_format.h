#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cctype>
#include <initializer_list>

// Content identifiers only; no filename, folder, storage or UI dependency.
namespace data_format {
enum class Type:uint8_t {Unknown,PMTiles,GPX,GeoJSON,KML,Waypoints,CarHistory,Protected,SplitArchive,NativeTrack};
inline constexpr char waypoint_header[]="#CALLISTO,WAYPOINTS,1,";
inline constexpr char waypoint_header_v2[]="#CALLISTO,WAYPOINTS,2,";
inline constexpr char car_header[]="#CALLISTO,CAR_HISTORY,1,";
inline constexpr char track_creator[]="CALLISTO Track Logger v1";
inline constexpr size_t probe_limit=4096;
// Strict unsigned decimal fields; do not allow signs, overflow, whitespace
// or scanf's implementation-defined out-of-range conversions.
inline bool uint_field(const char*& p,uint32_t& out,char delimiter){
    if(!p||*p<'0'||*p>'9')return false;
    uint32_t value=0;
    do{unsigned digit=unsigned(*p++-'0');if(value>(UINT32_MAX-digit)/10)return false;value=value*10+digit;}while(*p>='0'&&*p<='9');
    if(*p!=delimiter)return false;
    out=value;if(delimiter)++p;return true;
}
inline bool starts(const char* p,const char* end,const char* token){
    const size_t n=std::strlen(token);return size_t(end-p)>=n&&!std::memcmp(p,token,n);
}
inline void space(const char*& p,const char* end){while(p<end&&(*p==' '||*p=='\r'||*p=='\n'||*p=='\t'))++p;}
inline bool xml_name(char c){return std::isalnum(static_cast<unsigned char>(c))||c=='_'||c=='-'||c=='.'||c==':';}
inline bool skip_until(const char*& p,const char* end,const char* token){
    while(p<end){if(starts(p,end,token)){p+=std::strlen(token);return true;}++p;}return false;
}
// A bounded top-level JSON member scan. Nested "type" strings, including
// those inside properties, never select a parser. The GeoJSON parser later
// validates the complete document, geometry, depth and point limits.
inline bool geojson_type(const char* p,const char* end){
    unsigned depth=0;bool expect_key=false;
    while(p<end){
        space(p,end);if(p==end)break;
        char c=*p++;
        if(c=='{'||c=='['){if(++depth>24)return false;if(depth==1){if(c!='{')return false;expect_key=true;}continue;}
        if(c=='}'||c==']'){if(!depth||!--depth)return false;continue;}
        if(c==','&&depth==1){expect_key=true;continue;}
        if(c!='"')continue;
        const char* begin=p;bool escaped=false;
        while(p<end&&*p!='"'){if(*p++=='\\'){escaped=true;if(p==end)return false;++p;}}
        if(p==end)return false;const size_t n=p-begin;++p;
        if(depth!=1||!expect_key)continue;
        expect_key=false;
        if(escaped||n!=4||std::memcmp(begin,"type",4))continue;
        space(p,end);if(p==end||*p++!=':')return false;space(p,end);
        if(p==end||*p++!='"')return false;
        for(const char* type:{"Feature","FeatureCollection","GeometryCollection","Point","MultiPoint","LineString","MultiLineString","Polygon","MultiPolygon"}){
            const size_t len=std::strlen(type);if(size_t(end-p)>len&&!std::memcmp(p,type,len)&&p[len]=='"')return true;
        }return false;
    }return false;
}
inline Type identify(const void* data,size_t size){
    if(!data||!size)return Type::Unknown;
    const char* p=static_cast<const char*>(data);const char* end=p+size;
    if(starts(p,end,"PMTiles")&&size>=8&&static_cast<unsigned char>(p[7])==3)return Type::PMTiles;
    if(starts(p,end,"PMTSPLIT1\n"))return Type::SplitArchive;
    if(size>=8&&(!std::memcmp(p,"CTRK1\r\n",8)||!std::memcmp(p,"CTRK2\r\n",8)))return Type::NativeTrack;
    if(starts(p,end,"TWENC"))return Type::Protected;
    if(starts(p,end,waypoint_header)||starts(p,end,waypoint_header_v2))return Type::Waypoints;
    if(starts(p,end,car_header))return Type::CarHistory;
    if(size>=3&&static_cast<unsigned char>(p[0])==0xef&&static_cast<unsigned char>(p[1])==0xbb&&static_cast<unsigned char>(p[2])==0xbf)p+=3;
    space(p,end);if(p==end)return Type::Unknown;
    if(*p=='{')return geojson_type(p,end)?Type::GeoJSON:Type::Unknown;
    // Accept declarations/comments, but not DTD/entity declarations or a
    // nested tag masquerading as a document root.
    while(p<end){
        if(starts(p,end,"<?xml")&&size_t(end-p)>5&&std::isspace(static_cast<unsigned char>(p[5]))){p+=5;if(!skip_until(p,end,"?>"))return Type::Unknown;}
        else if(starts(p,end,"<!--")){p+=4;if(!skip_until(p,end,"-->"))return Type::Unknown;}
        else break;
        space(p,end);
    }
    if(p==end||*p++!='<')return Type::Unknown;
    const char* local=p;while(p<end&&xml_name(*p)){if(*p==':')local=p+1;++p;}
    if(p==end||!(*p=='>'||*p=='/'||std::isspace(static_cast<unsigned char>(*p))))return Type::Unknown;
    if(p-local==3&&!std::memcmp(local,"gpx",3))return Type::GPX;
    if(p-local==3&&!std::memcmp(local,"kml",3))return Type::KML;
    return Type::Unknown;
}
}

