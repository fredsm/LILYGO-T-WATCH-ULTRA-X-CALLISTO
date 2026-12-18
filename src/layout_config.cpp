#include "layout_config.h"
#ifdef TWATCH_ADDON_SDK
#include "package.h"
#endif
#include "layout_default_embedded.h"
#include "storage_manager.h"
#include <new>
#include <memory>
#include <string.h>
#include <stdlib.h>

namespace {
// Order matches the existing compiled Tools menu; labels are stable config IDs.
const char* const tools[]={
#define ROOT_TOOL(key,label,kind,action) label,
#define CHILD_TOOL(key,ref,parent,label,action)
#include "shortcut_registry_entries.inc"
#undef ROOT_TOOL
#undef CHILD_TOOL
};
static_assert(sizeof(tools)/sizeof(tools[0])==LAYOUT_TOOL_COUNT,"Tool inventory mismatch");
const char* const controls[]={"wifi","bluetooth","gps","lora","nfc","brightness"};
const char* const actions[]={"settings","lock"};
const char* const targets[]={"none","time","meshtastic","tools","quick_controls","settings","gps","lora",
    "wifi_radio","bluetooth","nfc","calendar","stopwatch","timer","alarm","diagnostics","task_manager","shortcuts","recent_apps"};
static_assert(sizeof(targets)/sizeof(*targets)==LAYOUT_STACK_ADDON_BASE,"Home target inventory mismatch");
const char* const keys[]={"home.swipe_left","home.swipe_right","home.swipe_up","home.swipe_down",
    "home.back","home.power","tools.order","tools.hide","quick.controls","quick.actions",
    "available-screens","available-home-targets","shortcuts.tools", // legacy inventory accepted for imports
    "home.swipe_left.stack","home.swipe_right.stack","home.power.stack","shortcuts.grid"};
char* trim(char* s){
    while(*s==' '||*s=='\t'||*s=='\r')++s;
    char* end=s+strlen(s);
    while(end>s&&(end[-1]==' '||end[-1]=='\t'||end[-1]=='\r'))*--end=0;
    return s;
}
template<size_t N> int find(const char* s,const char* const(&names)[N]){
    for(unsigned i=0;i<N;++i)if(!strcmp(s,names[i]))return int(i);
    return -1;
}
// Tool lists tolerate unavailable names so a changed tool inventory cannot
// invalidate an otherwise valid layout. Other lists remain strict.
template<size_t N> bool list(char* s,const char* const(&names)[N],uint8_t* out,uint8_t& count,bool ignore_unknown=false){
    count=0;bool seen[N]={};
    if(!*s)return true;
    while(true){
        char* comma=strchr(s,',');if(comma)*comma=0;
        auto* token=trim(s);
        if(!*token)return false; // malformed list, not an unavailable tool
        const int id=find(ignore_unknown?canonical_tool_reference(token):token,names);
        if(id<0){
            if(!ignore_unknown)return false;
        }else{
            if(seen[id]||count>=N)return false;
            seen[id]=true;out[count++]=uint8_t(id);
        }
        if(!comma)return true;
        s=comma+1;
    }
}
#ifdef TWATCH_ADDON_SDK
int addon_ref(LayoutConfig& c,const char* ref){
    if(!twatch::addons::tool_reference(ref))return -1;
    for(unsigned i=0;i<c.addon_count;++i)if(!strcmp(c.addon_pool+c.addon_offsets[i],ref))return int(i);
    auto n=strlen(ref)+1;
    if(c.addon_count>=LAYOUT_ADDON_MAX||n>LAYOUT_ADDON_POOL-c.addon_used)return -1;
    auto i=c.addon_count++;c.addon_offsets[i]=c.addon_used;
    memcpy(c.addon_pool+c.addon_used,ref,n);c.addon_used+=n;return i;
}
bool placement_list(char* value,LayoutConfig& c,uint8_t* out,uint8_t& count){
    count=0;bool seen[LAYOUT_TOOL_COUNT+LAYOUT_ADDON_MAX]={};
    if(!*value)return true;
    while(true){
        auto* comma=strchr(value,',');if(comma)*comma=0;
        auto* token=trim(value);
        if(!*token)return false;
        int i=layout_tool_id(token);
        // Preserve well-formed dormant add-on references for future installs.
        // Unknown ordinary tool names are skipped, not special-cased.
        if(i<0&&twatch::addons::tool_reference(token)){
            int a=addon_ref(c,token);if(a<0)return false;i=LAYOUT_TOOL_COUNT+a;
        }
        if(i>=0){
            if(seen[i])return false;seen[i]=true;out[count++]=uint8_t(i);
        }
        if(!comma)return true;value=comma+1;
    }
}
#endif
// Only the exact previous shipped layout is migrated. User-defined orders
// (including interleaved add-ons) retain their chosen positions.
constexpr ToolId previous_factory[]={
    ToolId::Layout,ToolId::Memory,ToolId::Sd,ToolId::Time,ToolId::DateTime,
    ToolId::Bluetooth,ToolId::Wardriver,ToolId::Analyze,ToolId::Scanner,ToolId::Wifi,
    ToolId::WifiAudit,ToolId::Mouse,ToolId::Pager,ToolId::Meshtastic,ToolId::Lora,
    ToolId::TaskManager,ToolId::BleAudit,ToolId::BleSpoof,ToolId::SubGhz,ToolId::Api,
    ToolId::Nfc,ToolId::EspNow,ToolId::Gps,ToolId::Mic,ToolId::Assist,ToolId::Panel,ToolId::Vault
};
template<class Count> bool upgrade_factory_order(uint8_t* order,Count& count){
    // Recognize only shipped orders from before IDWallet/Recent Tools/Diagnostics.
    bool legacy=count==sizeof(previous_factory)/sizeof(*previous_factory),recent=legacy;
    bool previous=count==unsigned(ToolId::Recent);
    bool before_diagnostics=count==unsigned(ToolId::SystemDiagnostics);
    for(unsigned i=0;i<count;++i){
        if(legacy)legacy=order[i]==unsigned(previous_factory[i]);
        recent=recent&&order[i]==(i<unsigned(ToolId::IdWallet)?i:i+1);
        previous=previous&&order[i]==i;
        before_diagnostics=before_diagnostics&&order[i]==(i==0?unsigned(ToolId::Recent):i-1);
    }
    if(!legacy&&!recent&&!previous&&!before_diagnostics)return false;
    count=0;order[count++]=unsigned(ToolId::Recent);
    for(unsigned i=0;i<TOOL_ROOT_COUNT;++i){
        if(i==unsigned(ToolId::Recent)||i==unsigned(ToolId::SystemDiagnostics))continue;
        order[count++]=i;
        if(i==unsigned(ToolId::TaskManager))order[count++]=unsigned(ToolId::SystemDiagnostics);
    }
    return true;
}
// Child tool references are recognized only here, not in tools.order/hide
// or the fixed home navigation stacks.
bool shortcut_list(char* value,LayoutConfig& c){
    c.shortcut_count=0;bool seen[LAYOUT_SHORTCUT_COUNT]={};
    if(!*value)return true;
    while(true){
        auto* comma=strchr(value,',');if(comma)*comma=0;
        auto* token=trim(value);if(!*token)return false;
        int id=!strcmp(token,"Tools Manager")?int(LAYOUT_TOOLS_MANAGER_SHORTCUT):layout_tool_id(token);
        if(id<0){int child=tool_catalog_shortcut_index(token);if(child>=int(TOOL_ROOT_COUNT))id=LAYOUT_CHILD_BASE+child-TOOL_ROOT_COUNT;}
#ifdef TWATCH_ADDON_SDK
        if(id<0&&!strcmp(token,"Add-on Manager"))id=LAYOUT_MANAGER_SHORTCUT;
        if(id<0&&twatch::addons::tool_reference(token)){
            int a=addon_ref(c,token);if(a<0)return false;id=LAYOUT_TOOL_COUNT+a;
        }
#endif
        if(id>=0){if(seen[id])return false;seen[id]=true;c.shortcuts[c.shortcut_count++]=uint8_t(id);}
        if(!comma)return true;value=comma+1;
    }
}
}
// Registry order is only the append order for tools absent from configuration.
// The complete standard layout is parsed from the embedded canonical file.
// Arduino's legacy non-add-on environment still compiles as C++11.
#ifdef TWATCH_ADDON_SDK
#define LAYOUT_CONSTEXPR constexpr
#else
#define LAYOUT_CONSTEXPR
#endif
static LAYOUT_CONSTEXPR LayoutConfig inventory(){
    LayoutConfig c{};
    for(unsigned i=0;i<LAYOUT_TOOL_COUNT;++i)c.tools[i]=i;
    c.tool_count=LAYOUT_TOOL_COUNT;
#ifdef TWATCH_ADDON_SDK
    c.placement_count=LAYOUT_TOOL_COUNT;
    for(unsigned i=0;i<LAYOUT_TOOL_COUNT;++i)c.placements[i]=i;
#endif
    return c;
}
const char* layout_tool_name(unsigned id){return id<LAYOUT_TOOL_COUNT?tools[id]:nullptr;}
int layout_tool_id(const char* name){
    if(!name)return -1;
    return find(canonical_tool_reference(name),tools);
}
namespace {
constexpr unsigned stack_inputs[]={0,1,5};
// Older single-target profiles expand to the same favorite/radio sequences
// previously implied by their entry point.
void legacy_home_stack(LayoutConfig& c,unsigned index){
    const auto input=stack_inputs[index];
    auto& stack=c.stacks[index];stack={};stack.configured=true;
#ifdef TWATCH_ADDON_SDK
    if(c.addon_home[input]){stack.targets[stack.count++]=LAYOUT_STACK_ADDON_BASE+c.addon_home[input]-1;return;}
#endif
    const auto target=c.home[input];
    if(target==HomeTarget::None)return;
    if(index==0&&target==HomeTarget::Time)stack.targets[stack.count++]=unsigned(HomeTarget::Shortcuts);
    if(index==2){
        const HomeTarget radios[]={HomeTarget::WifiRadio,HomeTarget::Gps,HomeTarget::LoRa,HomeTarget::Bluetooth,HomeTarget::Nfc};
        for(unsigned i=0;i<sizeof(radios)/sizeof(*radios);++i)if(target==radios[i]){
            for(;i<sizeof(radios)/sizeof(*radios);++i)stack.targets[stack.count++]=unsigned(radios[i]);
            return;
        }
    }
    stack.targets[stack.count++]=unsigned(target);
}
bool home_stack_list(char* value,LayoutConfig& c,HomeStack& stack){
    (void)c;
    stack={};stack.configured=true;
    if(!*value)return true;
    while(true){
        auto* comma=strchr(value,',');if(comma)*comma=0;
        auto* token=trim(value);if(!*token)return false;
        int id=find(token,targets);
#ifdef TWATCH_ADDON_SDK
        if(id<0){int a=addon_ref(c,token);if(a<0)return false;id=LAYOUT_STACK_ADDON_BASE+a;}
#endif
        if(id<=0||id==int(HomeTarget::RecentApps)||stack.count>=LAYOUT_STACK_MAX)return false;
        // Legacy add-on launches are standalone; their SDK owns the exit lifecycle.
        if((unsigned(id)>=LAYOUT_STACK_ADDON_BASE&&(stack.count||comma))||
           (stack.count&&stack.targets[0]>=LAYOUT_STACK_ADDON_BASE))return false;
        for(unsigned i=0;i<stack.count;++i)if(stack.targets[i]==id)return false;
        stack.targets[stack.count++]=uint8_t(id);
        if(!comma)return true;
        value=comma+1;
    }
}
const char* stack_target_name(const LayoutConfig& c,unsigned id){
    (void)c;
    if(id<LAYOUT_STACK_ADDON_BASE)return targets[id];
#ifdef TWATCH_ADDON_SDK
    if(id-LAYOUT_STACK_ADDON_BASE<c.addon_count)return c.addon_pool+c.addon_offsets[id-LAYOUT_STACK_ADDON_BASE];
#endif
    return nullptr;
}
}
bool layout_settings_reachable_without_back(const LayoutConfig& c){
    bool quick_settings=false;
    for(unsigned i=0;i<c.action_count;++i)if(c.actions[i]==0)quick_settings=true;
    auto reachable=[&](HomeTarget t){return t==HomeTarget::Settings||(t==HomeTarget::QuickControls&&quick_settings);};
    for(unsigned i=0;i<static_cast<unsigned>(HomeInput::Count);++i){
        if(i==static_cast<unsigned>(HomeInput::Back))continue;
        int index=layout_stack_index(static_cast<HomeInput>(i));
        if(index>=0&&c.stacks[index].configured){
            for(unsigned j=0;j<c.stacks[index].count;++j)if(c.stacks[index].targets[j]<LAYOUT_STACK_ADDON_BASE&&reachable(static_cast<HomeTarget>(c.stacks[index].targets[j])))return true;
        }else {
#ifdef TWATCH_ADDON_SDK
            if(c.addon_home[i])continue;
#endif
            if(reachable(c.home[i]))return true;
        }
    }
    return false;
}
static bool parse(char* text,size_t length,const LayoutConfig& base,LayoutConfig& output,bool complete){
    if(!text||length>LAYOUT_MAX_BYTES||memchr(text,0,length))return false;
    // Caller supplies capacity length+1.
    text[length]=0;
    if(length>=3&&uint8_t(text[0])==0xef&&uint8_t(text[1])==0xbb&&uint8_t(text[2])==0xbf)text+=3;
    // Keep the large add-on reference pool off the caller's stack.
    auto* mem=storage_allocate(sizeof(LayoutConfig));if(!mem)return false;
    std::unique_ptr<LayoutConfig,decltype(&free)> scratch(new(mem) LayoutConfig(base),&free);
    LayoutConfig& c=*scratch;uint32_t seen=0;
    for(char* line=text;line;){
        char* next=strchr(line,'\n');if(next)*next++=0;
        char* hash=strchr(line,'#');if(hash)*hash=0;
        line=trim(line);
        if(*line){
            char* eq=strchr(line,'=');if(!eq)return false;*eq++=0;
            int key=find(trim(line),keys);char* value=trim(eq);
            if(key<0||(seen&(1u<<key)))return false;
            seen|=1u<<key;
            if(key<6){
                int id=find(value,targets);
#ifdef TWATCH_ADDON_SDK
                if(id<0){int a=addon_ref(c,value);if(a<0)return false;c.addon_home[key]=uint8_t(a+1);line=next;continue;}
                c.addon_home[key]=0;
#endif
                if(id<0||(id==int(HomeTarget::RecentApps)&&key!=int(HomeInput::Back)))return false;
                c.home[key]=static_cast<HomeTarget>(id);
            }else if(key==6){
#ifdef TWATCH_ADDON_SDK
                uint8_t order[LAYOUT_TOOL_COUNT+LAYOUT_ADDON_MAX],count;
                if(!placement_list(value,c,order,count))return false;
                upgrade_factory_order(order,count);
                bool used[LAYOUT_TOOL_COUNT]={};unsigned built=0;
                c.placement_count=0;
                for(unsigned i=0;i<count;++i){
                    auto id=order[i];c.placements[c.placement_count++]=id;
                    if(id<LAYOUT_TOOL_COUNT){c.tools[built++]=id;used[id]=true;}
                }
                for(unsigned i=0;i<base.tool_count;++i)if(!used[base.tools[i]]){
                    auto id=base.tools[i];c.tools[built++]=id;c.placements[c.placement_count++]=id;
                }
#else
                uint8_t order[LAYOUT_TOOL_COUNT],count;
                if(!list(value,tools,order,count,true))return false;
                upgrade_factory_order(order,count);
                bool used[LAYOUT_TOOL_COUNT]={};
                for(unsigned i=0;i<count;++i){c.tools[i]=order[i];used[order[i]]=true;}
                for(unsigned i=0;i<base.tool_count;++i)if(!used[base.tools[i]])c.tools[count++]=base.tools[i];
#endif
            }else if(key==7){
#ifdef TWATCH_ADDON_SDK
                uint8_t ids[LAYOUT_TOOL_COUNT+LAYOUT_ADDON_MAX],count;
                if(!placement_list(value,c,ids,count))return false;
                memset(c.hidden,0,sizeof(c.hidden));memset(c.addon_hidden,0,sizeof(c.addon_hidden));
                for(unsigned i=0;i<count;++i)if(ids[i]<LAYOUT_TOOL_COUNT)c.hidden[ids[i]]=true;
                    else c.addon_hidden[ids[i]-LAYOUT_TOOL_COUNT]=true;
#else
                uint8_t ids[LAYOUT_TOOL_COUNT],count;
                if(!list(value,tools,ids,count,true))return false;
                memset(c.hidden,0,sizeof(c.hidden));
                for(unsigned i=0;i<count;++i)c.hidden[ids[i]]=true;
#endif
            }else if(key==8){
                if(!list(value,controls,c.controls,c.control_count))return false;
            }else if(key==9){
                if(!list(value,actions,c.actions,c.action_count))return false;
            }else if(key==12){
                if(!shortcut_list(value,c))return false;
            }else if(key>=13&&key<=15){
                if(!home_stack_list(value,c,c.stacks[key-13]))return false;
            }else if(key==16){
                unsigned grid=0;
                while(grid<SHORTCUT_GRID_COUNT&&strcmp(value,layout_shortcut_grid_name(static_cast<ShortcutGrid>(grid))))++grid;
                if(grid==SHORTCUT_GRID_COUNT)return false;
                c.shortcut_grid=static_cast<ShortcutGrid>(grid);
            }
            // The two inventory keys are informational only. They cannot
            // register screens or alter the compiled shortcut allowlist.
        }
        line=next;
    }
    constexpr unsigned required=(0x3ffu&~((1u<<0)|(1u<<1)|(1u<<5)))|(7u<<13);
    if(complete&&(seen&required)!=required)return false;
    for(unsigned index=0;index<3;++index){
        const auto input=stack_inputs[index];
        // Explicit stacks win regardless of file order. A legacy single
        // target overrides an inherited stack only when no stack was supplied.
        if(!(seen&(1u<<(13+index)))&&(seen&(1u<<input)))legacy_home_stack(c,index);
        auto& stack=c.stacks[index];
        if(!stack.configured)continue;
        const unsigned first=stack.count?stack.targets[0]:0;
        c.home[input]=first<LAYOUT_STACK_ADDON_BASE?static_cast<HomeTarget>(first):HomeTarget::None;
#ifdef TWATCH_ADDON_SDK
        c.addon_home[input]=first>=LAYOUT_STACK_ADDON_BASE?uint8_t(first-LAYOUT_STACK_ADDON_BASE+1):0;
#endif
    }
    // Preserve older profiles whose only Settings path was physical Back.
    // New recent-apps profiles must provide a separate Settings route.
    const auto back=c.home[static_cast<unsigned>(HomeInput::Back)];
    bool back_settings=back==HomeTarget::Settings;
    if(back==HomeTarget::QuickControls)for(unsigned i=0;i<c.action_count;++i)if(c.actions[i]==0)back_settings=true;
#ifdef TWATCH_ADDON_SDK
    if(c.addon_home[static_cast<unsigned>(HomeInput::Back)])back_settings=false;
#endif
    if(!layout_settings_reachable_without_back(c)&&!back_settings)return false;
    output=c;return true;
}


// The canonical layout is parsed lazily after PSRAM is available. Keep the
// emergency layout in flash, so an allocation failure never hides Settings
// or requires another full LayoutConfig in internal DRAM.
namespace {
LAYOUT_CONSTEXPR LayoutConfig emergency(){
    auto c=inventory();
    c.home[static_cast<unsigned>(HomeInput::Back)]=HomeTarget::Settings;
    c.home[static_cast<unsigned>(HomeInput::SwipeUp)]=HomeTarget::Tools;
    return c;
}
#ifdef TWATCH_ADDON_SDK
constexpr LayoutConfig emergency_config=emergency();
#else
const LayoutConfig emergency_config=emergency();
#endif
#undef LAYOUT_CONSTEXPR
struct EmbeddedLayout {
    LayoutConfig config=emergency_config;
    bool valid=false;
    EmbeddedLayout(){
        auto* text=static_cast<char*>(storage_allocate(sizeof(layout_embedded_text)));
        if(text){
            memcpy(text,layout_embedded_text,sizeof(layout_embedded_text));
            valid=parse(text,sizeof(layout_embedded_text)-1,config,config,true);
            free(text);
        }
    }
};
const EmbeddedLayout* embedded(){
    // Immutable after construction; C++ local-static initialization publishes
    // it once. No allocation or PSRAM access in global constructors.
    static const auto* result=[]()->EmbeddedLayout*{
        auto* mem=storage_allocate(sizeof(EmbeddedLayout));
        return mem?new(mem) EmbeddedLayout:nullptr;
    }();
    return result;
}
}
bool layout_upgrade_text(const char* text,size_t length,std::string& output,bool* factory_changed,bool migrate_power){
    if(factory_changed)*factory_changed=false;
    if(!text||length>LAYOUT_MAX_BYTES)return false;
    output.assign(text,length);
    bool changed=false;
    // Operate only on known list tokens and, during the one-time boot migration,
    // the old default Power target. Never change comments or add-on IDs.
    for(size_t pos=0;pos<output.size();){
        size_t end=output.find('\n',pos);if(end==std::string::npos)end=output.size();
        size_t comment=output.find('#',pos);if(comment==std::string::npos||comment>end)comment=end;
        size_t eq=output.find('=',pos);
        if(eq<comment){
            size_t key_start=pos==0&&output.compare(0,3,"\xef\xbb\xbf")==0?3:pos;
            auto key=output.substr(key_start,eq-key_start);
            auto first=key.find_first_not_of(" \t\r");auto last=key.find_last_not_of(" \t\r");
            if(first!=std::string::npos)key=key.substr(first,last-first+1);
            if(migrate_power&&key=="home.power"){
                size_t a=eq+1;while(a<comment&&(output[a]==' '||output[a]=='\t'))++a;
                size_t b=comment;while(b>a&&(output[b-1]==' '||output[b-1]=='\t'||output[b-1]=='\r'))--b;
                if(b-a==3&&output.compare(a,3,"gps")==0){
                    output.replace(a,3,"wifi_radio");end+=7;changed=true;
                    if(factory_changed)*factory_changed=true;
                }
            }else if(key=="tools.order"||key=="tools.hide"||key=="shortcuts.tools"){
                uint8_t ids[LAYOUT_TOOL_COUNT]{};unsigned n=0;bool previous=key=="tools.order";
                for(size_t start=eq+1;start<comment;){
                    size_t stop=output.find(',',start);if(stop==std::string::npos||stop>comment)stop=comment;
                    size_t a=output.find_first_not_of(" \t\r",start);
                    size_t b=stop;while(b>start&&(output[b-1]==' '||output[b-1]=='\t'||output[b-1]=='\r'))--b;
                    if(a<b){
                        std::string token=output.substr(a,b-a);
                        const auto* canonical=canonical_tool_reference(token.c_str());
                        const int id=layout_tool_id(canonical);
                        if(id>=0&&n<LAYOUT_TOOL_COUNT)ids[n++]=uint8_t(id);
                        else if(token!="Tools Manager"&&token!="Add-on Manager"&&token!="Pet"&&token!="Encryption")previous=false;
                        if(canonical!=token.c_str()){
                            const auto before=b-a;const auto after=strlen(canonical);
                            output.replace(a,before,canonical);end=end-before+after;comment=comment-before+after;stop=stop-before+after;changed=true;
                        }
                    }
                    start=stop+1;
                }
                if(previous&&upgrade_factory_order(ids,n)){
                    std::string order="Recent Tools, Tools Manager, Layout Manager, Add-on Manager";
                    for(unsigned i=2;i<n;++i){order+=", ";order+=layout_tool_name(ids[i]);}
                    size_t a=eq+1;while(a<comment&&(output[a]==' '||output[a]=='\t'))++a;
                    size_t b=comment;while(b>a&&(output[b-1]==' '||output[b-1]=='\t'||output[b-1]=='\r'))--b;
                    const auto before=b-a;const auto after=order.size();
                    output.replace(a,before,order);end=end-before+after;changed=true;
                    if(factory_changed)*factory_changed=true;
                }
            }
        }
        pos=end+1;
    }
    // Renames can expand a maximum-sized imported layout. Keep the original
    // in that rare case; its legacy aliases are still accepted by the parser.
    if(output.size()>LAYOUT_MAX_BYTES){output.assign(text,length);if(factory_changed)*factory_changed=false;return false;}
    return changed;
}
bool layout_canonical_text(const char* text,size_t length,const LayoutConfig& parsed,std::string& output){
    if(!text||length>LAYOUT_MAX_BYTES)return false;
    // Scan exact keys only, preserving BOM, unrelated comments and line endings.
    const size_t start=length>=3&&memcmp(text,"\xef\xbb\xbf",3)==0?3:0;
    auto field=[&](size_t first,size_t end)->int{
        while(first<end&&(text[first]==' '||text[first]=='\t'||text[first]=='\r'))++first;
        size_t eq=first;while(eq<end&&text[eq]!='='&&text[eq]!='#')++eq;
        if(eq==end||text[eq]!='=')return -1;
        size_t last=eq;while(last>first&&(text[last-1]==' '||text[last-1]=='\t'||text[last-1]=='\r'))--last;
        for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);++i)if(strlen(keys[i])==last-first&&memcmp(text+first,keys[i],last-first)==0)return int(i);
        return -1;
    };
    unsigned explicit_stacks=0;
    for(size_t pos=start;pos<length;){
        size_t end=pos;while(end<length&&text[end]!='\n')++end;
        int key=field(pos,end);if(key>=13&&key<=15)explicit_stacks|=1u<<(key-13);
        pos=end<length?end+1:end;
    }
    output.assign(text,start);output.reserve(length);
    for(size_t pos=start;pos<length;){
        size_t end=pos;while(end<length&&text[end]!='\n')++end;
        const size_t next=end<length?end+1:end;
        int key=field(pos,end);
        int index=key==0?0:key==1?1:key==5?2:-1;
        size_t first=pos,last=end;
        while(first<last&&(text[first]==' '||text[first]=='\t'||text[first]=='\r'))++first;
        while(last>first&&(text[last-1]==' '||text[last-1]=='\t'||text[last-1]=='\r'))--last;
        auto note=[&](const char* value){return strlen(value)==last-first&&memcmp(text+first,value,last-first)==0;};
        const bool retired=key==10||key==11||note("# Valid direct Home shortcut targets (none disables the shortcut).")||
            note("# Reference inventory only; these lists do not register or enable screens.")||
            note("# Reference inventory only; this list does not register or enable screens.")||
            note("# Includes internal screens reached through their existing menus and workflows.")||
            note("# Optional ordered stacks override the corresponding single target (empty disables).")||
            note("# Select up to 16 distinct direct Home targets; omit these keys for legacy behavior.")||
            note("# Legacy left swipe to Time includes favorites automatically. In custom stacks,")||
            note("# include shortcuts explicitly (all visible pages, 16 tiles/page; skipped if empty).")||
            note("# Use home.swipe_left = shortcuts for favorites only.");
        if(!retired){
            if(index<0)output.append(text+pos,next-pos);
            else if(!(explicit_stacks&(1u<<index))){
                output+=keys[13+index];output+=" = ";
                const auto& stack=parsed.stacks[index];
                for(unsigned j=0;j<stack.count;++j){
                    const char* name=stack_target_name(parsed,stack.targets[j]);if(!name)return false;
                    if(j)output+=", ";
                    output+=name;
                }
                size_t comment=first;while(comment<last&&text[comment]!='#')++comment;
                if(comment<last){output+=' ';output.append(text+comment,last-comment);}
                output.append(text+last,next-last); // original trailing whitespace and newline
            }
        }
        pos=next;
    }
    return output.size()<=LAYOUT_MAX_BYTES;
}
bool layout_embedded_valid(){auto* e=embedded();return e&&e->valid;}
const char* layout_embedded_data(size_t& size){size=sizeof(layout_embedded_text)-1;return layout_embedded_text;}
const LayoutConfig& layout_default_config(){auto* e=embedded();return e?e->config:emergency_config;}
LayoutConfig layout_defaults(){return layout_default_config();}
bool layout_parse_overlay(char* text,size_t length,const LayoutConfig& base,LayoutConfig& output){
    return parse(text,length,base,output,false);
}
bool layout_parse(char* text,size_t length,LayoutConfig& output){
    return layout_parse_overlay(text,length,layout_default_config(),output);
}
