#pragma once
#include <lvgl.h>

// PIN authentication is independent of the power manager's temporary input lock.
void pin_lock_init(lv_obj_t* clock);
void pin_lock_restore();        // reload internal flash state on boot
void pin_lock_activate();
bool pin_lock_active();
bool pin_lock_unlock_screen_active();
bool pin_lock_handle_back();   // toggle keypad / protected clock, consume Back
void pin_lock_show_unlock();   // show keypad on wake without entering a digit
void pin_lock_on_screenoff();  // discard partial PIN and return to locked clock
void pin_lock_enforce();       // reject incidental navigation while locked

// Shared padlock artwork for the clock status indicator and shortcut.
lv_obj_t* pin_lock_icon_create(lv_obj_t* parent, lv_color_t color, int size);

// Settings entry for first-time PIN creation and authenticated PIN changes.
bool pin_settings_configured();
bool pin_settings_is_active();
void pin_settings_show();
void pin_settings_show_from(void (*return_to)());
bool pin_settings_back();
// Scoped UI challenge for sensitive local records. Uses the configured watch
// PIN. A user-configured PIN is required; the factory default is not accepted.
bool pin_challenge_show(const char* heading, void (*complete)(bool));
bool pin_challenge_back();

bool pin_challenge_is_active();
