#include "map_attribution.h"
#include <cstring>
namespace maps {
namespace {
struct Reader {
    const uint8_t* p;size_t left;
    void ws(){while(left&&(*p==' '||*p=='\t'||*p=='\r'||*p=='\n')){++p;--left;}}
    bool eat(uint8_t c){ws();if(!left||*p!=c)return false;++p;--left;return true;}
    bool string(char* out,size_t cap){
        if(!eat('"'))return false;size_t n=0;bool tag=false;
        while(left){unsigned c=*p++;--left;
            if(c=='"'){if(out&&cap)out[n]=0;return true;}
            if(c<32)return false;
            if(c=='\\'){
                if(!left)return false;c=*p++;--left;
                if(c=='u'){
                    unsigned v=0;for(int i=0;i<4;++i){if(!left)return false;unsigned h=*p++;--left;unsigned d=h>='0'&&h<='9'?h-'0':h>='a'&&h<='f'?h-'a'+10:h>='A'&&h<='F'?h-'A'+10:16;if(d==16)return false;v=v*16+d;}
                    c=v==0xa9?0xa9:v>=32&&v<127?v:'?';
                }else if(c=='n'||c=='r'||c=='t'||c=='b'||c=='f')c=' ';
                else if(c!='"'&&c!='\\'&&c!='/')return false;
            }
            if(!out||!cap)continue;
            if(c=='<'){tag=true;continue;}if(tag){if(c=='>')tag=false;continue;}
            // Keep printable ASCII and normalize non-ASCII for the watch font.
            if(c==0xc2&&left&&*p==0xa9){++p;--left;c=0xa9;}
            if(c==0xa9){const char* copy="(c)";for(int i=0;i<3&&n+1<cap;++i)out[n++]=copy[i];}
            else if(c>=32&&c<127&&n+1<cap)out[n++]=char(c);
        }return false;
    }
    bool skip(unsigned depth){
        if(depth>24)return false;ws();if(!left)return false;
        if(*p=='"')return string(nullptr,0);
        if(*p=='{'||*p=='['){bool object=*p=='{';++p;--left;uint8_t end=object?'}':']';
            if(eat(end))return true;
            do{if(object&&(!string(nullptr,0)||!eat(':')))return false;if(!skip(depth+1))return false;if(eat(end))return true;}while(eat(','));return false;
        }
        size_t n=0;while(left&&*p!=','&&*p!='}'&&*p!=']'&&*p!=' '&&*p!='\r'&&*p!='\n'&&*p!='\t'){++p;--left;++n;}return n!=0;
    }
};
}
bool extract_attribution(const uint8_t* data,size_t size,char* out,size_t cap){
    if(!out||!cap)return false;out[0]=0;
    if(!data||!size||size>512*1024)return false;
    Reader r{data,size};if(!r.eat('{'))return false;
    do{char key[32];if(!r.string(key,sizeof(key))||!r.eat(':'))return false;
        if(!std::strcmp(key,"attribution")){if(!r.string(out,cap)){out[0]=0;return false;}return out[0]!=0;}
        if(!r.skip(0))return false;
    }while(r.eat(','));return false;
}
}
