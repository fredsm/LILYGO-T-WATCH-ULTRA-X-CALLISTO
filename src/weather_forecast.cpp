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
bool snow(int c){return (c>=71&&c<=77)||c==85||c==86;}
bool icing(int c){return c==56||c==57||c==66||c==67;}

// One compact signal per day: hazards take precedence over comfort, then
// consecutive days are compared for meaningful temperature changes.
enum class Outlook:uint8_t {Nice,Warm,Cool,ColdNight,Hot,Dry,Warmer,Colder,WarmerNight,ColderNight,
    RainChance,Rain,Wind,Freeze,Snow,Ice,Storm};
bool hazard(Outlook k){return k>=Outlook::RainChance;}
bool wet(Outlook k){return k==Outlook::RainChance||k==Outlook::Rain||k==Outlook::Snow||k==Outlook::Ice||k==Outlook::Storm;}
bool transition(Outlook k){return k==Outlook::Dry||k==Outlook::Warmer||k==Outlook::Colder||k==Outlook::WarmerNight||k==Outlook::ColderNight;}
Outlook day_outlook(const WeatherDay& d){
    if(d.code>=95)return Outlook::Storm;
    if(icing(d.code))return Outlook::Ice;
    if(snow(d.code))return Outlook::Snow;
    if(d.low_c<=0)return Outlook::Freeze;
    if(d.gust_kmh>=60)return Outlook::Wind;
    const bool rainy=(d.code>=51&&d.code<=55)||(d.code>=61&&d.code<=65)||(d.code>=80&&d.code<=82);
    if((d.rain_mm>=0.1f||rainy)&&d.precip_pct>=60)return Outlook::Rain;
    if(rainy||(d.rain_mm>=0.1f&&d.precip_pct>=40))return Outlook::RainChance;
    if(d.high_c>=30)return Outlook::Hot;
    if(d.low_c<5)return Outlook::ColdNight;
    if(d.high_c<10)return Outlook::Cool;
    if(d.high_c<=25)return Outlook::Nice;
    return Outlook::Warm;
}
Outlook compare_day(const WeatherDay& previous,const WeatherDay& current){
    const auto before=day_outlook(previous),after=day_outlook(current);
    if(hazard(after))return after;
    // A new hot day or cold night deserves its own signal. Otherwise weigh
    // the largest adjacent-day swing, including overnight temperatures.
    if((after==Outlook::Hot||after==Outlook::ColdNight)&&after!=before)return after;
    const float high=current.high_c-previous.high_c,low=current.low_c-previous.low_c;
    if(fabsf(high)>=5&&fabsf(high)>=fabsf(low))return high>0?Outlook::Warmer:Outlook::Colder;
    if(fabsf(low)>=5)return low>0?Outlook::WarmerNight:Outlook::ColderNight;
    if(wet(before))return Outlook::Dry;
    return after;
}
unsigned rank(Outlook k){
    switch(k){
        case Outlook::Storm:return 100;case Outlook::Ice:return 96;case Outlook::Snow:return 94;
        case Outlook::Freeze:return 92;case Outlook::Wind:return 88;case Outlook::Rain:return 84;
        case Outlook::RainChance:return 72;case Outlook::Hot:return 68;case Outlook::ColdNight:return 64;
        case Outlook::Warmer:case Outlook::Colder:case Outlook::WarmerNight:case Outlook::ColderNight:return 60;
        case Outlook::Dry:return 45;default:return 20;
    }
}
const char* wording(Outlook k,bool compact,bool plural){
    switch(k){
        case Outlook::Nice:return "Nice";case Outlook::Warm:return "Warm";case Outlook::Cool:return "Cool";
        case Outlook::ColdNight:return plural?"Cold nights":"Cold night";case Outlook::Hot:return "Hot";
        case Outlook::Dry:return "Drier";case Outlook::Warmer:return "Warmer";case Outlook::Colder:return "Colder";
        case Outlook::WarmerNight:return plural?"Milder nights":"Milder night";
        case Outlook::ColderNight:return plural?"Colder nights":"Colder night";
        case Outlook::RainChance:return compact?"Rain?":"Rain chance";case Outlook::Rain:return "Rain";
        case Outlook::Wind:return compact?"Windy":"Strong wind";case Outlook::Freeze:return "Freeze";
        case Outlook::Snow:return "Snow";case Outlook::Ice:return "Ice";case Outlook::Storm:return "Storms";
    }return "";
}
struct Group {Outlook kind;unsigned first,last;};
void phrase(const Group& g,bool compact,char* out,size_t capacity){
    const auto* word=wording(g.kind,compact,g.first!=g.last);
    if(g.first==0&&g.last==0&&g.kind==Outlook::ColdNight){snprintf(out,capacity,"Cold tonight");return;}
    if(g.first==0&&g.last==2){snprintf(out,capacity,"%s all 3 days",word);return;}
    if(g.first==1&&g.last==2){snprintf(out,capacity,"%s next 2 days",word);return;}
    if(g.first==0&&g.last==1){snprintf(out,capacity,"%s today & %s",word,compact?"+1":"tomorrow");return;}
    if(!g.first)snprintf(out,capacity,"%s today",word);
    else snprintf(out,capacity,"%s (+%u)",word,g.first);
}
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
    if(!s.forecast_valid||s.today_index<0||s.today_index>=int(WEATHER_DAYS)){show("Forecast unavailable");return;}
    const unsigned today=unsigned(s.today_index), available=WEATHER_DAYS-today;
    const unsigned days=available<3?available:3;
    Group groups[3]={{day_outlook(s.days[today]),0,0}};unsigned count=1;
    for(unsigned i=1;i<days;++i){
        auto k=compare_day(s.days[today+i-1],s.days[today+i]);
        // A new regime tomorrow that persists into day +2 should read as
        // one event (e.g. warmer next 2 days), not an unrelated bland day.
        if(i==2&&transition(groups[count-1].kind)&&!hazard(k)&&
           day_outlook(s.days[today+i-1])==day_outlook(s.days[today+i])&&
           fabsf(s.days[today+i].high_c-s.days[today+i-1].high_c)<5&&
           fabsf(s.days[today+i].low_c-s.days[today+i-1].low_c)<5)k=groups[count-1].kind;
        if(k==groups[count-1].kind)groups[count-1].last=i;
        else if((k==Outlook::Rain||k==Outlook::RainChance)&&
                (groups[count-1].kind==Outlook::Rain||groups[count-1].kind==Outlook::RainChance)){
            // Similar precipitation across adjacent days, but don't turn a
            // possible rain day into a certain one just because we group it.
            groups[count-1].kind=Outlook::RainChance;groups[count-1].last=i;
        }
        else groups[count++]={k,i,i};
    }
    // Try all informative groups in chronological order. If the single-line
    // budget is tight, shorten wording, then omit the least useful group
    // rather than cutting off the day marker or masking a severe hazard.
    const size_t budget=capacity-1<44?capacity-1:44;
    bool keep[3]={true,true,true};char parts[3][40]{};
    for(unsigned pass=0;pass<4;++pass){
        size_t total=0;unsigned included=0;
        for(unsigned i=0;i<count;++i)if(keep[i]){
            phrase(groups[i],pass>0,parts[i],sizeof(parts[i]));total+=strlen(parts[i])+(included++?3:0);
        }
        if(total<=budget&&included){
            size_t used=0;out[0]=0;
            for(unsigned i=0;i<count;++i)if(keep[i]){int n=snprintf(out+used,capacity-used,"%s%s",used?" | ":"",parts[i]);used+=size_t(n);}
            return;
        }
        if(!pass)continue;
        unsigned weakest=3,score=UINT_MAX;
        for(unsigned i=0;i<count;++i)if(keep[i]){const unsigned value=rank(groups[i].kind)+(groups[i].first==0?8:0);if(value<=score){score=value;weakest=i;}}
        if(included<=1){if(weakest<3)show(parts[weakest]);return;}
        if(weakest<3)keep[weakest]=false;
    }
    show("Forecast available");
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
