#include "publisher_crypto.h"
#if defined(ARDUINO_ARCH_ESP32) && !defined(TWATCH_SIMULATOR)
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
namespace twatch::addons {
namespace {
struct Key{
    mbedtls_pk_context key;
    Key(){mbedtls_pk_init(&key);}
    ~Key(){mbedtls_pk_free(&key);}
    bool parse(const std::string& pem){
        return !pem.empty()&&pem.size()<=512&&
            mbedtls_pk_parse_public_key(&key,reinterpret_cast<const unsigned char*>(pem.c_str()),pem.size()+1)==0&&
            mbedtls_pk_get_type(&key)==MBEDTLS_PK_ECKEY&&
            mbedtls_pk_ec(key)->grp.id==MBEDTLS_ECP_DP_SECP256R1;
    }
};
}
bool PublisherCrypto::hash(const uint8_t* p,size_t n,Digest& out)const{return mbedtls_sha256_ret(p,n,out.data(),0)==0;}
bool PublisherCrypto::verify(const uint8_t* p,size_t n,const uint8_t* sig,size_t len)const{
    Key k;Digest d{};return len>=8&&len<=80&&k.parse(pem_)&&hash(p,n,d)&&mbedtls_pk_verify(&k.key,MBEDTLS_MD_SHA256,d.data(),d.size(),sig,len)==0;
}
bool PublisherCrypto::fingerprint(Digest& out)const{
    Key k;unsigned char der[256];if(!k.parse(pem_))return false;
    int n=mbedtls_pk_write_pubkey_der(&k.key,der,sizeof(der));
    return n>0&&hash(der+sizeof(der)-n,size_t(n),out);
}
}
#else
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/core_names.h>
#include <cstring>
namespace twatch::addons {
namespace {
struct Key{
    EVP_PKEY* key=nullptr;
    ~Key(){EVP_PKEY_free(key);}
    bool parse(const std::string& pem){
        if(pem.empty()||pem.size()>512)return false;
        BIO* bio=BIO_new_mem_buf(pem.data(),int(pem.size()));if(!bio)return false;
        key=PEM_read_bio_PUBKEY(bio,nullptr,nullptr,nullptr);BIO_free(bio);
        char group[64]{};size_t n=0;
        return key&&EVP_PKEY_is_a(key,"EC")&&EVP_PKEY_get_utf8_string_param(key,OSSL_PKEY_PARAM_GROUP_NAME,group,sizeof(group),&n)==1&&
            (!strcmp(group,"prime256v1")||!strcmp(group,"P-256"));
    }
};
}
bool PublisherCrypto::hash(const uint8_t* p,size_t n,Digest& out)const{
    unsigned len=0;return EVP_Digest(p,n,out.data(),&len,EVP_sha256(),nullptr)==1&&len==out.size();
}
bool PublisherCrypto::verify(const uint8_t* p,size_t n,const uint8_t* sig,size_t len)const{
    Key k;if(len<8||len>80||!k.parse(pem_))return false;
    EVP_MD_CTX* ctx=EVP_MD_CTX_new();if(!ctx)return false;
    bool ok=EVP_DigestVerifyInit(ctx,nullptr,EVP_sha256(),nullptr,k.key)==1&&EVP_DigestVerify(ctx,sig,len,p,n)==1;
    EVP_MD_CTX_free(ctx);return ok;
}
bool PublisherCrypto::fingerprint(Digest& out)const{
    Key k;if(!k.parse(pem_))return false;
    unsigned char der[256],*p=der;int n=i2d_PUBKEY(k.key,nullptr);if(n<=0||n>int(sizeof(der)))return false;
    return i2d_PUBKEY(k.key,&p)==n&&hash(der,size_t(n),out);
}
}
#endif
