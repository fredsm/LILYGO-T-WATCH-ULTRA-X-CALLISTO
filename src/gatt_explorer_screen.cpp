#include "screen_owner.h"
#include "shortcut_registry.h"
#include "tools_screen.h"
#include "tool_policy.h"
#include "ble_pair_screen.h"
#include "ble_signatures.h"
#include "gatt_explorer_screen.h"
#include <LilyGoLib.h>
#include "bluetooth_manager.h"
#include "ble_gatt_inspector.h"
#include <string.h>
#include <stdio.h>


struct GxDev {uint8_t bda[6],type;int8_t rssi;char name[22];};
#define GX_MAX 16
static GxDev s_dev[GX_MAX];
static int s_dev_n=0;
#define GX_LINES 48
static char s_line[GX_LINES][52];
static int s_line_n=0,s_rendered=-1;
static BleInspectStatus s_last_status=BleInspectStatus::Idle;
static bool s_last_truncated=false;
static bool s_pending_scan=false,s_policy_ble_owned=false;
enum {VIEW_LIST,VIEW_ENUM};
static int s_view=VIEW_LIST;
static lv_obj_t *s_scr,*title_label,*info_label,*list_box;
static void gx_scan_cb(const BleAdvertisement *param)
{
    const auto &r=*param;
    if(!r.connectable()||r.address_type>1)return;
    // extract name from adv (0x08/0x09)
    char name[22]; name[0] = '\0';
    int total = int(r.length); if (total > int(sizeof(r.data))) total = sizeof(r.data);
    for (int pos = 0; pos + 1 < total; ) {
        uint8_t seg = r.data[pos]; if (seg == 0 || pos + 1 + seg > total) break;
        uint8_t t = r.data[pos + 1];
        if (t == 0x08 || t == 0x09) {
            int n = seg - 1; if (n > (int)sizeof(name) - 1) n = sizeof(name) - 1;
            for (int i = 0; i < n; i++) { uint8_t c = r.data[pos + 2 + i]; name[i] = (c >= 0x20 && c < 0x7f) ? c : '.'; }
            name[n] = '\0';
        }
        pos += 1 + seg;
    }
    for (int i = 0; i < s_dev_n; i++)
        if (s_dev[i].type==r.address_type && memcmp(s_dev[i].bda, r.address, 6) == 0) { if (r.rssi > s_dev[i].rssi) s_dev[i].rssi = r.rssi;
            if (name[0] && !strcmp(s_dev[i].name,"(no name)")) strncpy(s_dev[i].name, name, sizeof(s_dev[i].name)-1); return; }
    if (s_dev_n >= GX_MAX) return;
    GxDev &d = s_dev[s_dev_n];
    memcpy(d.bda, r.address, 6); d.type = r.address_type; d.rssi = (int8_t)r.rssi;
    strncpy(d.name, name[0] ? name : "(no name)", sizeof(d.name)-1); d.name[sizeof(d.name)-1] = '\0';
    s_dev_n++;
}

// ── connect + enumerate a chosen device (from a click) ────────────────────────
static void start_enum(const GxDev& dev){
    if(!ble_inspect_begin(gx_scan_cb,dev.bda,dev.type)){
        lv_label_set_text(info_label,"BLE busy or discovery unavailable");return;
    }
    s_policy_ble_owned=false;s_line_n=0;s_rendered=-1;s_view=VIEW_ENUM;
    lv_obj_clean(list_box);
    lv_label_set_text(info_label,"Connecting and enumerating...");
}
static void on_dev_clicked(lv_event_t *e){
    int idx=(int)(intptr_t)lv_event_get_user_data(e);
    if(idx>=0&&idx<s_dev_n)start_enum(s_dev[idx]);
}
static void build_device_list()
{
    lv_obj_clean(list_box);
    uint32_t nsel = s_dev_n;
    char info[48]; snprintf(info, sizeof(info), "%d devices - select to inspect", (int)nsel);
    lv_label_set_text(info_label, info);
    if (s_dev_n == 0) {
        lv_obj_t *l = lv_label_create(list_box);
        lv_obj_set_style_text_color(l, lv_color_make(0x00,0x66,0x66), LV_PART_MAIN);
        lv_obj_set_style_text_font(l, &lv_font_montserrat_16, LV_PART_MAIN);
        lv_label_set_text(l, !s_policy_ble_owned ? "BLE scan unavailable" :
                          ble_scan_confirmed() ? "Scanning BLE..." : "Waiting for NimBLE scan");
        return;
    }
    static int idxbuf[GX_MAX];
    for (int i = 0; i < s_dev_n; i++) {
        idxbuf[i] = i;
        GxDev &d = s_dev[i];
        lv_obj_t *card = lv_obj_create(list_box);
        lv_obj_set_width(card, lv_pct(100)); lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_color(card, lv_color_make(0x14,0x0c,0x14), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(card, lv_color_make(0xaa,0x55,0xff), LV_PART_MAIN);
        lv_obj_set_style_border_width(card, 1, LV_PART_MAIN);
        lv_obj_set_style_radius(card, 8, LV_PART_MAIN);
        lv_obj_set_style_pad_all(card, 8, LV_PART_MAIN);
        lv_obj_set_style_pad_row(card, 2, LV_PART_MAIN);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_layout(card, LV_LAYOUT_FLEX); lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_add_event_cb(card, on_dev_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)idxbuf[i]);

        lv_obj_t *l1 = lv_label_create(card);
        lv_obj_set_style_text_font(l1, &lv_font_montserrat_20, LV_PART_MAIN);
        lv_obj_set_style_text_color(l1, lv_color_make(0xcc,0x99,0xff), LV_PART_MAIN);
        lv_label_set_text_fmt(l1, "%s  %d dBm", d.name, d.rssi);
        lv_obj_t *l2 = lv_label_create(card);
        lv_obj_set_style_text_font(l2, &lv_font_montserrat_14, LV_PART_MAIN);
        lv_obj_set_style_text_color(l2, lv_color_make(0xaa,0xaa,0xaa), LV_PART_MAIN);
        lv_label_set_text_fmt(l2, "%02X:%02X:%02X:%02X:%02X:%02X",
                              d.bda[0],d.bda[1],d.bda[2],d.bda[3],d.bda[4],d.bda[5]);
    }
}

static void build_enum_list(){
    BleInspectLine line{};
    while(s_line_n<GX_LINES&&ble_inspect_next(line)){
        memcpy(s_line[s_line_n++],line.text,sizeof(line.text));
    }
    const auto state=ble_inspect_status();
    const bool limited=ble_inspect_truncated();
    if(s_rendered==s_line_n&&s_last_status==state&&s_last_truncated==limited)return;
    s_rendered=s_line_n;s_last_status=state;s_last_truncated=limited;
    lv_label_set_text(info_label,state==BleInspectStatus::Complete?
        (limited?"Enumeration complete (limited)":"Enumeration complete (Back to devices)"):
        state==BleInspectStatus::Failed?"Discovery failed or timed out":
        state==BleInspectStatus::Cancelled?"Cancelled":"Connecting and enumerating...");
    lv_obj_clean(list_box);
    for(int i=0;i<s_line_n;++i){
        bool svc=strncmp(s_line[i],"SVC",3)==0;
        lv_obj_t* l=lv_label_create(list_box);
        lv_obj_set_style_text_font(l,svc?&lv_font_montserrat_16:&lv_font_montserrat_14,LV_PART_MAIN);
        lv_obj_set_style_text_color(l,svc?lv_color_hex(0xaa55ff):lv_color_hex(0xdddddd),LV_PART_MAIN);
        lv_label_set_text(l,s_line[i]);
    }
}
static void on_refresh(lv_timer_t*){

    if(lv_scr_act()!=s_scr)return;
    if(s_view==VIEW_LIST){
        if(s_pending_scan){
            if(ble_exclusive_owner()==BleOwner::GattExplorer)return;
            s_pending_scan=false;s_policy_ble_owned=ble_scan_add(gx_scan_cb);
        }
        build_device_list();
    }else build_enum_list();
}
void gatt_explorer_screen_stop(){
    s_pending_scan=false;
    ble_scan_remove(gx_scan_cb);s_policy_ble_owned=false;
    ble_inspect_stop();
}
bool gatt_explorer_screen_back(){
    if(!gatt_explorer_screen_is_active())return false;
    if(s_view==VIEW_ENUM){
        gatt_explorer_screen_stop();s_view=VIEW_LIST;s_pending_scan=true;return true;
    }
    gatt_explorer_screen_stop();
    if(!tool_folder_return("BLE Audit"))tools_screen_show();
    return true;
}
void gatt_explorer_screen_create()
{
    s_scr = owned_screen_create("tool:ble-audit/gatt","gatt explorer");
    lv_obj_set_style_bg_color(s_scr, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(s_scr, 0, LV_PART_MAIN);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    title_label = lv_label_create(s_scr);
    lv_obj_set_style_text_color(title_label, lv_color_make(0xcc,0x99,0xff), LV_PART_MAIN);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_40, LV_PART_MAIN);
    lv_label_set_text(title_label, "GATT");
    lv_obj_align(title_label, LV_ALIGN_TOP_MID, 0, 10);

    info_label = lv_label_create(s_scr);
    lv_obj_set_style_text_font(info_label, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(info_label, lv_color_make(0x88,0x88,0x88), LV_PART_MAIN);
    lv_label_set_text(info_label, "Scanning BLE...");
    lv_obj_align(info_label, LV_ALIGN_TOP_MID, 0, 62);

    list_box = lv_obj_create(s_scr);
    lv_obj_set_size(list_box, 410, 402);
    lv_obj_align(list_box, LV_ALIGN_TOP_MID, 0, 90);
    lv_obj_set_style_bg_color(list_box, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_color(list_box, lv_color_make(0x22,0x11,0x33), LV_PART_MAIN);
    lv_obj_set_style_border_width(list_box, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(list_box, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(list_box, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_row(list_box, 12, LV_PART_MAIN);
    lv_obj_set_scroll_dir(list_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list_box, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_layout(list_box, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(list_box, LV_FLEX_FLOW_COLUMN);

    lv_obj_add_event_cb(s_scr,[](lv_event_t*){gatt_explorer_screen_stop();},LV_EVENT_SCREEN_UNLOADED,nullptr);
    lv_timer_create(on_refresh, 600, NULL);
}

void gatt_explorer_screen_show()
{
    if(!tool_policy_enabled("tool:ble-audit/gatt")||ble_signatures_monitoring())return;
    s_dev_n = 0; s_view = VIEW_LIST;
    lv_scr_load(s_scr);
    s_pending_scan = true;
}

bool gatt_explorer_screen_is_active() { return lv_scr_act() == s_scr; }
