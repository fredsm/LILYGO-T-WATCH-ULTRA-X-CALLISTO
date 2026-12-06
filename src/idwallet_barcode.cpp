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
}
std::string linear_modules(const std::string& type,const std::string& value){
    if(type=="EAN_13"||type=="EAN_8"||type=="UPC_A"){
        size_t n=type=="EAN_13"?13:type=="EAN_8"?8:12;
        if(value.size()!=n||!digits(value)||!checksum(value))return {};
        return retail(type=="UPC_A"?"0"+value:value,type=="EAN_8");
    }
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
