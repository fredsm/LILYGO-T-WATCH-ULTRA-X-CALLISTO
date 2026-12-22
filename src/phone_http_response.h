#pragma once
#include "phone_https.h"
#include <cstring>
#include <cctype>

// Bounded HTTP/1.x response reader. Read returns a byte, -1 on failure or
// -2 on authenticated TLS close_notify. Never accept an incomplete body.
template<class Read> PhoneHttpsResult phone_http_response(Read read,char* body,size_t cap,int& status){
    using R=PhoneHttpsResult;
    if(!body||cap<2)return R::Invalid;
    char line[512];size_t budget=8192;
    auto next_line=[&](){
        size_t n=0;
        while(budget){
            --budget;
            int c=read();if(c<0)return false;
            if(c=='\r'){if(read()!='\n')return false;line[n]=0;return true;}
            if(c<32&&c!='\t')return false;
            if(n+1>=sizeof(line))return false;
            line[n++]=char(c);
        }
        return false;
    };
    if(!next_line()||std::strlen(line)<12||
       (std::strncmp(line,"HTTP/1.0 ",9)&&std::strncmp(line,"HTTP/1.1 ",9))||
       !std::isdigit((unsigned char)line[9])||!std::isdigit((unsigned char)line[10])||
       !std::isdigit((unsigned char)line[11])||(line[12]&&line[12]!=' '))return R::Invalid;
    status=(line[9]-'0')*100+(line[10]-'0')*10+line[11]-'0';
    if(status!=200)return R::Http;
    bool have_length=false,chunked=false,have_encoding=false;
    size_t length=0,used=0;
    while(true){
        if(!next_line())return R::Invalid;
        if(!line[0])break;
        char* colon=std::strchr(line,':');if(!colon||colon==line)return R::Invalid;
        for(char* p=line;p<colon;++p){
            if(!std::isalnum((unsigned char)*p)&&*p!='-')return R::Invalid;
            *p=char(std::tolower((unsigned char)*p));
        }
        *colon=0;char* value=colon+1;
        while(*value==' '||*value=='\t')++value;
        char* end=value+std::strlen(value);while(end>value&&(end[-1]==' '||end[-1]=='\t'))*--end=0;
        if(!std::strcmp(line,"content-length")){
            if(have_length||!*value)return R::Invalid;
            for(auto* p=value;*p;++p){
                if(*p<'0'||*p>'9'||length>(cap-1)/10)return R::Invalid;
                length=length*10+size_t(*p-'0');if(length>=cap)return R::Invalid;
            }
            have_length=true;
        }else if(!std::strcmp(line,"transfer-encoding")){
            if(chunked||std::strcmp(value,"chunked"))return R::Invalid;
            chunked=true;
        }else if(!std::strcmp(line,"content-encoding")){
            if(have_encoding||std::strcmp(value,"identity"))return R::Invalid;
            have_encoding=true;
        }
    }
    if(have_length&&chunked)return R::Invalid;
    auto copy=[&](size_t count){
        if(count>=cap-used)return false;
        while(count--){int c=read();if(c<0||c==0)return false;body[used++]=char(c);}
        return true;
    };
    if(chunked){
        while(true){
            if(!next_line()||!line[0])return R::Invalid;
            size_t count=0;char* p=line;
            for(;*p&&*p!=';';++p){
                int c=std::tolower((unsigned char)*p),digit=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;
                if(digit<0||count>(cap-1)/16)return R::Invalid;
                count=count*16+size_t(digit);if(count>=cap)return R::Invalid;
            }
            if(p==line)return R::Invalid;
            if(!count){
                do {if(!next_line())return R::Invalid;}while(line[0]);
                break;
            }
            if(!copy(count)||read()!='\r'||read()!='\n')return R::Invalid;
        }
    }else if(have_length){if(!copy(length))return R::Invalid;}
    else {
        while(true){int c=read();if(c==-2)break;if(c<0||!c||used+1>=cap)return R::Invalid;body[used++]=char(c);}
    }
    if(!used)return R::Invalid;
    body[used]=0;return R::Ok;
}
