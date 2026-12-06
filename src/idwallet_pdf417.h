#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace idwallet {
struct Pdf417Symbol {
    unsigned rows=0,columns=0,level=0,scale=0;
    std::vector<uint16_t> words;
    ~Pdf417Symbol(){clear();}
    void clear();
    unsigned width() const {return columns?17*(columns+4)+1+4:0;}
    unsigned height() const {return rows?3*rows+4:0;}
};
// Standard full PDF417, with 2X quiet zones and 3X row heights.
// Fit whole modules to the display; never resample or truncate the payload.
bool pdf417_encode(const std::string& value,const std::string& encoding,
                   unsigned max_width,unsigned max_height,Pdf417Symbol& out);
// One logical barcode row including the horizontal quiet zones.
std::string pdf417_row(const Pdf417Symbol& symbol,unsigned row);
}
