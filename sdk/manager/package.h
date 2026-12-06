#pragma once
#include <twatch/sdk.h>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace twatch::addons {
constexpr size_t max_catalog=32768, max_archive=512*1024, max_manifest=16384;
constexpr unsigned max_packages=30, max_enabled=48, max_remote=32, max_tools=16, max_files=64;
constexpr size_t store_budget=3*1024*1024;
using Bytes=std::vector<uint8_t>;
using Digest=std::array<uint8_t,32>;
enum class Result:uint8_t { Ok, Invalid, Untrusted, Incompatible, Conflict, Rollback, NotFound, Busy, Limit, Io, Unavailable, Cancelled, InternetBlocked, Authentication };
const char* message(Result);
struct Version {
    uint16_t major=0,minor=0,patch=0;
    bool operator==(const Version& v) const;
    bool operator<(const Version& v) const;
    std::string str() const;
};
bool version(std::string_view,Version&);
bool package_id(std::string_view);
bool tool_id(std::string_view);
bool path(std::string_view);
bool tool_reference(std::string_view);
bool https_url(std::string_view);
bool digest_from_hex(std::string_view,Digest&);
std::string hex(const Digest&);
enum Runtime:uint8_t { Json=1,Lua=2,Elf=4 };
struct Tool {
    std::string id,name,entry,ui,icon,abi;
    Runtime runtime=Json;
    tw_permissions requested=0;
    uint16_t heap_kib=128,image_kib=0;
    std::vector<std::string> https_origins;
};
struct Manifest {
    std::string id,name;
    Version ver{};
    uint16_t major=0,minor=0;
    std::vector<Tool> tools;
};
struct Remote {
    std::string id,name,url,abi;
    Version ver{};
    uint16_t major=0,minor=0;
    uint8_t runtimes=0;
    uint32_t bytes=0;
    Digest sha{};
};
struct Catalog {
    std::string id;
    Version release{};
    uint32_t sequence=0;
    std::vector<Remote> packages;
    Digest signed_digest{};
};
struct Compatibility {
    uint16_t major=TW_SDK_MAJOR,minor=TW_SDK_MINOR;
    std::string elf_abi; // empty until exact target ABI is released
};
bool compatible(const Remote&,const Compatibility&);
bool compatible(const Manifest&,const Compatibility&);
bool matches(const Manifest&,const Remote&);
struct FileView {std::string_view path;const uint8_t* data=nullptr;size_t size=0;};
struct Package {
    Manifest manifest;
    std::vector<FileView> files; // borrowed from immutable verified archive
    const FileView* find(std::string_view) const;
};
// Trusted implementation owns the publisher key. Hash and verify must fail
// closed. Signature is DER ECDSA P-256 over SHA-256 of exact frame bytes.
class Crypto {
public:
    virtual ~Crypto()=default;
    virtual bool hash(const uint8_t*,size_t,Digest&) const=0;
    virtual bool verify(const uint8_t*,size_t,const uint8_t*,size_t) const=0;
    virtual bool fingerprint(Digest&) const=0;
};
Result parse_manifest(std::string_view,Manifest&);
Result verify_catalog(const Bytes&,const Crypto&,Catalog&);
Result verify_package(const Bytes&,const Crypto&,Package&);
}
