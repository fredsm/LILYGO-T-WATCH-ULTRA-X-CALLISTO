#pragma once
#include "owner_registry.h"
#include <twatch/services.h>
#include <cmath>
namespace twatch::sdk {
inline tw_status measure_maps(const OwnerRegistry& owners,tw_owner owner,const tw_map_point& a,const tw_map_point& b,tw_map_measurement& out){
    out={};auto rc=owners.authorize(owner,TW_PERM_MAPS_READ);if(rc!=TW_OK)return rc;
    auto valid=[](const tw_map_point& p){return p.latitude_e7>=-900000000&&p.latitude_e7<=900000000&&p.longitude_e7>=-1800000000&&p.longitude_e7<=1800000000;};
    if(!valid(a)||!valid(b))return TW_INVALID;
    constexpr double k=3.14159265358979323846/1800000000.0;
    double x=a.latitude_e7*k,y=b.latitude_e7*k,dl=(double(b.longitude_e7)-a.longitude_e7)*k;
    double s=std::sin((y-x)/2),t=std::sin(dl/2),h=s*s+std::cos(x)*std::cos(y)*t*t;
    out.distance_m=12742000.0*std::asin(std::sqrt(std::fmax(0.0,std::fmin(1.0,h))));
    out.bearing_deg=std::fmod(std::atan2(std::sin(dl)*std::cos(y),std::cos(x)*std::sin(y)-std::sin(x)*std::cos(y)*std::cos(dl))*180.0/3.14159265358979323846+360,360);
    return TW_OK;
}
}
