#pragma once
#include "FreeRTOS.h"
using TaskHandle_t=void*;
using TaskFunction_t=void(*)(void*);
namespace sim_task_mock {
inline int last_core=-1, last_priority=-1, current_priority=-1;
inline unsigned last_stack=0;
inline bool fail_create=false;
}
inline int xTaskCreatePinnedToCore(TaskFunction_t fn,const char*,unsigned stack,void* arg,int priority,TaskHandle_t* handle,int core){
    sim_task_mock::last_core=core;
    sim_task_mock::last_priority=priority;
    sim_task_mock::last_stack=stack;
    if(sim_task_mock::fail_create)return 0;
    if(handle)*handle=reinterpret_cast<void*>(1);
    fn(arg);return pdPASS;
}
inline void vTaskPrioritySet(TaskHandle_t,int priority){sim_task_mock::current_priority=priority;}
inline void vTaskDelay(unsigned){}
inline void vTaskDelete(TaskHandle_t){}
