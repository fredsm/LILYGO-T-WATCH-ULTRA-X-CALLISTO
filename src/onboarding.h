#pragma once
#include <lvgl.h>

// Local-only first-use authorized-use disclaimer. Only its acceptance flag
// is stored in NVS. No contact data, identifier, or network request.
void onboarding_init();            // remove legacy collection keys at boot
bool onboarding_needed();           // true until the user has accepted once
void onboarding_screen_create();
void onboarding_screen_show();
bool onboarding_screen_is_active();
