#include "../../src/idwallet.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <string>

int main(){
    using idwallet::linear_modules;
    // Reference module vectors: ZXing UPCEWriterTestCase and
    // CodaBarWriterTestCase, with IDWallet's own quiet-zone widths.
    const std::string upce0="0000000000010101110010100111000101101011110110111001011101010100000000000";
    const std::string upce1="0000000000010100100110111101010001101110010000101001000101010100000000000";
    assert(linear_modules("UPC_E","05096893")==upce0);
    assert(linear_modules("UPC_E","0509689")==upce0);
    assert(linear_modules("UPC_E","12345670")==upce1);
    assert(linear_modules("UPC_E","05096894").empty());
    assert(linear_modules("UPC_E","25096893").empty());
    assert(linear_modules("UPC_E","05096ABC").empty());

    const std::string codabar="0000000000"
        "1001001011" "0110101001" "0101011001" "0110101001" "0101001101"
        "0110010101" "01101101011" "01001001011" "0000000000";
    assert(linear_modules("CODABAR","B515-3/B")==codabar);
    assert(linear_modules("CODABAR","T123T")==linear_modules("CODABAR","A123A"));
    assert(linear_modules("CODABAR","123")==linear_modules("CODABAR","A123A"));
    assert(linear_modules("CODABAR","A123").empty());
    assert(linear_modules("CODABAR","12A3").empty());
    assert(linear_modules("CODABAR","A12-3E").empty());

    // ABC followed by C=H and K=K, start/stop and termination.
    assert(linear_modules("CODE_93","ABC")==
        "0000000000" "101011110" "110101000" "110100100" "110100010"
        "101100100" "100011010" "101011110" "1" "0000000000");
    // Extended encoding, including lower-case, punctuation and control bytes.
    const char extended[]={0,1,26,27,31,' ','$','%','+','!',',','0','9',':',';','@','A','Z','[','_','`','a','z','{',127};
    const std::string ext(extended,sizeof(extended));
    const std::string ext_expected="0000000000" "101011110"
        "111011010" "110010110" "100100110" "110101000"
        "100100110" "100111010" "111011010" "110101000"
        "111011010" "110010010" "111010010" "111001010"
        "110101110" "101110110" "111010110" "110101000"
        "111010110" "101011000" "100010100" "100001010"
        "111010110" "100111010" "111011010" "110001010"
        "111011010" "110011010" "110101000" "100111010"
        "111011010" "100011010" "111011010" "100101100"
        "111011010" "101101100" "100110010" "110101000"
        "100110010" "100111010" "111011010" "100010110"
        "111011010" "110100110" "110100010" "110101100"
        "101011110" "1" "0000000000";
    assert(linear_modules("CODE_93",ext)==ext_expected);
    assert(linear_modules("CODE_93","\xc3\xa9").empty());
    assert(linear_modules("CODE_93","").empty());
    assert(linear_modules("CODE_93",std::string(81,'A')).empty());
    std::cout<<"IDWallet UPC-E, Codabar and Code 93 reference vectors passed\n";
}
