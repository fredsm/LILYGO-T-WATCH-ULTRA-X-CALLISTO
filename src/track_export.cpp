#include "track_export.h"
#include "track_file.h"
#include "map_scope.h"
#include "storage_manager.h"
#include "data_format.h"
#include <cstdio>
#include <ctime>
#include <cstdlib>
namespace track_export {
namespace {
constexpr char folder[]="/GPS/TrackExports",temporary[]="/GPS/TrackExports/.export.part";
bool write(File& f,const char* s){size_t n=strlen(s);return f.write(reinterpret_cast<const uint8_t*>(s),n)==n;}
bool utc_time(time_t stamp,tm& utc){
#ifdef _WIN32
    return gmtime_s(&utc,&stamp)==0;
#else
    return gmtime_r(&stamp,&utc)!=nullptr;
#endif
}
}
Result gpx(const char* source,bool (*keep_going)(void*),void* context){
    if(!source||!maps::map_data_path(source)||!maps::in_folder(source,maps::track_data_root)||!track_format::native_name(source))return Result::Invalid;
    const char* name=strrchr(source,'/');if(!name||name[1]=='.'||strlen(name+1)>79)return Result::Invalid;++name;
    char target[128];int written=snprintf(target,sizeof(target),"%s/%.*s.gpx",folder,int(strlen(name)-4),name);if(written<0||size_t(written)>=sizeof(target))return Result::Invalid;
    StorageAccess access;if(!access)return Result::Unavailable;
    const auto generation=storage_stats().media_generation;
    auto current=[&](){return storage_stats().media_generation==generation&&(!keep_going||keep_going(context));};
    if(!current())return Result::Cancelled;
    auto in=SD.open(source,FILE_READ);track_format::Header header;if(!track_format::read_header(in,header))return Result::Invalid;
    if(SD.exists(target))return Result::Exists;
    if(!storage_path_missing(target))return Result::Unavailable;
    if((!SD.exists("/GPS")&&!SD.mkdir("/GPS"))||(!SD.exists(folder)&&!SD.mkdir(folder)))return Result::Unavailable;
    if(SD.exists(temporary)&&!SD.remove(temporary))return Result::Unavailable;
    auto* block=static_cast<track_format::Block*>(storage_allocate(sizeof(track_format::Block)));if(!block)return Result::Unavailable;
    auto out=SD.open(temporary,FILE_WRITE);Result result=Result::Saved;unsigned count=0,entries=0;
    bool ok=out&&write(out,"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"")&&write(out,data_format::track_creator)&&write(out,"\" xmlns=\"http://www.topografix.com/GPX/1/1\"><trk><name>CALLISTO recorded track</name>\n");
    while(ok){
        if(!current()){result=Result::Cancelled;ok=false;break;}
        auto r=track_format::read_block(in,*block,entries,header.version);if(r==track_format::Read::End)break;if(r!=track_format::Read::Ready){result=r==track_format::Read::Io?Result::Unavailable:Result::Invalid;ok=false;break;}
        for(unsigned i=0;ok&&i<block->count();++i){auto& p=block->records[i];++entries;if(p.pause())continue;
            if(!count||p.split()){if(count)ok=write(out,"</trkseg>\n");ok=ok&&write(out,"<trkseg>\n");}
            char point[128];snprintf(point,sizeof(point),"<trkpt lat=\"%.7f\" lon=\"%.7f\">",p.lat()/1e7,p.lon()/1e7);ok=ok&&write(out,point);
            if(p.altitude_valid()){snprintf(point,sizeof(point),"<ele>%.2f</ele>",p.altitude_cm()/100.);ok=ok&&write(out,point);}
            if(p.utc()){time_t stamp=p.utc();tm utc{};if(!utc_time(stamp,utc)||!strftime(point,sizeof(point),"<time>%Y-%m-%dT%H:%M:%SZ</time>",&utc)){ok=false;result=Result::Invalid;break;}ok=ok&&write(out,point);}
            if(p.external())ok=ok&&write(out,"<src>External GPS</src>");ok=ok&&write(out,"</trkpt>\n");++count;
        }
    }
    if(!count&&ok){result=Result::Invalid;ok=false;}
    if(ok)ok=write(out,"</trkseg>\n</trk></gpx>\n");
    const auto bytes=out?out.position():0;
    if(out)out.flush();out.close();in.close();std::free(block);
    if(ok){auto check=SD.open(temporary,FILE_READ);ok=check&&check.size()==bytes;check.close();}
    if(ok&&!current()){ok=false;result=Result::Cancelled;}
    if(ok){if(SD.exists(target)){result=Result::Exists;ok=false;}else ok=storage_path_missing(target)&&SD.rename(temporary,target);}
    if(!ok&&storage_stats().media_generation==generation&&SD.exists(temporary))SD.remove(temporary);
    return ok?Result::Saved:result==Result::Saved?Result::Unavailable:result;
}
}
