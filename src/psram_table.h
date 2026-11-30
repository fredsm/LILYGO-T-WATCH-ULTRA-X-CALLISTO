#pragma once
#include "memory_manager.h"
#include <stddef.h>
#include <stdint.h>
#include <type_traits>

// CPU-owned result/history tables only. Allocate once on first use, retain
// their contents for readers after a tool stops. Never consume internal SRAM
// as a fallback: radio, DMA buffers and RTOS stacks need that memory.
template<class T>
bool ensure_psram_table(T*& table,size_t count,MemoryOwner owner=MemoryOwner::Other){
    static_assert(std::is_trivial<T>::value,"PSRAM table entries must be trivial");
    if(table)return true;
    if(!count||count>SIZE_MAX/sizeof(T))return false;
    table=static_cast<T*>(tw_memory::allocate(owner,count*sizeof(T)));
    return table!=nullptr;
}

template<class T>
void release_psram_table(T*& table,size_t count,MemoryOwner owner=MemoryOwner::Other){
    if(table){tw_memory::release(owner,table,count*sizeof(T));table=nullptr;}
}
