#pragma once
#include <stddef.h>
#include <stdint.h>

// Stateless, opt-in authenticated encryption. No keys or files are registered
// globally. SessionKey is caller-owned and zeroized when destroyed.
namespace encryption {
constexpr size_t key_bytes=16, header_bytes=40, tag_bytes=16, chunk_bytes=4096, vault_header_bytes=56, key_id_bytes=16;
constexpr uint32_t passphrase_rounds=120000;
enum class Result : uint8_t { Ok, Invalid, Authentication, Io, Crypto, NoMemory, Access };
enum class KeyMode : uint8_t { Raw=0, Passphrase=1 };
// Vault master phrases may be shorter; this policy flag is not serialized.
// All other passphrase encryption retains its existing 12-byte minimum.
struct KeyView {
    KeyMode mode;
    const uint8_t* data;
    size_t size;
    bool vault_master;
    // Explicit constructors keep brace initialization compatible with C++11
    // firmware builds as well as the simulator's newer language standard.
    constexpr KeyView(KeyMode m=KeyMode::Raw,const uint8_t* d=nullptr,size_t n=0,bool vault=false)
        :mode(m),data(d),size(n),vault_master(vault){}
};
void clear(void* p,size_t n);
class SessionKey {
    uint8_t bytes_[128]{};
    size_t size_=0;
    KeyMode mode_=KeyMode::Raw;
    bool vault_master_=false;
public:
    SessionKey()=default;
    ~SessionKey(){reset();}
    SessionKey(const SessionKey&)=delete;
    SessionKey& operator=(const SessionKey&)=delete;
    bool set(KeyView);
    void reset();
    KeyView view() const{return {mode_,bytes_,size_,vault_master_};}
};
// Seed the device DRBG once, before ADC or WiFi/Bluetooth initialization.
// Host uses the operating system CSPRNG; no startup action is needed.
bool init();
bool generate_key(uint8_t out[key_bytes]);
bool valid_key(KeyView);
uint64_t encrypted_size(uint64_t plain_size); // zero on overflow/unsupported size
// A magic prefix is not authentication. Recognize unsupported/truncated
// containers too, so callers never treat them as ordinary plaintext.
bool has_encrypted_magic(const uint8_t*,size_t);
bool vault_key_id(const uint8_t*,size_t,uint8_t out[key_id_bytes]);
uint64_t vault_encrypted_size(uint64_t plain_size);
bool is_encrypted_header(const uint8_t*,size_t);
const char* result_text(Result);
// Stream callbacks must transfer exactly n bytes or fail. A null output on
// decryption verifies only. Records are authenticated before output; callers
// must not commit a streamed result until the complete operation succeeds.
using Read=bool(*)(void*,uint8_t*,size_t);
using Write=bool(*)(void*,const uint8_t*,size_t);
Result encrypt_stream(KeyView,uint64_t plain_size,Read,void*,Write,void*);
// V2 authenticates the opaque Vault record identifier along with the header.
Result encrypt_vault_stream(KeyView,const uint8_t id[key_id_bytes],uint64_t,Read,void*,Write,void*);
Result decrypt_vault_stream(KeyView,const uint8_t id[key_id_bytes],uint64_t,Read,void*,Write,void*);
Result decrypt_stream(KeyView,uint64_t cipher_size,Read,void*,Write,void*);
// Buffer APIs require distinct non-overlapping input/output; failed decrypt
// returns written=0 and wipes any plaintext already copied to the output.
Result encrypt(KeyView,const uint8_t*,size_t,uint8_t*,size_t,size_t& written);
Result decrypt(KeyView,const uint8_t*,size_t,uint8_t*,size_t,size_t& written);
}
