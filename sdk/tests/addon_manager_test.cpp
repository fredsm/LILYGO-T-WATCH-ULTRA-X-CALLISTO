#ifdef NDEBUG
#undef NDEBUG
#endif
#include "manager.h"
#include "publisher_crypto.h"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <cassert>
#include <map>
#include <cstdio>
#include <cstring>
using namespace twatch::addons;
#include "signed_package_fixture.h"
struct Memory:Store{
    std::map<std::string,Bytes> files;
    bool cut_index=false,cut_object=false;
    size_t free=4*1024*1024;
    Result read(const std::string& name,size_t max,Bytes& out)override{auto i=files.find(name);if(i==files.end())return Result::NotFound;if(i->second.size()>max)return Result::Limit;out=i->second;return Result::Ok;}
    Result write(const std::string& name,const Bytes& b)override{
        bool cut=(name.find("index")==0?cut_index:cut_object);
        files[name]=cut?Bytes(b.begin(),b.begin()+b.size()/2):b;return cut?Result::Io:Result::Ok;
    }
    Result erase(const std::string& n)override{files.erase(n);return Result::Ok;}
    Result list(std::vector<ObjectInfo>& o)override{o.clear();for(auto& f:files)o.push_back({f.first,f.second.size()});return Result::Ok;}
    size_t free_bytes()override{return free;}
};
int main(){
    SigningKey key,other;PublisherCrypto crypto(key.pem()),untrusted(other.pem());
    Digest fp{},fp2{};assert(crypto.fingerprint(fp)&&untrusted.fingerprint(fp2)&&fp!=fp2);
    Manifest m;assert(parse_manifest(manifest("1.0.0"),m)==Result::Ok);
    assert(parse_manifest(manifest("1.0.65536"),m)==Result::Invalid);
    assert(parse_manifest(manifest("01.0.0"),m)==Result::Invalid);
    assert(parse_manifest(manifest("1.0.0","\"power.read\",\"power.read\""),m)==Result::Invalid);
    assert(!tool_reference("addon:net.test.demo/../x"));assert(tool_reference("addon:net.test.demo/main"));
    // Signed origins must be canonical, explicitly requested and SDK 1.4.
    auto network_manifest=[](const char* version,const char* origin){
        return std::string("{\"manifest_version\":1,\"id\":\"net.test.demo\",\"name\":\"Demo\",\"version\":\"")+version+
            "\",\"sdk\":{\"major\":1,\"minor\":4},\"tools\":[{\"id\":\"main\",\"name\":\"Demo\",\"runtime\":\"json\",\"ui\":\"ui/main.json\",\"permissions\":[\"network.https\"],\"https_origins\":[\""+origin+"\"]}]}";
    };
    assert(parse_manifest(network_manifest("1.0.0","https://watch.webtoweb.net"),m)==Result::Ok&&m.tools[0].https_origins.size()==1);
    for(const char* invalid:{"http://watch.webtoweb.net","https://watch.webtoweb.net/","https://user@watch.webtoweb.net","https://watch.webtoweb.net:443","https://*.webtoweb.net"})
        assert(parse_manifest(network_manifest("1.0.0",invalid),m)==Result::Invalid);
    {
        Memory net;Manager endpoints(net,crypto);assert(endpoints.recover()==Result::Ok);
        assert(endpoints.install_direct(archive(key,network_manifest("1.0.0","https://watch.webtoweb.net")),true)==Result::Ok);
        assert(endpoints.set_tool("net.test.demo","main",true,TW_PERM_NETWORK_HTTPS,true)==Result::Ok);
        assert(endpoints.install_direct(archive(key,network_manifest("1.1.0","https://watch.webtoweb.net")),true)==Result::Ok);
        assert(endpoints.eligible("addon:net.test.demo/main"));
        assert(endpoints.install_direct(archive(key,network_manifest("1.2.0","https://other.webtoweb.net")),true)==Result::Ok);
        assert(!endpoints.eligible("addon:net.test.demo/main")&&!(endpoints.find("net.test.demo")->choices[0].granted&TW_PERM_NETWORK_HTTPS));
    }
    auto one=archive(key,manifest("1.0.0","\"power.read\""));
    auto two=archive(key,manifest("1.1.0","\"power.read\",\"time.read\"",",{\"id\":\"extra\",\"name\":\"Extra\",\"runtime\":\"json\",\"ui\":\"ui/main.json\"}"));
    auto a=archive(key,manifest("1.0.0"),"../bad");Package pkg;assert(verify_package(a,crypto,pkg)==Result::Invalid);
    a=archive(key,manifest("1.0.0"),"ui");assert(verify_package(a,crypto,pkg)==Result::Invalid);
    a=archive(key,manifest("1.0.0"),"ui/main.json");assert(verify_package(a,crypto,pkg)==Result::Invalid);
    assert(verify_package(one,untrusted,pkg)==Result::Untrusted);
    auto c1=catalog(key,crypto,one,"1.0.0",1),c2=catalog(key,crypto,two,"1.1.0",2);
    Catalog cat;assert(verify_catalog(c1,crypto,cat)==Result::Ok);
    Memory fs;Manager mgr(fs,crypto);assert(mgr.recover()==Result::Ok);
    auto bad=c1;bad[12]^=1;assert(mgr.refresh(bad)==Result::Untrusted);
    assert(mgr.refresh(c1)==Result::Ok);assert(mgr.availability(*mgr.remote("net.test.demo"))==Availability::Install);
    assert(mgr.install("net.test.demo",one,false)==Result::Busy);
    assert(mgr.install("net.test.demo",two,true)==Result::Invalid);
    fs.cut_object=true;assert(mgr.install("net.test.demo",one,true)==Result::Io);fs.cut_object=false;
    assert(!mgr.find("net.test.demo"));assert(mgr.install("net.test.demo",one,true)==Result::Ok);
    const char* ref="addon:net.test.demo/main";assert(!mgr.eligible(ref));
    assert(mgr.set_tool("net.test.demo","main",true,TW_PERM_TIME_READ,true)==Result::Invalid);
    assert(mgr.set_tool("net.test.demo","main",true,TW_PERM_POWER_READ,true)==Result::Ok&&mgr.eligible(ref));
    Manager boot(fs,crypto);assert(boot.recover()==Result::Ok&&boot.eligible(ref)&&boot.remote("net.test.demo"));
    Bytes opened;tw_permissions grants=0;assert(boot.open(ref,opened,pkg,grants)==Result::Ok&&grants==TW_PERM_POWER_READ);
    assert(boot.refresh(c2)==Result::Ok);
    assert(boot.refresh(c1)==Result::Rollback);
    auto conflict=catalog(key,crypto,two,"1.0.0",3);assert(boot.refresh(conflict)==Result::Conflict);
    fs.cut_index=true;assert(boot.install("net.test.demo",two,true)==Result::Io);fs.cut_index=false;
    assert(boot.eligible(ref)&&boot.find("net.test.demo")->active.ver.str()=="1.0.0");
    Manager retry(fs,crypto);assert(retry.recover()==Result::Ok&&retry.eligible(ref));
    assert(retry.install("net.test.demo",two,true)==Result::Ok&&!retry.eligible(ref));
    assert(!retry.eligible("addon:net.test.demo/extra"));assert(retry.find("net.test.demo")->choices[0].granted==TW_PERM_POWER_READ);
    assert(retry.set_tool("net.test.demo","main",true,TW_PERM_POWER_READ|TW_PERM_TIME_READ,true)==Result::Ok&&retry.eligible(ref));
    assert(retry.rollback("net.test.demo",true)==Result::Ok&&retry.find("net.test.demo")->active.ver.str()=="1.0.0");
    assert(retry.find("net.test.demo")->choices[0].granted==TW_PERM_POWER_READ);
    assert(retry.remove("net.test.demo",false)==Result::Busy);
    assert(retry.remove("net.test.demo",true)==Result::Ok&&!retry.eligible(ref));
    Manager after(fs,crypto);assert(after.recover()==Result::Ok&&!after.find("net.test.demo")&&after.discovery().sequence==2);
    assert(after.refresh(c1)==Result::Rollback);
    Manager wrong(fs,untrusted);assert(wrong.recover()==Result::Untrusted);
    fs.free=0;assert(after.install("net.test.demo",two,true)==Result::Limit);
    // Signed metadata incompatible must never authorize an install.
    auto ci=catalog(key,crypto,two,"1.1.0",3,std::to_string(TW_SDK_MINOR+1));fs.free=4*1024*1024;
    assert(after.refresh(ci)==Result::Ok&&after.availability(*after.remote("net.test.demo"))==Availability::Incompatible);
    assert(after.install("net.test.demo",two,true)==Result::Incompatible);
    // Standalone first install must survive reboot without a catalog or replay state.
    Memory local;Manager standalone(local,crypto);assert(standalone.recover()==Result::Ok);
    assert(standalone.install_direct(one,false)==Result::Busy);
    assert(standalone.install_direct(one,true)==Result::Ok);
    assert(standalone.installed().sequence==0&&standalone.installed().repository.empty());
    Manager direct_boot(local,crypto);assert(direct_boot.recover()==Result::Ok&&direct_boot.find("net.test.demo"));
    assert(direct_boot.set_tool("net.test.demo","main",true,TW_PERM_POWER_READ,true)==Result::Ok);
    auto gen=direct_boot.installed().generation;
    assert(direct_boot.install_direct(one,true)==Result::Ok&&direct_boot.installed().generation==gen);
    auto same_version=archive(key,manifest("1.0.0","\"power.read\""));
    assert(direct_boot.install_direct(same_version,true)==Result::Conflict);
    auto tampered=one;tampered[20]^=1;
    assert(direct_boot.install_direct(tampered,true)==Result::Untrusted);
    assert(direct_boot.install_direct(archive(other,manifest("2.0.0")),true)==Result::Untrusted);
    assert(direct_boot.refresh(c1)==Result::Ok);
    assert(direct_boot.refresh(c2)==Result::Ok);
    auto conflicting_new=archive(key,manifest("1.1.0"));
    assert(direct_boot.install_direct(conflicting_new,true)==Result::Conflict);
    local.cut_index=true;assert(direct_boot.install_direct(two,true)==Result::Io);local.cut_index=false;
    Manager direct_retry(local,crypto);assert(direct_retry.recover()==Result::Ok&&direct_retry.eligible(ref));
    assert(direct_retry.install_direct(two,true)==Result::Ok&&!direct_retry.eligible(ref));
    assert(direct_retry.install_direct(one,true)==Result::Rollback);
    assert(direct_retry.install_direct(same_version,true)==Result::Conflict);
    assert(direct_retry.rollback("net.test.demo",true)==Result::Ok);
    assert(direct_retry.find("net.test.demo")->active.ver.str()=="1.0.0");
    assert(direct_retry.installed().sequence==2);
    // Auto-start is an explicit persisted user choice, never a manifest grant.
    Memory boot_fs;Manager boot_mgr(boot_fs,crypto);assert(boot_mgr.recover()==Result::Ok);
    auto lua_manifest=[](std::string v){
        auto m=manifest(v,"\"background\"");
        auto pos=m.find("\"runtime\":\"json\"");
        m.replace(pos,strlen("\"runtime\":\"json\""),"\"runtime\":\"lua\",\"entry\":\"scripts/main.lua\"");
        return m;
    };
    auto boot_pkg=archive(key,lua_manifest("1.0.0"),"scripts/main.lua","{}","function on_background_start() end");
    assert(boot_mgr.install_direct(boot_pkg,true)==Result::Ok);
    assert(boot_mgr.set_auto_start("net.test.demo","main",true)==Result::Incompatible);
    assert(boot_mgr.set_tool("net.test.demo","main",true,TW_PERM_BACKGROUND,true)==Result::Ok);
    assert(boot_mgr.set_auto_start("net.test.demo","main",true)==Result::Ok);
    Manager reboot(boot_fs,crypto);assert(reboot.recover()==Result::Ok);
    assert(reboot.find("net.test.demo")->choices[0].auto_start);
    assert(reboot.set_tool("net.test.demo","main",false,0,true)==Result::Ok);
    assert(!reboot.find("net.test.demo")->choices[0].auto_start);
    assert(reboot.set_tool("net.test.demo","main",true,TW_PERM_BACKGROUND,true)==Result::Ok);
    assert(reboot.set_auto_start("net.test.demo","main",true)==Result::Ok);
    auto boot_update=archive(key,lua_manifest("1.1.0"),"scripts/main.lua","{}","function on_background_start() end");
    assert(reboot.install_direct(boot_update,true)==Result::Ok);
    assert(!reboot.find("net.test.demo")->choices[0].auto_start); // changed code needs new consent
    // All 30 independent packages and their enabled choices survive reboot.
    Memory many;Manager maxed(many,crypto);assert(maxed.recover()==Result::Ok);
    for(unsigned i=0;i<max_packages+1;++i){
        auto m=manifest("1.0.0");auto id="net.test.app"+std::to_string(i);
        m.replace(m.find("net.test.demo"),strlen("net.test.demo"),id);
        auto b=archive(key,m);
        assert(maxed.install_direct(b,true)==(i<max_packages?Result::Ok:Result::Limit));
        if(i<max_packages)assert(maxed.set_tool(id,"main",true,0,true)==Result::Ok);
    }
    Manager max_boot(many,crypto);assert(max_boot.recover()==Result::Ok&&max_boot.installed().packages.size()==30);
    for(unsigned i=0;i<30;++i)assert(max_boot.eligible("addon:net.test.app"+std::to_string(i)+"/main"));
    std::puts("Phase 3: real ECDSA/SHA, strict archive validation, install/update, rollback, permissions and interrupted journal recovery passed");
}
