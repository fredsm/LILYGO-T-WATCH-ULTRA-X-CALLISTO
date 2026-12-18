#include "screen_owner.h"
#include "api_tools_screen.h"
#include "subghz_manager.h"
#include "lora_radio_screen.h"
#include "subghz_radio_screen.h"
#include "edge_navigation.h"
#ifdef TWATCH_ADDON_SDK
#include "manager_screen.h"
#include "platform_hooks.h"
#include "manager_service.h"
#include "power_manager.h"
#include "pin_lock_screen.h"
#endif
#include "tools_screen.h"
#include "settings_screen.h"
#include "layout_config.h"
#include "tool_policy.h"
#include "fault_recovery.h"
#include "layout_manager_screen.h"
#include "layout_remote.h"
#include "recent_tools_usage.h"
#include "tool_art_cache.h"
#include "ui_scroll_busy.h"
#include <algorithm>
#include <string>
#include <vector>
#include <string.h>
#include "time_screen.h"
#include "wardriver_screen.h"
#include "gps_screen.h"
#include "meshtastic.h"           // meshtastic_set_active/announce/short_name
#include "meshtastic_screen.h"    // meshtastic_screen_show()
#include "lora_screen.h"
#include "voice_screen.h"         // voice_screen_show() per la tile Assistente
#include <LilyGoLib.h>            // instance, radio, POWER_RADIO, initLoRa
#include "pager.h"                // pager_stop()  (libera la radio SX1262)
#include "evil_twin.h"
#include "evil_twin_screen.h"
#include "flock.h"
#include "pager_screen.h"
#include "mouse_screen.h"
#include "sd_manager_screen.h"
#include "diagnostics_screen.h"
#include "wifi_screen.h"
#include "wifi_audit_screen.h"
#include "wifi_lan_screen.h"
#include "radio_analyze_screen.h"
#include "adsb_screen.h"
#include "mic_screen.h"
#include "webpanel_screen.h"
#include "calmati_remote_screen.h"

#include "scan_screen.h"
#include "car_screen.h"
#include "task_manager.h"
#include "handshake.h"
#include "camera_screen.h"
#include "deauther_screen.h"
#include "arp_mitm_screen.h"
#include "ble_pair_screen.h"
#include "ble_spoof_screen.h"
#include "tile_icons.h"
#include "gps_tool_icons.h"
#include "mifare_screen.h"
#include "badusb_screen.h"
#include "waterfall_screen.h"
#include "wpa3_sae_screen.h"
#include "espnow_screen.h"
#include "nfc_screen.h"
#include <LilyGoLib.h>

// Defined in main.cpp
void clock_screen_show();
void main_loop_request_lvgl_priority(int cycles);

static lv_obj_t *tools_screen;
static lv_obj_t *s_tools_grid = nullptr; // scrollable tile grid

// The evil-twin DETECTOR now runs inside the unified Scanner, so this tile is
// repurposed as the ACTIVE Evil Twin panel (scan → clone → capture). No more
// toggle/colour-swap here — it just opens the screen.



// Passive WPA handshake / PMKID capture toggle. Green while capturing.
void tools_toggle_handshake(){
    if(handshake_is_running())handshake_stop();
    else handshake_start();
}

// Tile container — 180x180 button-like card with a label at the bottom.
// The icon-drawing helpers below fill the upper portion using LVGL primitives
// (no image assets needed). The tile is clickable so future feature wiring
// is a single lv_obj_add_event_cb call per tile.
static lv_obj_t *make_tile(lv_obj_t *parent, const char *label_text)
{
    lv_obj_t *tile = lv_obj_create(parent);
    lv_obj_set_size(tile, 180, 180);
    lv_obj_set_style_bg_color(tile, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(tile, lv_color_make(0x00, 0x44, 0x00), LV_PART_MAIN);
    lv_obj_set_style_border_width(tile, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(tile, 14, LV_PART_MAIN);
    lv_obj_set_style_pad_all(tile, 0, LV_PART_MAIN);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(tile, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *lbl = lv_label_create(tile);
    lv_obj_set_style_text_color(lbl, lv_color_make(0x00, 0xCC, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(lbl, label_text);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -12);

    return tile;
}

// Make an icon and all its nested parts transparent to touch, so a tap anywhere
// on a tile reaches the tile's own CLICKED handler instead of being eaten by a
// decorative child shape.
static void tile_icons_passthrough(lv_obj_t *obj)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        lv_obj_t *c = lv_obj_get_child(obj, i);
        lv_obj_clear_flag(c, LV_OBJ_FLAG_CLICKABLE);
        tile_icons_passthrough(c);
    }
}

// The original icon artwork uses a 180px design coordinate system. Keep
// the individual colored LVGL shapes, but build them at 5/8 scale, inside a
// transparent canvas. This avoids full-tile transform layers and image copies.
constexpr int ART_FULL_SCALE=160, ART_SMALL_SCALE=80; // LVGL 256 = 1x
constexpr int ART_DENSE_SCALE=layout_shortcut_art_scale(ShortcutGrid::Grid4x4);
static int art_scale=ART_FULL_SCALE;
static constexpr int art_px_at(int value,int scale){
    return value>=0?(value*scale+128)/256:-((-value*scale+128)/256);
}
static int art_px(int value){return art_px_at(value,art_scale);}
// All tile construction happens on the LVGL owner thread. Restore the
// design scale after each icon; no transformed containers or extra bitmaps.
struct ArtScaleScope {
    int saved;
    explicit ArtScaleScope(int scale):saved(art_scale){art_scale=scale;}
    ~ArtScaleScope(){art_scale=saved;}
};
static const lv_font_t* art_font(int pixels){
    return pixels>=44?&lv_font_montserrat_48:pixels>=38?&lv_font_montserrat_40:pixels>=32?&lv_font_montserrat_36:
        pixels>=26?&lv_font_montserrat_28:pixels>=22?&lv_font_montserrat_24:
        pixels>=18?&lv_font_montserrat_20:pixels>=15?&lv_font_montserrat_16:&lv_font_montserrat_14;
}
static int art_thickness(int value){return value>0?std::max(1,art_px(value)):value;}
static void art_size(lv_obj_t* o,int w,int h){
    lv_obj_set_size(o,art_thickness(w),art_thickness(h));
}
static void art_align(lv_obj_t* o,lv_align_t align,int x,int y){
    lv_obj_align(o,align,art_px(x),art_px(y));
}
static void art_radius(lv_obj_t* o,int r,lv_style_selector_t selector){
    lv_obj_set_style_radius(o,r==LV_RADIUS_CIRCLE?r:art_thickness(r),selector);
}
static void art_border(lv_obj_t* o,int w,lv_style_selector_t selector){
    lv_obj_set_style_border_width(o,art_thickness(w),selector);
}
static void art_arc_width(lv_obj_t* o,int w,lv_style_selector_t selector){
    lv_obj_set_style_arc_width(o,art_thickness(w),selector);
}
static lv_obj_t* art_canvas(lv_obj_t* tile){
    auto* canvas=lv_obj_create(tile);
    lv_obj_remove_style_all(canvas);
    lv_obj_set_size(canvas,art_px(180),art_px(180));
    lv_obj_align(canvas,LV_ALIGN_TOP_MID,0,0);
    lv_obj_clear_flag(canvas,static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE));
    return canvas;
}

// Upper-left: WiFi — signal glyph in cyan, for the site-survey / ping-sweep tool
static void draw_wifi_icon(lv_obj_t *tile)
{
    lv_obj_t *wifi = lv_label_create(tile);
    lv_obj_set_style_text_color(wifi, lv_color_make(0x33, 0xBB, 0xFF), LV_PART_MAIN);
    lv_obj_set_style_text_font(wifi, art_font(art_px(45)), LV_PART_MAIN);
    lv_label_set_text(wifi, LV_SYMBOL_WIFI);
    art_align(wifi, LV_ALIGN_TOP_MID, 0, 44);
}

// Analyze — spectrum-analyzer logo: a row of vertical bars at varying heights
// sitting on a baseline, colours stepping from green through yellow to red to
// suggest channel saturation.
static void draw_analyzer_icon(lv_obj_t *tile)
{
    // Baseline (axis) under the bars.
    lv_obj_t *base = lv_obj_create(tile);
    art_size(base, 116, 2);
    lv_obj_set_style_bg_color(base, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(base, LV_OPA_COVER, LV_PART_MAIN);
    art_border(base, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(base, 0, LV_PART_MAIN);
    lv_obj_clear_flag(base, LV_OBJ_FLAG_SCROLLABLE);
    art_align(base, LV_ALIGN_TOP_MID, 0, 116);

    // Bar heights / colours give a spectrum-analyzer look with a clear peak.
    static const int heights[7]    = { 22, 44, 70, 96, 78, 50, 30 };
    static const uint32_t colors[7] = {
        0x00CC66, 0x00CC66, 0x44BBFF, 0xFFCC00,
        0xFF8844, 0xFFCC00, 0x00CC66,
    };
    const int bar_w = 12;
    const int gap   = 4;
    const int total = 7 * bar_w + 6 * gap;     // 84 + 24 = 108 px
    const int start = (180 - total) / 2;       // = 36 px

    for (int i = 0; i < 7; i++) {
        lv_obj_t *b = lv_obj_create(tile);
        art_size(b, bar_w, heights[i]);
        lv_obj_set_style_bg_color(b,
            lv_color_make((colors[i] >> 16) & 0xFF,
                          (colors[i] >>  8) & 0xFF,
                          (colors[i]      ) & 0xFF),
            LV_PART_MAIN);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
        art_radius(b, 2, LV_PART_MAIN);
        art_border(b, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(b, 0, LV_PART_MAIN);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        // Each bar stands on the baseline at y=116, growing upward.
        art_align(b, LV_ALIGN_TOP_LEFT,
                     start + i * (bar_w + gap),
                     116 - heights[i]);
    }
}



// Small helper: a filled circle on the tile at (dx,dy) from top-mid.
static lv_obj_t *icon_dot(lv_obj_t *tile, int sz, lv_color_t col, int dx, int dy) {
    lv_obj_t *o = lv_obj_create(tile);
    art_size(o, sz, sz);
    art_radius(o, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(o, col, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    art_border(o, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(o, 0, LV_PART_MAIN);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    art_align(o, LV_ALIGN_TOP_MID, dx, dy);
    return o;
}
static lv_obj_t *icon_rect(lv_obj_t *tile, int w, int h, int rad, lv_color_t col, int dx, int dy) {
    lv_obj_t *o = lv_obj_create(tile);
    art_size(o, w, h);
    art_radius(o, rad, LV_PART_MAIN);
    lv_obj_set_style_bg_color(o, col, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    art_border(o, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(o, 0, LV_PART_MAIN);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    art_align(o, LV_ALIGN_TOP_MID, dx, dy);
    return o;
}

// Glyph-Neon image icons (generated by tools/gen_tile_icons.py, ARGB8888 84x84).
static void place_icon(lv_obj_t *tile, const lv_image_dsc_t *dsc) {
    lv_obj_t *img = lv_image_create(tile);
    lv_image_set_src(img, dsc);
    lv_image_set_scale(img, art_scale);
    // LVGL's default image pivot is its center; center the scaled image at
    // the scaled original top offset rather than the unscaled bounds.
    lv_obj_align(img, LV_ALIGN_TOP_MID, 0, art_px(26) - (int(dsc->header.h)-art_px(dsc->header.h))/2);
}



static void draw_key_icon(lv_obj_t *tile) {
    lv_color_t pur = lv_color_make(0xcc, 0x99, 0xff);
    lv_obj_t *bow = icon_dot(tile, 34, pur, -14, 30);   // bow (ring)
    lv_obj_set_style_bg_opa(bow, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(bow, pur, LV_PART_MAIN);
    art_border(bow, 6, LV_PART_MAIN);
    icon_rect(tile, 40, 8, 4, pur, 12, 44);             // shaft
    icon_rect(tile, 8, 16, 2, pur, 26, 52);             // tooth 1
    icon_rect(tile, 8, 12, 2, pur, 34, 52);             // tooth 2
}

// AirTag Replay — two stacked "loop" bars with arrow-ish ends (broadcast copy).
static void draw_replay_icon(lv_obj_t *tile) {
    lv_color_t org = lv_color_make(0xff, 0xaa, 0x00);
    icon_rect(tile, 44, 10, 5, org, 6, 34);       // top bar
    icon_dot(tile, 14, org, 30, 32);              // top arrow head
    icon_rect(tile, 44, 10, 5, org, -6, 58);      // bottom bar
    icon_dot(tile, 14, org, -30, 56);             // bottom arrow head
}



// RID Spoof — drone body + a broadcast dot above (fake Remote ID).
static void draw_ridspoof_icon(lv_obj_t *tile) {
    lv_color_t bl = lv_color_make(0x33, 0xcc, 0xff);
    icon_dot(tile, 18, bl, 0, 52);                // body
    icon_dot(tile, 14, bl, -28, 40);              // rotor L
    icon_dot(tile, 14, bl,  28, 40);              // rotor R
    icon_dot(tile, 10, lv_color_make(0xff,0x66,0x00), 0, 28);  // broadcast/spoof pip
}

// SubGHz Sentinel — a shield outline with an inner dot.
static void draw_sentinel_icon(lv_obj_t *tile) {
    lv_color_t gr = lv_color_make(0x00, 0xff, 0xaa);
    lv_obj_t *sh = icon_rect(tile, 46, 54, 14, gr, 0, 30);  // shield body
    lv_obj_set_style_bg_opa(sh, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(sh, gr, LV_PART_MAIN);
    art_border(sh, 5, LV_PART_MAIN);
    icon_dot(tile, 14, gr, 0, 50);                // core
}

// Skimmer detector icon — a credit card on its side with a thin magnetic
// stripe and a small red warning chip in the corner, hinting at "card +
// compromise". Reads at-a-glance as "card reader / skimmer".


// Evil Twin -- two overlapping WiFi wedge shapes, the second one in red to
// signal "impostor".  The legitimate AP is drawn in white/grey at left-center;
// the rogue is drawn slightly offset and smaller in red at right, so at a
// glance the icon reads as "two APs claiming the same name".
static void draw_eviltwin_icon(lv_obj_t *tile)
{
    // Legitimate AP: three concentric arcs (large, medium, small) + dot,
    // stacked vertically, centre-left of the tile.
    lv_color_t legit  = lv_color_make(0xCC, 0xCC, 0xCC);
    lv_color_t rogue  = lv_color_make(0xDD, 0x22, 0x22);
    lv_color_t shared = lv_color_make(0xFF, 0xAA, 0x00);

    struct ArcDef { int x, y, w, h; lv_color_t col; };
    ArcDef arcs[] = {
        // legit AP arcs (left side)
        { -24, 28, 56, 28, legit },
        { -24, 42, 40, 20, legit },
        { -24, 56, 24, 12, legit },
        // rogue AP arcs (right side, red)
        {  12, 38, 56, 28, rogue },
        {  12, 52, 40, 20, rogue },
        {  12, 66, 24, 12, rogue },
    };
    for (auto &a : arcs) {
        lv_obj_t *arc = lv_obj_create(tile);
        art_size(arc, a.w, a.h);
        art_radius(arc, a.h / 2, LV_PART_MAIN);
        lv_obj_set_style_bg_color(arc, a.col, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(arc, LV_OPA_COVER, LV_PART_MAIN);
        art_border(arc, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(arc, 0, LV_PART_MAIN);
        lv_obj_clear_flag(arc, LV_OBJ_FLAG_SCROLLABLE);
        art_align(arc, LV_ALIGN_TOP_MID, a.x, a.y);
    }

    // Dot for legit AP
    lv_obj_t *d1 = lv_obj_create(tile);
    art_size(d1, 8, 8);
    art_radius(d1, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(d1, legit, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(d1, LV_OPA_COVER, LV_PART_MAIN);
    art_border(d1, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(d1, 0, LV_PART_MAIN);
    lv_obj_clear_flag(d1, LV_OBJ_FLAG_SCROLLABLE);
    art_align(d1, LV_ALIGN_TOP_MID, -24, 68);

    // Dot for rogue AP
    lv_obj_t *d2 = lv_obj_create(tile);
    art_size(d2, 8, 8);
    art_radius(d2, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(d2, rogue, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(d2, LV_OPA_COVER, LV_PART_MAIN);
    art_border(d2, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(d2, 0, LV_PART_MAIN);
    lv_obj_clear_flag(d2, LV_OBJ_FLAG_SCROLLABLE);
    art_align(d2, LV_ALIGN_TOP_MID, 12, 78);

    // Small "=" badge between the two APs to suggest "same name, different AP"
    for (int i = 0; i < 2; i++) {
        lv_obj_t *eq = lv_obj_create(tile);
        art_size(eq, 12, 3);
        art_radius(eq, 1, LV_PART_MAIN);
        lv_obj_set_style_bg_color(eq, shared, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(eq, LV_OPA_COVER, LV_PART_MAIN);
        art_border(eq, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(eq, 0, LV_PART_MAIN);
        lv_obj_clear_flag(eq, LV_OBJ_FLAG_SCROLLABLE);
        art_align(eq, LV_ALIGN_TOP_MID, -6, 56 + i * 7);
    }
}

// Flock -- camera silhouette (rectangular body + circular lens) to represent
// surveillance cameras and drones detected by OUI/name matching.


// Lower-left: microSD card — rounded body with a chamfered top-left corner and
// a row of gold contact pins. For the USB Mass Storage card-reader tool.
// Lower-left: microSD card — slimmer body than a full-size SD card, eight
// gold contact pins (the microSD pin count), and a small notch carved out of
// the lower-left edge as the distinguishing microSD silhouette feature.
static void draw_microsd_icon(lv_obj_t *tile)
{
    // Card body — narrower and a touch darker than the previous SD-ish slab.
    lv_obj_t *card = lv_obj_create(tile);
    art_size(card, 60, 88);
    art_radius(card, 6, LV_PART_MAIN);
    lv_obj_set_style_bg_color(card, lv_color_make(0x2A, 0x3A, 0x55), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(card, lv_color_make(0x7A, 0x90, 0xBA), LV_PART_MAIN);
    art_border(card, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(card, 0, LV_PART_MAIN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    // 180-wide tile → card spans x=60..120; top edge at y=24
    art_align(card, LV_ALIGN_TOP_MID, 0, 24);

    // Chamfered top-left corner — a tile-coloured square rotated 45° about
    // its own centre, positioned over the card's corner.
    lv_obj_t *chamfer = lv_obj_create(tile);
    art_size(chamfer, 30, 30);
    art_radius(chamfer, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(chamfer, lv_color_make(0x11, 0x11, 0x11), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(chamfer, LV_OPA_COVER, LV_PART_MAIN);
    art_border(chamfer, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(chamfer, 0, LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_x(chamfer, art_px(15), LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(chamfer, art_px(15), LV_PART_MAIN);
    lv_obj_set_style_transform_rotation(chamfer, 450, LV_PART_MAIN);
    lv_obj_clear_flag(chamfer, LV_OBJ_FLAG_SCROLLABLE);
    // Centre the 30x30 square on the card's top-left corner (60, 24)
    art_align(chamfer, LV_ALIGN_TOP_LEFT, 45, 9);

    // Eight gold contact pins — the microSD card layout (vs the nine of an
    // SD card). Pins centred under the chamfer.
    for (int i = 0; i < 8; i++) {
        lv_obj_t *pin = lv_obj_create(tile);
        art_size(pin, 4, 18);
        art_radius(pin, 1, LV_PART_MAIN);
        lv_obj_set_style_bg_color(pin, lv_color_make(0xD4, 0xAF, 0x37), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(pin, LV_OPA_COVER, LV_PART_MAIN);
        art_border(pin, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(pin, 0, LV_PART_MAIN);
        lv_obj_clear_flag(pin, LV_OBJ_FLAG_SCROLLABLE);
        // Pin centres at offsets -21 .. +21 in steps of 6 from tile centre
        art_align(pin, LV_ALIGN_TOP_MID, -21 + i * 6, 50);
    }

    // The microSD-defining notch on the lower-left edge — tile-coloured
    // rectangle that overlaps the card border to carve a small chunk out.
    lv_obj_t *notch = lv_obj_create(tile);
    art_size(notch, 6, 8);
    art_radius(notch, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(notch, lv_color_make(0x11, 0x11, 0x11), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(notch, LV_OPA_COVER, LV_PART_MAIN);
    art_border(notch, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(notch, 0, LV_PART_MAIN);
    lv_obj_clear_flag(notch, LV_OBJ_FLAG_SCROLLABLE);
    // Left edge of card is at x=60; place the notch straddling it so a few
    // px of card disappear (the rest of the notch sits over the tile bg).
    art_align(notch, LV_ALIGN_TOP_LEFT, 57, 88);
}

// Pager -- iconic yellow plastic body, wide green LCD across the top,
// and a control row below it: two rectangular keys each with a coloured
// LED indicator dot at the top (green and red), then a 4-way directional
// pad made of four separate rounded keys around a centre circle.
static void draw_pager_icon(lv_obj_t *tile)
{
    lv_color_t body_yellow = lv_color_make(0xFF, 0xCC, 0x33);
    lv_color_t body_shade  = lv_color_make(0xCC, 0x99, 0x22);
    lv_color_t btn_face    = lv_color_make(0x10, 0x10, 0x10);
    lv_color_t btn_edge    = lv_color_make(0x44, 0x44, 0x44);
    lv_color_t dpad_face   = lv_color_make(0x28, 0x28, 0x28);
    lv_color_t dpad_edge   = lv_color_make(0x55, 0x55, 0x55);

    // Yellow body -- body spans y=20..116 in tile coords
    lv_obj_t *body = lv_obj_create(tile);
    art_size(body, 116, 96);
    art_radius(body, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(body, body_yellow, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(body, body_shade, LV_PART_MAIN);
    art_border(body, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(body, 0, LV_PART_MAIN);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    art_align(body, LV_ALIGN_TOP_MID, 0, 20);

    // Green LCD display
    lv_obj_t *lcd = lv_obj_create(tile);
    art_size(lcd, 96, 30);
    art_radius(lcd, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(lcd, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(lcd, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(lcd, lv_color_make(0x00, 0x77, 0x33), LV_PART_MAIN);
    art_border(lcd, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(lcd, 0, LV_PART_MAIN);
    lv_obj_clear_flag(lcd, LV_OBJ_FLAG_SCROLLABLE);
    art_align(lcd, LV_ALIGN_TOP_MID, 0, 28);

    // Two darker bands standing in for pager message text
    for (int row = 0; row < 2; row++) {
        lv_obj_t *line = lv_obj_create(tile);
        art_size(line, 72, 3);
        art_radius(line, 1, LV_PART_MAIN);
        lv_obj_set_style_bg_color(line, lv_color_make(0x00, 0x55, 0x22), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, LV_PART_MAIN);
        art_border(line, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(line, 0, LV_PART_MAIN);
        lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);
        art_align(line, LV_ALIGN_TOP_MID, 0, 35 + row * 9);
    }

    // ---- Control row ----
    // Left side: green and red action buttons.  Each is an 18x18 rounded-rect
    // key with a small oval LED indicator pill near the top, matching the
    // physical Motorola Advisor indicator lights.

    // Green action button
    lv_obj_t *gbtn = lv_obj_create(tile);
    art_size(gbtn, 18, 18);
    art_radius(gbtn, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(gbtn, btn_face, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(gbtn, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(gbtn, btn_edge, LV_PART_MAIN);
    art_border(gbtn, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(gbtn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(gbtn, LV_OBJ_FLAG_SCROLLABLE);
    art_align(gbtn, LV_ALIGN_TOP_MID, -38, 76);

    lv_obj_t *gled = lv_obj_create(gbtn);
    art_size(gled, 8, 5);
    art_radius(gled, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(gled, lv_color_make(0x22, 0xFF, 0x44), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(gled, LV_OPA_COVER, LV_PART_MAIN);
    art_border(gled, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(gled, 0, LV_PART_MAIN);
    lv_obj_clear_flag(gled, LV_OBJ_FLAG_SCROLLABLE);
    art_align(gled, LV_ALIGN_TOP_MID, 0, 3);

    // Red action button
    lv_obj_t *rbtn = lv_obj_create(tile);
    art_size(rbtn, 18, 18);
    art_radius(rbtn, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(rbtn, btn_face, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(rbtn, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(rbtn, btn_edge, LV_PART_MAIN);
    art_border(rbtn, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(rbtn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(rbtn, LV_OBJ_FLAG_SCROLLABLE);
    art_align(rbtn, LV_ALIGN_TOP_MID, -18, 76);

    lv_obj_t *rled = lv_obj_create(rbtn);
    art_size(rled, 8, 5);
    art_radius(rled, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(rled, lv_color_make(0xFF, 0x22, 0x22), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(rled, LV_OPA_COVER, LV_PART_MAIN);
    art_border(rled, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(rled, 0, LV_PART_MAIN);
    lv_obj_clear_flag(rled, LV_OBJ_FLAG_SCROLLABLE);
    art_align(rled, LV_ALIGN_TOP_MID, 0, 3);

    // Right side: Advisor-style 4-way directional pad.
    // Four separate rounded keys with a 2 px gap between each arm and the
    // centre circle.  D-pad geometric centre sits at tile (+30, 87).
    //
    // Geometry (tile TOP_MID relative, y from tile top):
    //   up    align(+30, 73) size(12, 8)  bottom at 81
    //   ctr   align(+30, 83) size( 8, 8)  top 83, bot 91   <-- 2 px gaps
    //   down  align(+30, 93) size(12, 8)  top  at 93
    //   left  align(+20, 81) size( 8,12)  right at tile+24  <-- 2 px to ctr
    //   right align(+40, 81) size( 8,12)  left  at tile+36  <-- 2 px from ctr
    struct { int x, y, w, h; } dp_keys[4] = {
        { 30, 73, 12,  8 },
        { 30, 93, 12,  8 },
        { 20, 81,  8, 12 },
        { 40, 81,  8, 12 },
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *key = lv_obj_create(tile);
        art_size(key, dp_keys[i].w, dp_keys[i].h);
        art_radius(key, 2, LV_PART_MAIN);
        lv_obj_set_style_bg_color(key, dpad_face, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(key, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_border_color(key, dpad_edge, LV_PART_MAIN);
        art_border(key, 1, LV_PART_MAIN);
        lv_obj_set_style_pad_all(key, 0, LV_PART_MAIN);
        lv_obj_clear_flag(key, LV_OBJ_FLAG_SCROLLABLE);
        art_align(key, LV_ALIGN_TOP_MID, dp_keys[i].x, dp_keys[i].y);
    }

    // Centre circle (OK / select key)
    lv_obj_t *dp_ctr = lv_obj_create(tile);
    art_size(dp_ctr, 8, 8);
    art_radius(dp_ctr, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(dp_ctr, lv_color_make(0x44, 0x44, 0x44), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(dp_ctr, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(dp_ctr, lv_color_make(0x66, 0x66, 0x66), LV_PART_MAIN);
    art_border(dp_ctr, 1, LV_PART_MAIN);
    lv_obj_set_style_pad_all(dp_ctr, 0, LV_PART_MAIN);
    lv_obj_clear_flag(dp_ctr, LV_OBJ_FLAG_SCROLLABLE);
    art_align(dp_ctr, LV_ALIGN_TOP_MID, 30, 83);
}



// Lower-right: Mouse — rounded body with a button-divider line and scroll wheel
static void draw_mouse_icon(lv_obj_t *tile)
{
    // Mouse body — rounded, taller than wide
    lv_obj_t *body = lv_obj_create(tile);
    art_size(body, 62, 92);
    art_radius(body, 30, LV_PART_MAIN);
    lv_obj_set_style_bg_color(body, lv_color_make(0xCC, 0xCC, 0xCC), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(body, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    art_border(body, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(body, 0, LV_PART_MAIN);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    art_align(body, LV_ALIGN_TOP_MID, 0, 26);

    // Vertical divider separating the two top buttons
    lv_obj_t *divider = lv_obj_create(tile);
    art_size(divider, 2, 32);
    lv_obj_set_style_bg_color(divider, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(divider, LV_OPA_COVER, LV_PART_MAIN);
    art_border(divider, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(divider, 0, LV_PART_MAIN);
    lv_obj_clear_flag(divider, LV_OBJ_FLAG_SCROLLABLE);
    art_align(divider, LV_ALIGN_TOP_MID, 0, 30);

    // Scroll wheel
    lv_obj_t *wheel = lv_obj_create(tile);
    art_size(wheel, 8, 16);
    art_radius(wheel, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(wheel, lv_color_make(0x55, 0x55, 0x55), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(wheel, LV_OPA_COVER, LV_PART_MAIN);
    art_border(wheel, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(wheel, 0, LV_PART_MAIN);
    lv_obj_clear_flag(wheel, LV_OBJ_FLAG_SCROLLABLE);
    art_align(wheel, LV_ALIGN_TOP_MID, 0, 42);
}



// Helper icone: rettangolo/cerchio pieno (filled) o solo bordo.
static lv_obj_t *ic_shape(lv_obj_t *par, int w, int h, int radius, bool filled,
                          lv_color_t col, lv_align_t al, int xo, int yo)
{
    lv_obj_t *o = lv_obj_create(par);
    art_size(o, w, h);
    art_radius(o, radius, LV_PART_MAIN);
    lv_obj_set_style_pad_all(o, 0, LV_PART_MAIN);
    art_border(o, filled ? 0 : 4, LV_PART_MAIN);
    if (filled) {
        lv_obj_set_style_bg_color(o, col, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
    } else {
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_color(o, col, LV_PART_MAIN);
    }
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    art_align(o, al, xo, yo);
    return o;
}

static void draw_mic_icon(lv_obj_t *tile)   // microfono
{
    lv_color_t col = lv_color_make(0xE0, 0x5A, 0x5A);
    ic_shape(tile, 40, 66, 20, true, col, LV_ALIGN_TOP_MID, 0, 40);   // capsula
    ic_shape(tile, 10, 24, 4,  true, col, LV_ALIGN_TOP_MID, 0, 110);  // stelo
    ic_shape(tile, 56, 10, 5,  true, col, LV_ALIGN_TOP_MID, 0, 132);  // base
}

static void draw_panel_icon(lv_obj_t *tile) // finestra/dashboard
{
    lv_color_t col = lv_color_make(0x00, 0xCC, 0x66);
    lv_obj_t *win = ic_shape(tile, 104, 84, 10, false, col, LV_ALIGN_TOP_MID, 0, 46);
    ic_shape(win, 92, 20, 4, true, col, LV_ALIGN_TOP_MID,  0, 0);    // barra titolo
    ic_shape(win, 66, 8,  4, true, col, LV_ALIGN_TOP_LEFT, 4, 30);   // riga
    ic_shape(win, 44, 8,  4, true, col, LV_ALIGN_TOP_LEFT, 4, 46);   // riga
}



// Unified Scanner — a mini results panel: a dark display holding three neon
// signal rows (the flagged devices) with a bright green scan line sweeping
// across. Reads as "live list of detections", not a cold-war radar scope.
static void draw_scanner_icon(lv_obj_t *tile)
{
    lv_obj_t *panel = lv_obj_create(tile);
    art_size(panel, 108, 96);
    art_radius(panel, 14, LV_PART_MAIN);
    lv_obj_set_style_bg_color(panel, lv_color_make(0x08, 0x0A, 0x08), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_color(panel, lv_color_make(0x2c, 0xa0, 0x60), LV_PART_MAIN);
    art_border(panel, 2, LV_PART_MAIN);
    lv_obj_set_style_pad_all(panel, 0, LV_PART_MAIN);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    art_align(panel, LV_ALIGN_TOP_MID, 0, 30);

    const lv_color_t rowc[3] = {
        lv_color_make(0xFF, 0x33, 0x55),   // AirTag red
        lv_color_make(0xFF, 0x8C, 0x1A),   // Flipper orange
        lv_color_make(0xB2, 0x66, 0xFF),   // Flock violet
    };
    const int roww[3] = { 74, 58, 66 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *r = lv_obj_create(panel);
        art_size(r, roww[i], 10);
        art_radius(r, 5, LV_PART_MAIN);
        lv_obj_set_style_bg_color(r, rowc[i], LV_PART_MAIN);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_MAIN);
        art_border(r, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(r, 0, LV_PART_MAIN);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        art_align(r, LV_ALIGN_TOP_LEFT, 12, 16 + i * 22);
    }

    // Bright scan line sweeping down the panel.
    lv_obj_t *scan = lv_obj_create(panel);
    art_size(scan, 92, 3);
    art_radius(scan, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(scan, lv_color_make(0x66, 0xFF, 0xAA), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(scan, LV_OPA_90, LV_PART_MAIN);
    art_border(scan, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(scan, 0, LV_PART_MAIN);
    lv_obj_clear_flag(scan, LV_OBJ_FLAG_SCROLLABLE);
    art_align(scan, LV_ALIGN_TOP_MID, 0, 48);
}

// Task manager — a battery outline with a kill "×" over it, amber. Reads as
// "stop things to save power".
static void draw_taskmgr_icon(lv_obj_t *tile)
{
    lv_color_t c = lv_color_make(0xFF, 0x9A, 0x33);
    lv_obj_t *body = lv_obj_create(tile);          // battery body
    art_size(body, 104, 60);
    art_radius(body, 12, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_border_color(body, c, LV_PART_MAIN);
    art_border(body, 5, LV_PART_MAIN);
    lv_obj_set_style_pad_all(body, 0, LV_PART_MAIN);
    lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    art_align(body, LV_ALIGN_TOP_MID, -6, 56);
    lv_obj_t *nub = lv_obj_create(tile);           // + terminal
    art_size(nub, 10, 26);
    art_radius(nub, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(nub, c, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, LV_PART_MAIN);
    art_border(nub, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(nub, 0, LV_PART_MAIN);
    lv_obj_clear_flag(nub, LV_OBJ_FLAG_SCROLLABLE);
    art_align(nub, LV_ALIGN_TOP_MID, 52, 73);
    // kill "×" inside
    for (int i = 0; i < 2; i++) {
        lv_obj_t *bar = lv_obj_create(tile);
        art_size(bar, 44, 6);
        art_radius(bar, 3, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bar, lv_color_make(0xFF, 0x44, 0x44), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
        art_border(bar, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(bar, 0, LV_PART_MAIN);
        lv_obj_set_style_transform_rotation(bar, i == 0 ? 450 : -450, LV_PART_MAIN);
        lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
        art_align(bar, LV_ALIGN_TOP_MID, -6, 83);
    }
}

// by a bridge, with short temples. Blue to read as "Meta".


// Threat Radar — concentric sweep rings with a single red blip, evoking a
// radar scope. Rings are transparent circles with a green border; the blip is
// a contact riding a ring, the spoke a faint sweep line.
static void draw_radar_icon(lv_obj_t *tile)
{
    lv_color_t green = lv_color_make(0x22, 0xDD, 0x66);
    const int rings[3] = { 96, 64, 32 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *r = lv_obj_create(tile);
        art_size(r, rings[i], rings[i]);
        art_radius(r, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_color(r, green, LV_PART_MAIN);
        art_border(r, 2, LV_PART_MAIN);
        lv_obj_set_style_pad_all(r, 0, LV_PART_MAIN);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        art_align(r, LV_ALIGN_TOP_MID, 0, 30 + (96 - rings[i]) / 2);
    }
    lv_obj_t *spoke = lv_obj_create(tile);
    art_size(spoke, 3, 48);
    art_radius(spoke, 2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(spoke, green, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(spoke, LV_OPA_70, LV_PART_MAIN);
    art_border(spoke, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(spoke, 0, LV_PART_MAIN);
    lv_obj_clear_flag(spoke, LV_OBJ_FLAG_SCROLLABLE);
    art_align(spoke, LV_ALIGN_TOP_MID, 18, 34);

    lv_obj_t *blip = lv_obj_create(tile);
    art_size(blip, 14, 14);
    art_radius(blip, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_color(blip, lv_color_make(0xFF, 0x33, 0x33), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(blip, LV_OPA_COVER, LV_PART_MAIN);
    art_border(blip, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(blip, 0, LV_PART_MAIN);
    lv_obj_clear_flag(blip, LV_OBJ_FLAG_SCROLLABLE);
    art_align(blip, LV_ALIGN_TOP_MID, 28, 44);
}

// Handshake capture — signal rings with a captured packet dropping out (orange).
static void draw_handshake_icon(lv_obj_t *tile)
{
    lv_color_t o = lv_color_make(0xff, 0x8c, 0x1a);
    const int d[3] = { 96, 66, 36 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *a = lv_obj_create(tile);
        art_size(a, d[i], d[i]);
        art_radius(a, LV_RADIUS_CIRCLE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(a, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_color(a, o, LV_PART_MAIN);
        art_border(a, 3, LV_PART_MAIN);
        lv_obj_set_style_pad_all(a, 0, LV_PART_MAIN);
        lv_obj_clear_flag(a, LV_OBJ_FLAG_SCROLLABLE);
        art_align(a, LV_ALIGN_TOP_MID, 0, 30 + (96 - d[i]) / 2);
    }
    lv_obj_t *pkt = lv_obj_create(tile);
    art_size(pkt, 22, 16);
    art_radius(pkt, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(pkt, o, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(pkt, LV_OPA_COVER, LV_PART_MAIN);
    art_border(pkt, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(pkt, 0, LV_PART_MAIN);
    lv_obj_clear_flag(pkt, LV_OBJ_FLAG_SCROLLABLE);
    art_align(pkt, LV_ALIGN_TOP_MID, 0, 124);
}

// Cameras -- camera silhouette (body + lens + mount) with a small green WiFi
// glyph, for the live surveillance-camera scanner (WiFi + BLE). Distinct from
// the Flock detector tile by the green "networked scan" glyph.


// Deauth -- red WiFi glyph over a burst of red "packets", for the dedicated
// deauthentication transmitter.
static void draw_deauth_icon(lv_obj_t *tile)
{
    lv_color_t red = lv_color_make(0xE0, 0x33, 0x33);

    lv_obj_t *w = lv_label_create(tile);
    lv_obj_set_style_text_color(w, red, LV_PART_MAIN);
    lv_obj_set_style_text_font(w, art_font(art_px(45)), LV_PART_MAIN);
    lv_label_set_text(w, LV_SYMBOL_WIFI);
    art_align(w, LV_ALIGN_TOP_MID, 0, 40);

    const int xs[5] = { -40, -20, 0, 20, 40 };
    for (int i = 0; i < 5; i++) {
        lv_obj_t *p = lv_obj_create(tile);
        art_size(p, 14, 10);
        art_radius(p, 2, LV_PART_MAIN);
        lv_obj_set_style_bg_color(p, red, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(p, (i == 2) ? LV_OPA_COVER : LV_OPA_50, LV_PART_MAIN);
        art_border(p, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(p, 0, LV_PART_MAIN);
        lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
        art_align(p, LV_ALIGN_TOP_MID, xs[i], 120);
    }
}

// Waterfall -- cascata di righe colorate (blu->rosso, palette ESP32-DIV) per
// l'Analizzatore Banda FFT (port identico del waterfall del Marauder C5).


// ESP-NOW — two peer nodes joined by a link, in the same teal the ESP-NOW
// screen uses. Conveys "two devices talking directly" at a glance.
static void draw_espnow_icon(lv_obj_t *tile)
{
    lv_color_t teal = lv_color_make(0x33, 0xDD, 0xAA);
    int cy = 78;
    // Left + right nodes.
    for (int i = 0; i < 2; i++) {
        lv_obj_t *node = lv_obj_create(tile);
        art_size(node, 34, 34);
        art_radius(node, 8, LV_PART_MAIN);
        lv_obj_set_style_bg_color(node, teal, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(node, LV_OPA_COVER, LV_PART_MAIN);
        art_border(node, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(node, 0, LV_PART_MAIN);
        lv_obj_clear_flag(node, LV_OBJ_FLAG_SCROLLABLE);
        art_align(node, LV_ALIGN_TOP_MID, i == 0 ? -46 : 46, cy);
    }
    // Link bar between them.
    lv_obj_t *link = lv_obj_create(tile);
    art_size(link, 58, 8);
    art_radius(link, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(link, teal, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(link, LV_OPA_COVER, LV_PART_MAIN);
    art_border(link, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(link, 0, LV_PART_MAIN);
    lv_obj_clear_flag(link, LV_OBJ_FLAG_SCROLLABLE);
    art_align(link, LV_ALIGN_TOP_MID, 0, cy + 13);
}

// Auto / find-my-car — folded map (green + blue/yellow roads) with a red pin,
// drawn as cheap boxes. A full-colour ARGB8888 image here froze the menu on
// scroll (the heavy blit tripped the task watchdog), so it's box-art like the
// other tiles.


template<int Scale> static const lv_point_precise_t* time_icon_hands(){
    static const lv_point_precise_t points[]={
        {art_px_at(41,Scale),art_px_at(16,Scale)},
        {art_px_at(41,Scale),art_px_at(41,Scale)},
        {art_px_at(62,Scale),art_px_at(53,Scale)}};
    return points;
}
static void draw_time_icon(lv_obj_t* canvas){
    auto* face=lv_obj_create(canvas);art_size(face,88,88);art_align(face,LV_ALIGN_TOP_MID,0,24);
    lv_obj_set_style_radius(face,LV_RADIUS_CIRCLE,0);lv_obj_set_style_bg_color(face,lv_color_hex(0x101b25),0);
    lv_obj_set_style_border_color(face,lv_color_hex(0x65caff),0);art_border(face,3,0);
    lv_obj_set_style_pad_all(face,0,0);lv_obj_clear_flag(face,LV_OBJ_FLAG_SCROLLABLE);
    // LVGL retains the points pointer, so each scale has immutable storage.
    const auto* points=time_icon_hands<ART_FULL_SCALE>();
    switch(art_scale){
        case layout_shortcut_art_scale(ShortcutGrid::Grid2x2):points=time_icon_hands<layout_shortcut_art_scale(ShortcutGrid::Grid2x2)>();break;
        case layout_shortcut_art_scale(ShortcutGrid::Grid3x2):points=time_icon_hands<layout_shortcut_art_scale(ShortcutGrid::Grid3x2)>();break;
        case layout_shortcut_art_scale(ShortcutGrid::Grid3x3):points=time_icon_hands<layout_shortcut_art_scale(ShortcutGrid::Grid3x3)>();break;
        case layout_shortcut_art_scale(ShortcutGrid::Grid4x3):points=time_icon_hands<layout_shortcut_art_scale(ShortcutGrid::Grid4x3)>();break;
        case ART_DENSE_SCALE:points=time_icon_hands<ART_DENSE_SCALE>();break;
        case ART_SMALL_SCALE:points=time_icon_hands<ART_SMALL_SCALE>();break;
        case 64:points=time_icon_hands<64>();break;
    }
    auto* hand=lv_line_create(face);lv_line_set_points(hand,points,3);lv_obj_set_style_line_color(hand,lv_color_white(),0);
    lv_obj_set_style_line_width(hand,art_thickness(4),0);lv_obj_set_style_line_rounded(hand,true,0);
}

// Cache existing tile objects by stable config label; moving/hiding preserves
// every original event handler, icon and service lifecycle.
static lv_obj_t* layout_tiles[LAYOUT_TOOL_COUNT]={};
static lv_obj_t* recent_tools_tile=nullptr;
static lv_obj_t* layout_manager_tile=nullptr;
static lv_obj_t* tools_manager_tile=nullptr;
static lv_obj_t* task_manager_tile=nullptr;
static lv_obj_t* diagnostics_tile=nullptr;
static lv_obj_t* sd_manager_tile=nullptr;
static lv_obj_t* memory_details_tile=nullptr;
#ifdef TWATCH_ADDON_SDK
namespace {
struct AddonTile {std::string ref,name;lv_obj_t* tile=nullptr;bool runnable=false;};
std::vector<AddonTile> addon_tiles;
lv_obj_t* manager_tile=nullptr;
}
#endif
namespace {
// Only user-opened tools are counted. Keep counts and recency on the UI
// owner; no timers, background task, SD/NVS writes or persisted numeric IDs.
constexpr unsigned usage_tools_manager=TOOL_CATALOG_COUNT;
constexpr unsigned usage_addon_manager=TOOL_CATALOG_COUNT+1;
// Settings is a built-in system destination and must remain available.
constexpr unsigned usage_settings=TOOL_CATALOG_COUNT+2;
constexpr unsigned usage_addon_base=TOOL_CATALOG_COUNT+3;
#ifdef TWATCH_ADDON_SDK
constexpr unsigned usage_capacity=usage_addon_base+LAYOUT_ADDON_MAX;
std::vector<std::string> recent_addons; // actual references only; bounded
#else
constexpr unsigned usage_capacity=usage_addon_base;
#endif
RecentToolsUsage<usage_capacity> recent_usage;
lv_obj_t* recent_screen=nullptr;
bool recent_return_shortcuts=false;
uint8_t recent_cycle_ids[6]{},recent_cycle_count=0,recent_cycle_pos=0;
#ifdef TWATCH_ADDON_SDK
lv_obj_t* recent_cycle_home=nullptr;
bool recent_addon_back_pending=false,recent_addon_return_ready=false;
#endif

bool recent_item(unsigned id,RecentToolItem& out){
    if(id<TOOL_CATALOG_COUNT){
        if(id==unsigned(ToolId::Recent)||!tool_catalog_available(id))return false;
        auto* e=tool_catalog_entry(id);
        out={id,e->reference,e->label,e->parent,recent_usage.count(id)};return true;
    }
    if(id==usage_settings){
        out={id,"Settings","Settings",nullptr,recent_usage.count(id)};return true;
    }
    if(id==usage_tools_manager&&tools_manager_tile){
        out={id,"Tools Manager","Tools Manager",nullptr,recent_usage.count(id)};return true;
    }
#ifdef TWATCH_ADDON_SDK
    if(id==usage_addon_manager&&manager_tile&&addon_sdk_enabled()){
        out={id,"Add-on Manager","Add-on Manager",nullptr,recent_usage.count(id)};return true;
    }
    if(id>=usage_addon_base&&id-usage_addon_base<recent_addons.size()){
        const auto& ref=recent_addons[id-usage_addon_base];
        for(auto& t:addon_tiles)if(t.ref==ref&&t.tile&&t.runnable&&tool_policy_enabled(t.ref.c_str())){
            out={id,t.ref.c_str(),t.name.c_str(),nullptr,recent_usage.count(id)};return true;
        }
    }
#endif
    return false;
}
#ifdef TWATCH_ADDON_SDK
void recent_note_addon(const std::string& ref){
    unsigned slot=0;
    for(;slot<recent_addons.size();++slot)if(recent_addons[slot]==ref)break;
    if(slot==recent_addons.size()){
        if(slot<LAYOUT_ADDON_MAX)recent_addons.push_back(ref);
        else{
            slot=0;
            for(unsigned i=1;i<recent_addons.size();++i)
                if(recent_usage.stamp(usage_addon_base+i)<recent_usage.stamp(usage_addon_base+slot))slot=i;
            recent_usage.clear(usage_addon_base+slot);recent_addons[slot]=ref;
        }
    }
    recent_usage.record(usage_addon_base+slot);
}
#endif
void recent_open(unsigned id){
    RecentToolItem item{};if(!recent_item(id,item))return;
    if(id==usage_settings){
        tool_launch_set_origin(ToolLaunchOrigin::Recent);
        settings_screen_launch();
        return;
    }
    if(id<TOOL_CATALOG_COUNT){tool_catalog_open(id);return;}
    lv_obj_t* target=id==usage_tools_manager?tools_manager_tile:nullptr;
#ifdef TWATCH_ADDON_SDK
    if(id==usage_addon_manager)target=manager_tile;
    else if(id>=usage_addon_base)
        for(auto& t:addon_tiles)if(t.ref==item.reference){target=t.tile;break;}
#endif
    if(target){
        tool_launch_set_origin(ToolLaunchOrigin::Recent);
        lv_obj_send_event(target,LV_EVENT_CLICKED,nullptr);
        if(lv_screen_active()==recent_screen)tool_launch_clear();
    }
}
void tool_art(lv_obj_t* tile,const char* name,bool small,int custom_scale=0);
void render_recent(){
    if(!recent_screen){
        recent_screen=owned_screen_create("Recent Tools","Recent Tools");
        lv_obj_set_style_bg_color(recent_screen,lv_color_black(),0);
        lv_obj_set_style_border_width(recent_screen,0,0);
        lv_obj_set_style_pad_all(recent_screen,0,0);
        lv_obj_clear_flag(recent_screen,LV_OBJ_FLAG_SCROLLABLE);
    }
    lv_obj_clean(recent_screen);
    auto title=[&](const char* text,int y,const lv_font_t* font,lv_color_t color){
        auto* label=lv_label_create(recent_screen);lv_label_set_text(label,text);
        lv_obj_set_style_text_font(label,font,0);lv_obj_set_style_text_color(label,color,0);
        lv_obj_align(label,LV_ALIGN_TOP_MID,0,y);
    };
    title("RECENT TOOLS",18,&lv_font_montserrat_20,lv_color_hex(0x00cc88));
    const auto view=recent_tools_view();
    auto section=[&](const char* text,const RecentToolItem* entries,unsigned count,int y){
        title(text,y,&lv_font_montserrat_16,lv_color_hex(0x65caff));
        if(!count){title("No tools yet",y+55,&lv_font_montserrat_16,lv_color_hex(0x999999));return;}
        for(unsigned i=0;i<count;++i){
            const auto& item=entries[i];auto* tile=make_tile(recent_screen,item.label);
            // 112 x 86 vs the normal 180 x 128 tile. Safe 3-column rectangle.
            lv_obj_set_size(tile,112,86);lv_obj_set_style_radius(tile,9,0);
            lv_obj_set_pos(tile,29+(i%3)*120,y+24+(i/3)*92);
            auto* label=lv_obj_get_child(tile,0);lv_obj_set_width(label,108);
            lv_obj_set_style_text_font(label,&lv_font_montserrat_14,0);
            lv_label_set_long_mode(label,LV_LABEL_LONG_WRAP);
            lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
            lv_obj_align(label,LV_ALIGN_BOTTOM_MID,0,-5);
            if(gps_tool_icon_create(tile,item.id,true))tile_icons_passthrough(tile);
            else tool_art(tile,item.parent?item.parent:item.label,true);
            lv_obj_add_event_cb(tile,[](lv_event_t* e){
                recent_open(unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e))));
            },LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(item.id)));
        }
    };
    section("LAST OPENED",view.recent,view.recent_count,48);
    section("MOST OPENED",view.frequent,view.frequent_count,252);
    lv_screen_load(recent_screen);
}
lv_obj_t* favorites_screen=nullptr;
lv_obj_t* favorites_editor=nullptr;
unsigned favorite_page=0;
unsigned favorite_page_capacity(){return layout_shortcut_capacity(layout_config().shortcut_grid);}
bool favorite_legacy=true, favorite_forward_left=true;
struct Favorite {lv_obj_t* tile;const char* name;int catalog;Favorite(lv_obj_t* t,const char* n,int id=-1):tile(t),name(n),catalog(id){}};
std::vector<Favorite> visible_favorites;

// Fallback glyphs for roots without dedicated artwork and installed add-ons.
const char* compact_symbol(const char* name){
    if(!strcmp(name,"Time Tools")||!strcmp(name,"Pager"))return LV_SYMBOL_BELL;
    if(!strcmp(name,"Recent Tools"))return LV_SYMBOL_REFRESH;
    if(!strcmp(name,"Settings")||!strcmp(name,"Tools Manager")||!strcmp(name,"Layout Manager")||!strcmp(name,"Task Manager"))return LV_SYMBOL_SETTINGS;
    if(!strcmp(name,"Add-on Manager"))return LV_SYMBOL_DIRECTORY;
    if(!strcmp(name,"Memory Details"))return LV_SYMBOL_LIST;
    if(!strcmp(name,"WiFi")||!strcmp(name,"Scanner")||!strcmp(name,"WiFi Audit")||!strcmp(name,"WiFi Networks / LAN")||!strcmp(name,"WiFi Network Diagnostics"))return LV_SYMBOL_WIFI;
    if(!strcmp(name,"SD Manager"))return LV_SYMBOL_SD_CARD;
    if(!strcmp(name,"Mouse")||!strcmp(name,"BLE Audit")||!strcmp(name,"Bluetooth"))return LV_SYMBOL_BLUETOOTH;
    if(!strcmp(name,"Mic Rec")||!strcmp(name,"Assist"))return LV_SYMBOL_AUDIO;
    if(!strcmp(name,"GPS"))return LV_SYMBOL_GPS;
    if(!strcmp(name,"Pwn")||!strcmp(name,"Evil Twin")||!strcmp(name,"Deauth")||!strcmp(name,"WPA3 SAE"))return LV_SYMBOL_WARNING;
    if(!strcmp(name,"API Tools"))return LV_SYMBOL_WIFI;
    if(!strcmp(name,"ESP-NOW"))return LV_SYMBOL_REFRESH;
    if(!strcmp(name,"Panel"))return LV_SYMBOL_SETTINGS;

    return LV_SYMBOL_DIRECTORY;
}
const lv_image_dsc_t* compact_image(const char* name){
    struct Icon {const char* name;const lv_image_dsc_t* image;};
    static const Icon icons[]={
        {"BLE Spoof",&ic_rid},{"Meshtastic",&ic_lora},{"LoRa Radio",&ic_lora},{"SX1262 Sub-GHz Radio",&ic_sentinel},
        {"ARP MitM",&ic_arp},{"BLE Audit",&ic_bleaudit},{"NFC",&ic_mifare},
        {"Task Manager",&ic_task}};
    for(const auto& i:icons)if(!strcmp(name,i.name))return i.image;
    return nullptr;
}
void compact_art(lv_obj_t* tile,const char* name,bool small,int custom_scale=0){
    if(auto* image=compact_image(name)){
        auto* icon=lv_image_create(tile);lv_image_set_src(icon,image);
        const int scale=custom_scale?custom_scale:small?100:172;
        lv_image_set_scale(icon,scale);
        lv_obj_align(icon,LV_ALIGN_TOP_MID,0,custom_scale?art_px_at(26,scale)-(int(image->header.h)-art_px_at(image->header.h,scale))/2:small?-10:-1);
    }else{
        auto* icon=lv_label_create(tile);lv_label_set_text(icon,compact_symbol(name));
        lv_obj_set_style_text_color(icon,lv_color_hex(0x65caff),0);
        lv_obj_set_style_text_font(icon,custom_scale?art_font(art_px_at(76,custom_scale)):small?&lv_font_montserrat_24:&lv_font_montserrat_48,0);
        lv_obj_align(icon,LV_ALIGN_TOP_MID,0,custom_scale?art_px_at(28,custom_scale):small?9:11);
    }
}
// One artwork catalog for Tools, Favorites and Recent Tools. Child tools
// inherit their parent tool's artwork since they have no separate root tile.
// A shared, bounded cache: only complex immutable root art, three native
// sizes. No transformed bitmap, no network/SD data, no internal heap pixels.
constexpr size_t art_cache_budget=768*1024;
// Only these eleven complex roots have cache entries. Indexing by the
// complete tool catalog would waste static internal RAM for unused slots.
constexpr unsigned art_cache_roots=11;
tool_art_cache::Entry* art_cache[art_cache_roots][3]{};
uint8_t art_attempted[art_cache_roots]{};
size_t art_cache_bytes=0;
int art_cache_slot(int scale){return scale==ART_FULL_SCALE?0:scale==ART_SMALL_SCALE?1:scale==ART_DENSE_SCALE?2:-1;}
int art_cache_index(unsigned id){
    switch(static_cast<ToolId>(id)){
        case ToolId::Time:return 0;case ToolId::Scanner:return 1;
        case ToolId::WifiAudit:return 2;case ToolId::Analyze:return 3;
        case ToolId::Wardriver:return 4;case ToolId::Mouse:return 5;
        case ToolId::Sd:return 6;case ToolId::Pager:return 7;
        case ToolId::EspNow:return 8;case ToolId::Mic:return 9;
        case ToolId::Panel:return 10;default:return -1;
    }
}
bool cacheable_art(unsigned id){return id<TOOL_ROOT_COUNT&&art_cache_index(id)>=0;}
bool try_cached_art(lv_obj_t* tile,unsigned id,int scale){
    const int slot=art_cache_slot(scale);
    if(slot<0||id>=TOOL_ROOT_COUNT||!cacheable_art(id))return false;
    auto* entry=art_cache[art_cache_index(id)][slot];
    if(!entry)return false;
    tool_art_cache::image(tile,entry);return true;
}
bool cache_tile_art(lv_obj_t* tile,unsigned id,int scale){
    const int slot=art_cache_slot(scale);
    if(slot<0||id>=TOOL_ROOT_COUNT||!cacheable_art(id)||lv_obj_get_child_count(tile)!=2||
       lv_obj_has_flag(tile,LV_OBJ_FLAG_HIDDEN))return false;
    auto* canvas=lv_obj_get_child(tile,1);
    if(!canvas||!lv_obj_get_child_count(canvas)||lv_obj_get_width(canvas)!=art_px_at(180,scale))return false;
    const int index=art_cache_index(id);
    auto*& entry=art_cache[index][slot];
    if(!entry){
        const uint8_t bit=uint8_t(1u<<slot);
        if(art_attempted[index]&bit)return false;
        art_attempted[index]|=bit;
        entry=tool_art_cache::capture(canvas,art_cache_budget-art_cache_bytes,true);
        if(!entry)return true; // one attempted capture; never batch the next one
        art_cache_bytes+=entry->bytes;
    }
    // The label and tile click handler stay live; only decorations change.
    const auto offset=lv_obj_get_style_y(canvas,LV_PART_MAIN);
    lv_obj_set_y(tool_art_cache::image(tile,entry),offset);
    lv_obj_delete(canvas);
    return true;
}
void tool_art(lv_obj_t* tile,const char* name,bool small,int custom_scale){
    const unsigned id=unsigned(layout_tool_id(name));
    if(gps_tool_icon_create(tile,id,small))return;
    const int native_scale=custom_scale?custom_scale:small?ART_SMALL_SCALE:ART_FULL_SCALE;
    if(try_cached_art(tile,id,native_scale))return;
    ArtScaleScope scale(native_scale);
    const char* green_symbol=nullptr;
    switch(static_cast<ToolId>(id)){
        case ToolId::Time: draw_time_icon(art_canvas(tile));break;
        case ToolId::Scanner: draw_scanner_icon(art_canvas(tile));break;
        case ToolId::Wifi: draw_wifi_icon(art_canvas(tile));break;
        case ToolId::WifiAudit:
        case ToolId::Analyze: draw_analyzer_icon(art_canvas(tile));break;
        case ToolId::Wardriver: draw_radar_icon(art_canvas(tile));break;
        case ToolId::Mouse: draw_mouse_icon(art_canvas(tile));break;
        case ToolId::Sd: draw_microsd_icon(art_canvas(tile));break;
        case ToolId::Pager: draw_pager_icon(art_canvas(tile));break;
        case ToolId::BleSpoof: place_icon(art_canvas(tile),&ic_rid);break;
        case ToolId::Meshtastic:
        case ToolId::Lora: place_icon(art_canvas(tile),&ic_lora);break;
        case ToolId::SubGhz: place_icon(art_canvas(tile),&ic_sentinel);break;
        case ToolId::BleAudit: place_icon(art_canvas(tile),&ic_bleaudit);break;
        case ToolId::Nfc: place_icon(art_canvas(tile),&ic_mifare);break;
        case ToolId::TaskManager: place_icon(art_canvas(tile),&ic_task);break;
        case ToolId::SystemDiagnostics: green_symbol=LV_SYMBOL_LIST;break;
        case ToolId::EspNow: draw_espnow_icon(art_canvas(tile));break;
        case ToolId::Bluetooth:
        case ToolId::Gps:
        case ToolId::DateTime:
        case ToolId::Api: compact_art(art_canvas(tile),name,small,custom_scale);break;
        case ToolId::Mic: draw_mic_icon(art_canvas(tile));break;
        case ToolId::Panel: draw_panel_icon(art_canvas(tile));break;
        case ToolId::Layout: green_symbol=LV_SYMBOL_SETTINGS;break;
        case ToolId::IdWallet: green_symbol=LV_SYMBOL_IMAGE;break;
        case ToolId::Vault: green_symbol=LV_SYMBOL_EYE_CLOSE;break;
        default:
            if(!strcmp(name,"Add-on Manager"))green_symbol=LV_SYMBOL_DIRECTORY;
            else compact_art(tile,name,small,custom_scale);
            break;
    }
    if(green_symbol){
        auto* icon=lv_label_create(tile);lv_label_set_text(icon,green_symbol);
        lv_obj_set_style_text_font(icon,custom_scale?art_font(art_px(76)):small?&lv_font_montserrat_24:&lv_font_montserrat_48,0);
        lv_obj_set_style_text_color(icon,lv_color_hex(0x00cc88),0);
        lv_obj_align(icon,LV_ALIGN_TOP_MID,0,custom_scale?art_px(32):small?10:20);
    }
    tile_icons_passthrough(tile);
    // Mark only original immutable vector canvases. A later idle pass
    // replaces at most one, outside the LVGL input/navigation callback.
    if(art_cache_slot(native_scale)>=0&&id<TOOL_ROOT_COUNT&&cacheable_art(id)&&lv_obj_get_child_count(tile)==2){
        auto* canvas=lv_obj_get_child(tile,1);
        if(canvas&&lv_obj_get_child_count(canvas))lv_obj_set_user_data(canvas,reinterpret_cast<void*>(uintptr_t(id+1)));
    }
}
void compact_existing(lv_obj_t* tile){
    auto* label=lv_obj_get_child(tile,0);if(!label)return;
    lv_obj_set_size(tile,180,128);
    lv_obj_set_style_text_font(label,&lv_font_montserrat_18,0);
    lv_obj_set_width(label,172);lv_label_set_long_mode(label,LV_LABEL_LONG_DOT);
    const char* text=lv_label_get_text(label);
    if(!strcmp(text,"SX1262 Sub-GHz Radio")){
        lv_obj_set_style_text_font(label,&lv_font_montserrat_16,0);
        lv_label_set_long_mode(label,LV_LABEL_LONG_WRAP);
    }
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_align(label,LV_ALIGN_BOTTOM_MID,0,-11);
    if(lv_obj_get_child_count(tile)==1)tool_art(tile,lv_label_get_text(label),false);
    tile_icons_passthrough(tile);
}
const char* shortcut_ref(unsigned id){
    if(id<LAYOUT_TOOL_COUNT)return layout_tool_name(id);
    if(id==LAYOUT_TOOLS_MANAGER_SHORTCUT)return "Tools Manager";
    if(layout_is_child(id))return tool_catalog_entry(TOOL_ROOT_COUNT+id-LAYOUT_CHILD_BASE)->reference;
#ifdef TWATCH_ADDON_SDK
    if(id==LAYOUT_MANAGER_SHORTCUT)return "Add-on Manager";
    const auto& c=layout_config();if(id-LAYOUT_TOOL_COUNT<c.addon_count)
        return c.addon_pool+c.addon_offsets[id-LAYOUT_TOOL_COUNT];
#endif
    return nullptr;
}
void refresh_favorites(){
    visible_favorites.clear();
    const auto& c=layout_config();
    for(unsigned i=0;i<c.shortcut_count;++i){
        unsigned id=c.shortcuts[i];
        if(id<LAYOUT_TOOL_COUNT){
            if(layout_tiles[id]&&!c.hidden[id]&&tool_policy_enabled(layout_tool_name(id)))visible_favorites.push_back({layout_tiles[id],layout_tool_name(id),int(id)});
        }else if(id==LAYOUT_TOOLS_MANAGER_SHORTCUT){
            if(tools_manager_tile)visible_favorites.push_back({tools_manager_tile,"Tools Manager"});
        }else if(layout_is_child(id)){
            unsigned child=TOOL_ROOT_COUNT+id-LAYOUT_CHILD_BASE;
            if(tool_catalog_available(child))visible_favorites.push_back({nullptr,tool_catalog_entry(child)->label,int(child)});
        }
#ifdef TWATCH_ADDON_SDK
        else if(id==LAYOUT_MANAGER_SHORTCUT){if(manager_tile&&addon_sdk_enabled())visible_favorites.push_back({manager_tile,"Add-on Manager"});}
        else if(auto* ref=shortcut_ref(id)){
            for(auto& t:addon_tiles)if(t.tile&&t.ref==ref&&t.runnable)visible_favorites.push_back({t.tile,t.name.c_str()});
        }
#endif
    }
    // A trial is discoverable even when its owner was not originally a
    // favorite. This is a boot-local tile, never a saved layout change.
    for(unsigned i=0;i<recovery_count();++i){
        RecoveryItem item{};
        if(!recovery_item(i,item)||!item.trial||!item.owner)continue;
        int id=tool_catalog_index(item.owner);
        if(id<0||!tool_catalog_available(unsigned(id)))continue;
        if(std::any_of(visible_favorites.begin(),visible_favorites.end(),
                       [id](const Favorite& f){return f.catalog==id;}))continue;
        auto* e=tool_catalog_entry(unsigned(id));
        visible_favorites.insert(visible_favorites.begin(),Favorite(nullptr,e->label,id));
    }
}
void render_favorites(unsigned page){
    if(!favorites_screen){
        favorites_screen=owned_screen_create("Tools Manager","Shortcuts");
        lv_obj_set_style_bg_color(favorites_screen,lv_color_black(),0);
        lv_obj_set_style_border_width(favorites_screen,0,0);
        lv_obj_set_style_pad_all(favorites_screen,0,0);
        lv_obj_clear_flag(favorites_screen,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(favorites_screen,[](lv_event_t* e){
            auto* in=lv_event_get_indev(e);if(!in)return;
            auto dir=lv_indev_get_gesture_dir(in);
            if(dir==LV_DIR_LEFT||dir==LV_DIR_RIGHT){
                edge_navigation_consume_gesture(e);
                if(!layout_stack_swipe(dir==LV_DIR_LEFT))tool_shortcuts_step((dir==LV_DIR_LEFT)==favorite_forward_left);
            }
        },LV_EVENT_GESTURE,nullptr);
    }
    tool_launch_clear();
    favorite_page=page;
    lv_obj_clean(favorites_screen);
    const auto grid=layout_config().shortcut_grid;
    const unsigned columns=layout_shortcut_columns(grid), rows=layout_shortcut_rows(grid);
    const unsigned capacity=columns*rows;
    // Same safe rectangle and inter-tile gaps as the original 4x4 layout.
    const int width=layout_shortcut_width(grid), height=layout_shortcut_height(grid);
    const int grid_scale=layout_shortcut_art_scale(grid);
    const bool gps_compact=grid_scale==ART_DENSE_SCALE;
    unsigned first=page*capacity;
    for(unsigned i=first;i<visible_favorites.size()&&i<first+capacity;++i){
        const auto& entry=visible_favorites[i];
        auto* tile=make_tile(favorites_screen,entry.name);
        lv_obj_set_size(tile,width,height);lv_obj_set_style_radius(tile,columns==2?14:9,0);
        unsigned slot=i-first;
        lv_obj_set_pos(tile,29+(slot%columns)*(width+5),63+(slot/columns)*(height+6));
        lv_obj_add_flag(tile,LV_OBJ_FLAG_GESTURE_BUBBLE);
        auto* label=lv_obj_get_child(tile,0);lv_obj_set_width(label,width-4);
        const auto* caption_font=columns==2?&lv_font_montserrat_18:columns==3?&lv_font_montserrat_16:&lv_font_montserrat_14;
        lv_obj_set_style_text_font(label,caption_font,0);
        lv_label_set_long_mode(label,LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
        lv_obj_align(label,LV_ALIGN_BOTTOM_MID,0,-5);
        lv_point_t caption_size{};
        lv_text_get_size(&caption_size,entry.name,caption_font,lv_obj_get_style_text_letter_space(label,LV_PART_MAIN),
            lv_obj_get_style_text_line_space(label,LV_PART_MAIN),width-4,LV_TEXT_FLAG_NONE);
        const int art_height=std::max(1,height-int(caption_size.y)-8);
        // Very long captions may need an extra line on the dense layouts.
        // Fit native artwork above them, without shrinking the card or text.
        int scale=grid_scale;
        if(art_px_at(130,scale)>art_height){
            for(const int candidate:{224,160,144,112,96,80,64}){
                if(candidate<=grid_scale&&(art_px_at(130,candidate)<=art_height||candidate==64)){
                    scale=candidate;break;
                }
            }
        }
        auto* gps_icon=entry.catalog>=0?gps_tool_icon_create(tile,unsigned(entry.catalog),gps_compact):nullptr;
        if(gps_icon){
            // Reuse the existing immutable masks; size only the icon, not the tile.
            const int native_px=gps_compact?36:64;
            const int pixels=std::min(art_height,art_px_at(104,scale));
            lv_image_set_scale(gps_icon,std::max(1,pixels*256/native_px));
            lv_obj_align(gps_icon,LV_ALIGN_TOP_MID,0,(art_height-native_px)/2);
            tile_icons_passthrough(tile);
        }else{
            tool_art(tile,entry.catalog>=int(TOOL_ROOT_COUNT)?tool_catalog_entry(unsigned(entry.catalog))->parent:entry.name,false,scale);
            // Leave the caption in its own bottom region; decorative artwork
            // is constructed at the grid's native scale, with no tile transform.
            const int offset=std::max(0,(art_height-art_px_at(140,scale))/2);
            if(offset)for(unsigned child=0;child<lv_obj_get_child_count(tile);++child){
                auto* art=lv_obj_get_child(tile,child);
                if(art!=label)lv_obj_set_y(art,lv_obj_get_style_y(art,LV_PART_MAIN)+offset);
            }
        }
        lv_obj_add_event_cb(tile,[](lv_event_t* e){
            unsigned index=static_cast<unsigned>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
            if(index>=visible_favorites.size())return;
            auto entry=visible_favorites[index];
            if(entry.catalog>=0){tool_catalog_open(unsigned(entry.catalog));return;}
            auto* target=entry.tile;
            // Dispatch through the existing Tools tile, preserving its action and lifecycle.
            if(target){tool_launch_set_origin(ToolLaunchOrigin::Shortcuts);lv_obj_send_event(target,LV_EVENT_CLICKED,nullptr);}
        },LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(i)));
    }
    auto* dots=lv_label_create(favorites_screen);
    lv_label_set_text_fmt(dots,"%u / %u",page+1,unsigned((visible_favorites.size()+capacity-1)/capacity));
    lv_obj_set_style_text_font(dots,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_color(dots,lv_color_hex(0x888888),0);
    lv_obj_align(dots,LV_ALIGN_BOTTOM_MID,0,-24);
    lv_screen_load(favorites_screen);
}
struct EditChoice {std::string ref;lv_obj_t* box;};
std::vector<EditChoice> choices;
lv_obj_t* edit_status=nullptr;
void style_checkbox(lv_obj_t* box){
    lv_obj_set_style_text_font(box,&lv_font_montserrat_18,0);
    lv_obj_set_style_text_color(box,lv_color_hex(0xf0f4f8),LV_PART_MAIN);
    lv_obj_set_style_text_color(box,lv_color_hex(0x65ffb4),LV_PART_MAIN|LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(box,lv_color_hex(0x17232b),LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(box,LV_OPA_COVER,LV_PART_INDICATOR);
    lv_obj_set_style_border_color(box,lv_color_hex(0xa0b8c8),LV_PART_INDICATOR);
    lv_obj_set_style_border_width(box,2,LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(box,lv_color_hex(0x00834e),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_style_border_color(box,lv_color_hex(0x65ffb4),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_style_text_color(box,lv_color_white(),LV_PART_INDICATOR|LV_STATE_CHECKED);
    lv_obj_set_style_bg_opa(box,LV_OPA_COVER,LV_PART_INDICATOR|LV_STATE_CHECKED);
}
void add_choice(const char* ref,const char* name,bool selected){
    auto* box=lv_checkbox_create(favorites_editor);
    lv_checkbox_set_text(box,name);lv_obj_set_width(box,350);
    style_checkbox(box);
    if(selected)lv_obj_add_state(box,LV_STATE_CHECKED);
    choices.push_back({ref,box});
}
}
void tools_artwork_tick(){
    auto* active=lv_screen_active();
    lv_obj_t* parent=nullptr;
    int scale=ART_FULL_SCALE;
    if(active==tools_screen)parent=s_tools_grid;
    else if(active==favorites_screen){parent=active;scale=layout_shortcut_art_scale(layout_config().shortcut_grid);}
    else if(active==recent_screen){parent=active;scale=ART_SMALL_SCALE;}
    if(!parent||art_cache_slot(scale)<0||ui_scroll_busy())return;
    static uint32_t last=0;
    const auto now=lv_tick_get();
    if(uint32_t(now-last)<120)return;
    last=now;
    for(unsigned i=0;i<lv_obj_get_child_count(parent);++i){
        auto* tile=lv_obj_get_child(parent,i);
        if(lv_obj_get_child_count(tile)!=2||lv_obj_has_flag(tile,LV_OBJ_FLAG_HIDDEN))continue;
        auto* canvas=lv_obj_get_child(tile,1);
        if(!canvas||!lv_obj_get_child_count(canvas))continue;
        const auto key=reinterpret_cast<uintptr_t>(lv_obj_get_user_data(canvas));
        if(key&&key<=TOOL_ROOT_COUNT&&cache_tile_art(tile,unsigned(key-1),scale))break;
    }
}
void settings_screen_launch(){
    // Returns from Settings subpages use settings_screen_show() directly.
    recent_usage.record(usage_settings);
    settings_screen_show();
}
void recent_tools_note(unsigned id){
    if(id<TOOL_CATALOG_COUNT&&id!=unsigned(ToolId::Recent))recent_usage.record(id);
}
RecentToolsView recent_tools_view(){
    RecentToolsView out{};
    const auto selected=recent_usage.select([](unsigned id){RecentToolItem item{};return recent_item(id,item);});
    for(unsigned i=0;i<selected.recent_count;++i)
        if(recent_item(selected.recent[i],out.recent[out.recent_count]))++out.recent_count;
    for(unsigned i=0;i<selected.frequent_count;++i)
        if(recent_item(selected.frequent[i],out.frequent[out.frequent_count]))++out.frequent_count;
    return out;
}
void recent_tools_cycle_cancel(){
    recent_cycle_count=recent_cycle_pos=0;
#ifdef TWATCH_ADDON_SDK
    recent_cycle_home=nullptr;recent_addon_back_pending=recent_addon_return_ready=false;
#endif
}
void recent_tools_cycle_next(){
    while(recent_cycle_pos<recent_cycle_count){
        const unsigned id=recent_cycle_ids[recent_cycle_pos++];
        RecentToolItem item{};if(!recent_item(id,item))continue;
        if(id<TOOL_CATALOG_COUNT){if(tool_catalog_open_home_recent(id))return;continue;}
        auto* before=lv_screen_active();
        tool_launch_set_origin(ToolLaunchOrigin::HomeRecent);
        if(id==usage_settings)settings_screen_show();
        else if(id==usage_tools_manager)tools_manager_show();
#ifdef TWATCH_ADDON_SDK
        else if(id==usage_addon_manager)addon_manager_screen_show();
        else if(id>=usage_addon_base&&addon_manager_launch(item.reference))return;
#endif
        if(lv_screen_active()!=before){tool_launch_capture_root();return;}
        tool_launch_clear();
    }
    recent_tools_cycle_cancel();
}
void recent_tools_cycle_start(){
    recent_tools_cycle_cancel();
#ifdef TWATCH_ADDON_SDK
    recent_cycle_home=lv_screen_active();
#endif
    const auto view=recent_tools_view();
    for(unsigned i=0;i<view.recent_count;++i)recent_cycle_ids[recent_cycle_count++]=uint8_t(view.recent[i].id);
    recent_tools_cycle_next();
}
#ifdef TWATCH_ADDON_SDK
// An add-on's Back may finish later, after the renderer acknowledges exit.
// Advance only after the actual Home callback and outside renderer dispatch.
void recent_tools_cycle_addon_back(){
    recent_addon_back_pending=recent_cycle_home&&tool_launch_home_recent();
}
void recent_tools_cycle_addon_returned(){
    recent_addon_return_ready=recent_addon_back_pending&&tool_launch_home_recent();
    recent_addon_back_pending=false;
}
void recent_tools_cycle_addon_suspend(){recent_addon_back_pending=recent_addon_return_ready=false;}
void recent_tools_cycle_addon_tick(){
    if(!recent_addon_return_ready)return;
    recent_addon_return_ready=false;
    if(lv_screen_active()==recent_cycle_home&&!power_screen_off()&&!power_screen_locked()&&!pin_lock_active()&&!power_shutting_down())recent_tools_cycle_next();
    else recent_tools_cycle_cancel();
}
#endif
bool recent_tools_active(){return recent_screen&&lv_screen_active()==recent_screen;}
void recent_tools_show(){recent_return_shortcuts=tool_shortcuts_active();render_recent();}
void recent_tools_resume(){render_recent();}
bool recent_tools_back(){
    if(!recent_tools_active())return false;
    const bool from_shortcuts=recent_return_shortcuts;
    tool_launch_clear();
    if(!from_shortcuts||!tool_shortcuts_resume())tools_screen_show();
    // Release the small grid while elsewhere; next open reconstructs it.
    lv_obj_clean(recent_screen);
    return true;
}
bool tool_shortcuts_active(){return favorites_screen&&lv_screen_active()==favorites_screen;}
bool tool_shortcuts_show_first(){
    refresh_favorites();if(visible_favorites.empty())return false;
    favorite_legacy=true;favorite_forward_left=true;render_favorites(0);return true;
}
bool tool_shortcuts_show_last(){
    refresh_favorites();if(visible_favorites.empty())return false;
    favorite_legacy=true;favorite_forward_left=true;render_favorites((visible_favorites.size()-1)/favorite_page_capacity());return true;
}
bool tool_shortcuts_show_explicit(bool last,bool forward_left){
    refresh_favorites();if(visible_favorites.empty())return false;
    favorite_legacy=false;favorite_forward_left=forward_left;
    render_favorites(last?(visible_favorites.size()-1)/favorite_page_capacity():0);return true;
}
bool tool_shortcuts_resume(){
    refresh_favorites();if(visible_favorites.empty())return false;
    render_favorites(std::min(favorite_page,unsigned((visible_favorites.size()-1)/favorite_page_capacity())));return true;
}
bool tool_shortcuts_page_step(bool forward){
    if(!tool_shortcuts_active())return false;
    refresh_favorites();if(visible_favorites.empty())return false;
    const unsigned last=(visible_favorites.size()-1)/favorite_page_capacity();
    if(favorite_page>last){render_favorites(last);return true;}
    if(forward&&favorite_page<last){render_favorites(favorite_page+1);return true;}
    if(!forward&&favorite_page){render_favorites(favorite_page-1);return true;}
    return false;
}
bool tool_shortcuts_step(bool forward){
    if(!tool_shortcuts_active())return false;
    if(layout_stack_active())return layout_stack_step(forward);
    if(tool_shortcuts_page_step(forward))return true;
    if(favorite_legacy&&forward&&!visible_favorites.empty())time_screen_show_from_shortcuts();
    else clock_screen_show();
    return true;
}
bool tool_shortcuts_editor_back(){
    if(!favorites_editor||lv_screen_active()!=favorites_editor)return false;
    layout_manager_screen_return_from_shortcuts();
    return true;
}
void tool_shortcuts_edit(){
    if(layout_remote_busy())return;
    if(!favorites_editor){
        favorites_editor=owned_screen_create("Layout Manager","Shortcut Editor");
        lv_obj_add_event_cb(favorites_editor,[](lv_event_t*){
            lv_obj_clean(favorites_editor);std::vector<EditChoice>().swap(choices);edit_status=nullptr;
        },LV_EVENT_SCREEN_UNLOADED,nullptr);
        lv_obj_set_style_bg_color(favorites_editor,lv_color_black(),0);
        lv_obj_set_style_pad_all(favorites_editor,0,0);
        lv_obj_set_style_pad_top(favorites_editor,32,0);
        lv_obj_set_style_pad_bottom(favorites_editor,64,0);
        lv_obj_set_style_pad_row(favorites_editor,12,0);
        lv_obj_set_scroll_dir(favorites_editor,LV_DIR_VER);
        lv_obj_set_scrollbar_mode(favorites_editor,LV_SCROLLBAR_MODE_AUTO);
        lv_obj_set_flex_flow(favorites_editor,LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(favorites_editor,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    }
    lv_obj_clean(favorites_editor);choices.clear();
    auto* title=lv_label_create(favorites_editor);lv_label_set_text(title,"HOME SHORTCUTS");
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);
    lv_obj_set_style_text_color(title,lv_color_hex(0x00cc88),0);
    edit_status=lv_label_create(favorites_editor);lv_obj_set_width(edit_status,350);
    lv_label_set_long_mode(edit_status,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(edit_status,lv_color_hex(0xdce6ef),0);
    lv_label_set_text(edit_status,"Select grid size and tools. Save to apply; physical Back cancels.");
    auto* grid_label=lv_label_create(favorites_editor);lv_label_set_text(grid_label,"Shortcut grid (rows x columns)");
    lv_obj_set_style_text_font(grid_label,&lv_font_montserrat_18,0);
    auto* grid=lv_dropdown_create(favorites_editor);lv_obj_set_width(grid,350);
    lv_dropdown_set_options(grid,"4x4 (16 per page)\n2x2 (4 per page)\n3x2 (6 per page)\n3x3 (9 per page)\n4x3 (12 per page)");
    lv_dropdown_set_selected(grid,unsigned(layout_config().shortcut_grid));
    auto* save=lv_button_create(favorites_editor);lv_obj_set_size(save,350,50);
    auto* text=lv_label_create(save);lv_label_set_text(text,"Save shortcuts");lv_obj_center(text);
    lv_obj_add_event_cb(save,[](lv_event_t* e){
        auto* grid=static_cast<lv_obj_t*>(lv_event_get_user_data(e));
        std::string list;
        for(const auto& c:choices)if(lv_obj_has_state(c.box,LV_STATE_CHECKED)){
            if(!list.empty())list+=", ";list+=c.ref;
        }
        auto result=layout_set_shortcuts(list.c_str(),layout_shortcut_grid_name(static_cast<ShortcutGrid>(lv_dropdown_get_selected(grid))));
        if(result==LayoutResult::Ok)layout_manager_screen_return_from_shortcuts();
        else lv_label_set_text(edit_status,layout_result_message(result));
    },LV_EVENT_CLICKED,grid);
    const auto& c=layout_config();
    bool selected[LAYOUT_SHORTCUT_COUNT]={};
    // Existing selected entries retain their order. New selections append.
    for(unsigned i=0;i<c.shortcut_count;++i){
        auto id=c.shortcuts[i];auto* ref=shortcut_ref(id);if(!ref)continue;
        selected[id]=true;
        std::string child_name;
        const char* name=ref;
        if(layout_is_child(id)){auto* e=tool_catalog_entry(TOOL_ROOT_COUNT+id-LAYOUT_CHILD_BASE);child_name=std::string(e->parent)+" / "+e->label;name=child_name.c_str();}
#ifdef TWATCH_ADDON_SDK
        if(id>=LAYOUT_TOOL_COUNT&&id<LAYOUT_MANAGER_SHORTCUT)
            for(auto& t:addon_tiles)if(t.ref==ref){name=t.name.c_str();break;}
#endif
        add_choice(ref,name,true);
    }
    if(!selected[LAYOUT_TOOLS_MANAGER_SHORTCUT])add_choice("Tools Manager","Tools Manager",false);
    for(unsigned i=0;i<c.tool_count;++i){
        auto id=c.tools[i];const char* parent=layout_tool_name(id);
        if(!selected[id])add_choice(parent,parent,false);
        for(unsigned child=TOOL_ROOT_COUNT;child<TOOL_CATALOG_COUNT;++child){
            const auto* e=tool_catalog_entry(child);
            if(selected[LAYOUT_CHILD_BASE+child-TOOL_ROOT_COUNT]||strcmp(e->parent,parent))continue;
            std::string name=std::string(parent)+" / "+e->label;
            add_choice(e->reference,name.c_str(),false);
        }
    }
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_enabled()){
        bool exists=false;for(const auto& ch:choices)if(ch.ref=="Add-on Manager")exists=true;
        if(!exists)add_choice("Add-on Manager","Add-on Manager",false);
    }
    for(auto& t:addon_tiles)if(t.tile&&t.runnable){
        bool exists=false;for(const auto& ch:choices)if(ch.ref==t.ref)exists=true;
        if(!exists)add_choice(t.ref.c_str(),t.name.c_str(),false);
    }
#endif
    lv_obj_scroll_to_y(favorites_editor,0,LV_ANIM_OFF);lv_screen_load(favorites_editor);
}

void tools_screen_apply_layout(){
    if(!s_tools_grid)return;
    const auto& c=layout_config();
#ifdef TWATCH_ADDON_SDK
    using namespace twatch::addons;
    for(auto& t:addon_tiles)if(t.tile)lv_obj_delete(t.tile);
    addon_tiles.clear();
    if(addon_sdk_enabled())for(auto& p:manager_view().installed.packages)if(p.valid&&compatible(p.manifest,Compatibility{}))
        for(auto& choice:p.choices)if(choice.enabled)
            for(auto& t:p.manifest.tools)if(t.id==choice.id)
                addon_tiles.push_back({"addon:"+p.id+"/"+t.id,t.name,nullptr,(t.runtime==Json||t.runtime==Lua)});
    std::sort(addon_tiles.begin(),addon_tiles.end(),[](const AddonTile& a,const AddonTile& b){return a.ref<b.ref;});
    for(auto& t:addon_tiles){
        bool hidden=false;
        for(unsigned a=0;a<c.addon_count;++a)
            if(t.ref==c.addon_pool+c.addon_offsets[a]&&c.addon_hidden[a])hidden=true;
        if(hidden||!tool_policy_enabled(t.ref.c_str()))continue;
        t.tile=make_tile(s_tools_grid,t.name.c_str());
        compact_existing(t.tile);
        if(!t.runnable){auto* pending=lv_label_create(t.tile);lv_label_set_text(pending,"Runtime pending");lv_obj_align(pending,LV_ALIGN_TOP_MID,0,66);tile_icons_passthrough(t.tile);}
        lv_obj_add_event_cb(t.tile,[](lv_event_t* e){
            auto* t=static_cast<AddonTile*>(lv_event_get_user_data(e));
            if(addon_manager_launch(t->ref.c_str()))recent_note_addon(t->ref);
            else addon_manager_screen_show();
        },LV_EVENT_CLICKED,&t);
    }
    unsigned position=0;
    for(unsigned i=0;i<c.placement_count;++i){
        auto id=c.placements[i];
        if(id<LAYOUT_TOOL_COUNT){
            auto* tile=layout_tiles[id];if(!tile)continue;
            if(c.hidden[id]||!tool_policy_enabled(layout_tool_name(id)))lv_obj_add_flag(tile,LV_OBJ_FLAG_HIDDEN);else lv_obj_clear_flag(tile,LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_to_index(tile,position++);
        }else{
            auto* ref=c.addon_pool+c.addon_offsets[id-LAYOUT_TOOL_COUNT];
            for(auto& t:addon_tiles)if(t.tile&&t.ref==ref){lv_obj_move_to_index(t.tile,position++);break;}
        }
    }
    for(auto& t:addon_tiles)if(t.tile){
        bool placed=false;for(unsigned i=0;i<c.placement_count;++i)
            if(c.placements[i]>=LAYOUT_TOOL_COUNT&&t.ref==c.addon_pool+c.addon_offsets[c.placements[i]-LAYOUT_TOOL_COUNT])placed=true;
        if(!placed)lv_obj_move_to_index(t.tile,position++);
    }
    if(manager_tile){
        if(addon_sdk_enabled())lv_obj_clear_flag(manager_tile,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(manager_tile,LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_to_index(manager_tile,position);
    }
#else
    for(unsigned i=0;i<c.tool_count;++i){
        const unsigned id=c.tools[i];
        auto* tile=layout_tiles[id];
        if(!tile)continue;
        if(c.hidden[id]||!tool_policy_enabled(layout_tool_name(id)))lv_obj_add_flag(tile,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(tile,LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_to_index(tile,i);
    }
    #endif
    // Pin core management tools in a consistent order, even for older
    // imported profiles. Hidden/disabled tiles retain their visibility policy.
    unsigned manager_position=0;
    if(recent_tools_tile)lv_obj_move_to_index(recent_tools_tile,manager_position++);
    if(tools_manager_tile)lv_obj_move_to_index(tools_manager_tile,manager_position++);
    if(layout_manager_tile)lv_obj_move_to_index(layout_manager_tile,manager_position++);
#ifdef TWATCH_ADDON_SDK
    if(manager_tile)lv_obj_move_to_index(manager_tile,manager_position++);
#endif
    if(task_manager_tile)lv_obj_move_to_index(task_manager_tile,manager_position++);
    if(diagnostics_tile)lv_obj_move_to_index(diagnostics_tile,manager_position++);
    if(memory_details_tile)lv_obj_move_to_index(memory_details_tile,manager_position++);
    if(sd_manager_tile)lv_obj_move_to_index(sd_manager_tile,manager_position++);
    // Every standard tile has the same size. Use fixed two-column positions
    // after order/visibility changes rather than a repeated flex solver.
    unsigned visible=0;
    for(unsigned i=0;i<lv_obj_get_child_count(s_tools_grid);++i){
        auto* tile=lv_obj_get_child(s_tools_grid,i);
        if(lv_obj_has_flag(tile,LV_OBJ_FLAG_HIDDEN))continue;
        lv_obj_set_pos(tile,4+(visible%2)*196,(visible/2)*136);++visible;
    }
    lv_obj_update_layout(s_tools_grid);
    lv_obj_scroll_to_y(s_tools_grid,0,LV_ANIM_OFF);
    refresh_favorites();
    if(tool_shortcuts_active()){
        if(visible_favorites.empty())clock_screen_show();
        else render_favorites(std::min(favorite_page,unsigned((visible_favorites.size()-1)/favorite_page_capacity())));
    }
}

void tools_screen_create()
{
    tools_screen = owned_screen_create("Tools Manager","Tools");
    lv_obj_set_style_bg_color(tools_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(tools_screen, 0, LV_PART_MAIN);

    // Title
    lv_obj_t *title = lv_label_create(tools_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, LV_PART_MAIN);
    lv_label_set_text(title, "TOOLS");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 8);

    // Fixed two-column grid, repositioned only when the tool layout changes.
    // The container still scrolls vertically as more tiles are added.
    lv_obj_t *grid = lv_obj_create(tools_screen);
    s_tools_grid = grid;   // shared Tools tile grid
    lv_obj_set_size(grid, 400, 432);
    lv_obj_align(grid, LV_ALIGN_TOP_MID, 0, 52);
    lv_obj_set_style_bg_color(grid, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(grid, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(grid, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_row(grid, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_column(grid, 12, LV_PART_MAIN);
    lv_obj_set_scroll_dir(grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_AUTO);
    // Fixed-size tiles need no flex layout pass on every invalidation.
    lv_obj_set_layout(grid, LV_LAYOUT_NONE);

    // The catalog creates every root tile and provides its launch action.
    // Artwork is optional: future entries automatically get compact fallback art.
    for(unsigned id=0;id<TOOL_ROOT_COUNT;++id){
        auto* entry=tool_catalog_entry(id);
        const auto kind=static_cast<ToolId>(id);
        auto* tile=make_tile(grid,entry->label);
        layout_tiles[id]=tile;
        switch(kind){
            case ToolId::Recent: recent_tools_tile=tile;break;
            case ToolId::Sd: sd_manager_tile=tile;break;
            case ToolId::TaskManager: task_manager_tile=tile;break;
            case ToolId::SystemDiagnostics: diagnostics_tile=tile;break;
            case ToolId::Layout: layout_manager_tile=tile;break;
            case ToolId::Memory: memory_details_tile=tile;break;
            default: break;
        }
        // Decorative descendants must not consume the actual tile click.
        tile_icons_passthrough(tile);
        lv_obj_add_event_cb(tile,[](lv_event_t* e){
            tool_catalog_open(unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e))));
        },LV_EVENT_CLICKED,reinterpret_cast<void*>(uintptr_t(id)));
    }
#ifdef TWATCH_ADDON_SDK
    // SDK control surface is built into the firmware, not an installed add-on.
    auto* addons=manager_tile=make_tile(grid,"Add-on Manager");
    // Match other built-in tiles and ensure the longer title fits.
    lv_obj_set_style_text_font(lv_obj_get_child(addons,0),&lv_font_montserrat_16,0);
    lv_obj_add_event_cb(addons,[](lv_event_t*){auto* before=lv_screen_active();addon_manager_screen_show();
        if(lv_screen_active()!=before)recent_usage.record(usage_addon_manager);},LV_EVENT_CLICKED,nullptr);
    tile_icons_passthrough(addons);
#endif
    tools_manager_tile=make_tile(grid,"Tools Manager");
    lv_obj_add_event_cb(tools_manager_tile,[](lv_event_t*){auto* before=lv_screen_active();tools_manager_show();
        if(lv_screen_active()!=before)recent_usage.record(usage_tools_manager);},LV_EVENT_CLICKED,nullptr);
    for(unsigned i=0;i<lv_obj_get_child_count(grid);++i)compact_existing(lv_obj_get_child(grid,i));
    tools_screen_apply_layout();

}

void tools_screen_show()
{
    if(tool_launch_return_to_origin())return;
    tool_launch_clear();
    // Re-sync the switch-tile colours: the Scanner (and others) can stop these
    // detectors behind our back, so reflect the real running state on entry
    // instead of leaving a stale green tile.

    main_loop_request_lvgl_priority(12);
    lv_scr_load(tools_screen);
#ifdef TWATCH_ADDON_SDK
    // First Tools visit restores local registry only, never network.
    static bool loaded=false;
    if(!loaded&&!twatch::addons::manager_busy())loaded=twatch::addons::manager_start({twatch::addons::Action::Load});
#endif
}
bool tools_screen_is_active() { return lv_screen_active() == tools_screen; }

namespace {
lv_obj_t* policy_screen=nullptr;
lv_obj_t* policy_list=nullptr;
lv_obj_t* policy_status=nullptr;
lv_obj_t* policy_apply_button=nullptr;
struct PolicyChoice {std::string ref;lv_obj_t* box;bool saved;};
std::vector<PolicyChoice> policy_choices;
lv_obj_t* policy_label(lv_obj_t* parent,const char* text,lv_color_t color){
    auto* label=lv_label_create(parent);
    lv_obj_set_width(label,350);
    lv_label_set_long_mode(label,LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(label,color,0);
    lv_label_set_text(label,text);
    return label;
}
bool checked(const PolicyChoice& c){return lv_obj_has_state(c.box,LV_STATE_CHECKED);}
unsigned pending_choices(){
    unsigned count=0;for(const auto& c:policy_choices)if(checked(c)!=c.saved)++count;return count;
}
void policy_pending(const char* message=nullptr){
    unsigned count=pending_choices();
    if(count)lv_obj_clear_state(policy_apply_button,LV_STATE_DISABLED);else lv_obj_add_state(policy_apply_button,LV_STATE_DISABLED);
    if(message)lv_label_set_text(policy_status,message);
    else if(count)lv_label_set_text_fmt(policy_status,"%u pending change%s",count,count==1?"":"s");
    else lv_label_set_text(policy_status,"No pending changes");
}
void policy_apply(){
    std::vector<ToolPolicyChange> changes;changes.reserve(pending_choices());
    for(const auto& c:policy_choices)if(checked(c)!=c.saved)changes.push_back({c.ref.c_str(),c.saved,checked(c)});
    if(changes.empty())return;
    auto result=tool_policy_apply(changes.data(),changes.size());
    if(result==ToolPolicyApplyResult::Ok){
        for(auto& c:policy_choices){c.saved=tool_policy_configured_enabled(c.ref.c_str());if(c.saved)lv_obj_add_state(c.box,LV_STATE_CHECKED);else lv_obj_clear_state(c.box,LV_STATE_CHECKED);}
        policy_pending("Changes applied");
    }else if(result==ToolPolicyApplyResult::Conflict)policy_pending("Changed elsewhere. Refresh first.");
    else policy_pending("Could not apply. Nothing saved.");
}
void policy_choice(const char* ref,const char* name){
    if(tool_policy_protected(ref)){
        std::string text=std::string(name)+" (always enabled)";
        policy_label(policy_list,text.c_str(),lv_color_hex(0x65ffb4));
        return;
    }
    auto* box=lv_checkbox_create(policy_list);
    lv_obj_set_width(box,350);lv_checkbox_set_text(box,name);style_checkbox(box);
    // Larger indicator and touch row, without increasing the text size.
    lv_obj_set_style_pad_all(box,5,LV_PART_INDICATOR);
    lv_obj_set_style_width(box,28,LV_PART_INDICATOR);lv_obj_set_style_height(box,28,LV_PART_INDICATOR);
    lv_obj_set_style_min_height(box,34,LV_PART_MAIN);
    bool saved=tool_policy_configured_enabled(ref);
    if(saved)lv_obj_add_state(box,LV_STATE_CHECKED);
    policy_choices.push_back({ref,box,saved});
    lv_obj_add_event_cb(box,[](lv_event_t*){policy_pending();},LV_EVENT_VALUE_CHANGED,nullptr);
}
lv_obj_t* policy_button(lv_obj_t* parent,const char* text,lv_event_cb_t cb){
    auto* b=lv_button_create(parent);lv_obj_set_size(b,164,46);
    auto* label=lv_label_create(b);lv_label_set_text(label,text);lv_obj_center(label);
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,nullptr);return b;
}
}
void tools_manager_show(){
    if(!policy_screen){
        policy_screen=owned_screen_create("Tools Manager","Tools Manager");
        lv_obj_add_event_cb(policy_screen,[](lv_event_t*){
            lv_obj_clean(policy_list);std::vector<PolicyChoice>().swap(policy_choices);
        },LV_EVENT_SCREEN_UNLOADED,nullptr);
        lv_obj_set_style_bg_color(policy_screen,lv_color_black(),0);
        lv_obj_set_style_pad_all(policy_screen,0,0);
        lv_obj_set_style_pad_top(policy_screen,30,0);lv_obj_set_style_pad_bottom(policy_screen,36,0);
        lv_obj_set_style_pad_row(policy_screen,6,0);
        lv_obj_clear_flag(policy_screen,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(policy_screen,LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(policy_screen,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        policy_list=lv_obj_create(policy_screen);lv_obj_set_width(policy_list,lv_pct(100));lv_obj_set_height(policy_list,0);lv_obj_set_flex_grow(policy_list,1);
        lv_obj_set_style_bg_opa(policy_list,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(policy_list,0,0);
        lv_obj_set_style_pad_all(policy_list,0,0);lv_obj_set_style_pad_bottom(policy_list,12,0);lv_obj_set_style_pad_row(policy_list,15,0);
        lv_obj_set_scroll_dir(policy_list,LV_DIR_VER);lv_obj_set_scrollbar_mode(policy_list,LV_SCROLLBAR_MODE_AUTO);
        lv_obj_set_flex_flow(policy_list,LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(policy_list,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        policy_status=policy_label(policy_screen,"No pending changes",lv_color_hex(0xdce6ef));
        lv_obj_set_style_text_align(policy_status,LV_TEXT_ALIGN_CENTER,0);
        auto* footer=lv_obj_create(policy_screen);lv_obj_set_size(footer,350,50);
        lv_obj_set_style_bg_opa(footer,LV_OPA_TRANSP,0);lv_obj_set_style_border_width(footer,0,0);lv_obj_set_style_pad_all(footer,0,0);lv_obj_set_style_pad_column(footer,10,0);
        lv_obj_clear_flag(footer,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_flex_flow(footer,LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(footer,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        policy_apply_button=policy_button(footer,"Apply",[](lv_event_t*){policy_apply();});
        policy_button(footer,"Refresh",[](lv_event_t*){tools_manager_show();});
    }
    lv_obj_clean(policy_list);policy_choices.clear();
    auto* title=policy_label(policy_list,"TOOLS MANAGER",lv_color_hex(0x00cc88));
    lv_obj_set_style_text_font(title,&lv_font_montserrat_20,0);lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_CENTER,0);
    policy_label(policy_list,"Checked = enabled. Apply to save. Refresh or Back discards unsaved changes. Disabled folders block their subtools.",lv_color_hex(0xdce6ef));
    policy_label(policy_list,"BUILT-IN TOOLS",lv_color_hex(0x65caff));
    for(unsigned i=0;i<TOOL_ROOT_COUNT;++i){
        const auto* root=tool_catalog_entry(i);policy_choice(root->reference,root->label);
        for(unsigned j=TOOL_ROOT_COUNT;j<TOOL_CATALOG_COUNT;++j){
            const auto* child=tool_catalog_entry(j);if(strcmp(child->parent,root->reference))continue;
            std::string label=std::string(root->label)+" / "+child->label;policy_choice(child->reference,label.c_str());
        }
    }
    policy_label(policy_list,"Tools Manager (always enabled)",lv_color_hex(0x65ffb4));
#ifdef TWATCH_ADDON_SDK
    if(addon_sdk_enabled()){
        using namespace twatch::addons;
        policy_label(policy_list,"ADD-ON TOOLS",lv_color_hex(0x65caff));
        policy_label(policy_list,"Add-on Manager (always enabled)",lv_color_hex(0x65ffb4));
        const auto& view=manager_view();
        if(!view.ready)policy_label(policy_list,"Registry loading. Refresh to see installed tools.",lv_color_hex(0xdce6ef));
        for(const auto& p:view.installed.packages)if(p.valid)
            for(const auto& t:p.manifest.tools){
                std::string ref="addon:"+p.id+"/"+t.id;bool approved=false;
                for(const auto& choice:p.choices)if(choice.id==t.id&&choice.enabled)approved=true;
                policy_label(policy_list,(p.id+(approved?"":" (package disabled)")).c_str(),lv_color_hex(0xa0b8c8));
                policy_choice(ref.c_str(),t.name.c_str());
            }
        policy_label(policy_list,"Add-on permissions and package approval remain in Add-on Manager.",lv_color_hex(0xdce6ef));
    }
#endif
    policy_pending();lv_obj_scroll_to_y(policy_list,0,LV_ANIM_OFF);lv_screen_load(policy_screen);
}
bool tools_manager_is_active(){return policy_screen&&lv_screen_active()==policy_screen;}
bool tools_manager_back(){if(!tools_manager_is_active())return false;tools_screen_show();return true;}
