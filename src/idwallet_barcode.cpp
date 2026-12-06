#include "idwallet.h"
#include <algorithm>
namespace idwallet {
namespace {
bool digits(const std::string& s){return !s.empty()&&std::all_of(s.begin(),s.end(),[](char c){return c>='0'&&c<='9';});}
bool checksum(const std::string& s){unsigned sum=0;for(size_t i=0;i<s.size();++i)sum+=(s[s.size()-1-i]-'0')*(i%2?3:1);return sum%10==0;}
const char* L[]={"0001101","0011001","0010011","0111101","0100011","0110001","0101111","0111011","0110111","0001011"};
std::string inverse(std::string s){for(char& c:s)c=c=='0'?'1':'0';return s;}
std::string retail(const std::string& s,bool short_code){
    static const char* parity[]={"LLLLLL","LLGLGG","LLGGLG","LLGGGL","LGLLGG","LGGLLG","LGGGLL","LGLGLG","LGLGGL","LGGLGL"};
    std::string b="00000000000" "101";unsigned left=short_code?4:6,offset=short_code?0:1;
    for(unsigned i=0;i<left;++i){std::string p=L[s[i+offset]-'0'];if(!short_code&&parity[s[0]-'0'][i]=='G'){p=inverse(p);std::reverse(p.begin(),p.end());}b+=p;}
    b+="01010";for(unsigned i=left+offset;i<s.size();++i)b+=inverse(L[s[i]-'0']);
    return b+"101" "00000000000";
}
// UPC-E (GS1 zero-suppressed UPC-A). Expand for checksum verification;
// the parity of the six encoded digits carries the number system and check.
std::string upce(const std::string& value){
    if((value.size()!=7&&value.size()!=8)||!digits(value)||(value[0]!='0'&&value[0]!='1'))return {};
    std::string expanded=value.substr(0,3);
    char mode=value[6];
    if(mode<='2')expanded+=std::string(1,mode)+"0000"+value.substr(3,3);
    else if(mode=='3')expanded+=value.substr(3,1)+"00000"+value.substr(4,2);
    else if(mode=='4')expanded+=value.substr(3,2)+"00000"+value.substr(5,1);
    else expanded+=value.substr(3,3)+"0000"+mode;
    unsigned check=0;
    for(size_t i=0;i<expanded.size();++i)check+=(expanded[i]-'0')*(i%2?1:3);
    check=(10-check%10)%10;
    if(value.size()==8&&unsigned(value[7]-'0')!=check)return {};
    static const unsigned parity0[]={0x38,0x34,0x32,0x31,0x2c,0x26,0x23,0x2a,0x29,0x25};
    unsigned parity=parity0[check]^(value[0]=='1'?0x3f:0);
    std::string b="00000000000" "101";
    for(unsigned i=1;i<=6;++i){
        std::string p=L[value[i]-'0'];
        if(parity&(1u<<(6-i))){p=inverse(p);std::reverse(p.begin(),p.end());}
        b+=p;
    }
    return b+"010101" "00000000000";
}
// Codabar has mandatory guards (A-D, or the equivalent T/N/*/E aliases).
// Default A/A guards for unguarded payloads, as used by Catima's encoder.
std::string codabar(const std::string& value){
    static const std::string alphabet="0123456789-$:/.+ABCD";
    static const unsigned patterns[]={0x003,0x006,0x009,0x060,0x012,0x042,0x021,0x024,0x030,0x048,0x00c,0x018,0x045,0x051,0x054,0x015,0x01a,0x029,0x00b,0x00e};
    if(value.empty()||value.size()>48)return {};
    auto guard=[](char c)->int{
        if(c>='a'&&c<='z')c-=32;
        size_t i=std::string("ABCD").find(c);
        if(i!=std::string::npos)return int(i);
        i=std::string("TN*E").find(c);
        return i==std::string::npos?-1:int(i)+4;
    };
    int first=guard(value.front()),last=guard(value.back());
    std::string v=value;
    if(first<0&&last<0)v="A"+v+"A";
    else{
        if(v.size()<3||first<0||last<0||first/4!=last/4)return {};
        v.front()='A'+first%4;v.back()='A'+last%4;
    }
    if(v.size()<3)return {};
    std::string b(10,'0');
    for(size_t i=0;i<v.size();++i){
        size_t j=alphabet.find(v[i]);
        if(j==std::string::npos||(i>0&&i+1<v.size()&&j>=16))return {};
        if(i)b+='0';
        for(int k=6;k>=0;--k)b.append((patterns[j]&(1u<<k))?2:1,k%2==0?'1':'0');
    }
    return b+std::string(10,'0');
}
// Code 93 full ASCII: convert to the 47-symbol alphabet, then calculate
// the mandatory C and K modulo-47 checks (weights cycle at 20 and 15).
std::string code93(const std::string& value){
    static const std::string alphabet="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%abcd*";
    static const unsigned patterns[]={
        0x114,0x148,0x144,0x142,0x128,0x124,0x122,0x150,0x112,0x10a,
        0x1a8,0x1a4,0x1a2,0x194,0x192,0x18a,0x168,0x164,0x162,0x134,
        0x11a,0x158,0x14c,0x146,0x12c,0x116,0x1b4,0x1b2,0x1ac,0x1a6,
        0x196,0x19a,0x16c,0x166,0x136,0x13a,0x12e,0x1d4,0x1d2,0x1ca,
        0x16e,0x176,0x1ae,0x126,0x1da,0x1d6,0x132,0x15e};
    if(value.empty()||value.size()>80)return {};
    std::string symbols;
    auto shifted=[&](char shift,char letter){symbols+=shift;symbols+=letter;};
    for(unsigned char c:value){
        if(c>127)return {};
        if(c==0)shifted('b','U');
        else if(c<27)shifted('a','A'+c-1);
        else if(c<32)shifted('b','A'+c-27);
        else if(alphabet.find(char(c))<43)symbols+=char(c);
        else if(c>='!'&&c<=',')shifted('c','A'+c-'!');
        else if(c==':')shifted('c','Z');
        else if(c>=';'&&c<='?')shifted('b','F'+c-';');
        else if(c=='@')shifted('b','V');
        else if(c>='['&&c<='_')shifted('b','K'+c-'[');
        else if(c=='`')shifted('b','W');
        else if(c>='a'&&c<='z')shifted('d','A'+c-'a');
        else if(c>='{'&&c<=127)shifted('b','P'+c-'{');
        else return {};
        if(symbols.size()>80)return {};
    }
    for(unsigned limit:{20u,15u}){
        unsigned total=0;
        for(size_t i=0;i<symbols.size();++i)total+=unsigned(alphabet.find(symbols[symbols.size()-1-i]))*(1+i%limit);
        symbols+=alphabet[total%47];
    }
    std::string b(10,'0');
    for(char c:"*"+symbols+"*"){
        unsigned pattern=patterns[alphabet.find(c)];
        for(int bit=8;bit>=0;--bit)b+=(pattern&(1u<<bit))?'1':'0';
    }
    return b+"1"+std::string(10,'0');
}

}
std::string linear_modules(const std::string& type,const std::string& value){
    if(type=="EAN_13"||type=="EAN_8"||type=="UPC_A"){
        size_t n=type=="EAN_13"?13:type=="EAN_8"?8:12;
        if(value.size()!=n||!digits(value)||!checksum(value))return {};
        return retail(type=="UPC_A"?"0"+value:value,type=="EAN_8");
    }
    if(type=="UPC_E")return upce(value);
    if(type=="CODABAR")return codabar(value);
    if(type=="CODE_93")return code93(value);
    if(type=="ITF"){
        if(!digits(value)||value.size()%2||value.size()>48)return {};
        const char* widths[]={"11331","31113","13113","33111","11313","31311","13311","11133","31131","13131"};
        std::string b="0000000000" "1010";
        for(size_t i=0;i<value.size();i+=2)for(unsigned j=0;j<5;++j){b.append(widths[value[i]-'0'][j]-'0','1');b.append(widths[value[i+1]-'0'][j]-'0','0');}
        return b+"11101" "0000000000";
    }
    if(type=="CODE_39"){
        static const char alphabet[]="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-. $/+%*";
        static const unsigned patterns[]={0x034,0x121,0x061,0x160,0x031,0x130,0x070,0x025,0x124,0x064,0x109,0x049,0x148,0x019,0x118,0x058,0x00d,0x10c,0x04c,0x01c,0x103,0x043,0x142,0x013,0x112,0x052,0x007,0x106,0x046,0x016,0x181,0x0c1,0x1c0,0x091,0x190,0x0d0,0x085,0x184,0x0c4,0x0a8,0x0a2,0x08a,0x02a,0x094};
        if(value.empty()||value.size()>48||value.find('*')!=std::string::npos)return {};
        std::string b(10,'0');for(char c:"*"+value+"*"){auto p=std::string(alphabet).find(c);if(p==std::string::npos)return {};for(int j=8;j>=0;--j)b.append(patterns[p]&(1<<j)?3:1,(j%2)==0?'1':'0');b+='0';}return b+std::string(10,'0');
    }
    return {};
}
}
