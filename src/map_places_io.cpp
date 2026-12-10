#include "map_places_io.h"
#include "map_overlay.h"
#include "storage_manager.h"
#include <SD.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <new>
namespace maps {
namespace {
constexpr size_t text_limit=1024*1024;
const char* extensions[]={"csv","json","gpx","geojson","kml"};
bool path_for(char* p,size_t n,PlacesFormat f,bool input){if(unsigned(f)>4)return false;int k=std::snprintf(p,n,"%s/places.%s",input?places_import_root:places_export_root,extensions[unsigned(f)]);return k>0&&size_t(k)<n;}
bool dirs(){for(auto p:{"/maps",saved_places_root,places_import_root,places_export_root})if(!SD.exists(p)&&!SD.mkdir(p))return false;return true;}
struct Reader {const char* p;const char* end;
    void ws(){while(p<end&&(*p==' '||*p=='\r'||*p=='\n'||*p=='\t'))++p;}
    bool take(char c){ws();if(p==end||*p!=c)return false;++p;return true;}
    bool quoted(char* out,size_t cap,bool csv){
        if(csv){if(p==end||*p!='"')return false;++p;}else if(!take('"'))return false;
        size_t n=0;while(p<end){char c=*p++;if(c=='"'){if(csv&&p<end&&*p=='"'){++p;c='"';}else{out[n]=0;return true;}}
            else if(!csv&&c=='\\'){if(p==end)return false;c=*p++;if(c!='"'&&c!='\\'&&c!='/')return false;}
            if(static_cast<unsigned char>(c)<32||n+1>=cap)return false;out[n++]=c;}return false;
    }
    bool integer(int64_t& out){ws();if(p==end)return false;bool negative=*p=='-';if(negative)++p;if(p==end||*p<'0'||*p>'9')return false;uint64_t v=0;while(p<end&&*p>='0'&&*p<='9'){unsigned d=*p++-'0';if(v>(uint64_t(INT64_MAX)-d)/10)return false;v=v*10+d;}out=negative?-int64_t(v):int64_t(v);return true;}
};
PlacesStatus append(SavedPlaces& db,SavedPlace& p,unsigned& added){
    p.id=1;if(!valid_saved_place(p))return PlacesStatus::Invalid;p.id=0;
    for(unsigned i=0;i<db.count;++i){auto& x=db.items[i];if(x.lat_e7==p.lat_e7&&x.lon_e7==p.lon_e7&&!std::strcmp(x.name,p.name))return PlacesStatus::Ready;}
    auto status=put_saved_place(db,p);if(status==PlacesStatus::Ready)++added;return status;
}
// Versioned JSON interchange uses fixed arrays to keep parsing bounded;
// CSV uses the same fields in the same order. E7 avoids rounding.
bool row(Reader& r,SavedPlace& p,bool csv){
    if(!csv&&!r.take('['))return false;
    char* fields[]={p.name,p.address,p.category,p.tags,p.notes};size_t caps[]={sizeof(p.name),sizeof(p.address),sizeof(p.category),sizeof(p.tags),sizeof(p.notes)};
    for(unsigned i=0;i<5;++i)if(!r.quoted(fields[i],caps[i],csv)||!r.take(','))return false;
    int64_t v[6];for(unsigned i=0;i<6;++i){if(!r.integer(v[i]))return false;if(i!=5&&!r.take(','))return false;}
    if(v[0]<-900000000||v[0]>900000000||v[1]<-1800000000||v[1]>1800000000||v[2]<0||v[2]>1||v[3]<0||v[3]>1||v[4]<INT32_MIN||v[4]>INT32_MAX||v[5]<0||uint64_t(v[5])>UINT32_MAX)return false;
    p.lat_e7=v[0];p.lon_e7=v[1];p.favorite=v[2];p.has_altitude=v[3];p.altitude_cm=v[4];p.accuracy_cm=v[5];return csv||r.take(']');
}
constexpr char csv_header[]="name,address,category,tags,notes,lat_e7,lon_e7,favorite,has_altitude,altitude_cm,accuracy_cm";
PlacesStatus parse_records(const char* data,size_t size,SavedPlaces& db,bool csv,unsigned& added){
    Reader r{data,data+size};if(csv){size_t n=sizeof(csv_header)-1;if(size<n||std::memcmp(data,csv_header,n))return PlacesStatus::Invalid;r.p+=n;if(r.p<r.end&&*r.p=='\r')++r.p;if(r.p==r.end||*r.p++!='\n')return PlacesStatus::Invalid;}
    else{char key[16];int64_t version;if(!r.take('{')||!r.quoted(key,sizeof(key),false)||std::strcmp(key,"version")||!r.take(':')||!r.integer(version)||version!=1||!r.take(',')||!r.quoted(key,sizeof(key),false)||std::strcmp(key,"places")||!r.take(':')||!r.take('['))return PlacesStatus::Invalid;}
    unsigned rows=0;r.ws();
    while(r.p<r.end&&(csv||*r.p!=']')){
        if(++rows>saved_place_limit)return PlacesStatus::Limit;SavedPlace p;if(!row(r,p,csv))return PlacesStatus::Invalid;
        auto status=append(db,p,added);if(status!=PlacesStatus::Ready)return status;
        if(csv){if(r.p<r.end&&*r.p=='\r')++r.p;if(r.p<r.end&&*r.p++!='\n')return PlacesStatus::Invalid;}
        else{r.ws();if(r.p<r.end&&*r.p==']')break;if(!r.take(','))return PlacesStatus::Invalid;r.ws();if(r.p==r.end||*r.p==']')return PlacesStatus::Invalid;}r.ws();
    }
    if(!csv&&(!r.take(']')||!r.take('}')))return PlacesStatus::Invalid;r.ws();return r.p==r.end?PlacesStatus::Ready:PlacesStatus::Invalid;
}
bool put(File& f,const char* s){return f.write(reinterpret_cast<const uint8_t*>(s),std::strlen(s))==std::strlen(s);}
bool quoted(File& f,const char* p,bool csv){if(!put(f,"\""))return false;for(;*p;++p){if(*p=='"'||( !csv&&*p=='\\')){char e[3]={csv?'"':'\\',*p,0};if(!put(f,e))return false;}else if(f.write(reinterpret_cast<const uint8_t*>(p),1)!=1)return false;}return put(f,"\"");}
bool xml(File& f,const char* s){for(;*s;++s){const char* e=*s=='&'?"&amp;":*s=='<'?"&lt;":*s=='>'?"&gt;":*s=='"'?"&quot;":*s=='\''?"&apos;":nullptr;if(e){if(!put(f,e))return false;}else if(f.write(reinterpret_cast<const uint8_t*>(s),1)!=1)return false;}return true;}
}
const char* places_format_name(PlacesFormat f){const char* names[]={"CSV","JSON","GPX","GeoJSON","KML"};return unsigned(f)<5?names[unsigned(f)]:"Unknown";}
PlacesStatus import_saved_places(SavedPlaces& db,PlacesFormat format,unsigned& added){
    added=0;char path[96];if(!path_for(path,sizeof(path),format,true)||!dirs())return PlacesStatus::Io;
    auto file=SD.open(path,FILE_READ);if(!file)return PlacesStatus::Unavailable;size_t size=file.size();if(!size||size>text_limit){file.close();return PlacesStatus::Limit;}
    auto* text=static_cast<char*>(storage_allocate(size+1024));if(!text){file.close();return PlacesStatus::Limit;}
    bool ok=file.read(reinterpret_cast<uint8_t*>(text),size)==size;file.close();if(!ok){std::free(text);return PlacesStatus::Io;}text[size]=0;
    auto* staging=allocate_saved_places();if(!staging){std::free(text);return PlacesStatus::Limit;}*staging=db;
    PlacesStatus status=PlacesStatus::Invalid;unsigned count=0;
    if(format==PlacesFormat::CSV||format==PlacesFormat::JSON)status=parse_records(text,size,*staging,format==PlacesFormat::CSV,count);
    else{
        auto* mem=storage_allocate(sizeof(GpxData));auto* points=static_cast<RoutePoint*>(storage_allocate(route_point_limit*sizeof(RoutePoint)));
        if(mem&&points){auto* g=new(mem) GpxData{};g->points=points;g->capacity=route_point_limit;
            struct Input{const char* p;size_t size,pos;};Input in{text,size,0};
            auto read=[](void* ptr,uint8_t* out,size_t n)->size_t{auto& i=*static_cast<Input*>(ptr);if(n>i.size-i.pos)n=i.size-i.pos;std::memcpy(out,i.p+i.pos,n);i.pos+=n;return n;};
            auto st=format==PlacesFormat::GPX?parse_gpx(read,&in,*g):format==PlacesFormat::GeoJSON?parse_geojson(text,size,*g):parse_kml(text,size,*g);
            status=st==GpxStatus::Ready?PlacesStatus::Ready:st==GpxStatus::Limit?PlacesStatus::Limit:PlacesStatus::Invalid;
            for(unsigned i=0;status==PlacesStatus::Ready&&i<g->waypoint_count;++i){auto& w=g->waypoints[i];SavedPlace p;p.lat_e7=w.point.lat_e7;p.lon_e7=w.point.lon_e7;std::snprintf(p.name,sizeof(p.name),"%s",w.name[0]?w.name:"Imported place");std::snprintf(p.category,sizeof(p.category),"Imported");status=append(*staging,p,count);}
        }else status=PlacesStatus::Limit;std::free(points);std::free(mem);
    }
    std::free(text);if(status==PlacesStatus::Ready&&count){status=save_saved_places(*staging);if(status==PlacesStatus::Ready){db=*staging;added=count;}}std::free(staging);return status;
}
PlacesStatus export_saved_places(const SavedPlaces& db,PlacesFormat format){
    char path[96];if(!path_for(path,sizeof(path),format,false)||!dirs()||db.count>saved_place_limit)return PlacesStatus::Invalid;
    if(SD.exists(path))return PlacesStatus::Conflict;for(unsigned i=0;i<db.count;++i)if(!valid_saved_place(db.items[i]))return PlacesStatus::Invalid;
    constexpr char tmp[]="/maps/savedplaces/export/places.tmp";if(SD.exists(tmp)&&!SD.remove(tmp))return PlacesStatus::Io;
    auto f=SD.open(tmp,FILE_WRITE);if(!f)return PlacesStatus::Io;
    bool csv=format==PlacesFormat::CSV,json=format==PlacesFormat::JSON,gpx=format==PlacesFormat::GPX,geo=format==PlacesFormat::GeoJSON;
    bool ok=csv?put(f,csv_header)&&put(f,"\n"):put(f,json?"{\"version\":1,\"places\":[":gpx?"<gpx version=\"1.1\" creator=\"Callisto\">":geo?"{\"type\":\"FeatureCollection\",\"features\":[":"<kml><Document>");
    for(unsigned i=0;ok&&i<db.count;++i){auto& p=db.items[i];char buf[180];
        if(csv||json){
            if(json)ok=put(f,i?",[":"[");for(auto v:{p.name,p.address,p.category,p.tags,p.notes})if(ok)ok=quoted(f,v,csv)&&put(f,",");
            std::snprintf(buf,sizeof(buf),"%ld,%ld,%u,%u,%ld,%lu%s",(long)p.lat_e7,(long)p.lon_e7,unsigned(p.favorite),unsigned(p.has_altitude),(long)p.altitude_cm,(unsigned long)p.accuracy_cm,csv?"\n":"]");if(ok)ok=put(f,buf);
        }else if(geo){std::snprintf(buf,sizeof(buf),"%s{\"type\":\"Feature\",\"geometry\":{\"type\":\"Point\",\"coordinates\":[%.7f,%.7f]},\"properties\":{\"name\":",i?",":"",p.lon_e7/1e7,p.lat_e7/1e7);ok=put(f,buf)&&quoted(f,p.name,false)&&put(f,"}}");}
        else if(gpx){std::snprintf(buf,sizeof(buf),"<wpt lat=\"%.7f\" lon=\"%.7f\"><name>",p.lat_e7/1e7,p.lon_e7/1e7);ok=put(f,buf)&&xml(f,p.name)&&put(f,"</name></wpt>");}
        else{std::snprintf(buf,sizeof(buf),"</name><Point><coordinates>%.7f,%.7f</coordinates></Point></Placemark>",p.lon_e7/1e7,p.lat_e7/1e7);ok=put(f,"<Placemark><name>")&&xml(f,p.name)&&put(f,buf);}
    }
    if(ok&&!csv)ok=put(f,json||geo?"]}":gpx?"</gpx>":"</Document></kml>");f.flush();f.close();if(!ok||SD.exists(path)||!SD.rename(tmp,path)){SD.remove(tmp);return PlacesStatus::Io;}return PlacesStatus::Ready;
}
}
