#pragma once
#include <esp_heap_caps.h>
#include <stddef.h>
#include <stdint.h>
#include <type_traits>

// CPU-owned result/history tables only. Allocate once on first use, retain
// their contents for readers after a tool stops. Never consume internal SRAM
// as a fallback: radio, DMA buffers and RTOS stacks need that memory.
template<class T>
bool ensure_psram_table(T*& table,size_t count){
    static_assert(std::is_trivial<T>::value,"PSRAM table entries must be trivial");
    if(table)return true;
    if(!count||count>SIZE_MAX/sizeof(T))return false;
    table=static_cast<T*>(heap_caps_calloc(count,sizeof(T),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    return table!=nullptr;
}
