#pragma once
#include "manager.h"
namespace twatch::addons {
enum class Action { Load, Refresh, Install, Remove, Rollback, SetTool, SetUrl, InspectKey, TrustKey, InstallDirect, ListSd, ImportSd, ImportSdBatch };
struct Request {
    Action action=Action::Load;
    std::string package,tool,value;
    bool enabled=false;
    tw_permissions grants=0;
    std::vector<std::string> files; // exact bounded SD selection for batch import
};
struct View {
    Result result=Result::Unavailable;
    State installed;
    Catalog remote;
    std::string url,fingerprint,candidate,detail;
    std::vector<std::string> sd_packages;
    bool trusted=false,ready=false;
};
// UI owns view and request submission. No filesystem, TLS or crypto on UI task.
const View& manager_view();
bool manager_start(Request);
bool manager_poll();
bool manager_busy();
bool manager_working();
void manager_cancel(); // cancel source transfer/batch between durable transactions
#ifdef TWATCH_SIMULATOR
void manager_fixture(std::string url,Bytes bytes);
#endif
}
