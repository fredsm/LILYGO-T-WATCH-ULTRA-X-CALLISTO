#pragma once
#include <stdint.h>
void encryption_screen_create();
void encryption_screen_show();
void encryption_screen_show_file(const char* path,uint32_t media_generation);
bool encryption_screen_is_active();
bool encryption_screen_back();
void encryption_screen_stop();
