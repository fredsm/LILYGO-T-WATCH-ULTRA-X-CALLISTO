#ifdef NDEBUG
#undef NDEBUG
#endif
#include "flash_store.h"
#include "addon_fetch.h"
#include "manager_service.h"
#include "internal_flash_gate.h"
#include "FFat.h"
#include "SD.h"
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
    auto data=archive(key,manifest("1.0.0","\"power.read\""));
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
    // UI mailbox, explicit trust enrollment, fixture-only downloads.
    storage_init(true);sim::hardware.sd_ready=true;
    auto pub=key.pem();auto f=SD.open("/Settings/addons-publisher.pem",FILE_WRITE);
    assert(f.write(reinterpret_cast<const uint8_t*>(pub.data()),pub.size())==pub.size());f.close();
    job({Action::InspectKey});assert(!manager_view().trusted&&!manager_view().candidate.empty());
    Request trust{Action::TrustKey};trust.value=manager_view().candidate;job(trust);
    assert(manager_view().trusted&&manager_view().ready);
    manager_fixture(manager_view().url,index);job({Action::Refresh});
    manager_fixture("https://example.test/demo.twp",data);job({Action::Install,id});
    assert(manager_view().installed.packages.size()==1&&!manager_view().installed.packages[0].choices[0].enabled);
    Request enable{Action::SetTool,id,"main"};enable.enabled=true;enable.grants=TW_PERM_POWER_READ;job(enable);
    {FlashStore f;Manager mgr(f,c);assert(mgr.recover()==Result::Ok&&mgr.eligible(ref));}
    // Failed commit preserves prior installed selection.
    sim_ffat_fail_write=true;assert(manager_start({Action::Remove,id}));assert(manager_poll());
    assert(manager_view().result==Result::Io&&manager_view().installed.packages.size()==1);
    job({Action::Load});assert(manager_view().installed.packages[0].choices[0].enabled);
    job({Action::Remove,id});assert(manager_view().installed.packages.empty());
    // Reinstall is explicit and starts disabled. Layout references survive absence.
    LayoutConfig cfg=layout_defaults();
    char txt[]="tools.order=Time,addon:net.test.demo/main,Mouse\nhome.power=addon:net.test.demo/main\ntools.hide=addon:net.test.demo/other";
    assert(layout_parse(txt,sizeof(txt)-1,cfg)&&cfg.addon_count==2&&cfg.addon_home[5]==1);
    assert(cfg.home[5]==HomeTarget::Gps&&cfg.placements[1]==LAYOUT_TOOL_COUNT&&cfg.addon_hidden[1]);
    char bad[]="tools.order=addon:net.test.demo/main,addon:net.test.demo/main";
    assert(!layout_parse(bad,sizeof(bad)-1,cfg));
    std::puts("Mock FFat, trust enrollment, signed fixture downloads, registry and dormant layout passed");
}
