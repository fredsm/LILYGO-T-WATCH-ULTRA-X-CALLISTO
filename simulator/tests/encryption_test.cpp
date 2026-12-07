#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../../src/encryption_manager.h"
#include <cassert>
#include <cstring>
#include <vector>
#include <fstream>
#include <iterator>
#include <string>
using namespace encryption;
int main(int argc,char** argv){
    uint8_t raw[16]={0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
    KeyView key{KeyMode::Raw,raw,16};
    const uint8_t phrase[]="strong test passphrase";
    KeyView pass{KeyMode::Passphrase,phrase,sizeof(phrase)-1};
    const uint8_t numeric[]="073251";
    assert(!valid_key({KeyMode::Passphrase,numeric,6}));
    assert(valid_key({KeyMode::Passphrase,numeric,6,true}));
    assert(!valid_key({KeyMode::Passphrase,numeric,5,true}));
    assert(init());
    {KeyView master{KeyMode::Passphrase,numeric,6,true};uint8_t cleartext[3]={1,2,3},out[3]{};std::vector<uint8_t> cipher(encrypted_size(3));size_t n=0;
     assert(encrypt(master,cleartext,3,cipher.data(),cipher.size(),n)==Result::Ok);
     assert(cipher[8]==uint8_t(KeyMode::Passphrase));
     assert(decrypt(master,cipher.data(),cipher.size(),out,sizeof(out),n)==Result::Ok&&n==3&&!memcmp(cleartext,out,3));}
    uint8_t k1[16],k2[16];assert(generate_key(k1)&&generate_key(k2)&&memcmp(k1,k2,16));
    SessionKey session;assert(session.set(key)&&session.view().size==16);
    session.reset();assert(!valid_key(session.view()));
    for(size_t n:{size_t(0),size_t(1),size_t(4096),size_t(4097),size_t(12345)}){
        std::vector<uint8_t> input(n),cipher(encrypted_size(n)),second(cipher.size()),out(n+1);
        for(size_t i=0;i<n;++i)input[i]=uint8_t(i);
        size_t written=0;
        assert(encrypt(key,input.data(),n,cipher.data(),cipher.size(),written)==Result::Ok&&written==cipher.size());
        assert(encrypt(key,input.data(),n,second.data(),second.size(),written)==Result::Ok&&second!=cipher);
        assert(decrypt(key,cipher.data(),cipher.size(),out.data(),out.size(),written)==Result::Ok&&written==n&&std::equal(input.begin(),input.end(),out.begin()));
        assert(decrypt(key,cipher.data(),cipher.size()-1,out.data(),out.size(),written)!=Result::Ok&&written==0);
        raw[0]^=1;
        assert(decrypt(key,cipher.data(),cipher.size(),out.data(),out.size(),written)==Result::Authentication&&written==0);raw[0]^=1;
        cipher.back()^=1;
        assert(decrypt(key,cipher.data(),cipher.size(),out.data(),out.size(),written)==Result::Authentication&&written==0);
        cipher.back()^=1;
        cipher[16]^=1;
        assert(decrypt(key,cipher.data(),cipher.size(),out.data(),out.size(),written)!=Result::Ok&&written==0);
    }
    std::vector<uint8_t> b(12345),c(encrypted_size(b.size())),o(b.size());
    for(size_t i=0;i<b.size();++i)b[i]=uint8_t(i);
    size_t w=0;
    assert(encrypt(pass,b.data(),b.size(),c.data(),c.size(),w)==Result::Ok);
    assert(decrypt(pass,c.data(),c.size(),o.data(),o.size(),w)==Result::Ok&&b==o);
    // V2 key ID is part of GCM AAD, not just a dispatch hint.
    struct ReadBuffer {const std::vector<uint8_t>* data;size_t pos=0;};
    auto read=[](void* v,uint8_t* out,size_t n){auto& r=*static_cast<ReadBuffer*>(v);if(n>r.data->size()-r.pos)return false;memcpy(out,r.data->data()+r.pos,n);r.pos+=n;return true;};
    auto write=[](void* v,const uint8_t* in,size_t n){auto& output=*static_cast<std::vector<uint8_t>*>(v);output.insert(output.end(),in,in+n);return true;};
    uint8_t id[16]={7},found[16]{};std::vector<uint8_t> v2;ReadBuffer rb{&b};
    assert(encrypt_vault_stream(key,id,b.size(),read,&rb,write,&v2)==Result::Ok);
    assert(v2.size()==vault_encrypted_size(b.size())&&vault_key_id(v2.data(),v2.size(),found)&&!memcmp(id,found,16));
    ReadBuffer cr{&v2};std::vector<uint8_t> decoded;
    assert(decrypt_vault_stream(key,id,v2.size(),read,&cr,write,&decoded)==Result::Ok&&decoded==b);
    v2[40]^=1;id[0]^=1;cr.pos=0;decoded.clear();
    assert(decrypt_vault_stream(key,id,v2.size(),read,&cr,write,&decoded)==Result::Authentication&&decoded.empty());
    // Optional desktop interoperability fixture: write C++ container, read
    // independently generated Python container.
    if(argc==3){
        std::ofstream f(argv[1],std::ios::binary);f.write(reinterpret_cast<char*>(c.data()),c.size());f.close();
        std::ifstream in(argv[2],std::ios::binary);std::vector<uint8_t> py((std::istreambuf_iterator<char>(in)),{});
        assert(decrypt(pass,py.data(),py.size(),o.data(),o.size(),w)==Result::Ok&&w==b.size()&&b==o);
    }
}
