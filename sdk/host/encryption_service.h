#pragma once
#include "owner_registry.h"
#include "../../src/encryption_manager.h"
#include <twatch/services.h>

namespace twatch::sdk {
// Bounded raw-key API for add-ons. No implicit key persistence, no direct SD
// access, and no expensive password derivation on a runtime dispatch thread.
inline tw_status crypto_payload(OwnerRegistry& owners,tw_owner owner,bool decrypt,const uint8_t* key,const tw_payload& input,tw_payload& output){
    output={};
    const auto rc=owners.authorize(owner,TW_PERM_STORAGE_PRIVATE);
    if(rc!=TW_OK)return rc;
    if(!key||input.length>TW_PAYLOAD_MAX)return TW_INVALID;
    if(!decrypt&&encryption::encrypted_size(input.length)>TW_PAYLOAD_MAX)return TW_LIMIT;
    size_t n=0;
    encryption::KeyView k{encryption::KeyMode::Raw,key,encryption::key_bytes};
    auto result=decrypt?encryption::decrypt(k,input.bytes,input.length,output.bytes,sizeof(output.bytes),n):
        encryption::encrypt(k,input.bytes,input.length,output.bytes,sizeof(output.bytes),n);
    if(result==encryption::Result::Ok){output.length=uint16_t(n);return TW_OK;}
    output={};
    return result==encryption::Result::Invalid?TW_INVALID:result==encryption::Result::NoMemory?TW_LIMIT:
        result==encryption::Result::Authentication?TW_DENIED:TW_IO_ERROR;
}
}
