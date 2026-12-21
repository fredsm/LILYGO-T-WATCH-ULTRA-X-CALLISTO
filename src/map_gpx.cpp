#include "map_gpx.h"
#include "map_scope.h"
#include "data_format.h"
#include "waypoint_groups.h"
#include "storage_manager.h"
#include "map_sampling.h"
#include <SD.h>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <new>
namespace maps {
namespace {
struct Reader {
    GpxRead read;void* ctx;uint8_t buf[1024];size_t pos=0,len=0,total=0;bool limit=false,bad=false;
    int next(){
        if(pos==len){len=read(ctx,buf,sizeof(buf));pos=0;if(len>sizeof(buf)){bad=true;return -1;}if(!len)return -1;
            total+=len;if(total>gpx_file_limit){limit=true;return -1;}}
        int c=buf[pos++];if(!c){bad=true;return -1;}return c;
    }
};
bool space(int c){return c==' '||c=='\t'||c=='\r'||c=='\n';}
bool namechar(int c){return c>0&&(std::isalnum(static_cast<unsigned char>(c))||c=='_'||c=='-'||c==':'||c=='.');}
const char* local(const char* s){const char* p=std::strrchr(s,':');return p?p+1:s;}
bool number(const char* s,double& out){
    if(!*s)return false;const char* p=s;if(*p=='-'||*p=='+')++p;
    bool digit=false;while(*p>='0'&&*p<='9'){digit=true;++p;}if(*p=='.'){++p;while(*p>='0'&&*p<='9'){digit=true;++p;}}
    if(!digit||*p)return false;char* end=nullptr;out=std::strtod(s,&end);return end&&!*end&&std::isfinite(out);
}
// Parse explicit ISO-8601 offsets without depending on local timezone or
// mktime. Invalid/missing time leaves a perfectly usable undated map point.
uint32_t gpx_utc(const char* text){
    while(space(*text))++text;const char* p=text;
    auto digits=[&](unsigned n,int& out){out=0;while(n--){if(*p<'0'||*p>'9')return false;out=out*10+(*p++-'0');}return true;};
    auto delim=[&](char c){if(*p!=c)return false;++p;return true;};
    int year,month,day,hour,minute,second;
    if(!digits(4,year)||!delim('-')||!digits(2,month)||!delim('-')||!digits(2,day)||!delim('T')||!digits(2,hour)||!delim(':')||!digits(2,minute)||!delim(':')||!digits(2,second))return 0;
    if(year<2019||year>2100||month<1||month>12||hour>23||minute>59||second>59)return 0;
    auto leap=[](int y){return y%4==0&&(y%100!=0||y%400==0);};constexpr int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    if(day<1||day>days[month-1]+(month==2&&leap(year)))return 0;
    if(*p=='.'){++p;if(*p<'0'||*p>'9')return 0;while(*p>='0'&&*p<='9')++p;}
    int offset=0;if(*p=='Z')++p;else if(*p=='+'||*p=='-'){const int sign=*p++=='+'?1:-1;int h,m;if(!digits(2,h)||!delim(':')||!digits(2,m)||h>23||m>59)return 0;offset=sign*(h*60+m)*60;}else return 0;
    while(space(*p))++p;if(*p)return 0;
    auto leaps_before=[](int y){--y;return y/4-y/100+y/400;};
    int64_t d=int64_t(year-1970)*365+leaps_before(year)-leaps_before(1970);for(int m=1;m<month;++m)d+=days[m-1]+(m==2&&leap(year));
    return sampling::utc_or_zero((d+day-1)*86400+hour*3600+minute*60+second-offset);
}
enum class Kind:uint8_t{Other,Root,Track,Route,Segment,TrackPoint,RoutePoint,Waypoint,Name,Time};
struct Frame {char tag[48]{};Kind kind=Kind::Other;};
struct Parser {
    Reader in;GpxData& out;Frame stack[24];unsigned depth=0;bool root=false,closed=false,break_next=true,recorded=false;
    int line=-1,waypoint=-1;char* text=nullptr;unsigned text_len=0;bool limited=false;
    char time_text[40]{};unsigned time_len=0;bool time_overflow=false;
    bool skip_until(const char* suffix){
        unsigned n=std::strlen(suffix),match=0;int c;
        while((c=in.next())>=0){if(c==suffix[match]){if(++match==n)return true;}else match=c==suffix[0]?1:0;}return false;
    }
    bool start(const char* tag,bool has_lat,bool has_lon,double lat,double lon,bool self){
        if(depth>=24){limited=true;return false;}
        Kind parent=depth?stack[depth-1].kind:Kind::Other,k=Kind::Other;
        const char* n=local(tag);
        if(!depth){if(root||closed||std::strcmp(n,"gpx"))return false;root=true;k=Kind::Root;}
        else if(parent==Kind::Root&&(!std::strcmp(n,"trk")||!std::strcmp(n,"rte"))){
            if(out.line_count>=gpx_route_limit){limited=true;return false;}
            k=!std::strcmp(n,"trk")?Kind::Track:Kind::Route;line=int(out.line_count++);
            auto& l=out.lines[line];l=GpxLine{};l.first=out.count;l.track=k==Kind::Track;l.recorded=l.track&&recorded;break_next=true;
        }else if(parent==Kind::Track&&!std::strcmp(n,"trkseg")){k=Kind::Segment;break_next=true;}
        else if(parent==Kind::Segment&&!std::strcmp(n,"trkpt"))k=Kind::TrackPoint;
        else if(parent==Kind::Route&&!std::strcmp(n,"rtept"))k=Kind::RoutePoint;
        else if(parent==Kind::Root&&!std::strcmp(n,"wpt"))k=Kind::Waypoint;
        if(k==Kind::TrackPoint||k==Kind::RoutePoint||k==Kind::Waypoint){
            RoutePoint p;if(!has_lat||!has_lon||!route_point(lat,lon,p))return false;
            if(k==Kind::Waypoint){
                if(out.waypoint_count>=gpx_waypoint_limit){limited=true;return false;}
                waypoint=int(out.waypoint_count++);out.waypoints[waypoint]=GpxWaypoint{};out.waypoints[waypoint].point=p;
            }else{
                if(line<0||out.count>=out.capacity||out.count>=route_point_limit){limited=true;return false;}
                p.starts_segment=break_next;break_next=false;if(out.utc)out.utc[out.count]=0;out.points[out.count++]=p;++out.lines[line].count;
            }
        }
        if(!std::strcmp(n,"name")){
            if((parent==Kind::Track||parent==Kind::Route)&&line>=0)text=out.lines[line].name;
            else if(parent==Kind::Waypoint&&waypoint>=0)text=out.waypoints[waypoint].name;
            if(text){k=Kind::Name;text_len=0;text[0]=0;}
        }
        if(out.utc&&parent==Kind::TrackPoint&&line>=0&&out.lines[line].recorded&&!std::strcmp(n,"time")){k=Kind::Time;time_len=0;time_text[0]=0;time_overflow=false;}
        auto& f=stack[depth++];std::snprintf(f.tag,sizeof(f.tag),"%s",tag);f.kind=k;
        return !self||end(tag);
    }
    bool end(const char* tag){
        if(!depth||std::strcmp(stack[depth-1].tag,tag))return false;
        Kind k=stack[--depth].kind;
        if(k==Kind::Name){if(text){while(text_len&&space(text[text_len-1]))--text_len;text[text_len]=0;}text=nullptr;}
        if(k==Kind::Time&&out.utc&&out.count)out.utc[out.count-1]=time_overflow?0:gpx_utc(time_text);
        if(k==Kind::Track||k==Kind::Route){if(line>=0&&!out.lines[line].count)--out.line_count;line=-1;}
        if(k==Kind::Waypoint)waypoint=-1;
        if(k==Kind::Root)closed=true;
        return true;
    }
    bool tag(){
        int c=in.next();if(c<0)return false;
        if(c=='?')return skip_until("?>");
        if(c=='!'){
            // No DTD, external entities or CDATA. Only bounded comments.
            if(in.next()!='-'||in.next()!='-')return false;return skip_until("-->");
        }
        bool closing=c=='/';if(closing)c=in.next();
        char tag[48];unsigned n=0;while(namechar(c)){if(n+1>=sizeof(tag)){limited=true;return false;}tag[n++]=char(c);c=in.next();}tag[n]=0;if(!n)return false;
        while(space(c))c=in.next();
        if(closing)return c=='>'&&end(tag);
        bool lat=false,lon=false;double a=0,b=0;
        while(c!='>'&&c!='/'){
            char attr[48];n=0;while(namechar(c)){if(n+1>=sizeof(attr)){limited=true;return false;}attr[n++]=char(c);c=in.next();}attr[n]=0;if(!n)return false;
            while(space(c))c=in.next();if(c!='=')return false;c=in.next();while(space(c))c=in.next();
            if(c!='\''&&c!='"')return false;int quote=c;char value[64];unsigned used=0;bool overflow=false;
            while((c=in.next())>=0&&c!=quote){if(c=='<')return false;if(used+1<sizeof(value))value[used++]=char(c);else overflow=true;}
            if(c!=quote)return false;value[used]=0;
            if(!depth&&!overflow&&!std::strcmp(attr,"creator")&&!std::strcmp(value,data_format::track_creator))recorded=true;
            if(!std::strcmp(attr,"lat")){if(lat||overflow||!number(value,a))return false;lat=true;}
            if(!std::strcmp(attr,"lon")){if(lon||overflow||!number(value,b))return false;lon=true;}
            c=in.next();if(c!='>'&&c!='/'&&!space(c))return false;while(space(c))c=in.next();
        }
        bool self=c=='/';if(self&&in.next()!='>')return false;
        return start(tag,lat,lon,a,b,self);
    }
    bool run(){
        int c=in.next();if(c==0xef){if(in.next()!=0xbb||in.next()!=0xbf)return false;c=in.next();}
        for(;c>=0;c=in.next()){
            if(c=='<'){if(!tag())return false;}
            else if(!depth){if(!space(c))return false;}
            else if(stack[depth-1].kind==Kind::Time){if(time_len+1<sizeof(time_text)){time_text[time_len++]=char(c);time_text[time_len]=0;}else time_overflow=true;}
            else if(text&&depth&&stack[depth-1].kind==Kind::Name){
                if(c=='&'){
                    char e[8];unsigned n=0;while((c=in.next())>=0&&c!=';'&&n<sizeof(e)-1)e[n++]=char(c);e[n]=0;
                    if(c!=';')return false;
                    if(!std::strcmp(e,"amp"))c='&';else if(!std::strcmp(e,"lt"))c='<';else if(!std::strcmp(e,"gt"))c='>';else if(!std::strcmp(e,"quot"))c='"';else if(!std::strcmp(e,"apos"))c='\'';else c='?';
                }
                if(c>=32&&c<127&&text_len<63&&(!space(c)||text_len)){text[text_len++]=char(c);text[text_len]=0;}
            }
        }
        return root&&closed&&!depth&&!in.bad&&!in.limit;
    }
};
void reset(GpxData& out){out.count=out.line_count=out.waypoint_count=0;}
size_t file_read(void* context,uint8_t* data,size_t n){return static_cast<File*>(context)->read(data,n);}
}
GpxStatus parse_gpx(GpxRead read,void* ctx,GpxData& out){
    reset(out);if(!read||!out.points||!out.capacity||out.capacity>route_point_limit)return GpxStatus::Invalid;
    // Allocate parser state in PSRAM rather than consuming the storage task stack.
    auto* mem=storage_allocate(sizeof(Parser));if(!mem)return GpxStatus::Unavailable;
    auto* p=new(mem) Parser{{read,ctx},out};bool ok=p->run();bool limit=p->limited||p->in.limit;p->~Parser();std::free(mem);
    if(!ok){reset(out);return limit?GpxStatus::Limit:GpxStatus::Invalid;}return GpxStatus::Ready;
}
GpxStatus load_gpx(const char* path,GpxData& out){
    reset(out);if(!map_data_path(path)||in_folder(path,waypoint_group_root)||in_folder(path,car_history_root))return GpxStatus::Invalid;

    StorageAccess lease;if(!lease)return GpxStatus::Unavailable;
    auto file=SD.open(path,FILE_READ);if(!file)return GpxStatus::Unavailable;
    if(file.size()>gpx_file_limit){file.close();return GpxStatus::Limit;}
    const auto expected=file.size();auto status=parse_gpx(file_read,&file,out);
    // File::read can report an early EOF; require full byte consumption.
    if(status==GpxStatus::Ready&&file.position()!=expected){reset(out);status=GpxStatus::Invalid;}
    file.close();return status;
}
}
