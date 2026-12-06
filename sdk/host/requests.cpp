#include "requests.h"
#include <cstring>
#include <limits>

namespace twatch::sdk {
namespace {
bool alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
int hex(char c) {
    if (c >= '0' && c <= '9') return c-'0';
    if (c >= 'a' && c <= 'f') return c-'a'+10;
    if (c >= 'A' && c <= 'F') return c-'A'+10;
    return -1;
}
bool reserved(std::string_view s) {
    s = s.substr(0, s.find('.'));
    return s=="con" || s=="prn" || s=="aux" || s=="nul" ||
        (s.size()==4 && (s.substr(0,3)=="com" || s.substr(0,3)=="lpt") && s[3]>='1' && s[3]<='9');
}
tw_permissions required(tw_request_kind k, uint32_t flags) {
    tw_permissions bits = k == TW_NETWORK_HTTPS ? TW_PERM_NETWORK_HTTPS : TW_PERM_STORAGE_PRIVATE;
    return bits | ((flags & TW_REQUEST_BACKGROUND) ? TW_PERM_BACKGROUND : 0);
}
tw_payload sanitize(const tw_payload& body) {
    tw_payload result{}; result.length = body.length;
    if (body.length) std::memcpy(result.bytes, body.bytes, body.length);
    return result;
}
bool valid_result(const tw_request_result& r) {
    return r.body.length <= TW_PAYLOAD_MAX && r.status <= TW_OK && r.status >= TW_NOT_FOUND;
}
}
bool private_path(std::string_view path) {
    if (path.empty() || path.size() > TW_PATH_MAX) return false;
    while (true) {
        const auto slash = path.find('/');
        const auto part = path.substr(0, slash);
        if (part.empty() || part.size() > 64 || !alnum(part.front()) || part.back()=='.' || reserved(part)) return false;
        for (char c : part) if (!alnum(c) && c!='.' && c!='_' && c!='-') return false;
        if (slash == path.npos) return true;
        path.remove_prefix(slash+1);
    }
}
bool https_authority(std::string_view url, Authority& out) {
    out = {};
    if (url.size() <= 8 || url.size() > TW_URL_MAX || url.substr(0,8)!="https://") return false;
    for (size_t i=8; i<url.size(); ++i) {
        char c = url[i];
        const auto u = static_cast<unsigned char>(c);
        if (u <= 32 || u >= 127 || c=='\\' || c=='#') return false;
        if (c=='%') {
            if (i+2>=url.size() || hex(url[i+1])<0 || hex(url[i+2])<0) return false;
            int byte=hex(url[i+1])*16+hex(url[i+2]);
            if (byte<32 || byte==127 || byte==92) return false;
            i+=2;
        }
    }
    auto rest=url.substr(8);
    auto hostport=rest.substr(0,rest.find_first_of("/?"));
    auto colon=hostport.find(':');
    auto host=hostport.substr(0,colon);
    if (host.empty() || host.size()>=sizeof(out.host) || host.front()=='.' || host.back()=='.') return false;
    auto labels=host;
    while (true) {
        auto dot=labels.find('.');
        auto label=labels.substr(0,dot);
        if (label.empty() || label.size()>63 || !alnum(label.front()) || !alnum(label.back())) return false;
        for (char c : label) if (!alnum(c) && c!='-') return false;
        if (dot==labels.npos) break;
        labels.remove_prefix(dot+1);
    }
    if (colon!=hostport.npos) {
        auto port=hostport.substr(colon+1);
        if (port.empty() || port.size()>5 || (port.size()>1 && port.front()=='0')) return false;
        unsigned value=0;
        for (char c:port) { if (c<'0'||c>'9') return false; value=value*10+unsigned(c-'0'); }
        if (!value || value>65535) return false;
        out.port=uint16_t(value);
    }
    std::memcpy(out.host,host.data(),host.size());
    return true;
}
bool https_origin(std::string_view url,Authority& a){
    if(!https_authority(url,a)||url.find_first_of("/?",8)!=url.npos)return false;
    // One canonical spelling for default port; signed origin lists cannot alias.
    return a.port!=443||url.find(':',8)==url.npos;
}
bool valid_http_header_value(std::string_view value){
    if(value.size()>512)return false;
    for(unsigned char c:value)if(c<32||c>=127)return false;
    return true;
}
bool http_headers_parse(const tw_http_headers& block,std::array<HttpHeader,TW_HTTP_HEADER_COUNT>& out,size_t& count){
    count=0;out={};
    if(block.length>TW_HTTP_HEADER_BYTES)return false;
    auto p=reinterpret_cast<const char*>(block.bytes),end=p+block.length;
    auto lower=[](char c){return c>='A'&&c<='Z'?char(c+32):c;};
    auto equal=[&](std::string_view a,std::string_view b){
        if(a.size()!=b.size())return false;
        for(size_t i=0;i<a.size();++i){if(lower(a[i])!=lower(b[i]))return false;}
        return true;
    };
    while(p<end){
        if(count==out.size())return false;
        uint8_t source=uint8_t(*p++);
        if(source!=TW_HTTP_HEADER_LITERAL&&source!=TW_HTTP_HEADER_VAULT)return false;
        auto name=p;auto stop=static_cast<const char*>(memchr(p,0,end-p));
        if(!stop||stop==name||stop-name>63)return false;
        std::string_view key(name,stop-name);
        for(char c:key)if(!alnum(lower(c))&&!strchr("!#$%&'*+-.^_`|~",c))return false;
        // Transport and proxy routing are host-controlled. Content-Type and
        // Authorization are application headers and may be supplied freely.
        for(auto banned:{"host","content-length","transfer-encoding","connection","keep-alive",
                        "upgrade","te","trailer","expect","accept-encoding","forwarded"})
            if(equal(key,banned))return false;
        if((key.size()>=6&&equal(key.substr(0,6),"proxy-"))||
           (key.size()>=12&&equal(key.substr(0,12),"x-forwarded-")))return false;
        for(size_t i=0;i<count;++i)if(equal(key,out[i].name))return false;
        p=stop+1;auto value=p;stop=static_cast<const char*>(memchr(p,0,end-p));
        if(!stop||!valid_http_header_value({value,size_t(stop-value)}))return false;
        if(source==TW_HTTP_HEADER_VAULT){
            std::string_view ref(value,stop-value);
            if(ref.size()<=11||ref.size()>128||ref.substr(0,11)!="api-header-")return false;
        }
        out[count++]={source,name,value};p=stop+1;
    }
    return true;
}
const Requests::Entry* Requests::find(tw_owner owner, tw_handle h) const {
    for (const auto& e:entries_) if (e.state!=State::Free && same(e.owner,owner) && same(e.handle,h)) return &e;
    return nullptr;
}
Requests::Entry* Requests::find(tw_owner owner, tw_handle h) {
    return const_cast<Entry*>(static_cast<const Requests*>(this)->find(owner,h));
}
void Requests::drop(Entry& e) {
    // During stop, the owner cannot release individual resources; the
    // lifecycle manager retires all of them only after worker/UI ACKs.
    if (owners_.authorize(e.owner,0)==TW_OK) resources_.release(e.owner,e.handle,ResourceKind::Request);
    events_.clear_subject(e.owner,e.handle);
    e={};
}
tw_status Requests::submit(tw_owner owner, const tw_request_spec& s, tw_handle& out,const tw_http_headers& headers) {
    out={};
    if (s.kind<TW_STORAGE_READ || s.kind>TW_NETWORK_HTTPS || s.flags&~TW_REQUEST_BACKGROUND ||
        !s.target_length || s.target_length>TW_URL_MAX || s.target[s.target_length]!=0 ||
        s.body.length>TW_PAYLOAD_MAX) return TW_INVALID;
    std::array<HttpHeader,TW_HTTP_HEADER_COUNT> parsed{};size_t count=0;
    if(!http_headers_parse(headers,parsed,count)||(count&&s.kind!=TW_NETWORK_HTTPS))return TW_INVALID;
    std::string_view target(s.target,s.target_length);
    auto rc=owners_.authorize(owner,required(s.kind,s.flags));
    if (rc!=TW_OK) return rc;
    if (s.kind==TW_NETWORK_HTTPS) {
        Authority endpoint{};
        if (!https_authority(target,endpoint) || s.method<TW_HTTP_GET || s.method>TW_HTTP_DELETE ||
            s.offset || !s.read_limit || s.read_limit>TW_PAYLOAD_MAX ||
            (s.method==TW_HTTP_GET && s.body.length)) return TW_INVALID;
        tw_identity id{};
        if (owners_.identity(owner,id)!=TW_OK || !policy_ || !policy_(id,endpoint)) return TW_DENIED;
    } else {
        if (!private_path(target) || s.method) return TW_INVALID;
        if (s.kind==TW_STORAGE_READ) {
            if (!s.read_limit || s.read_limit>TW_PAYLOAD_MAX || s.body.length ||
                s.offset>UINT32_MAX-s.read_limit) return TW_INVALID;
        } else if (s.offset || s.read_limit || (s.kind==TW_STORAGE_REMOVE && s.body.length)) return TW_INVALID;
    }
    if (seq_==std::numeric_limits<uint64_t>::max()) return TW_LIMIT;
    for (auto& e:entries_) {
        if (e.state!=State::Free) continue;
        rc=resources_.allocate(owner,ResourceKind::Request,out);
        if (rc!=TW_OK) return rc;
        e.state=State::Queued; e.owner=owner; e.handle=out; e.sequence=++seq_;
        // Copy only active fields (do not leak unrelated bytes from tail buffers).
        e.spec=s; std::memset(e.spec.target+s.target_length,0,sizeof(e.spec.target)-s.target_length);
        e.spec.body=sanitize(s.body);
        e.headers={};e.headers.length=headers.length;memcpy(e.headers.bytes,headers.bytes,headers.length);
        return TW_OK;
    }
    return TW_BUSY;
}
tw_status Requests::next(bool available, tw_owner fg, uint64_t now, RequestJob& out) {
    out={};
    Entry* best=nullptr;
    for (auto& e:entries_) {
        if (e.state==State::InFlight || e.state==State::Cancelling) return TW_BUSY;
        if (e.state!=State::Queued || (!(e.spec.flags&TW_REQUEST_BACKGROUND) && (!available || !same(e.owner,fg)))) continue;
        if (owners_.authorize(e.owner,required(e.spec.kind,e.spec.flags))!=TW_OK) continue;
        if (!best || e.sequence<best->sequence) best=&e;
    }
    if (!best) return TW_NOT_FOUND;
    if (owners_.identity(best->owner,out.identity)!=TW_OK) return TW_CANCELLED;
    if (best->spec.kind==TW_NETWORK_HTTPS) {
        Authority endpoint{};
        if (!https_authority({best->spec.target,best->spec.target_length},endpoint) ||
            !policy_ || !policy_(out.identity,endpoint)) {
            best->headers={};best->result.status=TW_DENIED; best->completion_ms=now; best->state=State::Ready; notify(); out={}; return TW_DENIED;
        }
    }
    best->state=State::InFlight;
    out.handle=best->handle; out.spec=best->spec;out.headers=best->headers;best->headers={};
    return TW_OK;
}
tw_status Requests::complete(tw_owner owner, tw_handle h, const tw_request_result& result, uint64_t now) {
    auto* e=find(owner,h);
    if (!e) return TW_STALE;
    if (e->state==State::Cancelling) { drop(*e); return TW_CANCELLED; }
    if (e->state!=State::InFlight) return TW_INVALID;
    if (owners_.authorize(owner,required(e->spec.kind,e->spec.flags))!=TW_OK) { drop(*e); return TW_CANCELLED; }
    if (!valid_result(result) || result.body.length>e->spec.read_limit ||
        (e->spec.kind==TW_NETWORK_HTTPS && result.status==TW_OK && (result.detail<100 || result.detail>599))) {
        // Worker has ACKed; surface a bounded error, never strand the slot.
        e->result={}; e->result.status=TW_IO_ERROR;
    } else { e->result=result; e->result.body=sanitize(result.body); }
    e->headers={};e->completion_ms=now; e->state=State::Ready; notify();
    return TW_OK;
}
tw_status Requests::cancel(tw_owner owner, tw_handle h) {
    auto rc=resources_.check(owner,h,ResourceKind::Request);
    if (rc!=TW_OK) return rc;
    auto* e=find(owner,h);
    if (!e) return TW_STALE;
    if (e->state==State::InFlight || e->state==State::Cancelling) e->state=State::Cancelling;
    else drop(*e);
    return TW_OK;
}
bool Requests::cancelled(tw_owner owner, tw_handle h) const {
    const auto* e=find(owner,h);
    return !e || e->state==State::Cancelling || owners_.authorize(owner,0)!=TW_OK;
}
tw_status Requests::take_result(tw_owner owner, tw_handle h, tw_request_result& out) {
    out={};
    auto rc=resources_.check(owner,h,ResourceKind::Request);
    if (rc!=TW_OK) return rc;
    auto* e=find(owner,h);
    if (!e) return TW_STALE;
    if (e->state!=State::Ready) return TW_BUSY;
    out=e->result; drop(*e); notify(); return TW_OK;
}
void Requests::notify() {
    for (auto& entry:entries_) {
        if (entry.state!=State::Ready || entry.notified) continue;
        tw_event event{}; event.kind=entry.spec.kind==TW_NETWORK_HTTPS?TW_EVENT_NETWORK:TW_EVENT_STORAGE;
        event.flags=(entry.spec.flags&TW_REQUEST_BACKGROUND)?TW_EVENT_BACKGROUND:0;
        event.subject=entry.handle; event.timestamp_ms=entry.completion_ms;
        event.status=entry.result.status; event.value=entry.result.detail;
        if (events_.enqueue(entry.owner,event,false)==TW_OK) entry.notified=true;
    }
}
void Requests::stop_foreground(tw_owner owner) {
    for(auto& e:entries_)if(e.state!=State::Free&&same(e.owner,owner)&&!(e.spec.flags&TW_REQUEST_BACKGROUND)){
        if(e.state==State::InFlight||e.state==State::Cancelling)e.state=State::Cancelling;
        else drop(e);
    }
}
void Requests::stop(tw_owner owner) {
    for(auto& e:entries_) if(e.state!=State::Free && same(e.owner,owner)) {
        if(e.state==State::InFlight || e.state==State::Cancelling) e.state=State::Cancelling;
        else drop(e);
    }
}
bool Requests::has_background(tw_owner owner) const {
    for(auto& e:entries_)if(e.state!=State::Free&&e.state!=State::Cancelling&&same(e.owner,owner)&&(e.spec.flags&TW_REQUEST_BACKGROUND))return true;
    return false;
}
bool Requests::quiescent(tw_owner owner) const {
    for(const auto& e:entries_) if(e.state!=State::Free && same(e.owner,owner)) return false;
    return true;
}
} // namespace twatch::sdk
