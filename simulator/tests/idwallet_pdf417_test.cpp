#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/idwallet_pdf417.h"
#include <cassert>
#include <iostream>
#include <string>
#include <algorithm>
using namespace idwallet;

// Independent decoder of the subset of ISO PDF417 compaction modes used by
// IDWallet. Compare decoded bytes rather than just checking a return code.
static std::string decode(const Pdf417Symbol& s,unsigned& eci){
    const std::string mixed="0123456789&\r\t,:#-.$/+%*=^";
    const std::string punct=";<>@[\\]_\x60~!\r\t,:\n-.$/\"|*()?{}'";
    std::string out;eci=0;
    unsigned end=s.words[0],i=1,mode=900;
    while(i<end){
        unsigned word=s.words[i];
        if(word==927){assert(i+1<end);eci=s.words[i+1];i+=2;continue;}
        if(word>=900){mode=word;++i;}
        if(mode==900){
            enum {Alpha,Lower,Mixed,AlphaShift,PunctShift};int sub=Alpha,previous=Alpha;
            while(i<end&&s.words[i]<900){
                unsigned cw=s.words[i++];
                for(unsigned ch:{cw/30,cw%30}){
                    switch(sub){
                    case Alpha:
                        if(ch<26)out+=char('A'+ch);else if(ch==26)out+=' ';
                        else if(ch==27)sub=Lower;else if(ch==28)sub=Mixed;
                        else{previous=sub;sub=PunctShift;}break;
                    case Lower:
                        if(ch<26)out+=char('a'+ch);else if(ch==26)out+=' ';
                        else if(ch==27)sub=AlphaShift;else if(ch==28)sub=Mixed;
                        else{previous=sub;sub=PunctShift;}break;
                    case Mixed:
                        if(ch<25)out+=mixed[ch];else if(ch==26)out+=' ';
                        else if(ch==27)sub=Lower;else if(ch==28)sub=Alpha;
                        else if(ch==29){previous=sub;sub=PunctShift;}else assert(false);
                        break;
                    case AlphaShift:
                        assert(ch<=26);out+=ch==26?' ':char('A'+ch);sub=Lower;break;
                    case PunctShift:
                        if(ch<29)out+=punct[ch];
                        sub=previous;break;
                    }
                }
            }
        }else if(mode==901){
            while(i<end&&s.words[i]<900){assert(s.words[i]<256);out+=char(s.words[i++]);}
        }else if(mode==924){
            while(i<end&&s.words[i]<900){
                assert(i+5<=end);uint64_t v=0;
                for(unsigned k=0;k<5;++k){assert(s.words[i]<900);v=v*900+s.words[i++];}
                for(int j=5;j>=0;--j)out+=char(v>>(8*j));
            }
        }else assert(false);
    }
    return out;
}
static void verify(const Pdf417Symbol& s){
    assert(s.columns>=1&&s.columns<=30&&s.rows>=3&&s.rows<=90);
    assert(s.words.size()==s.columns*s.rows&&s.words.size()<=928);
    assert(s.words[0]+(1u<<(s.level+1))==s.words.size());
    unsigned root=1;
    // Correct GF(929) Reed-Solomon blocks have zero syndromes at all
    // generator roots. Horner evaluation is independent of the encoder.
    for(unsigned i=0;i<(1u<<(s.level+1));++i){
        root=root*3%929;unsigned v=0;
        for(unsigned code:s.words){assert(code<929);v=(v*root+code)%929;}
        assert(v==0);
    }
    assert(s.width()*s.scale<=336&&s.height()*s.scale<=310);
    const std::string start="00" "11111111010101000";
    const std::string stop="111111101000101001" "00";
    for(unsigned r=0;r<s.rows;++r){
        auto row=pdf417_row(s,r);assert(row.size()==s.width());
        assert(row.compare(0,start.size(),start)==0);
        assert(row.compare(row.size()-stop.size(),stop.size(),stop)==0);
    }
}
int main(){
    Pdf417Symbol s;unsigned eci;
    auto roundtrip=[&](const std::string& payload){
        assert(pdf417_encode(payload,"UTF-8",336,310,s));verify(s);assert(decode(s,eci)==payload);
    };
    roundtrip("ABC");assert(s.scale>=2);
    roundtrip("ABCDE");
    roundtrip("abcdef ABCDEF 01234 !@#$%^&*()\r\n");
    roundtrip("REFERENCE\r\n\x1e" "SAMPLE\x1d" "FIELD\n");
    roundtrip("UTF-8 sample \xc3\xa9");assert(eci==26);
    std::string payload;
    for(int i=0;i<22;++i)payload+="REFERENCE SAMPLE FIELD 0123456789\r\n";
    roundtrip(payload);assert(payload.size()>512);
    for(int n=1;n<=30;++n){
        std::string bytes;for(int i=0;i<n;++i)bytes+=char(1+i%29);
        roundtrip(bytes);
    }
    assert(pdf417_encode("caf\xc3\xa9","ISO-8859-1",336,310,s));verify(s);
    assert(decode(s,eci)=="caf\xe9"&&eci==0);
    assert(!pdf417_encode("\xc3\xa9","US-ASCII",336,310,s));
    assert(!pdf417_encode("abc","UTF-16",336,310,s));
    assert(!pdf417_encode("\xc0\x80","UTF-8",336,310,s));
    assert(!pdf417_encode("abc","UTF-8",20,20,s));
    assert(!pdf417_encode(std::string(2048,'A'),"UTF-8",336,310,s));
    assert(s.words.empty()&&s.scale==0);
    std::cout<<"PDF417: byte/text compaction, UTF-8/Latin-1, Reed-Solomon and geometry tests passed\n";
}
