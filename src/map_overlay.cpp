#include "map_overlay.h"
#include "map_scope.h"
#include "data_format.h"
#include "map_data_probe.h"
#include "waypoint_groups.h"
#include "storage_manager.h"
#include "track_file.h"
#include <SD.h>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <cmath>
#include <cctype>
#include <new>
namespace maps {
namespace {
void reset(GpxData& d){d.count=d.line_count=d.waypoint_count=0;}
bool valid_output(const GpxData& d){return d.points&&d.capacity&&d.capacity<=route_point_limit;}
struct Sink {
    GpxData& d;bool limit=false;
    bool line(bool boundary,const char* name){
        if(d.line_count>=gpx_route_limit){limit=true;return false;}
        auto& l=d.lines[d.line_count++];l=GpxLine{};l.first=d.count;l.boundary=boundary;
        std::snprintf(l.name,sizeof(l.name),"%s",name);return true;
    }
    bool point(double lon,double lat,bool waypoint,const char* name){
        RoutePoint p;if(!route_point(lat,lon,p))return false;
        if(waypoint){
            if(d.waypoint_count>=gpx_waypoint_limit){limit=true;return false;}
            auto& w=d.waypoints[d.waypoint_count++];w=GpxWaypoint{};w.point=p;std::snprintf(w.name,sizeof(w.name),"%s",name);
        }else{
            if(!d.line_count)return false;
            if(d.count>=d.capacity){limit=true;return false;}
            auto& l=d.lines[d.line_count-1];p.starts_segment=l.count==0;d.points[d.count++]=p;++l.count;
        }return true;
    }
    bool finish(){
        auto& l=d.lines[d.line_count-1];if(l.count<(l.boundary?4u:2u))return false;
        if(l.boundary){auto& a=d.points[l.first];auto& b=d.points[l.first+l.count-1];if(a.lat_e7!=b.lat_e7||a.lon_e7!=b.lon_e7)return false;}
        return true;
    }
};
struct Span{const char* p=nullptr;const char* end=nullptr;};
struct Json {
    const char* p;const char* end;Sink& sink;
    void ws(){while(p<end&&(*p==' '||*p=='\r'||*p=='\n'||*p=='\t'))++p;}
    bool take(char c){ws();if(p==end||*p!=c)return false;++p;return true;}
    bool str(char* out,size_t cap){
        if(!take('"'))return false;size_t n=0;
        while(p<end){unsigned char c=*p++;if(c=='"'){if(cap)out[n]=0;return true;}if(c<32)return false;
            if(c=='\\'){if(p==end)return false;c=*p++;
                if(c=='u'){for(int i=0;i<4;++i){if(p==end||!std::isxdigit(static_cast<unsigned char>(*p++)))return false;}c='?';}
                else if(c=='n'||c=='r'||c=='t'||c=='b'||c=='f')c=' ';
                else if(c!='"'&&c!='\\'&&c!='/')return false;
            }
            if(cap&&n+1<cap)out[n++]=c<127?char(c):'?';
        }return false;
    }
    bool num(double& v){
        ws();const char* start=p;if(p<end&&*p=='-')++p;
        if(p==end)return false;
        if(*p=='0')++p;else{if(*p<'1'||*p>'9')return false;while(p<end&&*p>='0'&&*p<='9')++p;}
        if(p<end&&*p=='.'){++p;const char* q=p;while(p<end&&*p>='0'&&*p<='9')++p;if(q==p)return false;}
        if(p<end&&(*p=='e'||*p=='E')){++p;if(p<end&&(*p=='+'||*p=='-'))++p;const char* q=p;while(p<end&&*p>='0'&&*p<='9')++p;if(q==p)return false;}
        size_t n=p-start;if(n>=64)return false;char b[64];std::memcpy(b,start,n);b[n]=0;char* q;v=std::strtod(b,&q);return !*q&&std::isfinite(v);
    }
    bool literal(const char* s){ws();size_t n=std::strlen(s);if(size_t(end-p)<n||std::memcmp(p,s,n))return false;p+=n;return true;}
    bool skip(unsigned depth){
        if(depth>24){sink.limit=true;return false;}ws();if(p==end)return false;
        if(*p=='"')return str(nullptr,0);
        if(*p=='{'||*p=='['){
            bool obj=*p++=='{';char close=obj?'}':']';if(take(close))return true;
            do{if(obj&&(!str(nullptr,0)||!take(':')))return false;if(!skip(depth+1))return false;if(take(close))return true;}while(take(','));return false;
        }
        if(*p=='t')return literal("true");if(*p=='f')return literal("false");if(*p=='n')return literal("null");double v;return num(v);
    }
    bool position(bool waypoint,const char* name){
        double lon,lat,ignored;if(!take('[')||!num(lon)||!take(',')||!num(lat))return false;
        unsigned extra=0;while(take(',')){if(++extra>2||!num(ignored))return false;}
        return take(']')&&sink.point(lon,lat,waypoint,name);
    }
    bool line(bool boundary,const char* name){
        if(!take('[')||!sink.line(boundary,name))return false;
        do{if(!position(false,name))return false;if(take(']'))return sink.finish();}while(take(','));return false;
    }
    bool coordinates(const char* type,const char* name){
        if(!std::strcmp(type,"Point"))return position(true,name);
        if(!std::strcmp(type,"LineString"))return line(false,name);
        bool points=!std::strcmp(type,"MultiPoint"),lines=!std::strcmp(type,"MultiLineString"),poly=!std::strcmp(type,"Polygon"),multi=!std::strcmp(type,"MultiPolygon");
        if(!points&&!lines&&!poly&&!multi)return false;
        if(!take('['))return false;if(take(']'))return true;
        do{
            if(points){if(!position(true,name))return false;}
            else if(multi){
                if(!take('['))return false;do{if(!line(true,name))return false;if(take(']'))break;if(!take(','))return false;}while(true);
            }else if(!line(poly,name))return false;
            if(take(']'))return true;
        }while(take(','));return false;
    }
    bool property_name(Span span,char* name){
        if(!span.p)return true;Json j{span.p,span.end,sink};if(j.literal("null"))return true;if(!j.take('{'))return false;if(j.take('}'))return true;
        do{char key[32];if(!j.str(key,sizeof(key))||!j.take(':'))return false;
            j.ws();if(!std::strcmp(key,"name")&&j.p<j.end&&*j.p=='"'){if(!j.str(name,64))return false;}else if(!j.skip(0))return false;
            if(j.take('}'))return true;
        }while(j.take(','));return false;
    }
    bool object(unsigned depth,const char* inherited){
        if(depth>8){sink.limit=true;return false;}if(!take('{'))return false;
        char type[32]{},name[64]{};std::snprintf(name,sizeof(name),"%s",inherited);
        Span coords,features,geometry,geometries,props;
        do{
            char key[32];if(!str(key,sizeof(key))||!take(':'))return false;
            if(!std::strcmp(key,"type")){if(type[0]||!str(type,sizeof(type)))return false;}
            else{
                Span* dst=nullptr;
                if(!std::strcmp(key,"coordinates"))dst=&coords;else if(!std::strcmp(key,"features"))dst=&features;else if(!std::strcmp(key,"geometry"))dst=&geometry;else if(!std::strcmp(key,"geometries"))dst=&geometries;else if(!std::strcmp(key,"properties"))dst=&props;
                ws();const char* start=p;if(!skip(0))return false;
                if(dst){if(dst->p)return false;*dst={start,p};}
            }
            if(take('}'))break;if(!take(','))return false;
        }while(true);
        if(!property_name(props,name))return false;
        if(!std::strcmp(type,"Feature")){
            if(!geometry.p)return false;Json j{geometry.p,geometry.end,sink};if(j.literal("null"))return true;return j.object(depth+1,name);
        }
        if(!std::strcmp(type,"FeatureCollection")||!std::strcmp(type,"GeometryCollection")){
            Span a=!std::strcmp(type,"FeatureCollection")?features:geometries;if(!a.p)return false;
            Json j{a.p,a.end,sink};if(!j.take('['))return false;if(j.take(']'))return true;
            do{if(!j.object(depth+1,name))return false;if(j.take(']'))return true;}while(j.take(','));return false;
        }
        if(!coords.p)return false;Json j{coords.p,coords.end,sink};return j.coordinates(type,name);
    }
};
bool xml_space(char c){return c==' '||c=='\n'||c=='\r'||c=='\t';}
bool xml_name(char c){return std::isalnum(static_cast<unsigned char>(c))||c=='_'||c=='-'||c==':'||c=='.';}
const char* local(const char* s){auto* p=std::strrchr(s,':');return p?p+1:s;}
enum class XKind:uint8_t{Other,Root,Container,Placemark,Multi,Point,Line,Polygon,RingGroup,Ring,Coordinates,Name};
struct XFrame{char tag[48]{};XKind kind=XKind::Other;};
struct Kml {
    const char* p;const char* end;Sink& sink;XFrame frames[24];unsigned depth=0;bool root=false,closed=false;
    unsigned line_start=0,waypoint_start=0;char name[64]{};
    bool prefix(const char* s){size_t n=std::strlen(s);return size_t(end-p)>=n&&!std::memcmp(p,s,n);}
    bool skip_until(const char* s){while(p<end){if(prefix(s)){p+=std::strlen(s);return true;}++p;}return false;}
    void ws(){while(p<end&&xml_space(*p))++p;}
    bool tagname(char* out){unsigned n=0;while(p<end&&xml_name(*p)){if(n>=47){sink.limit=true;return false;}out[n++]=*p++;}out[n]=0;return n!=0;}
    bool number(const char*& q,const char* stop,double& v){
        const char* start=q;while(q<stop&&*q!=','&&!xml_space(*q))++q;size_t n=q-start;if(!n||n>=64)return false;
        char b[64];std::memcpy(b,start,n);b[n]=0;Json j{b,b+n,sink};return j.num(v)&&j.p==j.end;
    }
    bool coordinates(const char* start,const char* stop,XKind parent){
        bool waypoint=parent==XKind::Point,boundary=parent==XKind::Ring;
        if(!waypoint&&!sink.line(boundary,name))return false;
        unsigned count=0;const char* q=start;
        while(q<stop){
            while(q<stop&&xml_space(*q))++q;if(q==stop)break;
            double lon,lat,alt;if(!number(q,stop,lon)||q==stop||*q++!=','||!number(q,stop,lat))return false;
            if(q<stop&&*q==','){++q;if(!number(q,stop,alt))return false;}
            if(q<stop&&!xml_space(*q))return false;
            if(waypoint&&count)return false;
            if(!sink.point(lon,lat,waypoint,name))return false;++count;
        }
        return waypoint?count==1:sink.finish();
    }
    bool finish(const char* tag){
        if(!depth||std::strcmp(frames[depth-1].tag,tag))return false;
        XKind k=frames[--depth].kind;
        if(k==XKind::Placemark){
            for(unsigned i=line_start;i<sink.d.line_count;++i)std::snprintf(sink.d.lines[i].name,64,"%s",name);
            for(unsigned i=waypoint_start;i<sink.d.waypoint_count;++i)std::snprintf(sink.d.waypoints[i].name,64,"%s",name);
        }
        if(k==XKind::Root)closed=true;return true;
    }
    bool tag(){
        if(prefix("?")){++p;return skip_until("?>");}
        if(prefix("!--")){p+=3;return skip_until("-->");}
        if(prefix("!"))return false;
        bool close=prefix("/");if(close)++p;char tag[48];if(!tagname(tag))return false;ws();
        if(close){if(p==end||*p++!='>')return false;return finish(tag);}
        while(p<end&&*p!='>'&&*p!='/'){
            char attr[48];if(!tagname(attr))return false;ws();if(p==end||*p++!='=')return false;ws();
            if(p==end||(*p!='"'&&*p!='\''))return false;char quote=*p++;while(p<end&&*p!=quote){if(*p=='<')return false;++p;}if(p==end)return false;++p;ws();
        }
        bool self=p<end&&*p=='/';if(self)++p;if(p==end||*p++!='>')return false;
        if(depth>=24){sink.limit=true;return false;}auto parent=depth?frames[depth-1].kind:XKind::Other;XKind k=XKind::Other;auto* n=local(tag);
        if(!depth){if(root||closed||std::strcmp(n,"kml"))return false;root=true;k=XKind::Root;}
        else if((parent==XKind::Root||parent==XKind::Container)&&(!std::strcmp(n,"Document")||!std::strcmp(n,"Folder")))k=XKind::Container;
        else if((parent==XKind::Root||parent==XKind::Container)&&!std::strcmp(n,"Placemark")){k=XKind::Placemark;line_start=sink.d.line_count;waypoint_start=sink.d.waypoint_count;name[0]=0;}
        else if(parent==XKind::Placemark||parent==XKind::Multi){
            if(!std::strcmp(n,"MultiGeometry"))k=XKind::Multi;
            else if(!std::strcmp(n,"Point"))k=XKind::Point;else if(!std::strcmp(n,"LineString"))k=XKind::Line;else if(!std::strcmp(n,"Polygon"))k=XKind::Polygon;
            else if(parent==XKind::Placemark&&!std::strcmp(n,"name"))k=XKind::Name;
        }else if(parent==XKind::Polygon&&(!std::strcmp(n,"outerBoundaryIs")||!std::strcmp(n,"innerBoundaryIs")))k=XKind::RingGroup;
        else if(parent==XKind::RingGroup&&!std::strcmp(n,"LinearRing"))k=XKind::Ring;
        else if((parent==XKind::Point||parent==XKind::Line||parent==XKind::Ring)&&!std::strcmp(n,"coordinates"))k=XKind::Coordinates;
        auto& frame=frames[depth++];std::snprintf(frame.tag,48,"%s",tag);frame.kind=k;
        if(self)return k!=XKind::Coordinates&&finish(tag);
        if(k==XKind::Coordinates||k==XKind::Name){
            auto* start=p;while(p<end&&*p!='<')++p;if(p==end)return false;
            if(k==XKind::Coordinates){if(!coordinates(start,p,parent))return false;}
            else{size_t used=0;while(start<p&&used<63){unsigned char c=*start++;if(c>=32&&c<127)name[used++]=char(c);}name[used]=0;}
        }
        return true;
    }
    bool run(){
        if(size_t(end-p)>=3&&static_cast<unsigned char>(p[0])==0xef&&static_cast<unsigned char>(p[1])==0xbb&&static_cast<unsigned char>(p[2])==0xbf)p+=3;
        while(p<end){if(*p=='<'){++p;if(!tag())return false;}else{if(!depth&&!xml_space(*p))return false;++p;}}
        return root&&closed&&!depth;
    }
};
}
GpxStatus parse_geojson(const char* data,size_t size,GpxData& out){
    reset(out);if(!data||!size||!valid_output(out))return GpxStatus::Invalid;if(size>overlay_text_limit)return GpxStatus::Limit;
    if(std::memchr(data,0,size))return GpxStatus::Invalid;
    Sink sink{out};Json j{data,data+size,sink};bool ok=j.object(0,"");j.ws();ok=ok&&j.p==j.end;
    if(!ok){reset(out);return sink.limit?GpxStatus::Limit:GpxStatus::Invalid;}return GpxStatus::Ready;
}
GpxStatus parse_kml(const char* data,size_t size,GpxData& out){
    reset(out);if(!data||!size||!valid_output(out))return GpxStatus::Invalid;if(size>overlay_text_limit)return GpxStatus::Limit;
    if(std::memchr(data,0,size))return GpxStatus::Invalid;
    Sink sink{out};auto* mem=storage_allocate(sizeof(Kml));if(!mem)return GpxStatus::Unavailable;
    auto* k=new(mem) Kml{data,data+size,sink};bool ok=k->run();k->~Kml();std::free(mem);
    if(!ok){reset(out);return sink.limit?GpxStatus::Limit:GpxStatus::Invalid;}return GpxStatus::Ready;
}
GpxStatus load_native_track(const char* path,GpxData& out,TrackGeometry* detail,unsigned detail_budget,bool (*keep_going)(),uint16_t source){
    reset(out);if(!valid_output(out)||!map_data_path(path)||!in_folder(path,track_data_root))return GpxStatus::Invalid;
    StorageAccess lease;if(!lease)return GpxStatus::Unavailable;
    auto file=SD.open(path,FILE_READ);track_format::Header h;
    if(!file)return GpxStatus::Unavailable;
    if(!track_format::read_header(file,h))return GpxStatus::Invalid;
    if(file.size()>track_format::header_bytes+size_t(track_format::file_point_limit)*(sizeof(track_format::Record)+track_format::block_header_bytes))return GpxStatus::Limit;
    TrackGeometry full;
    if(detail&&detail_budget){
        const unsigned estimate=unsigned(std::min<size_t>(track_format::file_point_limit,(file.size()-track_format::header_bytes)/sizeof(track_format::Record)));
        const unsigned capacity=std::min(estimate,std::min(detail_budget,sampling::map_budget));
        if(capacity){full.points=static_cast<sampling::Point*>(storage_allocate(size_t(capacity)*sizeof(sampling::Point)));if(full.points){full.capacity=capacity;for(unsigned i=0;i<capacity;++i)new(full.points+i) sampling::Point{};}}
    }
    sampling::Sampler<> sampler(full.points,full.capacity,{},std::max(60u,h.interval*3));
    auto note_pause=[&](const track_format::Record& r){
        auto& t=full.timing;if(!full.points||t.limited)return;
        if(t.count==t.capacity){
            if(t.capacity==TrackTiming::pause_limit){t.limited=true;return;}
            unsigned cap=std::min(TrackTiming::pause_limit,t.capacity?unsigned(t.capacity)*2:8u);
            auto* next=static_cast<PauseRange*>(storage_allocate(cap*sizeof(PauseRange)));
            if(!next){t.limited=true;return;}
            for(unsigned i=0;i<t.count;++i)new(next+i) PauseRange(t.pauses[i]);
            std::free(t.pauses);t.pauses=next;t.capacity=uint16_t(cap);
        }
        new(t.pauses+t.count++) PauseRange{r.pause_start(),r.pause_end()};
    };
    auto* block=static_cast<track_format::Block*>(storage_allocate(sizeof(track_format::Block)));
    if(!block){track_geometry_release(full);return GpxStatus::Unavailable;}
    const auto generation=storage_stats().media_generation;GpxStatus result=GpxStatus::Ready;
    unsigned total=0,entries=0,stride=1,last_kept=0;bool split=false;RoutePoint last{};
    auto compact=[&](){unsigned write=0;bool gap=false;for(unsigned i=0;i<out.count;++i){gap|=out.points[i].starts_segment;if(!(i&1)){auto p=out.points[i];p.starts_segment|=gap;out.points[write++]=p;gap=false;}}split|=gap;out.count=write;stride*=2;last_kept=(write-1)*stride;};
    for(;;){
        if(storage_stats().media_generation!=generation||(keep_going&&!keep_going())){result=GpxStatus::Unavailable;break;}
        const auto r=track_format::read_block(file,*block,entries,h.version);if(r==track_format::Read::End)break;if(r!=track_format::Read::Ready){result=r==track_format::Read::Io?GpxStatus::Unavailable:GpxStatus::Invalid;break;}
        for(unsigned i=0;i<block->count();++i){
            const auto& record=block->records[i];++entries;if(record.pause()){note_pause(record);continue;}
            full.timing.observe(record.utc());RoutePoint p{record.lat(),record.lon(),record.split()||!total};last=p;split|=p.starts_segment;
            if(full.points){sampling::Point sample;if(!sampling::from_track(sample,record,source)){result=GpxStatus::Invalid;break;}if(!sampler.push(sample)){result=GpxStatus::Invalid;break;}}
            if(total%stride==0){
                if(out.count==out.capacity){if(out.capacity<2){result=GpxStatus::Limit;break;}compact();}
                if(total%stride==0){p.starts_segment|=split;out.points[out.count++]=p;last_kept=total;split=false;}
            }
            ++total;
        }
        if(result!=GpxStatus::Ready)break;
    }
    file.close();std::free(block);
    if(result==GpxStatus::Ready&&!total)result=GpxStatus::Invalid;
    if(result==GpxStatus::Ready&&last_kept!=total-1){if(out.count==out.capacity){if(out.capacity<2)result=GpxStatus::Limit;else compact();}if(result==GpxStatus::Ready){last.starts_segment|=split;out.points[out.count++]=last;}}
    if(result!=GpxStatus::Ready){track_geometry_release(full);reset(out);return result;}
    out.line_count=1;auto& line=out.lines[0];line=GpxLine{};line.track=line.recorded=true;line.count=out.count;line.simplified=out.count<total;
    full.original_count=total;if(full.points){full.count=sampler.finish();full.timing.normalize();}
    const char* name=std::strrchr(path,'/');name=name?name+1:path;std::snprintf(line.name,sizeof(line.name),"%s",name);
    if(detail)*detail=full;else track_geometry_release(full);return GpxStatus::Ready;
}
GpxStatus load_overlay(const char* path,GpxData& out){
    reset(out);if(!map_data_path(path))return GpxStatus::Invalid;
    // Read the content identifier, not the filename suffix. Never inspect
    // protected GPS roots through this generic plaintext geometry reader.
    if(in_folder(path,waypoint_group_root)||in_folder(path,car_history_root))return GpxStatus::Invalid;
    data_format::Type type=data_format::Type::Unknown;
    {
        StorageAccess lease;if(!lease)return GpxStatus::Unavailable;
        auto file=SD.open(path,FILE_READ);if(!file)return GpxStatus::Unavailable;
        auto* probe=static_cast<uint8_t*>(storage_allocate(data_format::probe_limit));
        if(!probe){file.close();return GpxStatus::Unavailable;}
        bool readable=false;type=probe_data_file(file,probe,readable);
        file.close();std::free(probe);
        if(!readable)return GpxStatus::Unavailable;
    }
    if(type==data_format::Type::GPX)return load_gpx(path,out);
    if(type==data_format::Type::NativeTrack)return load_native_track(path,out);
    bool json=type==data_format::Type::GeoJSON;if(!json&&type!=data_format::Type::KML)return GpxStatus::Invalid;
    char* data=nullptr;size_t size=0;
    {
        StorageAccess lease;if(!lease)return GpxStatus::Unavailable;
        auto file=SD.open(path,FILE_READ);if(!file)return GpxStatus::Unavailable;size=file.size();
        if(!size||size>overlay_text_limit){file.close();return size?GpxStatus::Limit:GpxStatus::Invalid;}
        data=static_cast<char*>(storage_allocate(size<1024?1024:size));if(!data){file.close();return GpxStatus::Unavailable;}
        size_t used=0;while(used<size){size_t n=size-used;if(n>4096)n=4096;auto got=file.read(reinterpret_cast<uint8_t*>(data+used),n);if(!got||got>n)break;used+=got;}
        file.close();if(used!=size){std::free(data);return GpxStatus::Invalid;}
    }
    auto status=json?parse_geojson(data,size,out):parse_kml(data,size,out);std::free(data);return status;
}
}
