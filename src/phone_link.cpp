#include "phone_link.h"
// The unauthenticated legacy threat mirror is retired. BLE Smart Link
// Manager replaces it in Stage 4; no compatibility service is exposed.
bool phone_link_start(){return false;}
void phone_link_stop(){}
bool phone_link_active(){return false;}
bool phone_link_connected(){return false;}
void phone_link_bg_tick(){}
