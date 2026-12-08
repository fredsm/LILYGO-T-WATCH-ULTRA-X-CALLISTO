#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/idwallet.h"
#include "../../src/record_mirror.h"
#include "../../src/idwallet_screen.h"
#include "../../src/pin_lock_screen.h"
#include "../../src/sim/screens.hpp"
#include "../../src/sim/clock.hpp"
#include "../../src/power_manager.h"
#include "../../src/storage_manager.h"
#include "../../src/settings_screen.h"
#include "../../src/shortcut_registry.h"
#include <SD.h>
#include <lvgl.h>
#include <array>
#include <cassert>
#include <cstring>
using namespace idwallet;
static lv_obj_t* label(lv_obj_t* o,const char* t){
    if(lv_obj_check_type(o,&lv_label_class)&&!strcmp(lv_label_get_text(o),t))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* f=label(lv_obj_get_child(o,i),t))return f;
    return nullptr;
}
static lv_obj_t* canvas_find(lv_obj_t* o){
    if(lv_obj_check_type(o,&lv_canvas_class))return o;
    for(unsigned i=0;i<lv_obj_get_child_count(o);++i)if(auto* f=canvas_find(lv_obj_get_child(o,i)))return f;
    return nullptr;
}
static void click(const char* t){auto* l=label(lv_screen_active(),t);assert(l);lv_obj_send_event(lv_obj_get_parent(l),LV_EVENT_CLICKED,nullptr);}
static void pump(){for(unsigned i=0;i<8;++i){lv_tick_inc(20);sim::tick();lv_timer_handler();}}
static void pin(const char* p){for(;*p;++p){char n[]={*p,0};click(n);pump();}}
int main(){
    lv_init();auto* d=lv_display_create(410,502);static std::array<uint16_t,410*32> buf{};
    lv_display_set_color_format(d,LV_COLOR_FORMAT_RGB565);lv_display_set_buffers(d,buf.data(),nullptr,sizeof(buf),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d,[](lv_display_t* d,const lv_area_t*,uint8_t*){lv_display_flush_ready(d);});
    auto* h=sim::create_clock();sim::initialize_screens(h);power_init();pump();
    record_mirror::wallet_store().request(true);assert(record_mirror::wallet_store().primary());
    Card c;c.entry.name="Private card";c.entry.sensitive=true;c.number="786543210";c.type="CODE_128";c.barcode="00123 ABC";
    assert(save(c,false));std::vector<Entry> entries;assert(list(entries)&&entries.size()==1&&entries[0].sensitive);
    assert(sim_ffat_files["/IDWallet/index.csv"]->find("786543210")==std::string::npos);
    Entry forged=c.entry;forged.sensitive=false;Card data;
    assert(!read(forged,data,false)&&data.number.empty());assert(!remove(forged,false));c.entry.sensitive=false;assert(!save(c,false));
    assert(read(forged,data,true)&&data.barcode=="00123 ABC");
    pin_settings_show();pump();pin("1234");pin("1234");assert(pin_settings_configured());pin_settings_back();pump();
    assert(tool_catalog_open(ToolId::IdWallet));pump();
    click(LV_SYMBOL_EYE_CLOSE " Private card");pump();
    assert(label(lv_screen_active(),"SENSITIVE CARD")&&!label(lv_screen_active(),"786543210"));
    pin("1111");assert(label(lv_screen_active(),"Incorrect PIN - try again"));pin("1234");
    assert(idwallet_screen_is_active()&&label(lv_screen_active(),"786543210"));
    click("Show barcode");pump();assert(label(lv_screen_active(),"SCAN CARD"));
    assert(!label(lv_screen_active(),"Unsupported type, invalid value, or too wide for the watch. Original data is unchanged."));
    screenoff();screenon();pump();assert(!label(lv_screen_active(),"786543210")&&label(lv_screen_active(),"IDWALLET"));
    click(LV_SYMBOL_EYE_CLOSE " Private card");pump();assert(label(lv_screen_active(),"SENSITIVE CARD"));assert(pin_challenge_back());pump();
    assert(idwallet_screen_is_active()&&!label(lv_screen_active(),"786543210"));
    auto f=SD.open("/IDWallet/import/catima.csv",FILE_WRITE);
    f.print("2\r\n\r\n_id\r\nFood\r\n\r\n_id,store,note,expiry,cardid,barcodeid,headercolor,barcodetype,starstatus,barcodeencoding\r\n"
            "7,\"Store, Inc\",\"line 1\nline 2\",2028,00042,12345670,-16711936,EAN_8,1,UTF-8\r\n\r\ncardId,groupId\r\n7,Food\r\n");f.close();
    // Source image name comes directly from Catima's exporter. Header-only
    // fixture is enough to exercise the bounded copy; rendering needs a real PNG.
    const uint8_t png[]={137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,16,0,0,0,16};
    auto img=SD.open("/IDWallet/import/card_7_front.png",FILE_WRITE);assert(img.write(png,sizeof(png))==sizeof(png));img.close();
    assert(import_request());ImportResult r;assert(import_take_result(r)&&r.ok&&r.added==1&&r.skipped==0&&r.images_skipped==0);
    r=import_catima();assert(r.ok&&r.added==0&&r.skipped==1);
    assert(list(entries)&&entries.size()==2);
    for(auto& e:entries)if(e.name=="Store, Inc"){assert(e.favorite&&e.color==0x00ff00&&!e.sensitive);assert(read(e,data,false)&&data.number=="00042"&&data.barcode=="12345670"&&data.note=="line 1\nline 2");assert(image_path(e,"front",false)=="I:/IDWallet/cards/"+e.id+"-front.png");}
    assert(linear_modules("EAN_8","12345670").size()==89);
    assert(linear_modules("EAN_13","4006381333931").size()==117);
    assert(linear_modules("UPC_A","036000291452").size()==117);
    assert(linear_modules("EAN_8","12345671").empty());
    assert(!linear_modules("CODE_39","ABC-123").empty());
    assert(!linear_modules("ITF","123456").empty()&&linear_modules("ITF","123").empty());
    // Catima can store the barcode payload in cardid when barcodeid is empty.
    // Long multiline PDF417 data must survive CSV import and metadata edits.
    std::string original="REFERENCE\r\n\x1e" "SAMPLE\x1d" "FIELD\n";
    for(int i=0;i<20;++i)original+="REFERENCE SAMPLE FIELD 0123456789\r\n";
    auto pdf=SD.open("/IDWallet/import/catima.csv",FILE_WRITE);
    pdf.print("2\r\n\r\n_id\r\n_id,store,note,expiry,cardid,barcodeid,headercolor,barcodetype,starstatus,barcodeencoding\r\n");
    std::string pdfrow="8,Reference PDF417,,,\""+original+"\",,,PDF_417,0,UTF-8\r\n";
    pdf.print(pdfrow.c_str());pdf.close();
    r=import_catima();assert(r.ok&&r.added==1);
    assert(list(entries));Entry pdf_entry;
    for(auto& e:entries)if(e.name=="Reference PDF417")pdf_entry=e;
    assert(read(pdf_entry,data,false)&&data.number==original&&data.barcode==original);
    data.entry.sensitive=true;assert(save(data,false));pdf_entry=data.entry;
    idwallet_screen_show();pump();click(LV_SYMBOL_EYE_CLOSE " Reference PDF417");pump();
    assert(label(lv_screen_active(),"SENSITIVE CARD")&&!canvas_find(lv_screen_active()));
    pin("1234");assert(idwallet_screen_is_active());
    // Save the metadata form without touching the barcode or card number.
    click("Edit card");pump();click("Save");pump();
    assert(list(entries));assert(read(pdf_entry,data,true)&&data.barcode==original&&data.number==original);
    idwallet_screen_show();pump();click(LV_SYMBOL_EYE_CLOSE " Reference PDF417");pump();pin("1234");
    click("Show barcode");pump();
    auto* canvas=canvas_find(lv_screen_active());assert(canvas&&label(lv_screen_active(),"SCAN CARD"));
    auto* draw=lv_canvas_get_draw_buf(canvas);assert(draw&&draw->header.cf==LV_COLOR_FORMAT_I1);
    assert(draw->header.w<=336&&draw->header.h<=310);
    auto* row=static_cast<const uint8_t*>(lv_draw_buf_goto_xy(draw,0,draw->header.h/2));
    bool black=false;for(unsigned j=0;j<draw->header.stride;++j)black|=row[j]!=0;assert(black);
    screenoff();screenon();pump();assert(!canvas_find(lv_screen_active())&&label(lv_screen_active(),"IDWALLET"));
    // Both new formats use a monochrome canvas and release it when backing
    // out. The entire LVGL wallet screen and timer are reclaimed on exit.
    settings_set_brightness(85);pump();assert(sim::hardware.watch.brightness()==85);
    for(auto type:{"AZTEC","DATA_MATRIX"}){
        Card matrix;matrix.entry.name=type;matrix.number="Reference";
        matrix.type=type;matrix.barcode=original;assert(save(matrix,false));
        idwallet_screen_show();pump();auto* root=lv_screen_active();
        click(type);pump();click("Show barcode");pump();
        auto* image=canvas_find(lv_screen_active());assert(image);
        auto* buf=lv_canvas_get_draw_buf(image);
        assert(buf&&buf->header.cf==LV_COLOR_FORMAT_I1&&buf->header.w==buf->header.h&&buf->header.w<=310);
        assert(sim::hardware.watch.brightness()>85);
        assert(idwallet_screen_back());pump();assert(!lv_obj_is_valid(image)&&sim::hardware.watch.brightness()==85);
        assert(idwallet_screen_back());pump();assert(idwallet_screen_back());pump();
        assert(!idwallet_screen_is_active()&&!lv_obj_is_valid(root));
    }
    // Leave while an import is queued: cancel before the next transaction.
    idwallet_screen_show();pump();auto* root=lv_screen_active();
    storage_sim_defer(true);assert(import_request());assert(import_running());
    assert(idwallet_screen_back());pump();assert(!lv_obj_is_valid(root));
    while(storage_sim_pump()){}storage_sim_defer(false);
    assert(import_take_result(r)&&!r.ok&&r.added==0&&!import_running());
    // Corrupt/missing sensitive flag must fail closed.
    *sim_ffat_files["/IDWallet/index.csv"]="id,name,sensitive,favorite,color\n00000001,Private card,,0,123456\n";
    assert(!read(forged,data,false)&&!list(entries));
}

