#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#if __cplusplus >= 201703L
#include <string_view>
#endif
namespace twatch { namespace addons { namespace json {
inline bool digit(char c){return c>='0'&&c<='9';}
inline int nibble(char c){return digit(c)?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;}
// Schema-directed reader: no general recursive DOM, no duplicate/unknown keys,
// no floating-point numbers, no arbitrary skip of unvalidated fields.
class Reader {
    struct View { const char* data; size_t length; size_t size() const{return length;} char operator[](size_t i)const{return data[i];} };
    View s_;size_t p_=0;
    void ws(){while(p_<s_.size()&&(s_[p_]==' '||s_[p_]=='\t'||s_[p_]=='\r'||s_[p_]=='\n'))++p_;}
    bool literal(char c){ws();if(p_>=s_.size()||s_[p_]!=c)return false;++p_;return true;}
    bool hex4(uint32_t& u){u=0;for(int i=0;i<4;++i){if(p_>=s_.size())return false;char c=s_[p_++];if(c>='A'&&c<='F')c=char(c-'A'+'a');int n=nibble(c);if(n<0)return false;u=u*16+unsigned(n);}return true;}
    static void utf(std::string& s,uint32_t cp){
        if(cp<0x80)s+=char(cp);
        else if(cp<0x800){s+=char(0xc0|(cp>>6));s+=char(0x80|(cp&63));}
        else if(cp<0x10000){s+=char(0xe0|(cp>>12));s+=char(0x80|((cp>>6)&63));s+=char(0x80|(cp&63));}
        else{s+=char(0xf0|(cp>>18));s+=char(0x80|((cp>>12)&63));s+=char(0x80|((cp>>6)&63));s+=char(0x80|(cp&63));}
    }
public:
    Reader(const char* data,size_t length):s_{data,length}{}
#if __cplusplus >= 201703L
    explicit Reader(std::string_view s):Reader(s.data(),s.size()){}
#endif
    bool done(){ws();return p_==s_.size();}
    bool str(std::string& out,size_t max,bool multiline=false){
        out.clear();if(!literal('"'))return false;
        while(p_<s_.size()){
            unsigned char c=s_[p_++];if(c=='"')return true;
            if(c<32)return false;
            if(c!='\\')out+=char(c);
            else{
                if(p_>=s_.size())return false;
                char e=s_[p_++];
                if(e=='"'||e=='\\'||e=='/')out+=e;
                else if(e=='n'&&multiline)out+='\n';
                else if(e=='u'){
                    uint32_t u;if(!hex4(u))return false;
                    if(u>=0xd800&&u<=0xdbff){
                        if(p_+2>s_.size()||s_[p_++]!='\\'||s_[p_++]!='u')return false;
                        uint32_t lo;if(!hex4(lo)||lo<0xdc00||lo>0xdfff)return false;u=0x10000+((u-0xd800)<<10)+(lo-0xdc00);
                    }else if(u>=0xdc00&&u<=0xdfff)return false;
                    if((u<32&&!(multiline&&u==10))||u==127)return false;
                    utf(out,u);
                }else return false; // no control escapes in any v1 field
            }
            if(out.size()>max)return false;
        }return false;
    }
    bool number(uint32_t& n,uint32_t min,uint32_t max){
        ws();n=0;size_t start=p_;
        while(p_<s_.size()&&digit(s_[p_])){
            unsigned d=unsigned(s_[p_++]-'0');
            if(n>(UINT32_MAX-d)/10)return false;
            n=n*10+d;
        }
        return p_>start&&!(p_-start>1&&s_[start]=='0')&&n>=min&&n<=max;
    }
    bool integer(int32_t& n){
        ws();bool neg=p_<s_.size()&&s_[p_]=='-';if(neg)++p_;
        uint32_t value=0;
        if(p_>=s_.size()||!digit(s_[p_]))return false;
        auto start=p_;
        while(p_<s_.size()&&digit(s_[p_])){
            unsigned d=unsigned(s_[p_++]-'0');if(value>(UINT32_MAX-d)/10)return false;value=value*10+d;
        }
        if(p_-start>1&&s_[start]=='0')return false;
        if(value>uint32_t(INT32_MAX)+(neg?1u:0u))return false;
        n=neg?int32_t(-int64_t(value)):int32_t(value);return true;
    }
    // Bounded metadata-only traversal for GitHub's extensible REST response.
    // Signed catalog/manifest parsers continue to use the strict object() API.
    template<class F>bool members(unsigned max,F f){
        if(!literal('{'))return false;
        unsigned n=0;
        if(!literal('}'))while(true){
            std::string key;
            if(n++==max||!str(key,128)||!literal(':')||!f(key))return false;
            if(literal('}'))break;
            if(!literal(','))return false;
        }return true;
    }
    bool decimal(std::string& out,size_t max){
        ws();size_t start=p_;
        while(p_<s_.size()&&digit(s_[p_]))++p_;
        if(p_==start||p_-start>max||(p_-start>1&&s_[start]=='0'))return false;
        out.assign(s_.data+start,p_-start);return true;
    }
    bool skip(unsigned depth=0){
        ws();if(depth>12||p_==s_.size())return false;
        char c=s_[p_];
        if(c=='{')return members(256,[&](const std::string&){return skip(depth+1);});
        if(c=='[')return array(0,256,[&]{return skip(depth+1);});
        if(c=='"'){
            ++p_;
            while(p_<s_.size()){
                unsigned char a=s_[p_++];if(a=='"')return true;if(a<32)return false;
                if(a=='\\'){
                    if(p_==s_.size())return false;char e=s_[p_++];
                    if(e=='u'){uint32_t u;if(!hex4(u))return false;}
                    else if(e!='"'&&e!='\\'&&e!='/'&&e!='b'&&e!='f'&&e!='n'&&e!='r'&&e!='t')return false;
                }
            }return false;
        }
        const char* word=c=='t'?"true":c=='f'?"false":c=='n'?"null":nullptr;
        if(word){while(*word){if(p_==s_.size()||s_[p_++]!=*word++)return false;}return true;}
        if(c=='-')++p_;
        if(p_==s_.size()||!digit(s_[p_]))return false;
        if(s_[p_]=='0')++p_;else while(p_<s_.size()&&digit(s_[p_]))++p_;
        if(p_<s_.size()&&s_[p_]=='.'){++p_;size_t start=p_;while(p_<s_.size()&&digit(s_[p_]))++p_;if(start==p_)return false;}
        if(p_<s_.size()&&(s_[p_]=='e'||s_[p_]=='E')){
            ++p_;if(p_<s_.size()&&(s_[p_]=='+'||s_[p_]=='-'))++p_;
            size_t start=p_;while(p_<s_.size()&&digit(s_[p_]))++p_;if(start==p_)return false;
        }return true;
    }
    template<size_t N,class F>bool object(const char*const(&keys)[N],uint32_t required,F f,uint32_t* seen_out=nullptr){
        if(!literal('{'))return false;
        uint32_t seen=0;
        if(!literal('}'))while(true){
            std::string key;if(!str(key,32)||!literal(':'))return false;
            unsigned i=0;while(i<N&&key!=keys[i])++i;
            if(i==N||(seen&(1u<<i))||!f(i))return false;
            seen|=1u<<i;
            if(literal('}'))break;
            if(!literal(','))return false;
        }
        if(seen_out)*seen_out=seen;
        return (seen&required)==required;
    }
    template<class F>bool array(unsigned min,unsigned max,F f){
        if(!literal('['))return false;
        unsigned n=0;
        if(!literal(']'))while(true){
            if(n==max||!f())return false;
            ++n;
            if(literal(']'))break;
            if(!literal(','))return false;
        }return n>=min;
    }
};
}}}
