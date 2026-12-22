#pragma once
#include <cstddef>
#include <cstdint>
// Worker-only HTTPS GET; request path is encrypted on the watch. The token
// is a UI-reserved, one-use relay stream. Always releases it before returning.
enum class PhoneHttpsResult:uint8_t { Ok, Transport, Trust, Http, Invalid };
PhoneHttpsResult phone_https_get(uint32_t token,const char* host,const char* path,
                               char* body,size_t cap,int& status);
