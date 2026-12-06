#include "idwallet_matrix.h"
#include <algorithm>
#include <cstring>

// ISO/IEC 24778 and ISO/IEC 16022 symbol construction. Placement and
// compaction rules adapted from ZXing's Aztec and Data Matrix encoders.
// Copyright ZXing authors (Apache-2.0); modified for bounded-memory C++.
// See THIRD_PARTY_NOTICES.txt for the full license.
namespace idwallet {
namespace {
template<class T> void wipe(std::vector<T>& v){
    volatile unsigned char* p=reinterpret_cast<volatile unsigned char*>(v.data());
    for(size_t i=0;i<v.size()*sizeof(T);++i)p[i]=0;
    std::vector<T>().swap(v);
}
template<class T> struct Secret : std::vector<T> {
    using std::vector<T>::vector;
    ~Secret(){wipe(*this);}
};
struct Input {
    Secret<uint8_t> bytes;
    bool utf8=false;
};
bool prepare(const std::string& value,const std::string& encoding,Input& input){
    if(value.empty()||value.size()>2048)return false;
    bool utf=encoding=="UTF-8"||encoding=="UTF8";
    bool latin=encoding=="ISO-8859-1"||encoding=="ISO8859-1"||encoding=="ISO8859_1"||encoding=="ISO_8859_1";
    bool ascii=encoding=="US-ASCII"||encoding=="ASCII";
    if(!utf&&!latin&&!ascii)return false;
    input.bytes.reserve(value.size());
    for(size_t i=0;i<value.size();){
        size_t start=i;unsigned char c=value[i++];unsigned cp=c,n=0,min=0;
        if(c<128){}
        else if(c>=0xc2&&c<=0xdf){cp=c&31;n=1;min=128;}
        else if(c>=0xe0&&c<=0xef){cp=c&15;n=2;min=2048;}
        else if(c>=0xf0&&c<=0xf4){cp=c&7;n=3;min=65536;}
        else return false;
        if(i+n>value.size())return false;
        for(unsigned j=0;j<n;++j){unsigned char d=value[i++];if((d&0xc0)!=0x80)return false;cp=(cp<<6)|(d&63);}
        if(cp<min||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff))return false;
        if(ascii&&cp>127)return false;
        if(latin){if(cp>255)return false;input.bytes.push_back(uint8_t(cp));}
        else{if(cp>127)input.utf8=true;for(size_t j=start;j<i;++j)input.bytes.push_back(uint8_t(value[j]));}
    }
    return true;
}
struct Bits {
    Secret<uint8_t> bytes;
    unsigned count=0;
    void push(unsigned v,unsigned n){
        for(unsigned i=n;i>0;--i){if(count%8==0)bytes.push_back(0);if(v&(1u<<(i-1)))bytes.back()|=1u<<(7-count%8);++count;}
    }
    bool get(unsigned i) const{return i<count&&(bytes[i/8]&(1u<<(7-i%8)));}
    unsigned read(unsigned i,unsigned n) const{unsigned v=0;while(n--)v=(v<<1)|get(i++);return v;}
};
// Binary extension fields for Aztec and ECC200. Tables are per encode,
// not permanent firmware RAM. All word and polynomial buffers are scoped.
struct Field {
    unsigned order;
    Secret<uint16_t> exp,log;
    Field(unsigned width,unsigned primitive):order((1u<<width)-1),exp(order),log(order+1){
        unsigned x=1;
        for(unsigned i=0;i<order;++i){exp[i]=x;log[x]=i;x<<=1;if(x>order)x^=primitive;}
    }
    unsigned mul(unsigned a,unsigned b) const{return !a||!b?0:exp[(log[a]+log[b])%order];}
    void ecc(Secret<uint16_t>& words,unsigned parity) const{
        Secret<uint16_t> generator(parity+1,0),remainder(parity,0);
        generator[0]=1;
        for(unsigned i=1;i<=parity;++i){
            unsigned root=exp[i%order];
            for(unsigned j=i;j>0;--j)generator[j]=generator[j-1]^mul(generator[j],root);
            generator[0]=mul(generator[0],root);
        }
        for(auto code:words){
            unsigned lead=code^remainder[parity-1];
            for(unsigned j=parity-1;j>0;--j)remainder[j]=remainder[j-1]^mul(lead,generator[j]);
            remainder[0]=mul(lead,generator[0]);
        }
        for(unsigned i=parity;i>0;--i)words.push_back(remainder[i-1]);
    }
};
unsigned primitive(unsigned width){
    switch(width){case 4:return 0x13;case 6:return 0x43;case 8:return 0x12d;case 10:return 0x409;default:return 0x1069;}
}
unsigned azword(unsigned layer){return layer<=2?6:layer<=8?8:layer<=22?10:12;}
void azbinary(const Input& input,Bits& bits){
    // ECI 26 in the punctuation FLG(n) shift from upper mode.
    if(input.utf8){bits.push(0,5);bits.push(0,5);bits.push(2,3);bits.push(4,4);bits.push(8,4);}
    size_t length=input.bytes.size();
    // Binary shift can encode any payload without lossy character mapping.
    if(length>62){
        bits.push(31,5);bits.push(unsigned(length-31),16);
        for(auto b:input.bytes)bits.push(b,8);
    }else{
        for(size_t p=0;p<length;){
            unsigned n=unsigned(std::min(size_t(31),length-p));
            bits.push(31,5);bits.push(n,5);
            while(n--)bits.push(input.bytes[p++],8);
        }
    }
}
void stuff(const Bits& bits,unsigned width,Secret<uint16_t>& words){
    words.clear();unsigned mask=(1u<<width)-2;
    for(unsigned i=0;i<bits.count;){
        unsigned code=0;
        for(unsigned j=0;j<width;++j)code=(code<<1)|(i+j>=bits.count||bits.get(i+j));
        if((code&mask)==mask){words.push_back(mask);i+=width-1;}
        else if(!(code&mask)){words.push_back(code|1);i+=width-1;}
        else{words.push_back(code);i+=width;}
    }
}
void bullseye(MatrixSymbol& out,unsigned center,unsigned radius){
    for(unsigned r=0;r<radius;r+=2)for(unsigned j=center-r;j<=center+r;++j){
        out.set(j,center-r);out.set(j,center+r);out.set(center-r,j);out.set(center+r,j);
    }
    out.set(center-radius,center-radius);out.set(center-radius+1,center-radius);out.set(center-radius,center-radius+1);
    out.set(center+radius,center-radius);out.set(center+radius,center-radius+1);out.set(center+radius,center+radius-1);
}
void mode_ring(MatrixSymbol& out,bool compact,unsigned layers,unsigned datawords){
    Bits info;info.push(layers-1,compact?2:5);info.push(datawords-1,compact?6:11);
    Secret<uint16_t> words;for(unsigned i=0;i<info.count;i+=4)words.push_back(info.read(i,4));
    Field field(4,primitive(4));field.ecc(words,compact?5:6);
    Bits ring;for(auto w:words)ring.push(w,4);
    unsigned center=out.size/2,n=compact?7:10,d=compact?5:7;
    for(unsigned i=0;i<n;++i){
        unsigned offset=center-(compact?3:5)+i+(compact?0:i/5);
        if(ring.get(i))out.set(offset,center-d);
        if(ring.get(n+i))out.set(center+d,offset);
        if(ring.get(3*n-1-i))out.set(offset,center+d);
        if(ring.get(4*n-1-i))out.set(center-d,offset);
    }
}
struct DMInfo {unsigned capacity,ecc,region,regions,blocks;};
constexpr DMInfo dm_sizes[]={
    {3,5,8,1,1},{5,7,10,1,1},{8,10,12,1,1},{12,12,14,1,1},
    {18,14,16,1,1},{22,18,18,1,1},{30,20,20,1,1},{36,24,22,1,1},{44,28,24,1,1},
    {62,36,14,2,1},{86,42,16,2,1},{114,48,18,2,1},{144,56,20,2,1},{174,68,22,2,1},
    {204,84,24,2,2},{280,112,14,4,2},{368,144,16,4,4},{456,192,18,4,4},
    {576,224,20,4,4},{696,272,22,4,4},{816,336,24,4,6},{1050,408,18,6,6},
    {1304,496,20,6,8},{1558,620,22,6,10}
};
void dm_prefix(const Input& input,Secret<uint16_t>& words){if(input.utf8){words.push_back(241);words.push_back(27);}}
void dm_ascii(const Input& input,Secret<uint16_t>& words){
    dm_prefix(input,words);
    for(size_t i=0;i<input.bytes.size();){
        unsigned b=input.bytes[i++];
        if(b>='0'&&b<='9'&&i<input.bytes.size()&&input.bytes[i]>='0'&&input.bytes[i]<='9'){
            words.push_back(130+10*(b-'0')+input.bytes[i++]-'0');
        }else if(b<128)words.push_back(b+1);
        else{words.push_back(235);words.push_back(b-127);}
    }
}
void dm_binary(const Input& input,Secret<uint16_t>& words){
    dm_prefix(input,words);words.push_back(231);
    auto add=[&](unsigned value){
        unsigned pseudo=((149*(words.size()+1))%255)+1;
        words.push_back((value+pseudo)%256);
    };
    auto n=input.bytes.size();
    if(n<=249)add(n);else{add(249+n/250);add(n%250);}
    for(auto b:input.bytes)add(b);
}
class Placement {
    const Secret<uint16_t>& words;
    int n; // square unbordered data area
    MatrixSymbol& target;
    unsigned region;
    Secret<uint8_t> seen;
    bool valid=true;
    bool was(int r,int c) const{return seen[size_t(r*n+c)/8]&(1u<<((r*n+c)%8));}
    void set(int r,int c,bool value){
        if(r<0||c<0||r>=n||c>=n){valid=false;return;}
        unsigned index=unsigned(r*n+c);seen[index/8]|=1u<<(index%8);
        if(value)target.set(unsigned(c)+2*(unsigned(c)/region)+1,unsigned(r)+2*(unsigned(r)/region)+1);
    }
    void placebit(int r,int c,unsigned p,unsigned b){
        if(r<0){r+=n;c+=4-((n+4)%8);}
        if(c<0){c+=n;r+=4-((n+4)%8);}
        if(p>=words.size()){valid=false;return;}
        set(r,c,(words[p]&(1u<<(7-b)))!=0);
    }
    void shape(unsigned p,const int (&coords)[8][2]){
        for(unsigned k=0;k<8;++k)placebit(coords[k][0],coords[k][1],p,k);
    }
    void utah(int r,int c,unsigned p){
        const int d[8][2]={{r-2,c-2},{r-2,c-1},{r-1,c-2},{r-1,c-1},{r-1,c},{r,c-2},{r,c-1},{r,c}};
        shape(p,d);
    }
    void corner(unsigned kind,unsigned p){
        if(kind==1){const int d[8][2]={{n-1,0},{n-1,1},{n-1,2},{0,n-2},{0,n-1},{1,n-1},{2,n-1},{3,n-1}};shape(p,d);}
        else if(kind==2){const int d[8][2]={{n-3,0},{n-2,0},{n-1,0},{0,n-4},{0,n-3},{0,n-2},{0,n-1},{1,n-1}};shape(p,d);}
        else if(kind==3){const int d[8][2]={{n-3,0},{n-2,0},{n-1,0},{0,n-2},{0,n-1},{1,n-1},{2,n-1},{3,n-1}};shape(p,d);}
        else{const int d[8][2]={{n-1,0},{n-1,n-1},{0,n-3},{0,n-2},{0,n-1},{1,n-3},{1,n-2},{1,n-1}};shape(p,d);}
    }
public:
    Placement(const Secret<uint16_t>& w,const DMInfo& s,MatrixSymbol& out):
        words(w),n(int(s.region*s.regions)),target(out),region(s.region),seen((n*n+7)/8,0){}
    bool run(){
        int r=4,c=0;unsigned p=0;
        do{
            if(r==n&&c==0)corner(1,p++);
            if(r==n-2&&c==0&&n%4)corner(2,p++);
            if(r==n-2&&c==0&&n%8==4)corner(3,p++);
            if(r==n+4&&c==2&&n%8==0)corner(4,p++);
            do{if(r<n&&r>=0&&c>=0&&c<n&&!was(r,c))utah(r,c,p++);r-=2;c+=2;}while(r>=0&&c<n);
            ++r;c+=3;
            do{if(r>=0&&r<n&&c>=0&&c<n&&!was(r,c))utah(r,c,p++);r+=2;c-=2;}while(r<n&&c>=0);
            r+=3;++c;
        }while(r<n||c<n);
        if(!was(n-1,n-1)){set(n-1,n-1,true);set(n-2,n-2,true);}
        return valid&&p==words.size();
    }
};
}
void MatrixSymbol::clear(){wipe(pixels);size=0;}
void MatrixSymbol::init(unsigned dimension){clear();size=dimension;pixels.resize((size*size+7)/8,0);}
void MatrixSymbol::set(unsigned x,unsigned y){if(x<size&&y<size){unsigned i=y*size+x;pixels[i/8]|=1u<<(i%8);}}
bool MatrixSymbol::dark(unsigned x,unsigned y) const{if(x>=size||y>=size)return false;unsigned i=y*size+x;return pixels[i/8]&(1u<<(i%8));}

bool aztec_encode(const std::string& value,const std::string& encoding,MatrixSymbol& out){
    out.clear();Input input;if(!prepare(value,encoding,input))return false;
    Bits bits;azbinary(input,bits);
    // At least 33% error correction plus 11 bits. Search smallest valid
    // compact or full symbol; never drop data to make the symbol fit.
    unsigned need=bits.count*33/100+11,layers=0,width=0,total=0;bool compact=false;
    Secret<uint16_t> words;
    for(unsigned candidate=1;candidate<=36;++candidate){
        bool c=candidate<=4;unsigned l=c?candidate:candidate-4;
        unsigned cap=((c?88:112)+16*l)*l,w=azword(l);
        if(bits.count+need>cap)continue;
        stuff(bits,w,words);
        if(c&&words.size()>64)continue;
        if(words.size()*w+need>cap-cap%w)continue;
        compact=c;layers=l;width=w;total=cap;break;
    }
    if(!layers)return false;
    unsigned datawords=words.size();Field field(width,primitive(width));
    field.ecc(words,total/width-datawords);
    Bits message;message.push(0,total%width);for(auto w:words)message.push(w,width);
    unsigned base=(compact?11:14)+4*layers;
    unsigned dimension=compact?base:base+1+2*((base/2-1)/15);
    out.init(dimension);
    std::vector<unsigned> map(base);
    if(compact){for(unsigned i=0;i<base;++i)map[i]=i;}
    else{unsigned center=dimension/2;
        for(unsigned i=0;i<base/2;++i){unsigned d=i+i/15;map[base/2-1-i]=center-d-1;map[base/2+i]=center+d+1;}
    }
    unsigned offset=0;
    for(unsigned ring=0;ring<layers;++ring){
        unsigned side=(layers-ring)*4+(compact?9:12);
        unsigned lo=2*ring,hi=base-1-lo;
        for(unsigned j=0;j<side;++j)for(unsigned k=0;k<2;++k){
            unsigned at=offset+2*j+k;
            if(message.get(at))out.set(map[lo+k],map[lo+j]);
            if(message.get(at+2*side))out.set(map[lo+j],map[hi-k]);
            if(message.get(at+4*side))out.set(map[hi-k],map[hi-j]);
            if(message.get(at+6*side))out.set(map[hi-j],map[lo+k]);
        }
        offset+=8*side;
    }
    mode_ring(out,compact,layers,datawords);
    unsigned center=dimension/2;bullseye(out,center,compact?5:7);
    if(!compact)for(unsigned i=0,d=0;i<base/2;i+=15,d+=16)
        for(unsigned k=center%2;k<dimension;k+=2){
            out.set(center-d,k);out.set(center+d,k);out.set(k,center-d);out.set(k,center+d);
        }
    return true;
}

bool datamatrix_encode(const std::string& value,const std::string& encoding,MatrixSymbol& out){
    out.clear();Input input;if(!prepare(value,encoding,input))return false;
    Secret<uint16_t> ascii,binary;dm_ascii(input,ascii);
    if(input.bytes.size()<=1555)dm_binary(input,binary);
    Secret<uint16_t> data;
    const auto& best=!binary.empty()&&binary.size()<ascii.size()?binary:ascii;
    const DMInfo* chosen=nullptr;
    for(const auto& s:dm_sizes)if(best.size()<=s.capacity){chosen=&s;break;}
    if(!chosen)return false;
    auto& s=*chosen;data.insert(data.end(),best.begin(),best.end());
    if(data.size()<s.capacity)data.push_back(129);
    while(data.size()<s.capacity){
        unsigned pad=129+((149*(data.size()+1))%253)+1;
        data.push_back(pad<=254?pad:pad-254);
    }
    data.resize(s.capacity+s.ecc,0);Field field(8,0x12d);
    for(unsigned i=0;i<s.blocks;++i){
        Secret<uint16_t> block;
        for(unsigned p=i;p<s.capacity;p+=s.blocks)block.push_back(data[p]);
        unsigned n=block.size();field.ecc(block,s.ecc/s.blocks);
        for(unsigned j=0;j<s.ecc/s.blocks;++j)data[s.capacity+i+j*s.blocks]=block[n+j];
    }
    out.init((s.region+2)*s.regions);
    Placement placement(data,s,out);
    if(!placement.run()){out.clear();return false;}
    // Each ECC200 region has solid left/bottom and alternating top/right.
    for(unsigned ry=0;ry<s.regions;++ry)for(unsigned rx=0;rx<s.regions;++rx){
        unsigned x=rx*(s.region+2),y=ry*(s.region+2),end=s.region+1;
        for(unsigned k=0;k<=end;++k){
            out.set(x,y+k);out.set(x+k,y+end);
            if(k%2==0)out.set(x+k,y);
            if(k%2==1)out.set(x+end,y+k);
        }
    }
    return true;
}
}
