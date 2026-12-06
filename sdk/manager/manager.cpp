#include "manager.h"
#include <algorithm>
#include <cstring>
namespace twatch::addons {
namespace {
constexpr size_t max_index=32768,reserve_flash=256*1024;
// Worst-case encoded journal: header + 30 package IDs/artifacts/choices.
static_assert(208+max_packages*(184+max_tools*56)<=max_index,"installed journal bound");
std::string pname(const Digest& d){return "p-"+hex(d)+".twp";}
std::string cname(const Digest& d){return "c-"+hex(d)+".twc";}
std::string slotname(int i){return i?"index1.bin":"index0.bin";}
void u16(Bytes& b,uint16_t v){b.push_back(uint8_t(v));b.push_back(uint8_t(v>>8));}
void u32(Bytes& b,uint32_t v){for(unsigned i=0;i<4;++i)b.push_back(uint8_t(v>>(8*i)));}
void string(Bytes& b,const std::string& s){u16(b,uint16_t(s.size()));b.insert(b.end(),s.begin(),s.end());}
void digest(Bytes& b,const Digest& d){b.insert(b.end(),d.begin(),d.end());}
void artifact(Bytes& b,const Artifact& a){u16(b,a.ver.major);u16(b,a.ver.minor);u16(b,a.ver.patch);u32(b,a.bytes);digest(b,a.sha);}
class Decoder {
    const uint8_t* p_;size_t n_;
public:
    Decoder(const uint8_t* p,size_t n):p_(p),n_(n){}
    bool take(void* p,size_t n){if(n>n_)return false;memcpy(p,p_,n);p_+=n;n_-=n;return true;}
    bool u16(uint16_t& a){uint8_t b[2];if(!take(b,2))return false;a=uint16_t(b[0])|uint16_t(b[1])<<8;return true;}
    bool u32(uint32_t& a){uint8_t b[4];if(!take(b,4))return false;a=uint32_t(b[0])|uint32_t(b[1])<<8|uint32_t(b[2])<<16|uint32_t(b[3])<<24;return true;}
    bool str(std::string& s,size_t max){uint16_t n;if(!u16(n)||n>max||n>n_)return false;s.assign(reinterpret_cast<const char*>(p_),n);p_+=n;n_-=n;return true;}
    bool dig(Digest& d){return take(d.data(),d.size());}
    bool art(Artifact& a){return u16(a.ver.major)&&u16(a.ver.minor)&&u16(a.ver.patch)&&u32(a.bytes)&&a.bytes<=max_archive&&dig(a.sha);}
    bool done()const{return !n_;}
};
bool encode(const State& s,const Crypto& c,Bytes& b){
    b={'T','W','I','1'};u32(b,s.generation);u32(b,s.sequence);string(b,s.repository);digest(b,s.publisher);digest(b,s.catalog);u16(b,uint16_t(s.packages.size()));
    for(auto& p:s.packages){string(b,p.id);artifact(b,p.active);artifact(b,p.previous);u16(b,uint16_t(p.choices.size()));
        for(auto& t:p.choices){string(b,t.id);u16(b,(t.enabled?1:0)|(t.auto_start?2:0));u32(b,t.granted);}}
    Digest sha{};if(b.size()+sha.size()>max_index||!c.hash(b.data(),b.size(),sha))return false;digest(b,sha);return true;
}
bool decode(const Bytes& b,const Crypto& c,State& s){
    if(b.size()<36||b.size()>max_index||memcmp(b.data(),"TWI1",4))return false;
    Digest hash{};if(!c.hash(b.data(),b.size()-32,hash)||memcmp(hash.data(),b.data()+b.size()-32,32))return false;
    Decoder d(b.data()+4,b.size()-36);State t;uint16_t n;
    if(!d.u32(t.generation)||!t.generation||!d.u32(t.sequence)||!d.str(t.repository,96)||!d.dig(t.publisher)||!d.dig(t.catalog)||!d.u16(n)||n>max_packages)return false;
    if(t.sequence? !package_id(t.repository):(!t.repository.empty()||t.catalog!=Digest{}))return false;
    for(unsigned i=0;i<n;++i){
        Installed p;uint16_t count;
        if(!d.str(p.id,96)||!package_id(p.id)||!d.art(p.active)||!p.active.present()||!d.art(p.previous)||!d.u16(count)||count>max_tools)return false;
        for(auto& e:t.packages)if(e.id==p.id)return false;
        if(p.previous.present()&&p.previous.ver==p.active.ver)return false;
        for(unsigned j=0;j<count;++j){Choice x;uint16_t enabled;uint32_t granted;
            if(!d.str(x.id,48)||!tool_id(x.id)||!d.u16(enabled)||enabled>3||enabled==2||!d.u32(granted)||(granted&~TW_PERM_ALL))return false;
            for(auto& old:p.choices)if(old.id==x.id)return false;
            x.enabled=(enabled&1)!=0;x.auto_start=(enabled&2)!=0;x.granted=granted;
            if(x.auto_start&&!(granted&TW_PERM_BACKGROUND))return false;
            p.choices.push_back(std::move(x));}
        t.packages.push_back(std::move(p));
    }
    if(!d.done())return false;
    s=std::move(t);return true;
}
const Tool* tool(const Manifest& m,std::string_view id){for(auto& t:m.tools)if(t.id==id)return &t;return nullptr;}
const Choice* choice(const Installed& p,std::string_view id){for(auto& t:p.choices)if(t.id==id)return &t;return nullptr;}
std::vector<Choice> preserve(const Installed* old,const Manifest& m){
    std::vector<Choice> result;for(auto& t:m.tools){
        Choice c{t.id,false,0};
        if(old&&old->valid){
            auto* p=choice(*old,t.id);auto* before=tool(old->manifest,t.id);
            if(p&&before&&before->runtime==t.runtime&&before->abi==t.abi){
                c.granted=p->granted&t.requested;
                // Newly requested permission or changed runtime needs a new approval.
                c.enabled=p->enabled&&!(t.requested&~before->requested);
                for(const auto& origin:t.https_origins)
                    if(std::find(before->https_origins.begin(),before->https_origins.end(),origin)==before->https_origins.end()){
                        c.granted&=~TW_PERM_NETWORK_HTTPS;c.enabled=false;break;
                    }
            }
        }result.push_back(std::move(c));
    }return result;
}
bool generated(const std::string& n){
    if(n.size()!=70||n[1]!='-'||(n[0]!='p'&&n[0]!='c'))return false;
    if(n.substr(66)!=(n[0]=='p'?".twp":".twc"))return false;
    Digest d{};return digest_from_hex(std::string_view(n).substr(2,64),d);
}
}
const Installed* Manager::find(std::string_view id)const{for(auto& p:state_.packages)if(p.id==id)return &p;return nullptr;}
const Remote* Manager::remote(std::string_view id)const{for(auto& p:discovery_.packages)if(p.id==id)return &p;return nullptr;}
Result Manager::load_artifact(const std::string& id,const Artifact& a,Bytes& b,Package& pkg){
    auto rc=store_.read(pname(a.sha),max_archive,b);if(rc!=Result::Ok)return rc;
    Digest sha{};if(b.size()!=a.bytes||!crypto_.hash(b.data(),b.size(),sha)||sha!=a.sha)return Result::Invalid;
    rc=verify_package(b,crypto_,pkg);if(rc!=Result::Ok)return rc;
    return pkg.manifest.id==id&&pkg.manifest.ver==a.ver?Result::Ok:Result::Invalid;
}
Result Manager::read_state(int slot,State& out){
    Bytes b;auto rc=store_.read(slotname(slot),max_index,b);if(rc!=Result::Ok)return rc;
    if(!decode(b,crypto_,out))return Result::Invalid;
    Digest fp{};if(!crypto_.fingerprint(fp)||fp!=out.publisher)return Result::Untrusted;
    return Result::Ok;
}
Result Manager::recover(){
    ready_=false;state_={};discovery_={};active_slot_=-1;
    Result results[2];
    for(int i=0;i<2;++i){slots_[i]={};results[i]=read_state(i,slots_[i]);valid_[i]=results[i]==Result::Ok;}
    for(auto rc:results)if(rc==Result::Io||rc==Result::Busy||rc==Result::Unavailable||rc==Result::Limit)return rc;
    if(!valid_[0]&&!valid_[1]){
        if(results[0]!=Result::NotFound||results[1]!=Result::NotFound)return (results[0]==Result::Untrusted||results[1]==Result::Untrusted)?Result::Untrusted:Result::Invalid;
        Digest fp;if(!crypto_.fingerprint(fp))return Result::Untrusted;
        state_.publisher=fp;ready_=true;return Result::Ok;
    }
    active_slot_=valid_[1]&&(!valid_[0]||slots_[1].generation>slots_[0].generation)?1:0;
    state_=slots_[active_slot_];ready_=true;
    // Missing/corrupt content is quarantined without rolling back the replay
    // counter or reviving removed tools. A later verified reinstall can repair.
    for(auto& p:state_.packages){
        Package pkg;Bytes archive;
        p.valid=load_artifact(p.id,p.active,archive,pkg)==Result::Ok;
        if(!p.valid)continue;
        p.manifest=std::move(pkg.manifest);
        for(auto& c:p.choices){auto* t=tool(p.manifest,c.id);if(!t||(c.granted&~t->requested)||(c.auto_start&&(t->runtime!=Lua||!compatible(p.manifest,compat_)))){p.valid=false;break;}}
        if(p.choices.size()!=p.manifest.tools.size())p.valid=false;
    }

    Bytes cache;Catalog cat;
    if(state_.sequence&&store_.read(cname(state_.catalog),max_catalog,cache)==Result::Ok&&
       verify_catalog(cache,crypto_,cat)==Result::Ok&&cat.id==state_.repository&&cat.sequence==state_.sequence&&cat.signed_digest==state_.catalog)
        discovery_=std::move(cat);
    return Result::Ok;
}
Result Manager::commit(State&& next){
    if(!ready_||state_.generation==UINT32_MAX)return Result::Limit;
    next.generation=state_.generation+1;int target=active_slot_==0?1:0;
    Bytes data,verify;if(!encode(next,crypto_,data))return Result::Invalid;
    auto rc=store_.write(slotname(target),data);if(rc!=Result::Ok)return rc;
    if(store_.read(slotname(target),max_index,verify)!=Result::Ok||verify!=data)return Result::Io;
    // Old active slot was never overwritten; no publication until readback.
    state_=std::move(next);slots_[target]=state_;for(auto& p:slots_[target].packages){p.manifest={};p.valid=false;}valid_[target]=true;active_slot_=target;
    collect();return Result::Ok; // GC is best effort and never touches live objects
}
Result Manager::publish_object(const std::string& name,const Bytes& data){
    Bytes old;auto rc=store_.read(name,max_archive,old);
    if(rc==Result::Ok&&old==data)return Result::Ok;
    if(rc!=Result::Ok&&rc!=Result::NotFound)return rc;
    // A corrupt file can only be repaired with bytes already authenticated
    // by the caller for the same content address.
    if((rc=store_.write(name,data))!=Result::Ok)return rc;
    old.clear();return store_.read(name,max_archive,old)==Result::Ok&&old==data?Result::Ok:Result::Io;
}
Result Manager::collect(){
    if(!ready_)return Result::Unavailable;
    std::vector<ObjectInfo> objects;auto rc=store_.list(objects);if(rc!=Result::Ok)return rc;
    for(auto& f:objects){
        if(!generated(f.name))continue;
        bool keep=false;
        for(int i=0;i<2;++i)if(valid_[i]){
            auto& s=slots_[i];if(s.sequence&&f.name==cname(s.catalog))keep=true;
            for(auto& p:s.packages)if(f.name==pname(p.active.sha)||(p.previous.present()&&f.name==pname(p.previous.sha)))keep=true;
        }
        if(!keep&&store_.erase(f.name)!=Result::Ok)return Result::Io;
    }return Result::Ok;
}
Result Manager::reserve(size_t extra){
    auto rc=collect();if(rc!=Result::Ok)return rc;
    std::vector<ObjectInfo> o;if((rc=store_.list(o))!=Result::Ok)return rc;
    size_t used=0;for(auto& f:o){if(f.bytes>store_budget-used)return Result::Limit;used+=f.bytes;}
    return extra<=store_budget-used&&store_.free_bytes()>=extra+reserve_flash+max_index?Result::Ok:Result::Limit;
}
Result Manager::refresh(const Bytes& b){
    if(!ready_)return Result::Unavailable;
    Catalog cat;auto rc=verify_catalog(b,crypto_,cat);if(rc!=Result::Ok)return rc;
    if(!state_.repository.empty()&&state_.repository!=cat.id)return Result::Conflict;
    if(cat.sequence<state_.sequence)return Result::Rollback;
    if(cat.sequence==state_.sequence&&cat.signed_digest!=state_.catalog)return Result::Conflict;
    // Immutable released version: compare active and retained versions too.
    for(auto& e:cat.packages)if(auto*p=find(e.id)){
        if((p->active.ver==e.ver&&p->active.sha!=e.sha)||(p->previous.present()&&p->previous.ver==e.ver&&p->previous.sha!=e.sha))return Result::Conflict;
    }
    if(cat.sequence==state_.sequence&&discovery_.sequence==cat.sequence)return Result::Ok;
    if((rc=reserve(b.size()))!=Result::Ok)return rc;
    if((rc=publish_object(cname(cat.signed_digest),b))!=Result::Ok)return rc;
    if(cat.sequence!=state_.sequence){
        State next=state_;next.repository=cat.id;next.sequence=cat.sequence;next.catalog=cat.signed_digest;
        if((rc=commit(std::move(next)))!=Result::Ok)return rc;
    }
    discovery_=std::move(cat);return Result::Ok;
}
Availability Manager::availability(const Remote& r)const{
    auto* p=find(r.id);
    if(p&&p->active.ver==r.ver){if(p->active.sha!=r.sha)return Availability::Conflict;if(p->valid&&compatible(r,compat_))return Availability::Current;}
    if(p&&r.ver<p->active.ver)return Availability::Older;
    if(!compatible(r,compat_))return Availability::Incompatible;
    return p?Availability::Update:Availability::Install;
}
Result Manager::install(const std::string& id,const Bytes& b,bool stopped){
    if(!ready_)return Result::Unavailable;
    if(!stopped)return Result::Busy;
    auto* e=remote(id);if(!e)return Result::NotFound;
    auto kind=availability(*e);
    if(kind==Availability::Conflict)return Result::Conflict;
    if(kind==Availability::Older)return Result::Rollback;
    if(!compatible(*e,compat_))return Result::Incompatible;
    Digest d;if(b.size()!=e->bytes||!crypto_.hash(b.data(),b.size(),d)||d!=e->sha)return Result::Invalid;
    Package p;auto rc=verify_package(b,crypto_,p);if(rc!=Result::Ok)return rc;
    if(!matches(p.manifest,*e))return Result::Conflict;
    return install_verified(b,std::move(p),d);
}
Result Manager::install_direct(const Bytes& b,bool stopped){
    if(!ready_)return Result::Unavailable;
    if(!stopped)return Result::Busy;
    Package p;auto rc=verify_package(b,crypto_,p);if(rc!=Result::Ok)return rc;
    Digest d{};if(!crypto_.hash(b.data(),b.size(),d))return Result::Untrusted;
    return install_verified(b,std::move(p),d);
}
Result Manager::install_verified(const Bytes& b,Package&& p,const Digest& d){
    const auto id=p.manifest.id;
    if(!compatible(p.manifest,compat_))return Result::Incompatible;
    // Direct imports must not contradict a known signed repository version,
    // active artifact, or retained rollback version.
    if(auto* e=remote(id);e&&e->ver==p.manifest.ver){
        if(e->sha!=d||e->bytes!=b.size()||!matches(p.manifest,*e))return Result::Conflict;
    }
    const auto* old=find(id);
    if(old){
        if(old->active.ver==p.manifest.ver&&old->active.sha!=d)return Result::Conflict;
        if(old->previous.present()&&old->previous.ver==p.manifest.ver&&old->previous.sha!=d)return Result::Conflict;
        if(p.manifest.ver<old->active.ver)return Result::Rollback;
        if(old->active.ver==p.manifest.ver&&old->valid)return Result::Ok;
    }
    if(!old&&state_.packages.size()>=max_packages)return Result::Limit;
    auto rc=reserve(b.size());if(rc!=Result::Ok)return rc;
    if((rc=publish_object(pname(d),b))!=Result::Ok)return rc;
    Installed next;next.id=id;next.active={p.manifest.ver,d,uint32_t(b.size())};next.valid=true;
    next.choices=preserve(old,p.manifest);next.manifest=std::move(p.manifest);
    if(old){next.previous=old->active.ver==next.active.ver?old->previous:(old->valid?old->active:old->previous);}
    State s=state_;
    if(old){for(auto& x:s.packages)if(x.id==id){x=std::move(next);break;}}
    else s.packages.push_back(std::move(next));
    return commit(std::move(s));
}
Result Manager::set_tool(const std::string& id,const std::string& tid,bool enabled,tw_permissions grants,bool stopped){
    if(!ready_)return Result::Unavailable;
    if(!stopped)return Result::Busy;
    auto* p=find(id);if(!p||!p->valid)return Result::NotFound;
    auto* t=tool(p->manifest,tid);if(!t||(grants&~t->requested))return Result::Invalid;
    if(enabled&&!compatible(p->manifest,compat_))return Result::Incompatible;
    if(enabled){
        unsigned count=0;for(auto& x:state_.packages)for(auto& c:x.choices)if(c.enabled&&!(x.id==id&&c.id==tid))++count;
        if(count>=max_enabled)return Result::Limit;
    }
    State s=state_;for(auto& x:s.packages)if(x.id==id)for(auto& c:x.choices)if(c.id==tid){if(c.enabled==enabled&&c.granted==grants)return Result::Ok;c.enabled=enabled;c.granted=grants;if(!enabled||!(grants&TW_PERM_BACKGROUND))c.auto_start=false;return commit(std::move(s));}
    return Result::NotFound;
}
Result Manager::set_auto_start(const std::string& id,const std::string& tid,bool enabled){
    if(!ready_)return Result::Unavailable;
    auto* p=find(id);if(!p||!p->valid)return Result::NotFound;
    auto* t=tool(p->manifest,tid);auto* c=choice(*p,tid);
    if(!t||!c)return Result::NotFound;
    if(enabled&&(t->runtime!=Lua||!compatible(p->manifest,compat_)||!c->enabled||
        !(c->granted&TW_PERM_BACKGROUND)))return Result::Incompatible;
    if(c->auto_start==enabled)return Result::Ok;
    if(enabled){
        unsigned n=0;for(auto& x:state_.packages)for(auto& k:x.choices)if(k.auto_start)++n;
        if(n>=max_auto_start)return Result::Limit;
    }
    State s=state_;
    for(auto& x:s.packages)if(x.id==id)for(auto& k:x.choices)if(k.id==tid){
        k.auto_start=enabled;return commit(std::move(s));
    }
    return Result::NotFound;
}
Result Manager::remove(const std::string& id,bool stopped){
    if(!ready_)return Result::Unavailable;
    if(!stopped)return Result::Busy;
    if(!find(id))return Result::NotFound;
    State s=state_;s.packages.erase(std::remove_if(s.packages.begin(),s.packages.end(),[&](auto&p){return p.id==id;}),s.packages.end());
    return commit(std::move(s)); // separate AddonData namespace untouched
}
Result Manager::rollback(const std::string& id,bool stopped){
    if(!ready_)return Result::Unavailable;
    if(!stopped)return Result::Busy;
    auto* old=find(id);if(!old||!old->previous.present())return Result::NotFound;
    Bytes b;Package p;auto rc=load_artifact(id,old->previous,b,p);if(rc!=Result::Ok)return rc;
    if(!compatible(p.manifest,compat_))return Result::Incompatible;
    State s=state_;for(auto& x:s.packages)if(x.id==id){
        auto choices=preserve(old,p.manifest);std::swap(x.active,x.previous);x.manifest=std::move(p.manifest);x.choices=std::move(choices);x.valid=true;break;}
    return commit(std::move(s));
}
bool Manager::eligible(std::string_view ref)const{
    if(!ready_||!tool_reference(ref))return false;
    ref.remove_prefix(6);auto slash=ref.find('/');auto* p=find(ref.substr(0,slash));
    if(!p||!p->valid||!compatible(p->manifest,compat_))return false;
    auto* c=choice(*p,ref.substr(slash+1));return c&&c->enabled;
}
Result Manager::open(std::string_view ref,Bytes& b,Package& pkg,tw_permissions& grants){
    grants=0;if(!eligible(ref))return Result::Unavailable;
    ref.remove_prefix(6);auto slash=ref.find('/');auto* p=find(ref.substr(0,slash));
    auto rc=load_artifact(p->id,p->active,b,pkg);if(rc!=Result::Ok)return rc;
    auto* c=choice(*p,ref.substr(slash+1));auto* t=tool(pkg.manifest,ref.substr(slash+1));
    if(!c||!t||(c->granted&~t->requested)||!compatible(pkg.manifest,compat_))return Result::Invalid;
    grants=c->granted;return Result::Ok;
}
}
