#pragma once
#include <lvgl.h>

void wardriver_screen_create();
void wardriver_screen_show();
bool wardriver_screen_is_active();
void wardriver_screen_update();
void wardriver_bg_tick();
void wardriver_stop();
bool wardriver_storage_pending();
bool wardriver_is_running();
int  wardriver_get_wifi_count();
int  wardriver_get_bt_count();

void wardriver_screen_stop();

void wardriver_screen_hidden();
bool wardriver_internal_navigation();
