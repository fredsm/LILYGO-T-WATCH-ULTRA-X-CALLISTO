#include "screen_owner.h"
#include "tool_policy.h"
#include "ui_scroll_busy.h"
#include "wifi_audit_screen.h"
#include "wifi_lan_screen.h"
#include "portscan.h"
#include "pingsweep.h"
#include "hostresolve.h"
#include "portscan_screen.h"
#include <LilyGoLib.h>
#include <WiFi.h>
#include <string.h>

// Defined in tools_screen.cpp
void tools_screen_show();

static lv_obj_t *wifi_screen,*status_label,*btn1,*btn1_label,*list_box;
static int s_shown_dev=-1;
static bool s_resolving=false, s_showing_sweep=false;

// ---- list rendering --------------------------------------------------------

static lv_obj_t *make_card(bool clickable)
{
    lv_obj_t *card = lv_obj_create(list_box);
    lv_obj_set_width(card, lv_pct(100));
    lv_obj_set_height(card, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(card, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(card, lv_color_make(0x00, 0x33, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(card, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(card, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(card, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(card, 2, LV_PART_MAIN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_layout(card, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    if (clickable) lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
    return card;
}

static void set_text(lv_obj_t* label,const char* text){if(strcmp(lv_label_get_text(label),text))lv_label_set_text(label,text);}
static void row_text(lv_obj_t *card,unsigned index,const char *txt,const lv_font_t *font,lv_color_t col){
    auto* label=lv_obj_get_child(card,index);
    if(!label){label=lv_label_create(card);lv_obj_set_style_text_font(label,font,0);lv_obj_set_style_text_color(label,col,0);}
    set_text(label,txt);
}

static void placeholder(const char *txt)
{
    lv_obj_t *l = lv_label_create(list_box);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_make(0x00, 0x66, 0x00), LV_PART_MAIN);
    lv_label_set_text(l, txt);
    // float out of the flex flow so we can centre absolutely in the list box.
    lv_obj_add_flag(l, LV_OBJ_FLAG_FLOATING);
    lv_obj_center(l);
}

static void show_devices()
{
    int n = pingsweep_results_match_current_network()?pingsweep_device_count():0;
    if (n == 0) {
        const bool sweeping=pingsweep_is_running();
        if(s_shown_dev!=0||s_showing_sweep!=sweeping){
            lv_obj_clean(list_box);
            placeholder(sweeping?"Sweeping...":"Press PING SWEEP to discover devices");
        }
        s_showing_sweep=sweeping;s_shown_dev=0;
        return;
    }
    if(s_shown_dev<=0)lv_obj_clean(list_box);
    unsigned row=0;
    for (int i = 0; i < n; i++) {
        const PingDevice *d = pingsweep_device(i);
        if (!d) continue;
        lv_obj_t* card=lv_obj_get_child(list_box,row++);
        const bool new_card=!card;
        if(new_card)card=make_card(true); // clickable → opens port scanner
        // Carry the host-order IP on the row as user_data so the click
        // handler can pull it back out without re-indexing through
        // pingsweep_device(i) (which can mutate during a sweep).
        lv_obj_set_user_data(card, (void *)(uintptr_t)d->ip);
        if(new_card)lv_obj_add_event_cb(card, [](lv_event_t *e) {
            lv_obj_t *t = (lv_obj_t *)lv_event_get_target(e);
            uint32_t ip = (uint32_t)(uintptr_t)lv_obj_get_user_data(t);
            if (!ip||!pingsweep_results_match_current_network()||!tool_policy_enabled("tool:wifi-audit/networks")) return;
            // Look up the current row's resolved name (if any) and pass
            // it to the port scanner so the title can read e.g.
            // "printer.local — TCP+UDP" instead of just the IP.
            const char *name = nullptr;
            int dn = pingsweep_device_count();
            for (int j = 0; j < dn; j++) {
                const PingDevice *dd = pingsweep_device(j);
                if (dd && dd->ip == ip &&
                    dd->name_source != PNAME_NONE && dd->name[0])
                {
                    name = dd->name;
                    break;
                }
            }
            portscan_screen_show(ip, name);
        }, LV_EVENT_CLICKED, NULL);

        // Primary line — hostname when we have one, IP otherwise. Putting
        // the resolved name first puts the most useful identifier where
        // the user's eye lands.
        char ip[20];
        snprintf(ip, sizeof(ip), "%u.%u.%u.%u",
                 (d->ip >> 24) & 0xFF, (d->ip >> 16) & 0xFF,
                 (d->ip >> 8) & 0xFF, d->ip & 0xFF);
        if (d->name_source != PNAME_NONE && d->name[0])
            row_text(card,0,d->name, &lv_font_montserrat_20, lv_color_white());
        else
            row_text(card,0,ip, &lv_font_montserrat_20, lv_color_white());

        // Secondary line — the IP (when we showed a name above) plus the
        // RTT and MAC. The OUI vendor goes on this line too via the name
        // tag if we want, but it's already shown as the primary in the
        // OUI-only case.
        char det[96];
        const char *src_tag =
            (d->name_source == PNAME_MDNS) ? " (mdns)"  :
            (d->name_source == PNAME_NBNS) ? " (nbns)"  :
            (d->name_source == PNAME_PTR)  ? " (dns)"   :
            (d->name_source == PNAME_OUI)  ? " (oui)"   : "";
        bool show_ip_on_line2 = (d->name_source != PNAME_NONE && d->name[0]);
        if (d->has_mac) {
            snprintf(det, sizeof(det),
                "%s%s  %u ms  %02X:%02X:%02X:%02X:%02X:%02X",
                show_ip_on_line2 ? ip : "", src_tag,
                d->rtt_ms, d->mac[0], d->mac[1], d->mac[2],
                d->mac[3], d->mac[4], d->mac[5]);
        } else {
            snprintf(det, sizeof(det), "%s%s  %u ms",
                show_ip_on_line2 ? ip : "", src_tag, d->rtt_ms);
        }
        row_text(card,1,det, &lv_font_montserrat_14, lv_color_make(0x99, 0x99, 0x99));
    }
    while(lv_obj_get_child_count(list_box)>row)lv_obj_delete(lv_obj_get_child(list_box,-1));
    s_shown_dev=n;
}

// ---- status / buttons ------------------------------------------------------

static void update_status()
{
    char buf[80];
    const char* txt=buf;
    lv_color_t col=lv_color_white();
    if(WiFi.status()!=WL_CONNECTED){txt="Connect using WiFi first";col=lv_color_hex(0xffcc00);}
    else if(!pingsweep_results_match_current_network()){txt="Press PING SWEEP for current LAN";}
    else {
        if (pingsweep_is_running()) {
            snprintf(buf, sizeof(buf), "Sweeping %d/%d - %d found",
                     pingsweep_scanned(), pingsweep_total(),
                     pingsweep_device_count());
            col = lv_color_make(0xFF, 0xCC, 0x00);
        } else if (pingsweep_device_count() > 0) {
            // Once the sweep ends the hostname resolver kicks off — show
            // its pass + running totals so the user can see what's
            // actually happening (and whether DNS / mDNS are producing
            // any responses at all on this network).
            HostResolveStats hs;
            hostresolve_get_stats(&hs);
            if (hostresolve_is_running()) {
                if (hs.pass == HRPASS_MDNS) {
                    snprintf(buf, sizeof(buf),
                             "Resolving mDNS - sent %u, %u replies, %u named",
                             hs.mdns_sent, hs.mdns_replies, hs.mdns_named);
                } else if (hs.pass == HRPASS_NBNS) {
                    snprintf(buf, sizeof(buf),
                             "Resolving NetBIOS - sent %u, %u replies, %u named",
                             hs.nbns_sent, hs.nbns_replies, hs.nbns_named);
                } else if (hs.pass == HRPASS_DNS) {
                    if (hs.dns_server_ip == 0) {
                        snprintf(buf, sizeof(buf),
                                 "Resolving DNS - no LAN resolver configured");
                    } else {
                        snprintf(buf, sizeof(buf),
                                 "Resolving DNS %u.%u.%u.%u - sent %u, %u replies, %u named",
                                 (hs.dns_server_ip >> 24) & 0xFF,
                                 (hs.dns_server_ip >> 16) & 0xFF,
                                 (hs.dns_server_ip >>  8) & 0xFF,
                                  hs.dns_server_ip        & 0xFF,
                                 hs.dns_sent, hs.dns_replies, hs.dns_named);
                    }
                } else {
                    snprintf(buf, sizeof(buf), "Resolving OUI vendors...");
                }
                col = lv_color_make(0xFF, 0xCC, 0x00);
            } else if (hs.pass == HRPASS_DONE) {
                // Resolver just finished — show a breakdown so the user
                // sees what each pass actually contributed.
                snprintf(buf, sizeof(buf),
                         "%d dev  mdns=%u nbns=%u dns=%u oui=%u",
                         pingsweep_device_count(),
                         hs.mdns_named, hs.nbns_named,
                         hs.dns_named, hs.oui_named);
                col = lv_color_make(0x00, 0xCC, 0x66);
            } else {
                snprintf(buf, sizeof(buf), "Sweep complete - %d devices",
                         pingsweep_device_count());
                col = lv_color_make(0x00, 0xCC, 0x66);
            }
        } else {
            IPAddress ip = WiFi.localIP();
            snprintf(buf, sizeof(buf), "%s   %u.%u.%u.%u",
                     WiFi.SSID().c_str(), ip[0], ip[1], ip[2], ip[3]);
            col = lv_color_make(0x00, 0xCC, 0x66);
        }
    }
    set_text(status_label,txt);
    if(!lv_color_eq(lv_obj_get_style_text_color(status_label,LV_PART_MAIN),col))lv_obj_set_style_text_color(status_label,col,0);
}

static void on_refresh(lv_timer_t* timer){
    if(!wifi_lan_screen_is_active())return;
    if(WiFi.status()!=WL_CONNECTED){
        if(pingsweep_is_running())pingsweep_stop();
        if(s_shown_dev!=-2){lv_obj_clean(list_box);placeholder("Connect using WiFi first");s_shown_dev=-2;}
    } else {
        const bool resolving=hostresolve_is_running();
        if((!timer||!ui_scroll_busy())&&((pingsweep_results_match_current_network()?pingsweep_device_count():0)!=s_shown_dev||resolving||s_resolving||pingsweep_is_running()!=s_showing_sweep)){
            show_devices();s_resolving=resolving;s_showing_sweep=pingsweep_is_running();
        }
    }
    set_text(btn1_label,pingsweep_is_running()?"SWEEPING...":"PING SWEEP");
    update_status();
}
static void on_btn1(lv_event_t*){
    if(WiFi.status()==WL_CONNECTED&&tool_policy_enabled("tool:wifi-audit/networks")&&!pingsweep_is_running()){
        pingsweep_start();s_shown_dev=-1;on_refresh(nullptr);
    }
}

// ---- layout ----------------------------------------------------------------

static lv_obj_t *make_button(lv_obj_t *parent, lv_coord_t w, lv_coord_t h,
                             lv_color_t bg, lv_obj_t **label_out)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(b, 0, LV_PART_MAIN);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(b);
    // White: this button's bg is a caller-supplied color, so the label
    // stays readable regardless of which one gets passed in.
    lv_obj_set_style_text_color(l, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_center(l);
    if (label_out) *label_out = l;
    return b;
}

void wifi_lan_screen_create(){
    if(wifi_screen)return;
    wifi_screen=owned_screen_create("tool:wifi-audit/networks","wifi lan");lv_obj_set_style_bg_color(wifi_screen,lv_color_black(),0);
    lv_obj_clear_flag(wifi_screen,LV_OBJ_FLAG_SCROLLABLE);
    auto* title=lv_label_create(wifi_screen);lv_label_set_text(title,"WiFi Networks / LAN");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);lv_obj_set_style_text_color(title,lv_color_white(),0);
    lv_obj_align(title,LV_ALIGN_TOP_MID,0,24);
    status_label=lv_label_create(wifi_screen);lv_obj_set_width(status_label,380);lv_label_set_long_mode(status_label,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(status_label,LV_TEXT_ALIGN_CENTER,0);lv_obj_align(status_label,LV_ALIGN_TOP_MID,0,64);
    btn1=make_button(wifi_screen,220,48,lv_color_hex(0x0088cc),&btn1_label);
    lv_obj_align(btn1,LV_ALIGN_TOP_MID,0,116);lv_obj_add_event_cb(btn1,on_btn1,LV_EVENT_CLICKED,nullptr);
    list_box=lv_obj_create(wifi_screen);lv_obj_set_size(list_box,390,300);lv_obj_align(list_box,LV_ALIGN_TOP_MID,0,177);
    lv_obj_set_style_bg_color(list_box,lv_color_black(),0);lv_obj_set_flex_flow(list_box,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list_box,LV_DIR_VER);
    lv_obj_add_event_cb(wifi_screen,[](lv_event_t* e){auto* in=lv_event_get_indev(e);if(in&&lv_indev_get_gesture_dir(in)==LV_DIR_TOP)wifi_lan_screen_back();},LV_EVENT_GESTURE,nullptr);
    lv_timer_create(on_refresh,500,nullptr);
}
void wifi_lan_screen_show(){
    if(!tool_policy_enabled("tool:wifi-audit/networks"))return;
    wifi_lan_screen_create();s_shown_dev=-1;lv_scr_load(wifi_screen);on_refresh(nullptr);
}
bool wifi_lan_screen_is_active(){return wifi_screen&&lv_screen_active()==wifi_screen;}
void wifi_lan_screen_stop(){pingsweep_stop();portscan_stop();}
bool wifi_lan_screen_back(){if(!wifi_lan_screen_is_active())return false;wifi_lan_screen_stop();wifi_audit_return();return true;}
