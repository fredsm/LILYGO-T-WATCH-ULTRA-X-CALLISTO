#include "weather.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <climits>
#include <initializer_list>

namespace {
struct Slice {const char* begin;const char* end;};
const char* field(Slice s,const char* name){
    char key[64];if(snprintf(key,sizeof(key),"\"%s\"",name)>=int(sizeof(key)))return nullptr;
    auto* p=s.begin;
    while((p=strstr(p,key))&&p<s.end){
        p+=strlen(key);while(p<s.end&&(*p==' '||*p=='\t'||*p=='\r'||*p=='\n'))++p;
        if(p<s.end&&*p==':'){++p;while(p<s.end&&(*p==' '||*p=='\t'||*p=='\r'||*p=='\n'))++p;return p<s.end?p:nullptr;}
    }
    return nullptr;
}
Slice object(Slice s,const char* key){
    auto p=field(s,key);if(!p||*p!='{')return {s.end,s.end};
    auto end=strchr(p,'}');return end&&end<s.end?Slice{p+1,end}:Slice{s.end,s.end};
}
void spaces(const char*& p,const char* end){while(p<end&&(*p==' '||*p=='\t'||*p=='\n'||*p=='\r'))++p;}
bool number(const char*& p,const char* end,float& out){
    if(!p)return false;
    spaces(p,end);if(p==end||(!(*p>='0'&&*p<='9')&&*p!='-'))return false;
    char* next=nullptr;out=strtof(p,&next);if(next==p||next>end||!std::isfinite(out))return false;
    p=next;spaces(p,end);return true;
}
bool scalar(Slice s,const char* name,float& value,float low,float high){
    auto p=field(s,name);return number(p,s.end,value)&&value>=low&&value<=high&&(p==s.end||*p==','||*p=='}');
}
bool array(Slice s,const char* name,float* values,float low,float high){
    auto p=field(s,name);if(!p||*p++!='[')return false;
    for(unsigned i=0;i<WEATHER_DAYS;++i){
        if(!number(p,s.end,values[i])||values[i]<low||values[i]>high||p>=s.end||*p++!=(i+1==WEATHER_DAYS?']':','))return false;
    }
    return true;
}
// Forecast dates are explicit local ISO dates; convert without libc timezone/DST.
int32_t civil_day(int y,unsigned m,unsigned d){
    y-=m<=2;const int era=(y>=0?y:y-399)/400;const unsigned yoe=unsigned(y-era*400);
    const unsigned doy=(153*(m+(m>2?-3:9))+2)/5+d-1;
    return era*146097+int(yoe*365+yoe/4-yoe/100+doy)-719468;
}
bool dates(Slice s,int32_t& first){
    auto p=field(s,"time");if(!p||*p++!='[')return false;
    for(unsigned i=0;i<WEATHER_DAYS;++i){
        spaces(p,s.end);if(s.end-p<13||p[0]!='"'||p[5]!='-'||p[8]!='-'||p[11]!='"')return false;
        for(int j:{1,2,3,4,6,7,9,10})if(p[j]<'0'||p[j]>'9')return false;
        int y=(p[1]-'0')*1000+(p[2]-'0')*100+(p[3]-'0')*10+p[4]-'0',m=(p[6]-'0')*10+p[7]-'0',d=(p[9]-'0')*10+p[10]-'0';
        if(y<2020||y>2100||m<1||m>12||d<1||d>31)return false;
        auto day=civil_day(y,m,d);
        if(!i)first=day;else if(day!=first+int(i))return false;
        p+=12;spaces(p,s.end);if(p>=s.end||*p++!=(i+1==WEATHER_DAYS?']':','))return false;
    }
    return true;
}
const char* when(unsigned n){return n==1?"tomorrow":n==2?"in 2 days":"in 3 days";}
bool snow(int c){return (c>=71&&c<=77)||c==85||c==86;}
bool icing(int c){return c==56||c==57||c==66||c==67;}
}
bool weather_parse_response(const char* json,WeatherSample& out){
    out=WeatherSample{};if(!json)return false;
    Slice root{json,json+strlen(json)};auto current=object(root,"current");float t,h,p;
    if(!scalar(current,"temperature_2m",t,-100,70)||!scalar(current,"relative_humidity_2m",h,0,100)||!scalar(current,"surface_pressure",p,300,1100))return false;
    out.valid=true;out.temp_c=t;out.humidity_pct=int(h+0.5f);out.pressure_hpa=int(p+0.5f);
    auto daily=object(root,"daily");float hi[WEATHER_DAYS],lo[WEATHER_DAYS],rain[WEATHER_DAYS],showers[WEATHER_DAYS],prob[WEATHER_DAYS],gust[WEATHER_DAYS],code[WEATHER_DAYS],offset;
    if(!scalar(root,"utc_offset_seconds",offset,-50400,50400)||!dates(daily,out.first_day)||
       !array(daily,"temperature_2m_max",hi,-100,70)||!array(daily,"temperature_2m_min",lo,-100,70)||
       !array(daily,"rain_sum",rain,0,2000)||!array(daily,"showers_sum",showers,0,2000)||
       !array(daily,"precipitation_probability_max",prob,0,100)||!array(daily,"wind_gusts_10m_max",gust,0,500)||
       !array(daily,"weather_code",code,0,99))return true; // current conditions still useful
    for(unsigned i=0;i<WEATHER_DAYS;++i){
        if(lo[i]>hi[i]||code[i]!=int(code[i]))return true;
        auto& d=out.days[i];d.high_c=hi[i];d.low_c=lo[i];d.rain_mm=rain[i]+showers[i];d.gust_kmh=gust[i];d.code=int16_t(code[i]);d.precip_pct=int16_t(prob[i]+0.5f);
    }
    out.utc_offset=int32_t(offset);out.forecast_valid=true;return true;
}
void weather_set_age(WeatherSample& s,uint32_t saved,uint32_t now,uint32_t elapsed,bool same_boot){
    s.age_known=false;s.age_ms=0;s.today_index=-1;
    if(saved>=1600000000u&&now>=saved){
        const uint64_t ms=uint64_t(now-saved)*1000;s.age_ms=ms>UINT32_MAX?UINT32_MAX:uint32_t(ms);s.age_known=true;
    }else if(same_boot){s.age_ms=elapsed;s.age_known=true;}
    if(s.forecast_valid&&now>=1600000000u){
        auto day=(int64_t(now)+s.utc_offset)/86400;
        if(day>=s.first_day&&day<s.first_day+int(WEATHER_DAYS))s.today_index=int(day-s.first_day);
    }
}
void weather_format_conditions(const WeatherSample& s,char* out,size_t capacity){
    if(!out||!capacity)return;
    if(!s.valid){snprintf(out,capacity,"weather -");return;}
    // Only show today's forecast with a known, fresh cache and valid day index.
    if(s.forecast_valid&&s.age_known&&s.age_ms<86400000u&&s.today_index>=0&&s.today_index<int(WEATHER_DAYS)){
        const auto& d=s.days[s.today_index];
        snprintf(out,capacity,"%.0fC (%.0fC/%.0fC) H %d%% %dhPa P %d%%",s.temp_c,d.low_c,d.high_c,
                 s.humidity_pct,s.pressure_hpa,d.precip_pct);
    }else{
        snprintf(out,capacity,"%.0fC (--/--) H %d%% %dhPa P --",s.temp_c,s.humidity_pct,s.pressure_hpa);
    }
}
void weather_format_insight(const WeatherSample& s,char* out,size_t capacity){
    if(!out||!capacity)return;
    auto show=[&](const char* str){snprintf(out,capacity,"%s",str);};
    if(!s.valid){show("Tap to refresh");return;}
    if(!s.age_known||s.age_ms>=86400000u){show("Refresh for fresh outlook");return;}
    if(!s.forecast_valid||s.today_index<0||s.today_index>=int(WEATHER_DAYS)-1){show("Forecast unavailable");return;}
    const unsigned today=unsigned(s.today_index), n=WEATHER_DAYS-today-1;
    // Priority: significant hazards before ordinary rain or temperature trends.
    for(unsigned priority=0;priority<7;++priority)for(unsigned i=1;i<=n;++i){
        const auto& d=s.days[today+i];const char* message=nullptr;
        switch(priority){
            case 0:if(d.code>=95)message="Storms possible";break;
            case 1:if(icing(d.code))message="Freezing rain";else if(snow(d.code))message="Snow possible";break;
            case 2:if(d.gust_kmh>=60)message="Strong wind gusts";break;
            case 3:if(d.low_c<=0)message="Freeze possible";break;
            case 4:if(d.high_c>=35)message="High heat possible";break;
            case 5:if(d.precip_pct>=60&&d.rain_mm>=0.1f)message="Rain likely";break;
            case 6:if(d.precip_pct>=40&&d.rain_mm>=0.1f)message="Rain possible";break;
        }
        if(message){snprintf(out,capacity,"%s %s",message,when(i));return;}
    }
    float delta=s.days[today+1].high_c-s.days[today].high_c;
    float trend=s.days[today+n].high_c-s.days[today].high_c;
    if(n>=2&&fabsf(trend)>=4&&delta*trend>=0){snprintf(out,capacity,"%s over next %u days",trend>0?"Warmer":"Colder",n);return;}
    if(fabsf(delta)>=4){snprintf(out,capacity,"%s tomorrow by %.0fC",delta>0?"Warmer":"Colder",fabsf(delta));return;}
    bool dry=true;for(unsigned i=1;i<=n;++i)if(s.days[today+i].precip_pct>=30||s.days[today+i].rain_mm>=0.1f)dry=false;
    if(dry)snprintf(out,capacity,"Dry outlook next %u day%s",n,n==1?"":"s");else show("Little temperature change");
}

void weather_format_reading_age(const WeatherSample& s,char* out,size_t capacity){
    if(!out||!capacity)return;
    if(!s.valid){snprintf(out,capacity,"Read: --");return;}
    if(!s.age_known){snprintf(out,capacity,"Read: age unknown");return;}
    const unsigned minutes=s.age_ms/60000u;
    if(!minutes)snprintf(out,capacity,"Read: just now");
    else if(minutes<60)snprintf(out,capacity,"Read: %u min%s ago",minutes,minutes==1?"":"s");
    else if(minutes<1440){const unsigned h=minutes/60;snprintf(out,capacity,"Read: %u hour%s ago",h,h==1?"":"s");}
    else{const unsigned d=minutes/1440;snprintf(out,capacity,"Read: %u day%s ago",d,d==1?"":"s");}
}
