#include "../../src/sd_manager.h"
#include "../../src/diagnostic_log.h"
#include "../../src/sd_manager_screen.h"
#include "../../src/usb_sd_screen.h"
#include "../../src/usb_sd.h"
#include "../../src/storage_manager.h"
#include "../../src/sd_folders.h"
#include "../../src/tools_screen.h"
#include "../../src/sim/clock.hpp"
#include "../../src/sim/screens.hpp"
#include "../../src/tool_policy.h"
#include "../../src/power_manager.h"
#include "SD.h"
#include "FFat.h"
#include <lvgl.h>
#include <array>
#include <cstdio>
#include <cstring>

#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
namespace {
bool run(SdAction a,const char* path="/",const char* name="",unsigned page=0){
    return sd_manager_start(a,path,name,page)&&sd_manager_poll()&&sd_manager_view().success;
}
bool entry(const char* name,bool dir){
    for(auto& e:sd_manager_view().entries)if(e.name==name&&e.directory==dir)return true;
    return false;
}
lv_obj_t* find(lv_obj_t* o,const char* text){
    if(lv_obj_check_type(o,&lv_label_class)&&!strcmp(lv_label_get_text(o),text))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* v=find(lv_obj_get_child(o,i),text))return v;
    return nullptr;
}
lv_obj_t* find_type(lv_obj_t* o,const lv_obj_class_t* type){
    if(lv_obj_check_type(o,type))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* v=find_type(lv_obj_get_child(o,i),type))return v;
    return nullptr;
}
void pump(){for(int i=0;i<10;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
bool click(const char* text){auto* o=find(lv_screen_active(),text);if(!o)return false;lv_obj_send_event(lv_obj_get_parent(o),LV_EVENT_CLICKED,nullptr);pump();return true;}
bool entry_menu(const char* text){
    auto* o=find(lv_screen_active(),text);if(!o)return false;
    auto* row=lv_obj_get_parent(lv_obj_get_parent(o));
    if(lv_obj_get_child_count(row)!=2)return false;
    lv_obj_send_event(lv_obj_get_child(row,1),LV_EVENT_CLICKED,nullptr);pump();return true;
}
}
int main(){
    lv_init();auto* d=lv_display_create(410,502);static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    auto* home=sim::create_clock();sim::initialize_screens(home);power_init();pump();
    CHECK(run(SdAction::List)&&entry("Layouts",true));
    const unsigned sd=unsigned(ToolId::Sd);
    CHECK(diaglog::configure(sd,diaglog::Level::Debug));
    {StorageAccess lease;CHECK(bool(lease));CHECK(!sd_manager_start(SdAction::Initialize));}
    diaglog::Record recent[64];
    CHECK(diaglog::read(recent,1,0,sd)==1&&recent[0].event==diaglog::Event::InitBusy);
    // A file occupying a required folder must survive and independent repairs must continue.
    sim_sd_dirs.erase("/maps/cache");
    sim_sd_dirs.erase("/maps/routes");
    auto conflict=SD.open("/maps/cache",FILE_WRITE);CHECK(conflict);conflict.print("preserve");conflict.close();
    CHECK(!run(SdAction::Initialize));
    CHECK(sd_manager_view().message.find("File blocks folder: /maps/cache")!=std::string::npos);
    CHECK(*sim_sd_files.at("/maps/cache")=="preserve"&&sim_sd_dirs.count("/maps/routes"));
    bool loggedConflict=false;
    unsigned nr=diaglog::read(recent,64,0,sd,diaglog::Level::Error);
    for(unsigned i=0;i<nr;++i)if(recent[i].event==diaglog::Event::FolderConflict){
        char text[80];
        loggedConflict=!strcmp(diaglog::describe(recent[i],text,sizeof(text)),"File blocks folder: /maps/cache");
    }
    CHECK(loggedConflict);
    const auto failures=storage_stats().failed;
    storage_media_removed();
    storage_media_inserted();
    CHECK(storage_stats().failed==failures+1&&storage_stats().accepting);
    CHECK(*sim_sd_files.at("/maps/cache")=="preserve"&&SD.remove("/maps/cache"));
    CHECK(run(SdAction::Initialize)&&sim_sd_dirs.count("/maps/cache"));
    CHECK(run(SdAction::Initialize));
    unsigned map_folders=0;
    for(auto path:sd_folders::paths)if(sd_folders::is_maps(path))++map_folders;
    const auto all_maps_existing=std::string("Maps: 0 created, ")+std::to_string(map_folders)+" existing, 0 failed.";
    CHECK(sd_manager_view().message.find(all_maps_existing)!=std::string::npos);
    CHECK(sim_sd_dirs.count("/maps/mapsdata/Tracks"));
    CHECK(run(SdAction::CreateFolder,"/","Test"));
    CHECK(!run(SdAction::CreateFolder,"/","Test"));
    CHECK(sd_manager_view().message=="mkdir FR_EXIST (8)");
    CHECK(!run(SdAction::CreateFolder,"/missing-parent","private-directory"));
    CHECK(sd_manager_view().message=="mkdir FR_NO_PATH (5)");
    CHECK(diaglog::read(recent,4,0,sd,diaglog::Level::Error)>=2);
    CHECK(recent[1].event==diaglog::Event::MkNoPath&&recent[1].detail_id==0);
    CHECK(run(SdAction::CreateFolder,"/maps","local-write-test"));
    CHECK(run(SdAction::CreateFile,"/maps/local-write-test","data.bin"));
    const char* localFile="/maps/local-write-test/data.bin";
    {
        StorageAccess lease;CHECK(bool(lease));
        auto writer=SD.open(localFile,FILE_APPEND);CHECK(writer);
        std::array<uint8_t,513> pattern{},result{};
        for(unsigned i=0;i<pattern.size();++i)pattern[i]=uint8_t(i^0xa5);
        CHECK(writer.write(pattern.data(),pattern.size())==pattern.size());
        writer.flush();writer.close();
        auto reader=SD.open(localFile,FILE_READ);CHECK(reader&&reader.size()==pattern.size());
        CHECK(reader.read(result.data(),result.size())==result.size()&&result==pattern);
        reader.close();
    }
    CHECK(run(SdAction::Delete,localFile)&&run(SdAction::Delete,"/maps/local-write-test"));
    CHECK(run(SdAction::CreateFile,"/Test","zero.txt"));
    CHECK(SD.exists("/Test/zero.txt"));
    auto f=SD.open("/Test/zero.txt",FILE_WRITE);f.print("keep");f.close();
    CHECK(!run(SdAction::CreateFile,"/Test","zero.txt"));
    CHECK(SD.open("/Test/zero.txt").size()==4);
    CHECK(!sd_manager_start(SdAction::CreateFile,"/Test","../bad"));
    CHECK(!sd_manager_start(SdAction::Delete,"/"));
    CHECK(run(SdAction::Rename,"/Test/zero.txt","renamed.txt"));
    CHECK(run(SdAction::List,"/Test")&&entry("renamed.txt",false));
    CHECK(!run(SdAction::Delete,"/Test")); // not recursive
    CHECK(run(SdAction::Rename,"/Test","Moved")&&SD.exists("/Moved/renamed.txt"));
    CHECK(run(SdAction::Delete,"/Moved/renamed.txt")&&run(SdAction::Delete,"/Moved"));
    CHECK(!SD.exists("/Moved"));
    CHECK(run(SdAction::Check)&&!SD.exists("/.twatch-sd-check.tmp"));
    auto test_file=SD.open("/.twatch-sd-check.tmp",FILE_WRITE);test_file.print("preserve");test_file.close();
    CHECK(!run(SdAction::Check)&&SD.exists("/.twatch-sd-check.tmp"));
    CHECK(*sim_sd_files["/.twatch-sd-check.tmp"]=="preserve");
    CHECK(SD.remove("/.twatch-sd-check.tmp"));
    CHECK(!storage_recovery_blocked());
    CHECK(run(SdAction::Benchmark)&&!SD.exists("/.twatch-sd-bench.tmp"));
    CHECK(sd_manager_view().message.find("Benchmark verified")!=std::string::npos);
    auto bench_file=SD.open("/.twatch-sd-bench.tmp",FILE_WRITE);bench_file.print("preserve");bench_file.close();
    CHECK(!run(SdAction::Benchmark));
    CHECK(*sim_sd_files["/.twatch-sd-bench.tmp"]=="preserve");
    CHECK(SD.remove("/.twatch-sd-bench.tmp"));
    CHECK(!storage_recovery_blocked());
    {StorageAccess lease;CHECK(bool(lease));CHECK(!sd_manager_start(SdAction::Benchmark));}
    // Pagination and non-overwrite.
    CHECK(run(SdAction::CreateFolder,"/","Many"));
    for(unsigned i=0;i<SD_MANAGER_PAGE_SIZE+1;++i){char name[20];snprintf(name,sizeof(name),"item%03u",i);CHECK(run(SdAction::CreateFile,"/Many",name));}
    CHECK(run(SdAction::List,"/Many")&&sd_manager_view().more&&sd_manager_view().entries.size()==SD_MANAGER_PAGE_SIZE);
    CHECK(run(SdAction::List,"/Many","",1)&&!sd_manager_view().more&&sd_manager_view().entries.size()==1);

    // Global modification order across files and folders, not just sorting
    // the current FAT page. A newest entry with a late name must be first.
    CHECK(run(SdAction::CreateFolder,"/","Sorted"));
    for(unsigned i=0;i<85;++i){
        char name[20];snprintf(name,sizeof(name),"file%03u",i);
        CHECK(run(SdAction::CreateFile,"/Sorted",name));
        sim_sd_modified[std::string("/Sorted/")+name]=100+i;
    }
    CHECK(run(SdAction::CreateFolder,"/Sorted","zzz-folder"));
    sim_sd_modified["/Sorted/zzz-folder"]=1000;
    // Two equal timestamps straddle the ordinary name order; undated is last.
    sim_sd_modified["/Sorted/file083"]=184;
    sim_sd_modified["/Sorted/file000"]=0;
    CHECK(run(SdAction::List,"/Sorted")&&sd_manager_view().more);
    CHECK(sd_manager_view().entries[0].name=="zzz-folder"&&sd_manager_view().entries[0].directory);
    CHECK(sd_manager_view().entries[1].name=="file083"&&sd_manager_view().entries[2].name=="file084");
    std::vector<std::string> sorted;
    uint32_t prior=UINT32_MAX;
    for(unsigned p=0;p<3;++p){
        if(p)CHECK(run(SdAction::List,"/Sorted","",p));
        for(const auto& e:sd_manager_view().entries){CHECK(e.modified<=prior);prior=e.modified;sorted.push_back(e.name);}
        CHECK(sd_manager_view().more==(p<2));
    }
    CHECK(sorted.size()==86&&sorted.back()=="file000");
    auto unique=sorted;std::sort(unique.begin(),unique.end());CHECK(std::unique(unique.begin(),unique.end())==unique.end());
    CHECK(run(SdAction::List,"/Sorted","",1)&&sd_manager_view().entries.front().name==sorted[40]);
    CHECK(run(SdAction::List,"/Sorted")&&sd_manager_view().entries.front().name==sorted[0]);
    CHECK(run(SdAction::List,"/Sorted","",2)&&sd_manager_view().entries.front().name==sorted[80]);
    CHECK(run(SdAction::List,"/Sorted","",3)&&sd_manager_view().entries.empty()&&!sd_manager_view().more);
    // A refreshed directory reflects new modification metadata immediately.
    sim_sd_modified["/Sorted/file000"]=1001;
    CHECK(run(SdAction::List,"/Sorted")&&sd_manager_view().entries.front().name=="file000");

    // Browsing and non-overwriting creation share local access with unrelated
    // open files and pending writes; destructive maintenance still excludes them.
    CHECK(storage_local_acquire());
    CHECK(run(SdAction::List,"/Many"));
    CHECK(run(SdAction::CreateFile,"/Many","with-open-handle.txt"));
    CHECK(!sd_manager_start(SdAction::Format));storage_local_release();
    CHECK(storage_try_usb_claim());CHECK(!sd_manager_start(SdAction::List));
    CHECK(!sd_manager_start(SdAction::Format));storage_usb_release();storage_media_inserted();
    storage_sim_defer(true);
    CHECK(storage_submit_write("/queued","x",1,StorageMode::Replace));
    CHECK(sd_manager_start(SdAction::List));CHECK(sd_manager_busy()&&!storage_idle());
    CHECK(!storage_try_usb_claim()&&storage_local_acquire());storage_local_release();
    CHECK(storage_sim_pump()&&!sd_manager_poll()); // earlier normal job first
    CHECK(storage_sim_pump()&&sd_manager_poll()&&sd_manager_view().success);
    CHECK(sd_manager_start(SdAction::Check));
    CHECK(!storage_try_usb_claim()&&!storage_local_acquire());
    CHECK(!storage_submit_write("/blocked","x",1,StorageMode::Replace));
    CHECK(storage_sim_pump()&&sd_manager_poll()&&sd_manager_view().success);
    auto generation=storage_stats().media_generation;
    storage_media_removed();storage_media_inserted();
    CHECK(!sd_manager_start(SdAction::Format,"/","",0,generation));
    CHECK(sd_manager_start(SdAction::Format));
    storage_media_removed();storage_media_inserted();
    CHECK(storage_sim_pump()&&sd_manager_poll()&&!sd_manager_view().success&&SD.exists("/Many"));
    CHECK(sd_manager_start(SdAction::List));
    storage_media_removed();storage_media_inserted();
    CHECK(storage_sim_pump()&&sd_manager_poll()&&!sd_manager_view().success);
    storage_sim_defer(false);

    // Formatting is explicitly confirmed on screen, only virtual SD changes.
    CHECK(FFat.begin());auto ff=FFat.open("/internal-sentinel",FILE_WRITE);ff.print("safe");ff.close();
    tools_screen_show();pump();CHECK(!find(lv_screen_active(),"USB SD"));
    CHECK(click("SD Manager"));CHECK(sd_manager_screen_is_active());
    CHECK(find(lv_screen_active(),"File Browser")&&find(lv_screen_active(),"USB SD")&&find(lv_screen_active(),"Card maintenance"));
    CHECK(!find(lv_screen_active(),"Folder: /"));
    // Reproduce a computer-created Maps tree using the watch maintenance buttons.
    const char* missing[]={"/maps/index","/maps/index/routing","/maps/index/search","/maps/cache",
        "/maps/savedplaces","/maps/savedplaces/import","/maps/savedplaces/export","/maps/routes","/maps/inbox","/maps/mapsdata/Tracks"};
    for(auto path:missing)sim_sd_dirs.erase(path);
    auto fixture=SD.open("/maps/mapsdata/keep.bin",FILE_WRITE);CHECK(fixture);fixture.print("keep");fixture.close();
    CHECK(click("Card maintenance")&&click("Initialize T-Watch folders"));
    pump();
    constexpr unsigned missing_count=sizeof(missing)/sizeof(missing[0]);
    char repair_summary[160];
    std::snprintf(repair_summary,sizeof(repair_summary),
        "Folders: %u created, %u existing, 0 failed.\nMaps: %u created, %u existing, 0 failed.",
        missing_count,sd_folders::count-missing_count,missing_count,map_folders-missing_count);
    CHECK(find(lv_screen_active(),repair_summary)&&find(lv_screen_active(),"CARD MAINTENANCE"));
    CHECK(click("Storage health")&&find(lv_screen_active(),"STORAGE HEALTH"));
    CHECK(click("Run read/write test")&&find(lv_screen_active(),"STORAGE HEALTH"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"CARD MAINTENANCE"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"SD MANAGER"));
    for(auto path:missing)CHECK(sim_sd_dirs.count(path));
    CHECK(*sim_sd_files.at("/maps/mapsdata/keep.bin")=="keep");
    bool origin=false,created=false,verified=false;
    nr=diaglog::read(recent,64,0,sd);
    for(unsigned i=0;i<nr;++i){
        const auto& row=recent[i];
        if(row.event==diaglog::Event::InitWatch){origin=true;break;}
        if(row.event==diaglog::Event::FolderCreated)created=true;
        if(row.event==diaglog::Event::FolderExists)verified=true;
    }
    CHECK(origin&&created&&verified);
    // Real screen callbacks: navigate to nested folders (the previous
    // selected-path self-alias bug was not covered by backend-only tests).
    CHECK(run(SdAction::CreateFolder,"/Many","Nested"));
    CHECK(click("File Browser")&&find(lv_screen_active(),"Folder: /"));
    CHECK(!find(lv_screen_active(),"Page 1"));
    CHECK(entry_menu("Many")&&find(lv_screen_active(),"FOLDER ACTIONS"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"Folder: /"));
    CHECK(click("Many")&&find(lv_screen_active(),"Folder: /Many")&&find(lv_screen_active(),"Page 1"));
    auto* page_label=find(lv_screen_active(),"Page 1");
    CHECK(lv_obj_has_flag(lv_obj_get_parent(lv_obj_get_parent(page_label)),LV_OBJ_FLAG_SCROLLABLE));
    CHECK(!find(lv_screen_active(),"USB SD")&&!find(lv_screen_active(),"Card maintenance")&&find(lv_screen_active(),LV_SYMBOL_REFRESH));
    CHECK(click(LV_SYMBOL_RIGHT)&&find(lv_screen_active(),"Page 2"));
    CHECK(click(LV_SYMBOL_REFRESH)&&find(lv_screen_active(),"Page 1"));
    CHECK(click(LV_SYMBOL_RIGHT)&&find(lv_screen_active(),"Page 2"));
    CHECK(click(LV_SYMBOL_LEFT)&&find(lv_screen_active(),"Page 1"));
    CHECK(click("Nested")&&find(lv_screen_active(),"Folder: /Many/Nested"));
    CHECK(!find(lv_screen_active(),"Page 1"));
    CHECK(!find(lv_screen_active(),"USB SD")&&!find(lv_screen_active(),"Card maintenance")&&find(lv_screen_active(),LV_SYMBOL_REFRESH));
    CHECK(click(LV_SYMBOL_PLUS " New")&&click("Create empty file"));
    auto* field=find_type(lv_screen_active(),&lv_textarea_class);
    auto* kb=find_type(lv_screen_active(),&lv_keyboard_class);
    CHECK(field&&kb);lv_textarea_set_text(field,"nested.txt");
    lv_obj_send_event(kb,LV_EVENT_READY,nullptr);pump();
    CHECK(SD.exists("/Many/Nested/nested.txt")&&find(lv_screen_active(),"nested.txt (0 B)"));
    CHECK(click("nested.txt (0 B)")&&find(lv_screen_active(),"Encrypt / decrypt copy"));
    CHECK(click("Delete")&&find(lv_screen_active(),"Confirm delete"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"FILE ACTIONS")&&SD.exists("/Many/Nested/nested.txt"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"Folder: /Many/Nested"));
    CHECK(click(LV_SYMBOL_UP " Parent folder")&&click(LV_SYMBOL_UP " Parent folder")&&find(lv_screen_active(),"Folder: /"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"Card maintenance"));
    CHECK(click("USB SD")&&usb_sd_screen_is_active());
    CHECK(click("MOUNT")&&usb_sd_is_running());
    CHECK(click("USB Diagnostics")&&find(lv_screen_active(),"USB DIAGNOSTICS")&&usb_sd_is_running());
    CHECK(usb_sd_screen_back()&&find(lv_screen_active(),"USB SD")&&usb_sd_is_running());
    sim::back_button_click();pump();
    CHECK(sd_manager_screen_is_active()&&find(lv_screen_active(),"USB SD (mounted)"));
    CHECK(click("USB SD (mounted)")&&click("UNMOUNT")&&!usb_sd_is_running());
    sim::back_button_click();pump();
    CHECK(sd_manager_screen_is_active()&&find(lv_screen_active(),"SD MANAGER"));
    CHECK(click("Card maintenance")&&click("Format SD card (FAT32)")&&find(lv_screen_active(),"ERASE SD CARD"));
    CHECK(click("Cancel")&&SD.exists("/Many"));
    CHECK(click("Format SD card (FAT32)")&&click("ERASE SD CARD"));
    CHECK(!SD.exists("/Many")&&SD.exists("/Layouts")&&SD.exists("/Recordings")&&FFat.exists("/internal-sentinel"));
    CHECK(find(lv_screen_active(),"CARD MAINTENANCE"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"SD MANAGER"));
    CHECK(sd_manager_screen_back()&&tools_screen_is_active());
    // Launch through a favorite and unwind the nested navigation to the same page.
    CHECK(tool_shortcuts_show_first());pump();
    CHECK(click("SD Manager")&&find(lv_screen_active(),"SD MANAGER"));
    CHECK(click("File Browser")&&find(lv_screen_active(),"Folder: /"));
    CHECK(sd_manager_screen_back()&&find(lv_screen_active(),"SD MANAGER"));
    CHECK(sd_manager_screen_back()&&tool_shortcuts_active());
    tools_screen_show();
    CHECK(usb_sd_start());
    CHECK(tool_policy_set("SD Manager",false));CHECK(!sd_manager_start(SdAction::List));
    CHECK(!usb_sd_is_running()&&!usb_sd_start());
    CHECK(tool_policy_set("SD Manager",true));
    for(unsigned i=0;i<10;++i){CHECK(usb_sd_start()&&storage_usb_owned());CHECK(!storage_local_acquire());usb_sd_confirm_ejected();CHECK(!usb_sd_is_running()&&storage_stats().accepting);CHECK(!storage_recovery_blocked());}
    return 0;
}
