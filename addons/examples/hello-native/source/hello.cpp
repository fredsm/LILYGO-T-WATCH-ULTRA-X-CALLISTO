// Freestanding trusted fixture. No external imports or static constructors.
#include <twatch/native.h>
static uint32_t count;
static tw_handle screen,label,button;
static uint32_t started;
static void clear(void* p,size_t n){auto* b=static_cast<volatile uint8_t*>(p);while(n--)*b++=0;}
static void text(tw_text& t,const char* value){
    unsigned n=0;while(value[n]&&n<TW_TEXT_MAX){t.bytes[n]=value[n];++n;}
    t.length=uint16_t(n);t.bytes[n]=0;
}
static tw_status widget(tw_native_frame& f,tw_widget_kind kind,tw_handle parent,const char* caption,tw_handle& result){
    tw_widget_spec spec;clear(&spec,sizeof(spec));spec.kind=kind;spec.parent=parent;text(spec.text,caption);
    return f.api->ui_create(f.owner,&spec,&result);
}
static tw_status start(tw_native_frame& f){
    if(started||count)return TW_INVALID; // verifies fresh data/BSS on reload
    started=1;
    if(widget(f,TW_WIDGET_SCREEN,{},"Native C++",screen)!=TW_OK||
       widget(f,TW_WIDGET_LABEL,screen,"Count: 0",label)!=TW_OK||
       widget(f,TW_WIDGET_BUTTON,screen,"Count",button)!=TW_OK)return TW_IO_ERROR;
    // A permission check must deny an ungranted read.
    tw_power_snapshot power;clear(&power,sizeof(power));
    auto rc=f.api->power_read(f.owner,5000,&power);
    if(rc!=TW_DENIED)return TW_INVALID;
    return f.api->navigate_show(f.owner,screen);
}
static tw_status event(tw_native_frame& f){
    if(!started)return TW_INVALID;
    if(f.event.kind==TW_EVENT_CLICK&&f.event.subject.slot==button.slot&&f.event.subject.generation==button.generation){
        if(++count==10)count=0;
        tw_text t;clear(&t,sizeof(t));
        // Only single-digit display in this minimal fixture; no libc format calls.
        char caption[]="Count: 0";caption[7]=char('0'+count);text(t,caption);
        return f.api->ui_set_text(f.owner,label,&t);
    }
    return TW_OK;
}
// For host fixture linker. The ESP module wrapper forwards app_main to
// this entry in the exact argv convention of Espressif's application loader.
extern "C" int twatch_fixture_entry(int argc,char** argv){
    if(argc!=2||!argv||!argv[1])return 1;
    auto& f=*reinterpret_cast<tw_native_frame*>(argv[1]);
    if(!tw_native_frame_valid(&f))return 1;
    if(f.operation==TW_NATIVE_START)f.result=start(f);
    else if(f.operation==TW_NATIVE_EVENT)f.result=event(f);
    else {started=0;f.result=TW_OK;} // no SDK, no retained pointers
    return 0;
}
