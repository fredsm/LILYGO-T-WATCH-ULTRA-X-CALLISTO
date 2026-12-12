#include "screen_owner.h"
#include "onboarding.h"
#include <Preferences.h>

// Defined in main.cpp
void clock_screen_show();

// --- authorized-use disclaimer -------------------------------------
static const char *DISCLAIMER =
"13:37 is a SECURITY RESEARCH and EDUCATIONAL tool. It includes radio features "
"(WiFi, Bluetooth, LoRa) that can interfere with networks and devices.\n\n"
"USE IT ONLY on equipment, networks and systems you OWN or for which you have "
"EXPLICIT, WRITTEN AUTHORIZATION to test. Unauthorized use (deauth, "
"interception, scanning of networks or cameras you don't own) may be a CRIMINAL "
"OFFENSE under applicable law.\n\n"
"You are SOLELY RESPONSIBLE for how you use it. The author is NOT liable for any "
"damage, loss or unlawful use. Software provided \"AS IS\", WITHOUT WARRANTY.\n\n"
"By continuing you confirm you have read and understood this, are of legal age, "
"and accept these terms and all applicable laws.\n\n"
"Privacy: onboarding is local only. No contact information or install "
"identifier is collected or sent.\n\nCALLISTO";

static lv_obj_t *screen, *cb, *hint;

// Migrate only the old onboarding data. Keep the existing authorized-use
// acceptance and leave all other namespaces (PIN, settings, etc.) intact.
// No legacy values are ever read into application memory.
void onboarding_init()
{
    Preferences prefs;
    if (!prefs.begin("onboard", false)) return;
    const char *const legacy_keys[] = {"email", "iid", "pinged"};
    for (const char *key : legacy_keys) {
        if (prefs.isKey(key)) prefs.remove(key);
    }
    prefs.end();
}

bool onboarding_needed()
{
    Preferences prefs;
    if (!prefs.begin("onboard", true)) return true;
    bool done = prefs.getBool("done", false);
    prefs.end();
    return !done;
}

static void on_accept(lv_event_t *)
{
    if (!lv_obj_has_state(cb, LV_STATE_CHECKED)) {
        lv_label_set_text(hint, "Tick the box to continue");
        lv_obj_set_style_text_color(hint, lv_color_make(0xFF, 0x66, 0x44), LV_PART_MAIN);
        return;
    }
    Preferences prefs;
    if (prefs.begin("onboard", false)) {
        prefs.putBool("done", true);
        prefs.end();
    }
    clock_screen_show();
}

void onboarding_screen_create()
{
    screen = owned_screen_create("Settings","Onboarding");
    lv_obj_set_style_bg_color(screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(screen, 0, LV_PART_MAIN);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(screen);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(title, lv_color_make(0xFF, 0xAA, 0x33), LV_PART_MAIN);
    lv_label_set_text(title, "AUTHORIZED USE");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 24);   // lower: clears the rounded top + no box overlap

    // scrollable disclaimer
    lv_obj_t *box = lv_obj_create(screen);
    lv_obj_set_size(box, 360, 300);   // narrower than the 410 panel so it clears the rounded corners
    lv_obj_align(box, LV_ALIGN_TOP_MID, 0, 56);
    lv_obj_set_style_bg_color(box, lv_color_make(0x0d, 0x0f, 0x12), LV_PART_MAIN);
    lv_obj_set_style_border_color(box, lv_color_make(0x33, 0x33, 0x33), LV_PART_MAIN);
    lv_obj_set_style_border_width(box, 1, LV_PART_MAIN);
    lv_obj_set_style_radius(box, 8, LV_PART_MAIN);
    lv_obj_set_style_pad_all(box, 10, LV_PART_MAIN);
    lv_obj_set_scroll_dir(box, LV_DIR_VER);
    lv_obj_t *txt = lv_label_create(box);
    lv_obj_set_width(txt, 336);   // box (360) minus the 10px padding on each side
    lv_label_set_long_mode(txt, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(txt, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(txt, lv_color_make(0xCC, 0xCC, 0xCC), LV_PART_MAIN);
    lv_label_set_text(txt, DISCLAIMER);

    cb = lv_checkbox_create(screen);
    lv_checkbox_set_text(cb, "I confirm authorized use");
    lv_obj_set_style_text_font(cb, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(cb, lv_color_white(), LV_PART_MAIN);
    // Bigger tick box — the default indicator is tiny and hard to hit.
    lv_obj_set_style_width(cb, 30, LV_PART_INDICATOR);
    lv_obj_set_style_height(cb, 30, LV_PART_INDICATOR);
    lv_obj_set_style_border_width(cb, 2, LV_PART_INDICATOR);
    lv_obj_set_style_radius(cb, 4, LV_PART_INDICATOR);
    lv_obj_align(cb, LV_ALIGN_TOP_MID, 0, 366);

    hint = lv_label_create(screen);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(hint, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    lv_label_set_text(hint, "");
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 409);

    lv_obj_t *btn = lv_obj_create(screen);
    lv_obj_set_size(btn, 260, 46);
    lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, 0, -12);
    lv_obj_set_style_radius(btn, 10, LV_PART_MAIN);
    lv_obj_set_style_bg_color(btn, lv_color_make(0x00, 0x88, 0x44), LV_PART_MAIN);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn, on_accept, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(btn);
    lv_obj_set_style_text_font(bl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(bl, lv_color_white(), LV_PART_MAIN);
    lv_label_set_text(bl, "ACCEPT");
    lv_obj_center(bl);
}

void onboarding_screen_show()
{
    lv_scr_load(screen);
}

bool onboarding_screen_is_active(){return screen&&lv_screen_active()==screen;}
