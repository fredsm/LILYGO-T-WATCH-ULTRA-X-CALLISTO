#include "subghz_radio_screen.h"
#include "radio_tool_ui.h"
namespace { RadioToolUI ui(false); }
void subghz_radio_screen_create(){ui.create();}
void subghz_radio_screen_show(){ui.show();}
void subghz_radio_screen_stop(){ui.stop();}
bool subghz_radio_screen_is_active(){return ui.active();}
bool subghz_radio_screen_back(){return ui.back();}

void subghz_radio_show_page(RadioToolUI::Page page){ui.show(page);}
