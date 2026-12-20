#pragma once
#include "vault_manager.h"
#include "map_auth.h"
#include "gps_aga_protocol.h"
#include <cstring>
#include <strings.h>

namespace vault_requirements {
// Pure validation shared by the requirement editor and runtime consumers.
// No storage, new keys, background task, or secret copies are needed.
enum class Rule : uint8_t { Panel, Chipcode, MapHeaders, ApiHeader, Wifi, SdkHeader, AddonToken };
inline constexpr char panel_reference[]="panel-auth-login";
// Bounded, non-secret requirement descriptor. Construct from the consumer's
// current configuration on demand; no persistent registry or idle polling.
struct Requirement {
    char name[65]{},reference[vault::reference_size]{},user[65]{},detail[129]{},id[vault::id_size]{};
    const char* grant="";const char* status="Not configured";
    Rule rule=Rule::MapHeaders;vault::Kind kind=vault::Kind::Api;ToolId caller=ToolId::Vault;
    bool required=false,configured=false,creatable=false;
};
inline bool panel(const vault::Record& r){return r.kind==vault::Kind::Credential&&r.user[0]&&strlen(r.secret)>=8&&!strpbrk(r.user,"\r\n")&&!strpbrk(r.secret,"\r\n");}
inline bool chipcode(const vault::Record& r){return r.kind==vault::Kind::Api&&!strcmp(r.user,gps_aga::assistnow_user)&&!strcmp(r.detail,gps_aga::assistnow_origin)&&gps_aga::chipcode_valid(r.secret);}
inline bool api_header(const vault::Record& r,const char* user,const char* origin){return r.kind==vault::Kind::Api&&!strcasecmp(r.user,user)&&!strcmp(r.detail,origin)&&maps::map_auth_header_value(r.secret);}
inline bool map_headers(const vault::Record& r,const char* user,const char* origin){
    if(r.kind!=vault::Kind::Api||strcmp(r.user,user)||strcmp(r.detail,origin))return false;
    bool any=false;
    if(r.secret[0]){if(!maps::map_auth_header_value(r.secret)||(strncmp(r.secret,"Bearer ",7)&&strncmp(r.secret,"Basic ",6)))return false;any=true;}
    for(unsigned i=0;i<3;++i){const auto& f=r.fields[i];if(!f.name[0]&&!f.value[0])continue;
        if(!maps::map_auth_header_name(f.name)||!maps::map_auth_header_value(f.value)||(r.secret[0]&&!strcasecmp(f.name,"Authorization")))return false;
        for(unsigned j=0;j<i;++j)if(!strcasecmp(f.name,r.fields[j].name))return false;any=true;}
    return any;
}
inline bool matches(Rule rule,const vault::Record& r,const char* user,const char* origin){
    switch(rule){
        case Rule::Panel:return panel(r);
        case Rule::Chipcode:return chipcode(r);
        case Rule::MapHeaders:return map_headers(r,user,origin);
        case Rule::ApiHeader:return api_header(r,user,origin);
        case Rule::Wifi:return r.kind==vault::Kind::Wifi&&r.title[0];
        case Rule::SdkHeader:return r.kind==vault::Kind::Api&&r.title[0]&&r.user[0]&&r.detail[0]&&r.secret[0];
        case Rule::AddonToken:return r.kind==vault::Kind::Api&&!strcmp(r.user,"Authorization")&&r.detail[0]&&r.secret[0]&&!strpbrk(r.secret," \t\r\n");
    }return false;
}
inline bool has_grant(const vault::Grants& grants,const char* required){
    for(auto& ref:grants.refs)if(ref[0]&&!strcmp(canonical_tool_reference(ref),canonical_tool_reference(required)))return true;return false;
}
}
