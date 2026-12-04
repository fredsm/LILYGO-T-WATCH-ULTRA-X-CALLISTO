#include "lora_radio_screen.h"
#include "radio_tool_ui.h"
namespace { RadioToolUI ui(true); }
void lora_radio_screen_create(){ui.create();}
void lora_radio_screen_show(){ui.show();}
void lora_radio_screen_stop(){ui.stop();}
bool lora_radio_screen_is_active(){return ui.active();}
bool lora_radio_screen_back(){return ui.back();}

void lora_radio_show_page(RadioToolUI::Page page){ui.show(page);}
