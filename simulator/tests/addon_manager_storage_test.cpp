#include "../../src/network_access.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "flash_store.h"
#include "addon_fetch.h"
#include "manager_service.h"
#include "internal_flash_gate.h"
#include "FFat.h"
#include "SD.h"
#include "Preferences.h"
#include "storage_manager.h"
#include "layout_config.h"
#include "../../sdk/tests/signed_package_fixture.h"
#include <cassert>
#include <cstdio>
using namespace twatch::addons;
static void job(Request r){
    assert(manager_start(std::move(r)));assert(manager_busy());assert(manager_poll());assert(!manager_busy());
    assert(manager_view().result==Result::Ok);
}
int main(){
    SigningKey key;PublisherCrypto c(key.pem());
    auto data=archive(key,manifest("1.0.0","\"power.read\""),"",
        R"({"ui_version":1,"start":"main","screens":[{"id":"main","title":"Test","widgets":[{"id":"hello","type":"label","text":"Hello"}]}]})");
    auto index=catalog(key,c,data,"1.0.0",1);
    auto* id="net.test.demo";
    const auto ref="addon:net.test.demo/main";
    // Flash mount, lease, namespace and fail-closed behavior.
    {InternalFlashLease l;FlashStore f;assert(f.status()==Result::Busy);}
    sim_ffat_available=false;{FlashStore f;assert(f.status()==Result::Unavailable);}
    sim_ffat_available=true;
    {
        FlashStore f;assert(f.status()==Result::Ok);
        assert(f.write("../Settings/layout.txt",data)==Result::Invalid);
        assert(f.erase("index0.bin")==Result::Invalid);
    }
    assert(repository_redirect("https://github.com/a","https://release-assets.githubusercontent.com/x"));
    assert(!repository_redirect("https://github.com/a","http://release-assets.githubusercontent.com/x"));
    assert(!repository_redirect("https://github.com/a","https://github.com.evil.test/x"));
    std::string repo,tag,asset,asset_url;
    const std::string callisto="fredsm/LILYGO-T-WATCH-ULTRA-X-CALLISTO";
    assert(github_release_url("https://github.com/"+callisto+"/releases/download/addons-latest/repository.twc",repo,tag,asset));
    assert(repo==callisto&&tag=="addons-latest"&&asset=="repository.twc");
    assert(!github_release_url("https://github.com/"+callisto+"/releases/download/../repository.twc",repo,tag,asset));
    assert(!github_release_url("https://github.com/"+callisto+"/releases/download/addons-latest/repository.twc?token=x",repo,tag,asset));
    const auto api="https://api.github.com/repos/"+callisto;
    assert(github_authenticated_path(api+"/releases/tags/addons-latest",callisto));
    assert(github_authenticated_path(api+"/releases/assets/42949672960",callisto));
    assert(!github_authenticated_path(api+"/releases/assets/1?x=y",callisto));
    assert(!github_authenticated_path(api+"-OTHER/releases/assets/1",callisto));
    assert(!github_authenticated_path("https://api.github.com.evil.test/repos/"+callisto+"/releases/assets/1",callisto));
    assert(repository_redirect(api+"/releases/assets/1","https://release-assets.githubusercontent.com/x?sig=123"));
    assert(!repository_redirect(api+"/releases/assets/1","https://evil.test/x"));
    assert(github_asset_url(R"({"body":"release\nnotes","author":{"id":123,"active":true},"assets":[{"id":123,"name":"other.twp"},{"name":"repository.twc","id":42949672960,"url":"https://evil.test/ignore","size":1024}]})",callisto,"repository.twc",asset_url));
    assert(asset_url==api+"/releases/assets/42949672960");
    assert(!github_asset_url(R"({"assets":[{"id":1,"name":"repository.twc"},{"id":2,"name":"repository.twc"}]})",callisto,"repository.twc",asset_url));
    assert(!github_asset_url(R"({"assets":[{"id":1,"name":"wrong.twc"}]})",callisto,"repository.twc",asset_url));
    assert(!github_asset_url(R"({"assets":[{"id":1,"id":2,"name":"repository.twc"}]})",callisto,"repository.twc",asset_url));
    // UI mailbox, explicit trust enrollment, fixture-only downloads.
    storage_init(true);sim::hardware.sd_ready=true;
    auto pub=key.pem();auto f=SD.open("/Settings/addons-publisher.pem",FILE_WRITE);
    assert(f.write(reinterpret_cast<const uint8_t*>(pub.data()),pub.size())==pub.size());f.close();
    Preferences legacy;assert(legacy.begin("addon_mgr",false));legacy.putString("source","https://github.com/fredsm/LILYGO-T-WATCH-ULTRA-X-CALMATI/releases/download/addons-latest/repository.twc");legacy.end();
    job({Action::InspectKey});assert(manager_view().url=="https://github.com/"+callisto+"/releases/download/addons-latest/repository.twc");assert(!manager_view().trusted&&!manager_view().candidate.empty());
    Request trust{Action::TrustKey};trust.value=manager_view().candidate;job(trust);
    assert(manager_view().trusted&&manager_view().ready);
    // Direct HTTPS installs even before any signed repository exists.
    auto url=manager_view().url;
    Request direct{Action::InstallDirect};direct.value="https://example.test/demo.twp";
    network_access_load();manager_fixture(direct.value,data);
    assert(manager_start(direct)&&manager_poll()&&manager_view().result==Result::InternetBlocked);
    assert(network_access_set_enabled(true));job(direct);
    assert(manager_view().installed.sequence==0&&manager_view().installed.packages.size()==1);
    job({Action::Load});assert(manager_view().installed.packages.size()==1);
    const auto gen=manager_view().installed.generation;
    job(direct);assert(manager_view().detail=="Already installed; no changes"&&manager_view().installed.generation==gen);
    assert(manager_view().url==url);
    manager_fixture(manager_view().url,index);job({Action::Refresh});
    manager_fixture("https://example.test/demo.twp",data);job({Action::Install,id});
    assert(manager_view().installed.packages.size()==1&&!manager_view().installed.packages[0].choices[0].enabled);
    Request enable{Action::SetTool,id,"main"};enable.enabled=true;enable.grants=TW_PERM_POWER_READ;job(enable);
    {FlashStore f;Manager mgr(f,c);assert(mgr.recover()==Result::Ok&&mgr.eligible(ref));}
    Request open{Action::OpenJson};open.value=ref;job(open);
    auto launch=manager_take_launch();assert(launch&&launch->document.nodes.size()==2&&launch->granted==TW_PERM_POWER_READ);
    assert(!manager_take_launch());
    manager_runtime_busy(true);assert(!manager_start({Action::Remove,id}));manager_runtime_busy(false);
    // Failed commit preserves prior installed selection.
    sim_ffat_fail_write=true;assert(manager_start({Action::Remove,id}));assert(manager_poll());
    assert(manager_view().result==Result::Io&&manager_view().installed.packages.size()==1);
    job({Action::Load});assert(manager_view().installed.packages[0].choices[0].enabled);
    job({Action::Remove,id});assert(manager_view().installed.packages.empty());
    // SD files are only import media; never deleted or executed from SD.
    auto file=[&](const char* p,const Bytes& b){
        auto f=SD.open(p,FILE_WRITE);assert(f&&f.write(b.data(),b.size())==b.size());f.close();
    };
    SD.mkdir("/Addons");
    file("/Addons/demo.twp",data);file("/Addons/ignore.zip",data);
    file("/Addons/sub/hidden.twp",data);
    auto damaged=data;damaged[20]^=1;file("/Addons/bad.twp",damaged);
    job({Action::ListSd});assert(manager_view().sd_packages==std::vector<std::string>({"bad.twp","demo.twp"}));
    Request invalid{Action::ImportSd};invalid.value="../Settings/addons-publisher.pem";
    assert(manager_start(invalid)&&manager_poll()&&manager_view().result==Result::Invalid);
    Request sd{Action::ImportSd};sd.value="demo.twp";job(sd);
    assert(manager_view().installed.packages.size()==1&&!manager_view().installed.packages[0].choices[0].enabled);
    assert(SD.exists("/Addons/demo.twp"));
    Request batch{Action::ImportSdBatch};batch.files=manager_view().sd_packages;
    assert(manager_start(batch)&&manager_poll()&&manager_view().result==Result::Untrusted);
    assert(manager_view().detail.find("1 unchanged, 1 failed")!=std::string::npos);
    assert(manager_view().installed.packages.size()==1);
    job({Action::Remove,id});
    assert(manager_start(sd));manager_cancel();assert(manager_poll()&&manager_view().result==Result::Cancelled);
    assert(manager_view().installed.packages.empty());
    // Reinstall is explicit and starts disabled. Layout references survive absence.
    LayoutConfig cfg=layout_defaults();
    char txt[]="tools.order=Time,addon:net.test.demo/main,Mouse\nhome.power=addon:net.test.demo/main\ntools.hide=addon:net.test.demo/other";
    assert(layout_parse(txt,sizeof(txt)-1,cfg)&&cfg.addon_count==2&&cfg.addon_home[5]==1);
    // Legacy Power mappings now normalize into the canonical standalone stack.
    assert(cfg.home[5]==HomeTarget::None&&cfg.stacks[2].configured&&cfg.stacks[2].count==1);
    assert(cfg.stacks[2].targets[0]==LAYOUT_STACK_ADDON_BASE);
    assert(cfg.placements[1]==LAYOUT_TOOL_COUNT&&cfg.addon_hidden[1]);
    char bad[]="tools.order=addon:net.test.demo/main,addon:net.test.demo/main";
    assert(!layout_parse(bad,sizeof(bad)-1,cfg));
    std::puts("Mock FFat, trust enrollment, signed fixture downloads, registry and dormant layout passed");
}
