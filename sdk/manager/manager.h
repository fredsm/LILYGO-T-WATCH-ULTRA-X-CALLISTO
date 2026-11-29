#pragma once
#include "package.h"
namespace twatch::addons {
struct ObjectInfo {std::string name;size_t bytes=0;};
// Only manager-generated flat object names. Backend is exclusively worker-owned;
// write may be interrupted at any byte, and must close/sync before returning.
class Store {
public:
    virtual ~Store()=default;
    virtual Result read(const std::string&,size_t limit,Bytes&)=0;
    virtual Result write(const std::string&,const Bytes&)=0;
    virtual Result erase(const std::string&)=0;
    virtual Result list(std::vector<ObjectInfo>&)=0;
    virtual size_t free_bytes()=0;
};
constexpr unsigned max_auto_start=2;
struct Choice {std::string id;bool enabled=false;tw_permissions granted=0;bool auto_start=false;};
struct Artifact {Version ver{};Digest sha{};uint32_t bytes=0;bool present()const{return bytes!=0;}};
struct Installed {
    std::string id;Artifact active,previous;
    std::vector<Choice> choices;
    Manifest manifest; // reconstructed from authenticated active archive
    bool valid=false;
};
struct State {
    uint32_t generation=0,sequence=0;
    std::string repository;
    Digest publisher{},catalog{};
    std::vector<Installed> packages;
};
enum class Availability { Install, Current, Update, Incompatible, Conflict, Older, Unlisted };
class Manager {
public:
    Manager(Store& store,const Crypto& crypto,Compatibility compatibility={})
        :store_(store),crypto_(crypto),compat_(std::move(compatibility)){}
    Result recover(); // no network; fails closed if neither journal slot validates
    Result refresh(const Bytes& signed_catalog);
    Result install(const std::string& id,const Bytes& archive,bool runtime_quiescent);
    // Independent signed package, without requiring a repository catalog.
    Result install_direct(const Bytes& archive,bool runtime_quiescent);
    Result remove(const std::string& id,bool runtime_quiescent);
    Result rollback(const std::string& id,bool runtime_quiescent);
    Result set_tool(const std::string& package,const std::string& tool,bool enabled,tw_permissions granted,bool runtime_quiescent);
    Result set_auto_start(const std::string& package,const std::string& tool,bool enabled);
    Availability availability(const Remote&)const;
    const State& installed()const{return state_;}
    const Catalog& discovery()const{return discovery_;}
    bool ready()const{return ready_;}
    const Installed* find(std::string_view id)const;
    const Remote* remote(std::string_view id)const;
    bool eligible(std::string_view reference)const;
    // Later execution engines must re-open and authenticate exact committed bytes.
    Result open(std::string_view reference,Bytes& archive,Package& pkg,tw_permissions& grants);
private:
    Store& store_;const Crypto& crypto_;Compatibility compat_;
    State state_;Catalog discovery_;
    State slots_[2];bool valid_[2]={false,false};int active_slot_=-1;bool ready_=false;
    Result install_verified(const Bytes&,Package&&,const Digest&);
    Result commit(State&&);
    Result read_state(int,State&);
    Result load_artifact(const std::string&,const Artifact&,Bytes&,Package&);
    Result publish_object(const std::string&,const Bytes&);
    Result collect();
    Result reserve(size_t);
};
}
