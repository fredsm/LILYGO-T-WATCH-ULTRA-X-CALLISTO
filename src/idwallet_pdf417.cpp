#include "idwallet_pdf417.h"
#include "idwallet_pdf417_table.h"
#include <algorithm>
#include <cstdlib>

namespace idwallet {
namespace {
using Words=std::vector<uint16_t>;
constexpr unsigned prime=929;

template<class T> void wipe(T& value){
    if(!value.empty()){
        volatile unsigned char* p=reinterpret_cast<volatile unsigned char*>(&value[0]);
        for(size_t i=0;i<value.size()*sizeof(value[0]);++i)p[i]=0;
    }
    value.clear();
}
struct Scratch {
    Words bytes,hybrid;
    std::string data;
    ~Scratch(){wipe(bytes);wipe(hybrid);wipe(data);}
};
bool utf8(const std::string& in,std::string& data,bool latin){
    for(size_t i=0;i<in.size();){
        unsigned char c=in[i++];unsigned cp=c,need=0,min=0;
        if(c<128){}
        else if(c>=0xc2&&c<=0xdf){cp=c&31;need=1;min=128;}
        else if(c>=0xe0&&c<=0xef){cp=c&15;need=2;min=2048;}
        else if(c>=0xf0&&c<=0xf4){cp=c&7;need=3;min=65536;}
        else return false;
        if(i+need>in.size())return false;
        for(unsigned j=0;j<need;++j){unsigned char d=in[i++];if((d&0xc0)!=0x80)return false;cp=(cp<<6)|(d&63);}
        if(cp<min||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
        if(latin){if(cp>255)return false;data+=char(cp);}
    }
    if(!latin)data=in;
    return true;
}
bool prepare(const std::string& in,const std::string& encoding,Scratch& s,unsigned& eci){
    eci=0;bool ascii=std::all_of(in.begin(),in.end(),[](unsigned char c){return c<128;});
    if(encoding=="US-ASCII"||encoding=="ASCII"){if(!ascii)return false;s.data=in;return true;}
    if(encoding=="UTF-8"||encoding=="UTF8"){if(!ascii)eci=26;return utf8(in,s.data,false);}
    if(encoding=="ISO-8859-1"||encoding=="ISO8859_1"||encoding=="ISO8859-1"||encoding=="ISO_8859_1"){
        return utf8(in,s.data,true);
    }
    return false;
}
void binary(const std::string& data,size_t pos,size_t n,Words& words){
    // Use 924 for complete six-byte groups and 901 for the remaining
    // literal bytes. Keeping the final group separate avoids ambiguity.
    size_t groups=n/6;
    if(groups){words.push_back(924);
        for(size_t i=0;i<groups;++i){
            uint64_t v=0;for(unsigned j=0;j<6;++j)v=(v<<8)|uint8_t(data[pos++]);
            uint16_t digits[5];for(int k=4;k>=0;--k){digits[k]=v%900;v/=900;}
            words.insert(words.end(),digits,digits+5);
        }
    }
    if(n%6){words.push_back(901);for(size_t i=0;i<n%6;++i)words.push_back(uint8_t(data[pos++]));}
}
bool text_char(unsigned char c){return c=='\t'||c=='\n'||c=='\r'||(c>=32&&c<=126);}
constexpr char mixed[]="0123456789&\r\t,:#-.$/+%*=^";
constexpr char punct[]=";<>@[\\]_\x60~!\r\t,:\n-.$/\"|*()?{}'";
int index(const char* chars,char c){for(int i=0;chars[i];++i)if(chars[i]==c)return i;return -1;}
void text(const std::string& data,size_t pos,size_t n,Words& words){
    words.push_back(900);
    enum Mode { Alpha,Lower,Mixed };Mode mode=Alpha;
    int pending=-1;
    auto put=[&](unsigned code){
        if(pending<0)pending=int(code);
        else{words.push_back(uint16_t(30*pending+code));pending=-1;}
    };
    for(size_t i=pos;i<pos+n;++i){
        char c=data[i];int m=index(mixed,c),p=index(punct,c);
        if(c==' '){put(26);continue;}
        if(c>='A'&&c<='Z'){
            if(mode==Lower){
                // Latch via Mixed for an upper-case run; otherwise shift once.
                if(i+1<pos+n&&data[i+1]>='A'&&data[i+1]<='Z'){put(28);put(28);mode=Alpha;}
                else put(27);
            }else if(mode==Mixed){put(28);mode=Alpha;}
            put(c-'A');
        }else if(c>='a'&&c<='z'){
            if(mode!=Lower){put(27);mode=Lower;}put(c-'a');
        }else if(m>=0){
            if(mode!=Mixed){put(28);mode=Mixed;}put(unsigned(m));
        }else if(p>=0){put(29);put(unsigned(p));}
    }
    if(pending>=0)put(29);
}
void eci_prefix(unsigned eci,Words& out){if(eci){out.push_back(927);out.push_back(eci);}}
void hybrid(const std::string& data,Words& out){
    size_t i=0;
    while(i<data.size()){
        size_t j=i;while(j<data.size()&&text_char(uint8_t(data[j])))++j;
        if(j-i>=8){text(data,i,j-i,out);i=j;continue;}
        // Short text runs are kept with binary segments to minimize mode changes.
        size_t end=j;
        if(end==i)++end;
        while(end<data.size()){
            size_t next=end;while(next<data.size()&&text_char(uint8_t(data[next])))++next;
            if(next-end>=8)break;
            end=next==end?end+1:next;
        }
        binary(data,i,end-i,out);i=end;
    }
}
unsigned level_for(size_t n){return n<=40?2:n<=160?3:n<=320?4:5;}
void error_correction(Words& words,unsigned level){
    const unsigned k=1u<<(level+1);
    // Generator polynomial product (x - 3^i), i=1..k over GF(929).
    // Compute coefficients rather than storing the additional tables.
    Words poly(k+1,0),rem(k,0);poly[0]=1;unsigned root=1;
    for(unsigned i=0;i<k;++i){
        root=root*3%prime;
        for(unsigned j=i+1;j>0;--j)poly[j]=(poly[j-1]+prime-root*poly[j]%prime)%prime;
        poly[0]=(prime-root*poly[0]%prime)%prime;
    }
    for(uint16_t word:words){
        unsigned t=(word+rem[k-1])%prime;
        for(unsigned j=k-1;j>0;--j)rem[j]=(rem[j-1]+prime-t*poly[j]%prime)%prime;
        rem[0]=(prime-t*poly[0]%prime)%prime;
    }
    for(unsigned j=k;j>0;--j)words.push_back((prime-rem[j-1])%prime);
    wipe(rem);
}
void pattern(std::string& row,unsigned bits,unsigned n){
    for(unsigned i=n;i>0;--i)row+=bits&(1u<<(i-1))?'1':'0';
}
}
void Pdf417Symbol::clear(){wipe(words);rows=columns=level=scale=0;}

bool pdf417_encode(const std::string& value,const std::string& encoding,
                   unsigned max_width,unsigned max_height,Pdf417Symbol& out){
    out.clear();
    if(value.empty()||value.size()>2048||!max_width||!max_height)return false;
    Scratch s;unsigned eci;
    if(!prepare(value,encoding,s,eci))return false;
    eci_prefix(eci,s.bytes);binary(s.data,0,s.data.size(),s.bytes);
    eci_prefix(eci,s.hybrid);hybrid(s.data,s.hybrid);
    const Words& data=s.hybrid.size()<s.bytes.size()?s.hybrid:s.bytes;
    unsigned level=level_for(data.size()),ecc=1u<<(level+1);
    size_t required=1+data.size()+ecc;
    if(required>928)return false;
    unsigned best_gap=~0u,best_pad=~0u;
    for(unsigned cols=1;cols<=30;++cols){
        unsigned rows=std::max(3u,unsigned((required+cols-1)/cols));
        if(rows>90||cols*rows>928)continue;
        unsigned w=17*(cols+4)+5,h=3*rows+4;
        unsigned scale=std::min(max_width/w,max_height/h);
        if(!scale)continue;
        // Largest integral module first; among ties, balanced dimensions
        // and fewer pads. No scaling interpolation or shortened stop bars.
        unsigned gap=unsigned(std::abs(int(w*max_height)-int(h*max_width)));
        unsigned pad=cols*rows-required;
        if(scale>out.scale||(scale==out.scale&&(gap<best_gap||(gap==best_gap&&pad<best_pad)))){
            out.rows=rows;out.columns=cols;out.level=level;out.scale=scale;best_gap=gap;best_pad=pad;
        }
    }
    if(!out.scale)return false;
    unsigned count=out.rows*out.columns-ecc;
    out.words.reserve(out.rows*out.columns);out.words.push_back(count);
    out.words.insert(out.words.end(),data.begin(),data.end());
    out.words.resize(count,900);
    error_correction(out.words,level);
    return true;
}

std::string pdf417_row(const Pdf417Symbol& s,unsigned y){
    if(y>=s.rows||!s.columns||s.words.size()!=s.rows*s.columns)return {};
    unsigned cluster=y%3,base=30*(y/3);
    unsigned row_count=(s.rows-1)/3, remainder=(s.rows-1)%3;
    unsigned left,right;
    if(cluster==0){left=base+row_count;right=base+s.columns-1;}
    else if(cluster==1){left=base+3*s.level+remainder;right=base+row_count;}
    else{left=base+s.columns-1;right=base+3*s.level+remainder;}
    std::string row="00";row.reserve(s.width());
    auto code=[&](unsigned v){pattern(row,unsigned(idwallet_pdf417_patterns[cluster*929+v])<<1,17);};
    pattern(row,0x1fea8,17);code(left);
    for(unsigned i=0;i<s.columns;++i)code(s.words[y*s.columns+i]);
    code(right);pattern(row,0x3fa29,18);row+="00";
    return row;
}
}
