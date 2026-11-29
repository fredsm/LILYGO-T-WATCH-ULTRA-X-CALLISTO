#pragma once
#include <twatch/ui.h>
#include <cstddef>
#include <cstdint>

namespace twatch::sdk {
inline bool same(tw_owner a, tw_owner b) { return a.slot == b.slot && a.generation == b.generation; }
inline bool same(tw_handle a, tw_handle b) { return a.slot == b.slot && a.generation == b.generation; }
inline bool empty(tw_handle a) { return !a.slot && !a.generation; }
inline bool empty(tw_owner a) { return !a.slot && !a.generation; }

// Reject malformed UTF-8, embedded NUL, C0/C1 controls (except optional LF),
// surrogate code points, overlong and out-of-range encodings.
inline bool valid_text(const tw_text& t, bool multiline = false) {
    if (t.length > TW_TEXT_MAX || t.bytes[t.length] != 0) return false;
    const auto* p = reinterpret_cast<const unsigned char*>(t.bytes);
    for (size_t i = 0; i < t.length;) {
        uint32_t cp = p[i++];
        unsigned more = 0;
        uint32_t min = 0;
        if (cp >= 0x80) {
            if (cp >= 0xC2 && cp <= 0xDF) { cp &= 0x1F; more = 1; min = 0x80; }
            else if (cp >= 0xE0 && cp <= 0xEF) { cp &= 0x0F; more = 2; min = 0x800; }
            else if (cp >= 0xF0 && cp <= 0xF4) { cp &= 0x07; more = 3; min = 0x10000; }
            else return false;
            if (more > t.length - i) return false;
            while (more--) {
                if ((p[i] & 0xC0) != 0x80) return false;
                cp = (cp << 6) | (p[i++] & 0x3F);
            }
            if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        }
        if ((cp < 32 && !(multiline && cp == 10)) || (cp >= 127 && cp <= 159)) return false;
    }
    return true;
}

inline tw_text copy_text(const tw_text& t) {
    tw_text result{};
    result.length = t.length;
    for (size_t i = 0; i < t.length; ++i) result.bytes[i] = t.bytes[i];
    return result;
}
} // namespace twatch::sdk
