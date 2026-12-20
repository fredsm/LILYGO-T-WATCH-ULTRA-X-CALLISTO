#pragma once
#include "gps_aga.h"
#include <ctime>

namespace gps_aga::settings {
// Nonsecret settings and durable provider quota. Called only on explicit
// settings operations / request admission, never during an HTTP transfer.
struct State {Config config{};uint32_t quota=0,sequence=0;};
enum class Result:uint8_t {Ok,Busy,Unavailable,LegacyInvalid,Damaged,WriteFailed,QuotaDenied};
const char* text(Result);
Result load(State&);
Result save(const Config&,State&);
Result reserve(const Config& expected,const tm& day,State&);
}
