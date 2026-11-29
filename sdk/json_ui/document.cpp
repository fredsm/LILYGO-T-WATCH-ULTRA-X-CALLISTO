#include "document.h"
#include "json_reader.h"
#include "validation.h"
#include <cstring>
namespace twatch::addons::ui {
namespace {
using json::Reader;
bool id(Reader& r,std::string& s){
    if(!r.str(s,max_id)||s.empty())return false;
    for(char c:s)if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-'||c=='_'))return false;
    return s.front()>='a'&&s.front()<='z';
}
bool text(Reader& r,tw_text& out,bool multiline){
    std::string s;if(!r.str(s,TW_TEXT_MAX,multiline))return false;
    out={};out.length=uint16_t(s.size());memcpy(out.bytes,s.data(),s.size());
    return sdk::valid_text(out,multiline);
}
uint8_t find(const Document& d,std::string_view id){
    for(unsigned i=0;i<d.nodes.size();++i)if(d.nodes[i].id==id)return uint8_t(i);
    return no_node;
}
struct Pending {
    std::string parent;
    std::array<std::string,3> targets;
};
bool action(Reader& r,Action& a,std::string& target){
    const char*const keys[]={"action","target","text","value"};
    uint32_t seen=0;
    if(!r.object(keys,1,[&](unsigned i){
        switch(i){
          case 0:{
            std::string s;if(!r.str(s,20))return false;
            if(s=="set_text")a.op=Op::SetText;
            else if(s=="set_value")a.op=Op::SetValue;
            else if(s=="copy_text")a.op=Op::CopyText;
            else if(s=="show_value")a.op=Op::ShowValue;
            else if(s=="navigate")a.op=Op::Navigate;
            else if(s=="back")a.op=Op::Back;
            else if(s=="exit")a.op=Op::Exit;
            else if(s=="read_battery")a.op=Op::ReadBattery;
            else if(s=="read_cpu")a.op=Op::ReadCpu;
            else if(s=="read_utc")a.op=Op::ReadUtc;
            else return false;
            return true;
          }
          case 1:return id(r,target);
          case 2:return text(r,a.text,true);
          case 3:return r.integer(a.value);
        }return false;
    },&seen))return false;
    switch(a.op){
      case Op::SetText:return seen==7;
      case Op::SetValue:return seen==11;
      case Op::CopyText:case Op::ShowValue:case Op::Navigate:case Op::ReadBattery:case Op::ReadCpu:case Op::ReadUtc:return seen==3;
      case Op::Back:case Op::Exit:return seen==1;
      default:return false;
    }
}
bool kind(Reader& r,tw_widget_kind& k){
    const char* names[]={"container","label","button","toggle","slider","text","number","password"};
    std::string s;if(!r.str(s,16))return false;
    for(unsigned i=0;i<8;++i)if(s==names[i]){k=TW_WIDGET_CONTAINER+i;return true;}
    return false;
}
bool numeric(const tw_text& t){
    unsigned i=t.length&&t.bytes[0]=='-'?1:0;
    for(;i<t.length;++i)if(t.bytes[i]<'0'||t.bytes[i]>'9')return false;
    return true;
}
bool widget(Reader& r,Node& n,Pending& p){
    const char*const keys[]={"id","type","parent","text","min","max","value","input_limit","on_click","on_change","on_submit"};
    uint32_t seen=0;
    if(!r.object(keys,3,[&](unsigned i){
        switch(i){
          case 0:return id(r,n.id);
          case 1:return kind(r,n.spec.kind);
          case 2:return id(r,p.parent);
          case 3:return text(r,n.spec.text,true);
          case 4:return r.integer(n.spec.min_value);
          case 5:return r.integer(n.spec.max_value);
          case 6:return r.integer(n.spec.value);
          case 7:{uint32_t v;if(!r.number(v,1,TW_TEXT_MAX))return false;n.spec.input_limit=uint16_t(v);return true;}
          default:return action(r,n.actions[i-8],p.targets[i-8]);
        }
    },&seen))return false;
    auto k=n.spec.kind;
    if(!sdk::valid_text(n.spec.text,k==TW_WIDGET_LABEL))return false;
    if(k==TW_WIDGET_CONTAINER&&seen&8)return false;
    if(k==TW_WIDGET_SLIDER){
        if((seen&112)!=112||n.spec.min_value>=n.spec.max_value||n.spec.value<n.spec.min_value||n.spec.value>n.spec.max_value)return false;
        // LVGL's slider range uses signed arithmetic internally.
        if(n.spec.min_value < -1000000||n.spec.max_value>1000000||int64_t(n.spec.max_value)-n.spec.min_value>1000000)return false;
    }else if(seen&48)return false;
    if(k==TW_WIDGET_TOGGLE){if(n.spec.value<0||n.spec.value>1)return false;}
    else if(k!=TW_WIDGET_SLIDER&&(seen&64))return false;
    const bool editing=k>=TW_WIDGET_TEXT;
    if(editing){
        if(!n.spec.input_limit)n.spec.input_limit=64;
        if(n.spec.text.length>n.spec.input_limit||(k==TW_WIDGET_PASSWORD&&n.spec.text.length)||(k==TW_WIDGET_NUMBER&&!numeric(n.spec.text)))return false;
    }else if(seen&128)return false;
    if((seen&256)&&k!=TW_WIDGET_BUTTON)return false;
    if((seen&512)&&!(k==TW_WIDGET_TOGGLE||k==TW_WIDGET_SLIDER||k==TW_WIDGET_TEXT||k==TW_WIDGET_NUMBER))return false;
    if((seen&1024)&&!editing)return false;
    return true;
}
}
Result parse(std::string_view raw,Document& out){
    if(raw.empty()||raw.size()>max_document)return Result::Limit;
    Reader r(raw);Document d;std::vector<Pending> pending;std::string start;
    const char*const keys[]={"ui_version","start","screens"};
    if(!r.object(keys,7,[&](unsigned i){
        if(i==0){uint32_t v;return r.number(v,1,1);}
        if(i==1)return id(r,start);
        return r.array(1,max_screens,[&]{
            if(d.nodes.size()>=max_nodes)return false;
            uint8_t root=uint8_t(d.nodes.size());
            Node screen;screen.spec.kind=TW_WIDGET_SCREEN;screen.screen=root;
            // JSON keys can occur in any order; reserve root before children.
            d.nodes.push_back(screen);pending.push_back({});
            const char*const sk[]={"id","title","widgets"};
            return r.object(sk,7,[&](unsigned j){
                if(j==0)return id(r,d.nodes[root].id);
                if(j==1)return text(r,d.nodes[root].spec.text,false);
                return r.array(0,max_nodes-1,[&]{
                    if(d.nodes.size()>=max_nodes)return false;
                    Node n;n.screen=root;Pending p;
                    if(!widget(r,n,p))return false;
                    d.nodes.push_back(std::move(n));pending.push_back(std::move(p));return true;
                });
            });
        });
    })||!r.done())return Result::Invalid;
    for(unsigned i=0;i<d.nodes.size();++i){
        auto& n=d.nodes[i];auto& p=pending[i];
        if(find(d,n.id)!=i)return Result::Invalid;
        if(n.spec.kind!=TW_WIDGET_SCREEN){
            n.parent=p.parent.empty()?n.screen:find(d,p.parent);
            if(n.parent>=i||d.nodes[n.parent].screen!=n.screen)return Result::Invalid;
            auto k=d.nodes[n.parent].spec.kind;if(k!=TW_WIDGET_SCREEN&&k!=TW_WIDGET_CONTAINER)return Result::Invalid;
            // Bound container nesting; no recursive render tree explosion.
            unsigned depth=0;for(auto j=n.parent;j!=no_node;j=d.nodes[j].parent)if(++depth>4)return Result::Invalid;
        }
        for(unsigned e=0;e<3;++e){
            auto& a=n.actions[e];if(a.op==Op::None||a.op==Op::Back||a.op==Op::Exit)continue;
            a.target=find(d,p.targets[e]);if(a.target==no_node)return Result::Invalid;
            const auto& t=d.nodes[a.target];
            switch(a.op){
              case Op::Navigate:if(t.spec.kind!=TW_WIDGET_SCREEN)return Result::Invalid;
                break;
              case Op::ReadBattery:case Op::ReadCpu:case Op::ReadUtc:
              case Op::SetText:if(t.spec.kind!=TW_WIDGET_LABEL)return Result::Invalid;
                break;
              case Op::CopyText:
                if((n.spec.kind!=TW_WIDGET_TEXT&&n.spec.kind!=TW_WIDGET_NUMBER)||t.spec.kind!=TW_WIDGET_LABEL)return Result::Invalid;
                break;
              case Op::ShowValue:
                if((n.spec.kind!=TW_WIDGET_TOGGLE&&n.spec.kind!=TW_WIDGET_SLIDER)||t.spec.kind!=TW_WIDGET_LABEL)return Result::Invalid;
                break;
              case Op::SetValue:
                if(t.spec.kind==TW_WIDGET_TOGGLE){if(a.value<0||a.value>1)return Result::Invalid;}
                else if(t.spec.kind!=TW_WIDGET_SLIDER||a.value<t.spec.min_value||a.value>t.spec.max_value)return Result::Invalid;
                break;
              default:return Result::Invalid;
            }
        }
    }
    d.start=find(d,start);if(d.start==no_node||d.nodes[d.start].spec.kind!=TW_WIDGET_SCREEN)return Result::Invalid;
    out=std::move(d);return Result::Ok;
}
}
