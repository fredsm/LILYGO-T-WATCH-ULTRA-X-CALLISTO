#include "encryption_manager.h"
#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <climits>
#if (defined(ARDUINO) || defined(ESP_PLATFORM)) && !defined(TWATCH_SIMULATOR)
#include <esp_system.h>
#include <esp_random.h>
#include <esp_heap_caps.h>
#include "memory_manager.h"
#include <bootloader_random.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/gcm.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <mutex>
#else
#include <openssl/evp.h>
#include <openssl/rand.h>
#endif

namespace encryption {
void clear(void* p,size_t n){volatile uint8_t* a=static_cast<volatile uint8_t*>(p);while(n--)*a++=0;}
bool valid_key(KeyView k){return k.data&&((k.mode==KeyMode::Raw&&k.size==key_bytes)||(k.mode==KeyMode::Passphrase&&k.size>=(k.vault_master?6u:12u)&&k.size<=128));}
bool SessionKey::set(KeyView k){if(!valid_key(k))return false;uint8_t copy[128];memcpy(copy,k.data,k.size);reset();memcpy(bytes_,copy,k.size);size_=k.size;mode_=k.mode;vault_master_=k.vault_master;clear(copy,sizeof(copy));return true;}
void SessionKey::reset(){clear(bytes_,sizeof(bytes_));size_=0;vault_master_=false;}
namespace {
constexpr uint8_t magic[8]={'T','W','E','N','C',1,0,0};
constexpr uint64_t max_plain=UINT64_C(4096)*UINT32_MAX;
void put(uint8_t* p,uint64_t x,size_t n){while(n){p[--n]=uint8_t(x);x>>=8;}}
uint64_t get(const uint8_t* p,size_t n){uint64_t v=0;while(n--)v=(v<<8)|*p++;return v;}
#if (defined(ARDUINO) || defined(ESP_PLATFORM)) && !defined(TWATCH_SIMULATOR)
mbedtls_ctr_drbg_context rng;
std::mutex rng_lock;
bool seeded=false,boot_entropy=false,attempted=false;
int entropy(void*,unsigned char* out,size_t n){if(!boot_entropy)return -1;esp_fill_random(out,n);return 0;}
bool random_bytes(uint8_t* out,size_t n){std::lock_guard<std::mutex> lock(rng_lock);return seeded&&mbedtls_ctr_drbg_random(&rng,out,n)==0;}
bool derive(KeyView k,const uint8_t* salt,uint32_t rounds,uint8_t* out){
    mbedtls_md_context_t ctx;mbedtls_md_init(&ctx);
    bool ok=mbedtls_md_setup(&ctx,mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),1)==0&&
      mbedtls_pkcs5_pbkdf2_hmac(&ctx,k.data,k.size,salt,16,rounds,key_bytes,out)==0;
    mbedtls_md_free(&ctx);return ok;
}
bool gcm(bool enc,const uint8_t* key,const uint8_t* nonce,const uint8_t* aad,size_t aad_len,const uint8_t* in,size_t n,uint8_t* out,uint8_t* tag){
    mbedtls_gcm_context ctx;mbedtls_gcm_init(&ctx);
    bool ok=mbedtls_gcm_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,key,128)==0;
    if(ok)ok=(enc?mbedtls_gcm_crypt_and_tag(&ctx,MBEDTLS_GCM_ENCRYPT,n,nonce,12,aad,aad_len,in,out,16,tag):
        mbedtls_gcm_auth_decrypt(&ctx,n,nonce,12,aad,aad_len,tag,16,in,out))==0;
    mbedtls_gcm_free(&ctx);return ok;
}
#else
bool random_bytes(uint8_t* out,size_t n){return RAND_bytes(out,int(n))==1;}
bool derive(KeyView k,const uint8_t* salt,uint32_t rounds,uint8_t* out){return PKCS5_PBKDF2_HMAC(reinterpret_cast<const char*>(k.data),int(k.size),salt,16,int(rounds),EVP_sha256(),key_bytes,out)==1;}
bool gcm(bool enc,const uint8_t* key,const uint8_t* nonce,const uint8_t* aad,size_t aad_len,const uint8_t* in,size_t n,uint8_t* out,uint8_t* tag){
    EVP_CIPHER_CTX* ctx=EVP_CIPHER_CTX_new();if(!ctx)return false;
    int len=0,tail=0;
    bool ok=EVP_CipherInit_ex(ctx,EVP_aes_128_gcm(),nullptr,key,nonce,enc)==1&&
        EVP_CipherUpdate(ctx,nullptr,&len,aad,int(aad_len))==1&&EVP_CipherUpdate(ctx,out,&len,in,int(n))==1&&len==int(n);
    if(ok&&!enc)ok=EVP_CIPHER_CTX_ctrl(ctx,EVP_CTRL_GCM_SET_TAG,16,tag)==1;
    if(ok)ok=EVP_CipherFinal_ex(ctx,out+len,&tail)==1&&tail==0;
    if(ok&&enc)ok=EVP_CIPHER_CTX_ctrl(ctx,EVP_CTRL_GCM_GET_TAG,16,tag)==1;
    EVP_CIPHER_CTX_free(ctx);return ok;
}
#endif
struct Secret {uint8_t key[key_bytes]{};~Secret(){clear(key,sizeof(key));}};
struct Buffers {
    size_t size; uint8_t* p;
    explicit Buffers(size_t n):size(n),p(nullptr){
#if (defined(ARDUINO) || defined(ESP_PLATFORM)) && !defined(TWATCH_SIMULATOR)
        if(n>=1024)p=static_cast<uint8_t*>(tw_memory::allocate(MemoryOwner::Encryption,n));
        else p=static_cast<uint8_t*>(malloc(n));
#else
        p=static_cast<uint8_t*>(malloc(n));
#endif
    }
    ~Buffers(){if(p){clear(p,size);
#if (defined(ARDUINO) || defined(ESP_PLATFORM)) && !defined(TWATCH_SIMULATOR)
        if(size>=1024)tw_memory::release(MemoryOwner::Encryption,p,size);
        else free(p);
#else
        free(p);
#endif
    }}
};
uint64_t records(uint64_t n){return n?(n+chunk_bytes-1)/chunk_bytes:1;}
Result transform(bool enc,KeyView k,uint64_t size,Read read,void* ri,Write write,void* wi,const uint8_t* id=nullptr){
    if(!valid_key(k)||!read||(enc&&!write))return Result::Invalid;
    uint8_t header[vault_header_bytes]{};
    const size_t hlen=id?vault_header_bytes:header_bytes;
    if(id&&k.mode!=KeyMode::Raw)return Result::Invalid;
    uint64_t plain=size;
    uint32_t rounds=k.mode==KeyMode::Raw?1:passphrase_rounds;
    if(enc){
        if(!encrypted_size(plain))return Result::Invalid;
        memcpy(header,magic,8);if(id){header[5]=2;memcpy(header+header_bytes,id,key_id_bytes);}header[8]=uint8_t(k.mode);put(header+12,rounds,4);
        if(!random_bytes(header+16,16))return Result::Crypto;
        put(header+32,plain,8);
    }else{
        if(size<hlen+tag_bytes||!read(ri,header,hlen))return Result::Io;
        if(!is_encrypted_header(header,hlen)||header[5]!=(id?2:1)||(id&&memcmp(header+header_bytes,id,key_id_bytes))||header[8]!=uint8_t(k.mode))return Result::Invalid;
        plain=get(header+32,8);
        if(get(header+12,4)!=rounds||(id?vault_encrypted_size(plain):encrypted_size(plain))!=size)return Result::Invalid;
    }
    Secret secret;
    if(!derive(k,header+16,rounds,secret.key))return Result::Crypto;
    // Small payloads use proportionally small allocations. GCM never releases
    // unauthenticated bytes to our caller, including the empty-file record.
    size_t capacity=static_cast<size_t>(std::min<uint64_t>(plain,chunk_bytes))+1;
    Buffers b(capacity*2);if(!b.p)return Result::NoMemory;
    uint8_t* in=b.p;uint8_t* out=b.p+capacity;
    if(enc&&!write(wi,header,hlen))return Result::Io;
    uint64_t remains=plain;
    for(uint64_t i=0;i<records(plain);++i){
        uint8_t nonce[12],aad[vault_header_bytes+4],tag[tag_bytes];
        memcpy(nonce,header+16,8);put(nonce+8,i,4);
        memcpy(aad,header,hlen);put(aad+hlen,i,4);
        size_t n=static_cast<size_t>(std::min<uint64_t>(remains,chunk_bytes));
        if((n&&!read(ri,in,n))||(!enc&&!read(ri,tag,sizeof(tag))))return Result::Io;
        if(!gcm(enc,secret.key,nonce,aad,hlen+4,in,n,out,tag))return enc?Result::Crypto:Result::Authentication;
        if(write&&n&&!write(wi,out,n))return Result::Io;
        if(enc&&!write(wi,tag,sizeof(tag)))return Result::Io;
        remains-=n;
    }
    return Result::Ok;
}
struct Input {const uint8_t* p;size_t n;};
struct Output {uint8_t* p;size_t n,used;};
bool read_mem(void* v,uint8_t* p,size_t n){auto& s=*static_cast<Input*>(v);if(n>s.n)return false;if(n){memcpy(p,s.p,n);s.p+=n;s.n-=n;}return true;}
bool write_mem(void* v,const uint8_t* p,size_t n){auto& s=*static_cast<Output*>(v);if(n>s.n-s.used)return false;if(n)memcpy(s.p+s.used,p,n);s.used+=n;return true;}
}
bool init(){
#if (defined(ARDUINO) || defined(ESP_PLATFORM)) && !defined(TWATCH_SIMULATOR)
    std::lock_guard<std::mutex> lock(rng_lock);
    if(attempted)return seeded;
    attempted=true;
    mbedtls_ctr_drbg_init(&rng);
    bootloader_random_enable();boot_entropy=true;
    const unsigned char personalization[]="TWatch Encryption v1";
    seeded=mbedtls_ctr_drbg_seed(&rng,entropy,nullptr,personalization,sizeof(personalization)-1)==0;
    boot_entropy=false;bootloader_random_disable();
    if(seeded)mbedtls_ctr_drbg_set_reseed_interval(&rng,INT_MAX);
    else mbedtls_ctr_drbg_free(&rng);
    return seeded;
#else
    return RAND_status()==1;
#endif
}
bool generate_key(uint8_t out[key_bytes]){if(!out)return false;if(random_bytes(out,key_bytes))return true;clear(out,key_bytes);return false;}
uint64_t encrypted_size(uint64_t n){return n<=max_plain?header_bytes+n+records(n)*tag_bytes:0;}
uint64_t vault_encrypted_size(uint64_t n){return n<=max_plain?vault_header_bytes+n+records(n)*tag_bytes:0;}
bool has_encrypted_magic(const uint8_t* p,size_t n){return p&&n>=5&&!memcmp(p,magic,5);}
bool is_encrypted_header(const uint8_t* p,size_t n){
    return has_encrypted_magic(p,n)&&n>=header_bytes&&!p[6]&&!p[7]&&!p[9]&&!p[10]&&!p[11]&&
        ((p[5]==1&&p[8]<=1)||(p[5]==2&&n>=vault_header_bytes&&p[8]==0));
}
bool vault_key_id(const uint8_t* p,size_t n,uint8_t* out){
    if(!out||!is_encrypted_header(p,n)||p[5]!=2)return false;
    memcpy(out,p+header_bytes,key_id_bytes);return true;
}
Result encrypt_vault_stream(KeyView k,const uint8_t* id,uint64_t n,Read r,void* a,Write w,void* b){return id?transform(true,k,n,r,a,w,b,id):Result::Invalid;}
Result decrypt_vault_stream(KeyView k,const uint8_t* id,uint64_t n,Read r,void* a,Write w,void* b){return id?transform(false,k,n,r,a,w,b,id):Result::Invalid;}
const char* result_text(Result r){switch(r){case Result::Ok:return "Completed";case Result::Invalid:return "Invalid key, format or size";case Result::Authentication:return "Wrong key or damaged file";case Result::Io:return "Storage or stream error";case Result::NoMemory:return "Not enough memory";case Result::Access:return "Vault locked, key missing or access denied";default:return "Cryptography unavailable";}}
Result encrypt_stream(KeyView k,uint64_t n,Read r,void* a,Write w,void* b){return transform(true,k,n,r,a,w,b);}
Result decrypt_stream(KeyView k,uint64_t n,Read r,void* a,Write w,void* b){return transform(false,k,n,r,a,w,b);}
Result encrypt(KeyView k,const uint8_t* in,size_t n,uint8_t* out,size_t cap,size_t& written){
    written=0;if((n&&!in)||!out||!encrypted_size(n)||encrypted_size(n)>cap)return Result::Invalid;
    Input a{in,n};Output b{out,cap,0};auto rc=encrypt_stream(k,n,read_mem,&a,write_mem,&b);if(rc==Result::Ok)written=b.used;else clear(out,b.used);return rc;
}
Result decrypt(KeyView k,const uint8_t* in,size_t n,uint8_t* out,size_t cap,size_t& written){
    written=0;if(!in||!out||!is_encrypted_header(in,n)||in[5]!=1||get(in+32,8)>cap)return Result::Invalid;
    Input a{in,n};Output b{out,cap,0};auto rc=decrypt_stream(k,n,read_mem,&a,write_mem,&b);if(rc==Result::Ok)written=b.used;else clear(out,b.used);return rc;
}
}
