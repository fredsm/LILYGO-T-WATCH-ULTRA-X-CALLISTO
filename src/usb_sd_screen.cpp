#include "screen_owner.h"
#include "tool_policy.h"
#include "usb_sd_screen.h"
#include "usb_sd.h"
#include "usb_sd_transfer.h"
#include "sd_manager_screen.h"
#include <LilyGoLib.h>
#include <SD.h>
#include "storage_manager.h"
#include <stdio.h>

// Defined in tools_screen.cpp
void tools_screen_show();

static lv_obj_t *usb_sd_screen;
static lv_obj_t *status_label;
static lv_obj_t *card_label;
static lv_obj_t *usage_label;
static lv_obj_t *io_label;
static lv_obj_t *retry_label;
static lv_obj_t *timing_label;
static lv_obj_t *rate_label;
static lv_obj_t *start_btn;
static lv_obj_t *start_label;
static bool s_confirm_eject=false;
static uint32_t s_confirm_tick=0;
static bool confirm_pending(){
    if(!usb_sd_media_present()||lv_tick_elaps(s_confirm_tick)>=15000)s_confirm_eject=false;
    return s_confirm_eject;
}

// Used-bytes is the only expensive read here — it walks the entire FAT to
// count occupied clusters (~30–100 ms on FAT32, faster on exFAT). We cache
// the last computed value and only refresh on screen-open and after the
// USB mount cycles, never on the 500 ms screen-refresh timer. That keeps
// the contention off the shared SD/SPI bus during normal background
// logging by the other detectors.
static uint64_t s_used_bytes  = 0;
static uint64_t s_total_bytes = 0;
static bool     s_usage_known = false;

// ---- refresh ---------------------------------------------------------------

static void update_card_label()
{
    uint64_t bytes = usb_sd_card_bytes();
    if (bytes == 0) {
        lv_label_set_text(card_label, "Card: none");
        return;
    }
    // Report in GB with one decimal, the way card capacities are advertised.
    double gb = (double)bytes / 1000000000.0;
    char buf[32];
    snprintf(buf, sizeof(buf), "Card: %.1f GB", gb);
    lv_label_set_text(card_label, buf);
}

// Display the cached used-bytes figure. The value comes from
// recompute_usage() — this just renders whatever's in the cache.
//
// Unit auto-scales (KB / MB / GB) so a tiny usage like 4 MB of detector
// logs on a 32 GB card doesn't truncate to "0.00 GB". Percent shows
// "<1%" instead of "0%" whenever there's *any* non-zero usage, for the
// same reason — 4 MB / 32 GB rounds to 0 % otherwise.
static void update_usage_label()
{
    const auto usage=storage_usage();
    s_usage_known=usage.valid;s_total_bytes=usage.total;s_used_bytes=usage.used;

    if (usb_sd_card_bytes() == 0) {
        // No card → nothing meaningful to show.
        lv_label_set_text(usage_label, "Usage: --");
        return;
    }
    if (!s_usage_known || s_total_bytes == 0) {
        lv_label_set_text(usage_label, "Usage: ...");
        return;
    }

    // Pick the right unit so the visible digits are meaningful.
    char size_buf[24];
    if (s_used_bytes == 0) {
        snprintf(size_buf, sizeof(size_buf), "empty");
    } else if (s_used_bytes < 1024ULL * 1024) {
        snprintf(size_buf, sizeof(size_buf), "%llu KB",
                 (unsigned long long)(s_used_bytes / 1024ULL));
    } else if (s_used_bytes < 1000ULL * 1000 * 1000) {
        snprintf(size_buf, sizeof(size_buf), "%llu MB",
                 (unsigned long long)(s_used_bytes / (1000ULL * 1000)));
    } else {
        double used_gb = (double)s_used_bytes / 1000000000.0;
        snprintf(size_buf, sizeof(size_buf), "%.2f GB", used_gb);
    }

    // Percentage — guard against div-by-zero (s_total_bytes > 0 here per
    // the early-return above) and show "<1%" for any non-zero usage that
    // rounds to zero, so the user can tell "there's some data" apart
    // from "there's nothing".
    char pct_buf[12];
    if (s_used_bytes == 0) {
        snprintf(pct_buf, sizeof(pct_buf), "0%%");
    } else {
        double ratio = 100.0 * (double)s_used_bytes / (double)s_total_bytes;
        int pct = (int)(ratio + 0.5);
        if (pct == 0) snprintf(pct_buf, sizeof(pct_buf), "<1%%");
        else          snprintf(pct_buf, sizeof(pct_buf), "%d%%", pct);
    }

    char buf[48];
    snprintf(buf, sizeof(buf), "Usage: %s  (%s)", size_buf, pct_buf);
    lv_label_set_text(usage_label, buf);
}

// Walk the FAT once to refresh the cached used/total bytes. Skips the work
// when the card is unmounted OR currently exposed over USB MSC (host owns
// the FAT in the latter case — querying it would race with host I/O).
static void recompute_usage()
{
    if (usb_sd_is_running() || !storage_stats().media) return;
    storage_request_usage();
}

static void update_start_button()
{
    bool running = usb_sd_is_running();
    lv_label_set_text(start_label, confirm_pending() ? "CONFIRM" :
        usb_sd_preparing() ? (usb_sd_stop_pending() ? "WAITING" : "CANCEL") :
        usb_sd_media_present() ? "UNMOUNT" :
        (running || storage_needs_remount() || usb_sd_stop_pending()) ? "WAITING" : "MOUNT");
    lv_obj_set_style_bg_color(start_btn,
        running ? lv_color_make(0xCC, 0x00, 0x00)
                : lv_color_make(0x00, 0xAA, 0x44),
        LV_PART_MAIN);
}

static void update_status()
{
    const auto io=usb_sd_diagnostics();
    if (confirm_pending()) {
        lv_label_set_text(status_label,"Ejected safely on PC? CONFIRM");
        lv_obj_set_style_text_color(status_label,lv_color_hex(0xffcc00),LV_PART_MAIN);
    } else if (usb_sd_reconnecting()) {
        lv_label_set_text(status_label,usb_sd_stop_pending()?"Cancelling USB mount...":"Reconnecting USB...");
        lv_obj_set_style_text_color(status_label,lv_color_hex(0xffcc00),LV_PART_MAIN);
    } else if (usb_sd_stop_pending()) {
        lv_label_set_text(status_label,usb_sd_media_present()?"Eject on PC, then UNMOUNT":"Returning SD to watch...");
        lv_obj_set_style_text_color(status_label,lv_color_hex(0xffcc00),LV_PART_MAIN);
    } else if (usb_sd_preparing()) {
        lv_label_set_text(status_label,"Checking SD sectors...");
        lv_obj_set_style_text_color(status_label,lv_color_hex(0xffcc00),LV_PART_MAIN);
    } else if (storage_needs_remount()) {
        lv_label_set_text(status_label,"Waiting for SD remount");
        lv_obj_set_style_text_color(status_label,lv_color_hex(0xffcc00),LV_PART_MAIN);
    } else if (io.fault) {
        lv_label_set_text(status_label,io.fault);
        lv_obj_set_style_text_color(status_label,lv_color_make(0xff,0x77,0x55),LV_PART_MAIN);
    } else if (!usb_sd_is_running()) {
        if (usb_sd_card_bytes() == 0) {
            lv_label_set_text(status_label, "No SD card inserted");
            lv_obj_set_style_text_color(status_label,
                lv_color_make(0xFF, 0x55, 0x55), LV_PART_MAIN);
        } else {
            lv_label_set_text(status_label, "Ready - press MOUNT");
            lv_obj_set_style_text_color(status_label,
                lv_color_make(0x00, 0x88, 0x00), LV_PART_MAIN);
        }
    } else if (usb_sd_host_active()) {
        lv_label_set_text(status_label, "Host active - do not unplug");
        lv_obj_set_style_text_color(status_label,
            lv_color_make(0x00, 0xCC, 0x66), LV_PART_MAIN);
    } else {
        lv_label_set_text(status_label, io.reads||io.writes ? "Mounted - open the drive" : "Mounted - connect or reconnect USB");
        lv_obj_set_style_text_color(status_label,
            lv_color_make(0xFF, 0xCC, 0x00), LV_PART_MAIN);
    }
}

static void refresh()
{
    update_card_label();
    update_usage_label();   // paints the cached value; no FAT scan here
    update_start_button();
    const auto io=usb_sd_diagnostics();
    lv_label_set_text_fmt(io_label,"R:%lu W:%lu Err:%lu Late:%lu",(unsigned long)io.reads,(unsigned long)io.writes,(unsigned long)io.errors,(unsigned long)io.late_io);
    if(io.fault_latched&&io.write_clock_hz)
        lv_label_set_text_fmt(retry_label,"LBA:%lu T:%02X %lu MHz",(unsigned long)io.last_failed_sector,(unsigned)io.write_token,(unsigned long)(io.write_clock_hz/1000000));
    else if(io.fault_latched)
        lv_label_set_text_fmt(retry_label,"Eject required - LBA:%lu",(unsigned long)io.last_failed_sector);
    else if(io.last_failed_sector!=UINT32_MAX)
        lv_label_set_text_fmt(retry_label,"LBA:%lu F:%u R:%lu MHz",(unsigned long)io.last_failed_sector,(unsigned)io.single_fault,(unsigned long)(io.clock_hz/1000000));
    else if(io.batch_failed_sector!=UINT32_MAX)lv_label_set_text_fmt(retry_label,"B:%lu F:%u %lu MHz",(unsigned long)io.batch_failed_sector,(unsigned)io.batch_fault,(unsigned long)(io.batch_clock_hz/1000000));
    else if(io.boot_lba!=UINT32_MAX&&!usb_sd_media_present())lv_label_set_text_fmt(retry_label,"Check LBA:%lu  %lu MHz",(unsigned long)io.boot_lba,(unsigned long)(io.clock_hz/1000000));
    else lv_label_set_text_fmt(retry_label,"Retry:%lu R/W:%lu/%lu MHz",(unsigned long)io.retries,(unsigned long)(io.clock_hz/1000000),(unsigned long)(usb_sd_operation_clock(io.clock_hz,true)/1000000));
    char ready[20]="--",first[20]="--";
    if(io.ready_ms!=UINT32_MAX)snprintf(ready,sizeof(ready),"%lu ms",(unsigned long)io.ready_ms);
    if(io.first_read_ms!=UINT32_MAX)snprintf(first,sizeof(first),"%lu ms",(unsigned long)io.first_read_ms);
    lv_label_set_text_fmt(timing_label,"Ready: %s  First read: %s",ready,first);
    lv_label_set_text_fmt(rate_label,"R/W: %lu/%lu KiB/s  C:%lu B:%lu%s\nAhead: %lu sectors / %lu hits / %lu unused",
        (unsigned long)io.read_kib_s,(unsigned long)io.write_kib_s,
        (unsigned long)io.cache_hits,(unsigned long)io.batch_reads,io.batch_paused?" (pause)":"",(unsigned long)io.batch_sectors,(unsigned long)io.cached_sectors,(unsigned long)io.unused_sectors);
    update_status();
}

static void on_refresh(lv_timer_t *)
{
    // Only enqueue a metadata refresh if the remounted card has no
    // cached result; the actual FAT scan is performed by the worker.
    if (!usb_sd_screen_is_active()) return;
    const auto u=storage_usage();
    if(!usb_sd_is_running() && !u.valid && !u.pending)recompute_usage();
    refresh();
}

// ---- event handlers --------------------------------------------------------

static void on_start_stop(lv_event_t *)
{
    bool was_running = usb_sd_is_running();
    if (usb_sd_preparing()) {
        usb_sd_stop();
    } else if (usb_sd_media_present()) {
        if (confirm_pending()) {
            s_confirm_eject=false;
            usb_sd_confirm_ejected();
        } else {
            usb_sd_stop();
            // If the host only unmounted the filesystem, it may keep polling
            // this LUN. Require a second tap after safe eject on the computer.
            if(usb_sd_media_present()){
                s_confirm_tick=lv_tick_get();s_confirm_eject=true;
            }
        }
    } else if (was_running || storage_needs_remount() || usb_sd_stop_pending()) {
        refresh();return;
    } else if (!usb_sd_start()) {
        refresh();
        if (!usb_sd_diagnostics().fault && usb_sd_card_bytes()) lv_label_set_text(status_label,"SD busy - retry once writes finish");
        return;
    }

    // After an unmount the host may have written or deleted files — the
    // cached usage figure is now stale. Re-scan the FAT once (the only
    // place this expensive call happens outside of screen-open).
    if (was_running) recompute_usage();

    refresh();
}

// BACK leaves USB SD running if it was mounted — the drive stays available to
// the host while you use other watch screens. Stop it explicitly with UNMOUNT.

// ---- layout ----------------------------------------------------------------

static lv_obj_t *make_button(lv_obj_t *parent, const char *text,
                             lv_coord_t w, lv_coord_t h, lv_color_t bg)
{
    lv_obj_t *btn = lv_obj_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(btn, bg, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(btn, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(btn, 0, LV_PART_MAIN);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    // White: this button's bg is a caller-supplied color, so the label
    // stays readable regardless of which one gets passed in.
    lv_obj_set_style_text_color(lbl, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_center(lbl);
    return btn;
}

void usb_sd_screen_create()
{
    if(usb_sd_screen)return;
    usb_sd_screen = owned_screen_create("SD Manager","usb sd");
    lv_obj_set_style_bg_color(usb_sd_screen, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_border_width(usb_sd_screen, 0, LV_PART_MAIN);

    // Title — font_48 to match the PAGER / SETTINGS headers.
    lv_obj_t *title = lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_color(title, lv_color_make(0x00, 0xFF, 0x00), LV_PART_MAIN);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, LV_PART_MAIN);
    lv_label_set_text(title, "USB SD");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 12);

    // Each non-title row sits 20 px lower than before to clear the font_48
    // header (which extends to ~y=60 from its y=12 origin) without touching
    // the next row.

    // Status line
    status_label = lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(status_label, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(status_label, lv_color_make(0x00, 0x88, 0x00), LV_PART_MAIN);
    lv_label_set_text(status_label, "Ready");
    lv_obj_align(status_label, LV_ALIGN_TOP_MID, 0, 84);

    // Card capacity
    card_label = lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(card_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(card_label, lv_color_make(0x00, 0xCC, 0x00), LV_PART_MAIN);
    lv_label_set_text(card_label, "Card: none");
    lv_obj_align(card_label, LV_ALIGN_TOP_MID, 0, 116);

    // Usage — bytes currently in use, shown immediately below the card
    // size. Pulled from the cached value the on_refresh tick never
    // recomputes (only screen-open + after-unmount do, see
    // recompute_usage()), so this row has zero ongoing SD-I/O cost.
    usage_label = lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(usage_label, &lv_font_montserrat_20, LV_PART_MAIN);
    lv_obj_set_style_text_color(usage_label, lv_color_make(0x00, 0xAA, 0x00), LV_PART_MAIN);
    lv_label_set_text(usage_label, "Usage: --");
    lv_obj_align(usage_label, LV_ALIGN_TOP_MID, 0, 144);

    io_label=lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(io_label,&lv_font_montserrat_16,LV_PART_MAIN);
    lv_obj_set_style_text_color(io_label,lv_color_hex(0xaaaaaa),LV_PART_MAIN);
    lv_obj_align(io_label,LV_ALIGN_TOP_MID,0,174);

    retry_label=lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(retry_label,&lv_font_montserrat_16,LV_PART_MAIN);
    lv_obj_set_style_text_color(retry_label,lv_color_hex(0xaaaaaa),LV_PART_MAIN);
    lv_obj_align(retry_label,LV_ALIGN_TOP_MID,0,194);

    timing_label=lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(timing_label,&lv_font_montserrat_14,LV_PART_MAIN);
    lv_obj_set_style_text_color(timing_label,lv_color_hex(0xaaaaaa),LV_PART_MAIN);
    lv_obj_align(timing_label,LV_ALIGN_TOP_MID,0,214);

    rate_label=lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(rate_label,&lv_font_montserrat_14,LV_PART_MAIN);
    lv_obj_set_style_text_color(rate_label,lv_color_hex(0xaaaaaa),LV_PART_MAIN);
    lv_obj_align(rate_label,LV_ALIGN_TOP_MID,0,232);

    // Mount / Unmount button
    start_btn = make_button(usb_sd_screen, "MOUNT", 220, 64,
                            lv_color_make(0x00, 0xAA, 0x44));
    lv_obj_align(start_btn, LV_ALIGN_TOP_MID, 0, 258);
    start_label = lv_obj_get_child(start_btn, 0);
    lv_obj_add_event_cb(start_btn, on_start_stop, LV_EVENT_CLICKED, NULL);

    // Explanatory note
    lv_obj_t *note = lv_label_create(usb_sd_screen);
    lv_obj_set_style_text_font(note, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_color(note, lv_color_make(0x00, 0x77, 0x00), LV_PART_MAIN);
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(note, 360);
    lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_label_set_text(note,
        "MOUNT pauses watch SD, LoRa and NFC access. Stop active radio tools first.\n\n"
        "Safely eject on the computer first. If still mounted, tap UNMOUNT, then CONFIRM. Wait for Ready.\n\n"
        "C: cache hits. B: bulk reads (off = fallback).\nIf not detected, reconnect the USB cable.");
    lv_obj_align(note, LV_ALIGN_TOP_MID, 0, 330);

    lv_timer_create(on_refresh, 500, NULL);
}

void usb_sd_screen_show()
{
    if(!tool_policy_enabled("SD Manager"))return;
    usb_sd_screen_create();
    s_confirm_eject=false;
    // One FAT scan per screen-open — the user is actively looking at this
    // info, so it's worth paying ~50 ms once to give them a fresh value.
    recompute_usage();
    refresh();
    lv_scr_load(usb_sd_screen);
}

bool usb_sd_screen_is_active()
{
    return lv_screen_active() == usb_sd_screen;
}

bool usb_sd_screen_back(){
    if(!usb_sd_screen_is_active())return false;
    s_confirm_eject=false;
    if(tool_policy_enabled("SD Manager"))sd_manager_screen_show();
    else tools_screen_show();
    return true;
}
