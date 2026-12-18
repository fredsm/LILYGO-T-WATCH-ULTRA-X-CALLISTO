#pragma once
#include "gps_snapshot.h"
#include "map_json.h"
#include <ctime>
namespace gps_external {
enum class Mode:uint8_t {Internal,External,Hybrid};
enum class Format:uint8_t {Json,Nmea};
constexpr size_t response_limit=2048;
struct Reading {GpsSnapshot fix;int64_t utc=0;};
inline bool digits(const char* p,unsigned n,unsigned& v){
    v=0;for(unsigned i=0;i<n;++i){if(p[i]<'0'||p[i]>'9')return false;v=v*10+unsigned(p[i]-'0');}return true;
}
inline bool epoch(unsigned y,unsigned m,unsigned d,unsigned h,unsigned minute,unsigned s,int64_t& out){
    if(y<2020||y>2099||m<1||m>12||d<1||h>23||minute>59||s>59)return false;
    const unsigned days[]={31,28,31,30,31,30,31,31,30,31,30,31};if(d>days[m-1]+(m==2&&y%4==0))return false;
    int64_t n=0;for(unsigned i=1970;i<y;++i)n+=365+(i%4==0);for(unsigned i=1;i<m;++i)n+=days[i-1]+(i==2&&y%4==0);
    out=((n+d-1)*24+h)*3600+minute*60+s;return true;
}
inline bool iso(const char* p,int64_t& out){
    unsigned y,m,d,h,min,s;
    return strlen(p)==20&&p[4]=='-'&&p[7]=='-'&&p[10]=='T'&&p[13]==':'&&p[16]==':'&&p[19]=='Z'&&
      digits(p,4,y)&&digits(p+5,2,m)&&digits(p+8,2,d)&&digits(p+11,2,h)&&digits(p+14,2,min)&&digits(p+17,2,s)&&epoch(y,m,d,h,min,s,out);
}
inline bool json(const char* data,size_t size,Reading& out){
    if(!data||!size||size>response_limit)return false;
    maps::Json j{data,data+size};Reading r;unsigned seen=0;if(!j.take('{'))return false;
    do{
        char key[40];if(!j.str(key,sizeof(key))||!j.take(':'))return false;
        unsigned bit=0;bool ok=false;double d=0;
        if(!strcmp(key,"version")){bit=1;uint32_t v;ok=j.uint(v)&&v==1;}
        else if(!strcmp(key,"latitude")){bit=2;ok=j.num(r.fix.lat);}
        else if(!strcmp(key,"longitude")){bit=4;ok=j.num(r.fix.lon);}
        else if(!strcmp(key,"accuracy_m")){bit=8;ok=j.num(d)&&d>0&&d<=10000;r.fix.accuracy_m=float(d);r.fix.accuracy_valid=ok;}
        else if(!strcmp(key,"timestamp")){bit=16;char stamp[24];ok=j.str(stamp,sizeof(stamp))&&iso(stamp,r.utc);}
        else if(!strcmp(key,"valid")){bit=32;j.ws();ok=j.end-j.p>=4&&!memcmp(j.p,"true",4);if(ok)j.p+=4;}
        else if(!strcmp(key,"altitude_m")){bit=64;ok=j.num(d)&&fabs(d)<100000;r.fix.altitude_valid=ok;r.fix.altitude_m=d;}
        else if(!strcmp(key,"speed_mps")){bit=128;ok=j.num(d)&&d>=0&&d<=400;r.fix.speed_valid=ok;r.fix.speed_kmph=d*3.6;}
        else if(!strcmp(key,"heading_deg")){bit=256;ok=j.num(d)&&d>=0&&d<360;r.fix.course_valid=ok;r.fix.course_deg=d;}
        else ok=j.skip();
        if(!ok||(bit&&(seen&bit)))return false;seen|=bit;if(j.take('}'))break;if(!j.take(','))return false;
    }while(true);
    j.ws();if(j.p!=j.end||(seen&63)!=63||!r.fix.coordinates_valid())return false;
    r.fix.valid=true;r.fix.external=true;out=r;return true;
}
inline int hex(char c){return c>='0'&&c<='9'?c-'0':c>='A'&&c<='F'?c-'A'+10:c>='a'&&c<='f'?c-'a'+10:-1;}
inline bool decimal(const char* p,double& value){
    if(!*p)return false;char* end=nullptr;value=strtod(p,&end);return end&&!*end&&std::isfinite(value);
}
inline bool coordinate(const char* p,const char* hem,bool lat,double& out){
    double n;if(!decimal(p,n)||n<0||n>18060||strlen(hem)!=1)return false;unsigned deg=unsigned(n/100);double min=n-deg*100;
    if(min>=60||deg>(lat?90:180))return false;out=deg+min/60;
    if(out>(lat?90:180))return false;
    if(*hem==(lat?'S':'W'))out=-out;else if(*hem!=(lat?'N':'E'))return false;return true;
}
inline bool clock_field(const char* p,unsigned& h,unsigned& m,unsigned& s){
    size_t n=strlen(p);if(n<6||!digits(p,2,h)||!digits(p+2,2,m)||!digits(p+4,2,s)||h>23||m>59||s>59)return false;
    if(n>6){if(p[6]!='.'||n==7)return false;for(size_t i=7;i<n;++i)if(p[i]<'0'||p[i]>'9')return false;}return true;
}
// Require matching RMC and GGA from the same UTC second. GST is optional;
// HDOP is not converted to fictional metres of accuracy.
inline bool nmea(const char* data,size_t size,Reading& out){
    if(!data||!size||size>response_limit)return false;
    Reading r;bool rmc=false,gga=false,gst=false;unsigned rt=0,gt=0,st=0;double glat=0,glon=0,accuracy=0;
    size_t pos=0;while(pos<size){
        while(pos<size&&(data[pos]=='\r'||data[pos]=='\n'))++pos;if(pos==size)break;
        size_t start=pos;while(pos<size&&data[pos]!='\r'&&data[pos]!='\n')++pos;size_t n=pos-start;
        if(n<10||n>=160||data[start]!='$'||data[start+n-3]!='*')return false;
        int a=hex(data[start+n-2]),b=hex(data[start+n-1]);uint8_t sum=0;
        for(size_t i=start+1;i<start+n-3;++i){if(data[i]<32||data[i]>126)return false;sum^=uint8_t(data[i]);}
        if(a<0||b<0||sum!=uint8_t(a*16+b))return false;
        char line[160];memcpy(line,data+start+1,n-4);line[n-4]=0;
        char* fields[24];unsigned count=1;fields[0]=line;for(char* p=line;*p;++p)if(*p==','){if(count==24)return false;*p=0;fields[count++]=p+1;}
        if(strlen(fields[0])!=5)continue;const char* type=fields[0]+2;
        if(strcmp(type,"RMC")&&strcmp(type,"GGA")&&strcmp(type,"GST"))continue;
        unsigned h,m,s;if(count<2||!clock_field(fields[1],h,m,s))return false;unsigned t=h*3600+m*60+s;
        if(!strcmp(type,"RMC")){
            unsigned d,mo,y;if(rmc||count<10||strcmp(fields[2],"A")||strlen(fields[9])!=6||
                !digits(fields[9],2,d)||!digits(fields[9]+2,2,mo)||!digits(fields[9]+4,2,y)||!epoch(y+2000,mo,d,h,m,s,r.utc)||
                !coordinate(fields[3],fields[4],true,r.fix.lat)||!coordinate(fields[5],fields[6],false,r.fix.lon))return false;
            double v;if(*fields[7]){if(!decimal(fields[7],v)||v<0||v>800)return false;r.fix.speed_valid=true;r.fix.speed_kmph=v*1.852;}
            if(*fields[8]){if(!decimal(fields[8],v)||v<0||v>=360)return false;r.fix.course_valid=true;r.fix.course_deg=v;}
            rmc=true;rt=t;
        }else if(!strcmp(type,"GGA")){
            double q,sat,hdop,alt;if(gga||count<10||!coordinate(fields[2],fields[3],true,glat)||!coordinate(fields[4],fields[5],false,glon)||
               !decimal(fields[6],q)||q<1||q>5||floor(q)!=q||!decimal(fields[7],sat)||sat<4||sat>255||floor(sat)!=sat||!decimal(fields[8],hdop)||hdop<=0||hdop>5)return false;
            r.fix.satellites=uint32_t(sat);r.fix.hdop_valid=true;r.fix.hdop=float(hdop);r.fix.receiver_fix_known=true;r.fix.receiver_quality=uint8_t(q);
            if(*fields[9]){if(count<11||strcmp(fields[10],"M")||!decimal(fields[9],alt)||fabs(alt)>=100000)return false;r.fix.altitude_valid=true;r.fix.altitude_m=alt;}
            gga=true;gt=t;
        }else{
            double x,y;if(gst||count<9||!decimal(fields[6],x)||!decimal(fields[7],y)||x<0||y<0)return false;
            accuracy=sqrt(x*x+y*y);if(!std::isfinite(accuracy)||accuracy<=0||accuracy>10000)return false;gst=true;st=t;
        }
    }
    if(!rmc||!gga||rt!=gt||fabs(r.fix.lat-glat)>0.0001||fabs(r.fix.lon-glon)>0.0001)return false;
    if(gst&&st==rt){r.fix.accuracy_valid=true;r.fix.accuracy_m=float(accuracy);}
    r.fix.valid=true;r.fix.external=true;out=r;return true;
}
inline bool stamp(Reading& r,int64_t now,uint32_t uptime,uint32_t max_age_ms){
    if(now<1577836800||r.utc<1577836800||r.utc>now+2)return false;
    int64_t age=now>r.utc?now-r.utc:0;if(age>=int64_t(max_age_ms/1000)||age*1000>=max_age_ms)return false;
    r.fix.fix_ms=uptime-uint32_t(age*1000);r.fix.external_max_age_ms=max_age_ms;r.fix.utc=r.utc;return true;
}
inline GpsSnapshot select(Mode mode,const GpsSnapshot& internal,const GpsSnapshot& external,uint32_t now){
    if(mode==Mode::Internal)return internal;
    if(mode==Mode::Hybrid&&internal.navigation_ready(now))return internal;
    if(external.fresh(now,external.external_max_age_ms))return external;
    return mode==Mode::Hybrid?internal:GpsSnapshot{};
}
}
