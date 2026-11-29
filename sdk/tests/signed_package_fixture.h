#pragma once
#include "publisher_crypto.h"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <cassert>
using namespace twatch::addons;
struct SigningKey{
    EVP_PKEY* key=EVP_EC_gen("prime256v1");
    ~SigningKey(){EVP_PKEY_free(key);}
    std::string pem(){
        BIO* b=BIO_new(BIO_s_mem());assert(key&&b&&PEM_write_bio_PUBKEY(b,key)==1);
        char* p=nullptr;auto len=BIO_get_mem_data(b,&p);std::string out(p,len);BIO_free(b);return out;
    }
    Bytes sign(const char* magic,const Bytes& payload){
        Bytes b(magic,magic+4);uint32_t n=uint32_t(payload.size());for(unsigned i=0;i<4;++i)b.push_back(uint8_t(n>>(8*i)));
        b.insert(b.end(),payload.begin(),payload.end());
        auto* c=EVP_MD_CTX_new();assert(c&&EVP_DigestSignInit(c,nullptr,EVP_sha256(),nullptr,key)==1);
        unsigned char sig[80];size_t len=sizeof(sig);assert(EVP_DigestSign(c,sig,&len,b.data(),b.size())==1);
        EVP_MD_CTX_free(c);b.push_back(uint8_t(len));b.push_back(uint8_t(len>>8));b.insert(b.end(),sig,sig+len);return b;
    }
};
static Bytes bytes(std::string s){return Bytes(s.begin(),s.end());}
static std::string manifest(std::string v,std::string perms="",std::string extra=""){
    return "{\"manifest_version\":1,\"id\":\"net.test.demo\",\"name\":\"Demo\",\"version\":\""+v+"\",\"sdk\":{\"major\":1,\"minor\":0},\"tools\":[{\"id\":\"main\",\"name\":\"Demo\",\"runtime\":\"json\",\"ui\":\"ui/main.json\",\"permissions\":["+perms+"]}"+extra+"]}";
}
static Bytes archive(SigningKey& key,const std::string& manifest,std::string extra="",std::string ui="{}",std::string extra_data="x"){
    Bytes p={uint8_t(extra.empty()?2:3),0};
    auto file=[&](std::string name,std::string data){uint16_t l=name.size();uint32_t n=data.size();p.push_back(l);p.push_back(l>>8);for(unsigned i=0;i<4;++i)p.push_back(n>>(8*i));p.insert(p.end(),name.begin(),name.end());p.insert(p.end(),data.begin(),data.end());};
    file("manifest.json",manifest);file("ui/main.json",ui);if(!extra.empty())file(extra,extra_data);return key.sign("TWP1",p);
}
static Bytes catalog(SigningKey& k,const Crypto& c,const Bytes& b,std::string v,unsigned seq,std::string sdk="0",std::string name="Demo"){
    Digest d{};assert(c.hash(b.data(),b.size(),d));
    return k.sign("TWC1",bytes("{\"catalog_version\":1,\"repository_id\":\"net.test.repo\",\"release\":\"1.0.0\",\"sequence\":"+std::to_string(seq)+",\"packages\":[{\"id\":\"net.test.demo\",\"name\":\""+name+"\",\"version\":\""+v+"\",\"sdk\":{\"major\":1,\"minor\":"+sdk+"},\"runtimes\":[\"json\"],\"artifact\":\"https://example.test/demo.twp\",\"bytes\":"+std::to_string(b.size())+",\"sha256\":\""+hex(d)+"\"}]}"));
}
