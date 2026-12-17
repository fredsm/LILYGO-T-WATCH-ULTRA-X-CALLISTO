#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <initializer_list>
namespace maps {
struct Json{
    const char* p;const char* end;
    void ws(){while(p<end&&(*p==' '||*p=='\t'||*p=='\r'||*p=='\n'))++p;}
    bool take(char c){ws();if(p==end||*p!=c)return false;++p;return true;}
    bool hex4(uint32_t& v){v=0;for(unsigned i=0;i<4;++i){if(p==end)return false;unsigned char c=*p++;int x=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;if(x<0)return false;v=(v<<4)|unsigned(x);}return true;}
    // Validate UTF-8 and JSON escapes. In bounded display text, truncate only
    // at a complete code point; still validate the full input string.
    bool str(char* out,size_t cap,bool truncate=false){
        if((out&&!cap)||!take('"'))return false;size_t n=0;bool clipped=false;
        while(p<end){uint32_t c=uint8_t(*p++);if(c=='"'){if(out)out[n]=0;return true;}
            if(c=='\\'){
                if(p==end)return false;c=uint8_t(*p++);
                if(c=='u'){
                    if(!hex4(c))return false;
                    if(c>=0xd800&&c<=0xdbff){if(end-p<2||p[0]!='\\'||p[1]!='u')return false;p+=2;uint32_t lo;if(!hex4(lo)||lo<0xdc00||lo>0xdfff)return false;c=0x10000+((c-0xd800)<<10)+(lo-0xdc00);}
                    else if(c>=0xdc00&&c<=0xdfff)return false;
                }else if(c=='b'||c=='f'||c=='n'||c=='r'||c=='t'){if(out&&!truncate)return false;c=' ';}
                else if(c!='\\'&&c!='"'&&c!='/')return false;
            }else if(c<32)return false;
            else if(c>=128){
                unsigned count=c>=0xc2&&c<=0xdf?1:c>=0xe0&&c<=0xef?2:c>=0xf0&&c<=0xf4?3:0;
                if(!count||size_t(end-p)<count)return false;unsigned initial=count;c&=(1u<<(6-count))-1;
                while(count--){unsigned char b=*p++;if((b&0xc0)!=0x80)return false;c=(c<<6)|(b&63);}
                if(c<(initial==1?0x80u:initial==2?0x800u:0x10000u)||c>0x10ffff||(c>=0xd800&&c<=0xdfff))return false;
            }
            if(c<32||c==127){if(out&&!truncate)return false;c=' ';}
            char bytes[4];unsigned k=0;
            if(c<0x80)bytes[k++]=char(c);
            else if(c<0x800){bytes[k++]=char(0xc0|(c>>6));bytes[k++]=char(0x80|(c&63));}
            else if(c<0x10000){bytes[k++]=char(0xe0|(c>>12));bytes[k++]=char(0x80|((c>>6)&63));bytes[k++]=char(0x80|(c&63));}
            else{bytes[k++]=char(0xf0|(c>>18));bytes[k++]=char(0x80|((c>>12)&63));bytes[k++]=char(0x80|((c>>6)&63));bytes[k++]=char(0x80|(c&63));}
            if(out&&!clipped){if(k>=cap-n){if(!truncate)return false;clipped=true;}else{std::memcpy(out+n,bytes,k);n+=k;}}
        }return false;
    }
    bool num(double& out){ws();const char* start=p;if(p<end&&*p=='-')++p;if(p==end||*p<'0'||*p>'9')return false;if(*p=='0')++p;else while(p<end&&*p>='0'&&*p<='9')++p;if(p<end&&*p=='.'){++p;const char* a=p;while(p<end&&*p>='0'&&*p<='9')++p;if(a==p)return false;}if(p<end&&(*p=='e'||*p=='E')){++p;if(p<end&&(*p=='+'||*p=='-'))++p;const char* a=p;while(p<end&&*p>='0'&&*p<='9')++p;if(a==p)return false;}size_t n=p-start;if(n>=48)return false;char b[48];std::memcpy(b,start,n);b[n]=0;char* stop;out=std::strtod(b,&stop);return *stop==0&&std::isfinite(out);}
    bool uint(uint32_t& v){double d;if(!num(d)||d<0||d>UINT32_MAX||std::floor(d)!=d)return false;v=uint32_t(d);return true;}
    bool skip(unsigned depth=0){if(depth>=12)return false;ws();if(p==end)return false;if(*p=='"')return str(nullptr,0);if(*p=='{'||*p=='['){bool object=*p++=='{';char close=object?'}':']';if(take(close))return true;do{if(object&&(!str(nullptr,0)||!take(':')))return false;if(!skip(depth+1))return false;if(take(close))return true;}while(take(','));return false;}for(const char* s:{"true","false","null"}){size_t n=std::strlen(s);if(size_t(end-p)>=n&&!std::memcmp(p,s,n)){p+=n;return true;}}double d;return num(d);}
};
}
