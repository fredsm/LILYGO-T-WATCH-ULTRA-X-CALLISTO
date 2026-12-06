#include "mesh_privacy.h"
#include <Preferences.h>
namespace {
constexpr char ns[]="mesh_privacy",key[]="sharing_v1";
constexpr uint8_t version=1;
bool valid(const MeshPrivacySettings& s){
    return s.identity_interval<sizeof(mesh_announce_intervals)/sizeof(*mesh_announce_intervals)&&
        s.telemetry_interval<sizeof(mesh_announce_intervals)/sizeof(*mesh_announce_intervals)&&
        s.position_interval<sizeof(mesh_position_intervals)/sizeof(*mesh_position_intervals);
}
}
MeshPrivacySettings mesh_privacy_load(){
    MeshPrivacySettings s;
    Preferences p;if(!p.begin(ns,true))return s;
    uint8_t data[7]{};
    bool ok=p.getBytesLength(key)==sizeof(data)&&p.getBytes(key,data,sizeof(data))==sizeof(data);
    p.end();
    if(!ok||data[0]!=version||data[1]>1||data[2]>1||data[3]>1)return s;
    MeshPrivacySettings loaded;
    loaded.identity=data[1];loaded.telemetry=data[2];loaded.position=data[3];
    loaded.identity_interval=data[4];loaded.telemetry_interval=data[5];loaded.position_interval=data[6];
    if(!valid(loaded))return s;
    if(!loaded.position_interval)loaded.position=false;
    return loaded;
}
bool mesh_privacy_save(const MeshPrivacySettings& s){
    if(!valid(s))return false;
    // A one-shot GPS broadcast is session-only even if power is lost before TX.
    uint8_t data[]={version,uint8_t(s.identity),uint8_t(s.telemetry),
        uint8_t(s.position&&s.position_interval!=0),s.identity_interval,s.telemetry_interval,s.position_interval};
    Preferences p;if(!p.begin(ns,false))return false;
    bool ok=p.putBytes(key,data,sizeof(data))==sizeof(data);p.end();return ok;
}
