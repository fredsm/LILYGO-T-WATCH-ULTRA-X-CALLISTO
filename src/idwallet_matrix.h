#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace idwallet {
// Packed monochrome symbol, excluding quiet zone. All buffers are owned
// by the caller and released when the temporary symbol is destroyed.
struct MatrixSymbol {
    unsigned size=0;
    std::vector<uint8_t> pixels;
    ~MatrixSymbol(){clear();}
    void clear();
    void init(unsigned dimension);
    void set(unsigned x,unsigned y);
    bool dark(unsigned x,unsigned y) const;
};
bool aztec_encode(const std::string& value,const std::string& encoding,MatrixSymbol& out);
bool datamatrix_encode(const std::string& value,const std::string& encoding,MatrixSymbol& out);
}
