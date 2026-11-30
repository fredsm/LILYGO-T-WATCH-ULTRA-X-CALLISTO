#include "../../src/task_policy.h"
#include <cstdlib>
#define CHECK(x) do { if(!(x)) std::abort(); } while(0)
namespace {
void job(void* arg){++*static_cast<unsigned*>(arg);}
}
int main(){
    // Test the real creation wrapper against the host API mock. This checks
    // affinity, stack, priority and caller-visible error/handle preservation,
    // not SMP scheduling latency (requires ESP32-S3 hardware).
    unsigned ran=0;
    TaskHandle_t handle=nullptr;
    CHECK(watch_tasks::ui_core==1);
    CHECK(watch_tasks::start_background(job,"test",4096,&ran,&handle)==pdPASS);
    CHECK(ran==1 && handle);
    CHECK(sim_task_mock::last_core==tskNO_AFFINITY);
    CHECK(sim_task_mock::last_priority==watch_tasks::background_priority);
    CHECK(sim_task_mock::last_stack==4096);
    watch_tasks::prioritize_ui();
    CHECK(sim_task_mock::current_priority==watch_tasks::ui_priority);
    CHECK(watch_tasks::ui_priority>watch_tasks::background_priority);
    sim_task_mock::fail_create=true;
    CHECK(watch_tasks::start_background(job,"test",4096,&ran)!=pdPASS);
    CHECK(ran==1);
}
