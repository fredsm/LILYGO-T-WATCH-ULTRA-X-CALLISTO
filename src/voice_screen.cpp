#include "screen_owner.h"
#include "voice_screen.h"
#include "assist_manager.h"
#include "tool_policy.h"
#include "tools_screen.h"
#include <lvgl.h>
#include <cstdlib>
#include <cstdio>

static lv_obj_t  *s_scr, *s_status, *s_btn, *s_btnlbl, *s_you, *s_udda;
static lv_timer_t *s_tick = nullptr;

// --- voicebox stile KITT (Supercar): fila di LED rossi che pulsano col mic ---
// voicebox KITT: 3 colonne di segmenti rettangolari rossi (la centrale piu'
// alta), con bagliore (glow) sui segmenti accesi.
#define NCOL 3
static const uint8_t COL_MAX[NCOL] = {5, 7, 5};
static lv_obj_t *s_seg[NCOL][7];

static void kitt_set(int lvl)   // 0..100 -> riempie le 3 colonne dal basso
{
    if (lvl < 0) lvl = 0; if (lvl > 100) lvl = 100;
    for (int col = 0; col < NCOL; col++) {
        // piccola oscillazione indipendente per colonna: le 3 barre "ballano"
        // come il modulatore vocale di KITT quando c'e' voce.
        int j = lvl;
        if (lvl > 5) { j = lvl + (rand() % 31 - 15); if (j < 0) j = 0; if (j > 100) j = 100; }
        int n = (j * COL_MAX[col] + 50) / 100;      // segmenti accesi
        for (int s = 0; s < COL_MAX[col]; s++) {
            lv_obj_t *seg = s_seg[col][s];
            if (!seg) continue;
            bool on = s < n;
            lv_obj_set_style_bg_color(seg,
                on ? lv_color_make(0xff, 0x22, 0x00) : lv_color_make(0x1a, 0x02, 0x00),
                LV_PART_MAIN);
            lv_obj_set_style_shadow_width(seg, on ? 10 : 0, LV_PART_MAIN);  // glow
        }
    }
}

static uint32_t request=0;
static AssistState shown=AssistState::Idle;
static void set_status(const char* text){if(s_status)lv_label_set_text(s_status,text);}
static void tick_cb(lv_timer_t*){
    if(!request)return;
    AssistResult r;
    if(!assist_result(request,r)){request=0;shown=AssistState::Idle;lv_label_set_text(s_btnlbl,"SPEAK");return;}
    if(r.state==AssistState::Recording){
        kitt_set(r.level);lv_label_set_text_fmt(s_status,"Recording... %lus",(unsigned long)(r.elapsed_ms/1000));
        lv_label_set_text(s_btnlbl,"STOP");
    }else if(r.state!=shown){
        kitt_set(0);
        if(r.state==AssistState::Saving||r.state==AssistState::Uploading||r.state==AssistState::Cancelling){
            lv_label_set_text(s_btnlbl,"WAIT");set_status(r.status);
        }else{
            if(r.transcript[0])lv_label_set_text_fmt(s_you,"You: %s",r.transcript);
            else lv_label_set_text(s_you,"");
            lv_label_set_text(s_udda,r.response[0]?r.response:"(no response)");
            set_status(r.state==AssistState::Complete?"Ready - swipe up to exit":r.status);
            lv_label_set_text(s_btnlbl,"AGAIN");
        }
    }
    shown=r.state;
}
static void on_btn(lv_event_t*){
    AssistResult r;
    if(request&&assist_result(request,r)){
        if(r.state==AssistState::Recording){assist_finish(request);tick_cb(nullptr);return;}
        if(r.state==AssistState::Saving||r.state==AssistState::Uploading||r.state==AssistState::Cancelling){assist_cancel(request);return;}
    }
    request=assist_start();
    if(!request){set_status(assist_start_error());return;}
    shown=AssistState::Idle;lv_label_set_text(s_you,"");lv_label_set_text(s_udda,"");tick_cb(nullptr);
}

static void on_gesture(lv_event_t *e)
{
    if (lv_indev_get_gesture_dir(lv_event_get_indev(e)) == LV_DIR_TOP) {
        voice_screen_stop();
        tools_screen_show();
    }
}

static void build()
{
    s_scr = owned_screen_create("Assist","voice");
    lv_obj_set_style_bg_color(s_scr, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_scr, on_gesture, LV_EVENT_GESTURE, nullptr);
    lv_obj_add_event_cb(s_scr,[](lv_event_t*){voice_screen_stop();},LV_EVENT_SCREEN_UNLOAD_START,nullptr);
    lv_obj_set_flex_flow(s_scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(s_scr, 10, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_scr, 8, LV_PART_MAIN);

    lv_obj_t *title = lv_label_create(s_scr);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_label_set_text(title, "Assist");

    s_status = lv_label_create(s_scr);
    lv_obj_set_style_text_color(s_status, lv_color_make(0x88, 0x88, 0x88), LV_PART_MAIN);
    lv_obj_set_width(s_status, lv_pct(92));
    lv_label_set_long_mode(s_status, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_status, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(s_status, "Tap SPEAK and ask your question");

    // voicebox KITT: riquadro nero con 3 colonne di segmenti rossi rettangolari.
    // Sized to ~3/4 of the 410 px display width so the ESP-SR wake-word
    // listener's level meter is the visual centrepiece of the tile.
    lv_obj_t *kitt = lv_obj_create(s_scr);
    lv_obj_set_size(kitt, LV_SIZE_CONTENT, 210);
    lv_obj_set_style_bg_color(kitt, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(kitt, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(kitt, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(kitt, lv_color_make(0x1a, 0x1a, 0x1a), LV_PART_MAIN);
    lv_obj_set_style_radius(kitt, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_hor(kitt, 30, LV_PART_MAIN);
    lv_obj_set_style_pad_ver(kitt, 16, LV_PART_MAIN);
    lv_obj_clear_flag(kitt, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(kitt, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(kitt, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(kitt, 28, LV_PART_MAIN);   // spazio fra le 3 barre
    for (int col = 0; col < NCOL; col++) {
        lv_obj_t *bar = lv_obj_create(kitt);
        lv_obj_set_size(bar, 60, LV_SIZE_CONTENT);
        lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(bar, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(bar, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_row(bar, 6, LV_PART_MAIN);
        lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_COLUMN_REVERSE);   // riempie dal basso
        lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        for (int s = 0; s < COL_MAX[col]; s++) {
            lv_obj_t *seg = lv_obj_create(bar);
            lv_obj_set_size(seg, 60, 16);             // rettangolo largo e basso
            lv_obj_set_style_radius(seg, 1, LV_PART_MAIN);
            lv_obj_set_style_border_width(seg, 0, LV_PART_MAIN);
            lv_obj_set_style_bg_color(seg, lv_color_make(0x1a, 0x02, 0x00), LV_PART_MAIN);
            lv_obj_set_style_bg_opa(seg, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_shadow_color(seg, lv_color_make(0xff, 0x30, 0x10), LV_PART_MAIN);
            lv_obj_set_style_shadow_width(seg, 0, LV_PART_MAIN);   // glow acceso da kitt_set
            lv_obj_set_style_shadow_spread(seg, 1, LV_PART_MAIN);
            lv_obj_set_style_shadow_opa(seg, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_clear_flag(seg, LV_OBJ_FLAG_SCROLLABLE);
            s_seg[col][s] = seg;
        }
    }

    s_btn = lv_button_create(s_scr);
    lv_obj_set_size(s_btn, 170, 74);
    lv_obj_set_style_bg_color(s_btn, lv_color_make(0x00, 0x55, 0x2b), LV_PART_MAIN);
    lv_obj_add_event_cb(s_btn, on_btn, LV_EVENT_CLICKED, nullptr);
    s_btnlbl = lv_label_create(s_btn);
    lv_obj_set_style_text_font(s_btnlbl, &lv_font_montserrat_28, LV_PART_MAIN);
    lv_label_set_text(s_btnlbl, "SPEAK");
    lv_obj_center(s_btnlbl);

    s_you = lv_label_create(s_scr);
    lv_obj_set_style_text_color(s_you, lv_color_make(0x33, 0xBB, 0xFF), LV_PART_MAIN);
    lv_obj_set_width(s_you, lv_pct(92));
    lv_label_set_long_mode(s_you, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_you, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(s_you, "");

    s_udda = lv_label_create(s_scr);
    lv_obj_set_style_text_color(s_udda, lv_color_make(0x00, 0xDD, 0x77), LV_PART_MAIN);
    lv_obj_set_style_text_font(s_udda, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_width(s_udda, lv_pct(92));
    lv_label_set_long_mode(s_udda, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_udda, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(s_udda, "");
}

void voice_screen_show()
{
    if(!tool_policy_enabled("Assist"))return;
    if (!s_scr) build();
    if(!request){
        shown=AssistState::Idle;lv_label_set_text(s_btnlbl,"SPEAK");
        lv_label_set_text(s_you,"");lv_label_set_text(s_udda,"");
        set_status("Tap SPEAK and ask your question");kitt_set(0);
    }
    lv_scr_load(s_scr);
    if(!s_tick)s_tick=lv_timer_create(tick_cb,100,nullptr);
}
void voice_screen_stop(){if(request)assist_cancel(request);request=0;shown=AssistState::Idle;}
