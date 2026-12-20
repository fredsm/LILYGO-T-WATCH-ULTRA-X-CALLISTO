#ifdef NDEBUG
#undef NDEBUG
#endif
#include "vault_requirements.h"
#include <cassert>
#include <cstring>
int main(){
    using namespace vault_requirements;
    vault::Record r{};r.kind=vault::Kind::Api;
    strcpy(r.user,"gps-aga-chipcode");strcpy(r.detail,"https://assistnow.services.u-blox.com");strcpy(r.secret,"ABCDEFGHIJKLMNOPQRSTUVWXYZ12");
    assert(chipcode(r));r.secret[0]=' ';assert(!chipcode(r));r.secret[0]='A';strcat(r.detail,"/path");assert(!chipcode(r));
    r={};r.kind=vault::Kind::Api;strcpy(r.user,"maps");strcpy(r.detail,"https://example.test");
    strcpy(r.secret,"Bearer test-token");assert(map_headers(r,"maps","https://example.test"));assert(!map_headers(r,"gps-external","https://example.test"));
    strcpy(r.fields[0].name,"Authorization");strcpy(r.fields[0].value,"Bearer duplicate");assert(!map_headers(r,"maps","https://example.test"));
    r.secret[0]=0;assert(map_headers(r,"maps","https://example.test"));strcpy(r.fields[1].name,"authorization");strcpy(r.fields[1].value,"duplicate");assert(!map_headers(r,"maps","https://example.test"));
    r={};r.kind=vault::Kind::Api;strcpy(r.user,"Authorization");strcpy(r.detail,"https://example.test");strcpy(r.secret,"Bearer test-token");assert(api_header(r,"authorization","https://example.test"));assert(!api_header(r,"authorization","https://other.test"));r.secret[0]=0;assert(!api_header(r,"authorization","https://example.test"));
    r={};r.kind=vault::Kind::Credential;strcpy(r.user,"operator");strcpy(r.secret,"test-password");assert(panel(r));r.secret[0]='\n';assert(!panel(r));
    vault::Grants g{};strcpy(g.refs[0],"GPS");assert(has_grant(g,"GPS")&&!has_grant(g,"Panel"));
}
