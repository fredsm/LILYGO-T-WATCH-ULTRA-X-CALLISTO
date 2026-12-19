#pragma once
#include <stddef.h>
#include <stdint.h>

// Borrowed views into a caller-owned, complete NDEF message. No heap,
// no recursion, no RFAL or LVGL dependency, no automatic actions.
namespace nfc_ndef {
constexpr size_t MaxMessage=512;
constexpr unsigned MaxRecords=32;
struct Bytes { const uint8_t* data=nullptr; size_t size=0; };
struct Record { uint8_t tnf=0; Bytes type,id,payload; };
using Visit=void(*)(const Record&,void*);
// Validate the whole message before publishing any views. Chunked records
// are deliberately unsupported. Zero bytes denotes an empty tag.
bool walk(Bytes message,Visit visit,void* context);
const char* uri_prefix(uint8_t code);
bool text(const Record& record,Bytes& value);
bool uri(const Record& record,const char*& prefix,Bytes& value);
// Appends an individual record to caller-owned storage. The caller marks
// first/last; walk() validates the complete result before it can be used.
bool append(uint8_t* out,size_t capacity,size_t& used,const Record& record,bool first,bool last);
}
