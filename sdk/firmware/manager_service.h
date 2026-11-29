#pragma once
#include "manager.h"
#include "engine.h"
#include <memory>
namespace twatch::addons {
enum class Action { Load, Refresh, Install, Remove, Rollback, SetTool, SetUrl, InspectKey, TrustKey, InstallDirect, ListSd, ImportSd, ImportSdBatch, OpenJson, SetAutoStart };
struct Request {
    Action action=Action::Load;
    std::string package,tool,value;
    bool enabled=false;
    tw_permissions grants=0;
    std::vector<std::string> files; // exact bounded SD selection for batch import
};
struct View {
    Result result=Result::Unavailable;
    Action action=Action::Load;
    State installed;
    Catalog remote;
    std::string url,fingerprint,candidate,detail;
    std::vector<std::string> sd_packages;
    bool trusted=false,ready=false;
    std::unique_ptr<ui::Launch> launch;
};
// UI owns view and request submission. No filesystem, TLS or crypto on UI task.
const View& manager_view();
bool manager_start(Request);
bool manager_poll();
bool manager_busy();
bool manager_working();
void manager_runtime_busy(bool busy);
std::unique_ptr<ui::Launch> manager_take_launch();
void manager_cancel(); // cancel source transfer/batch between durable transactions
#ifdef TWATCH_SIMULATOR
void manager_fixture(std::string url,Bytes bytes);
#endif
}
