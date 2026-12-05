#include "wifi_radio_screen.h"
#include "wifi_screen.h"
#include "wifi_manager.h"
// Both entry points open the very same core WiFi screen.
void wifi_radio_screen_create(){wifi_screen_create();}
void wifi_radio_screen_show(){wifi_screen_show();}
bool wifi_radio_screen_is_active(){return wifi_screen_is_active();}
bool wifi_radio_screen_is_powered(){return wifi_manager_powered();}
void wifi_radio_screen_set_powered(bool on){wifi_manager_set_powered(on);}
