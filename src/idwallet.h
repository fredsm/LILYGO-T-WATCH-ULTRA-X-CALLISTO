#pragma once
#include <string>
#include <vector>
#include <cstdint>
// Local flash with SD mirror, not Vault. Index metadata never contains an ID or barcode value.
namespace idwallet {
struct Entry {
    std::string id, name;
    bool sensitive=false, favorite=false;
    uint32_t color=0x155c82;
};
struct Card {
    Entry entry;
    std::string category="Membership", number, barcode, type="NONE", note, expiry, encoding="UTF-8";
};
constexpr size_t max_cards=96;
// Even when stable; odd while the index is being published.
void init_storage();
uint32_t index_revision();
bool list(std::vector<Entry>& entries);
bool read(const Entry& entry, Card& card, bool pin_verified);
bool save(Card& card, bool pin_verified);
bool remove(const Entry& entry, bool pin_verified);
struct ImportResult {unsigned added=0, skipped=0, images_skipped=0; bool ok=false;};
ImportResult import_catima(const char* path="/IDWallet/import/catima.csv",bool (*cancel)(void*)=nullptr,void* context=nullptr);
// Single exclusive, generation-guarded import on the SD worker.
bool import_request();
bool import_running();
void import_cancel(); // stop after the current bounded SD transaction
bool import_take_result(ImportResult& result);
// Produce exact modules (1=dark), including quiet zones. Empty = invalid/unsupported.
std::string linear_modules(const std::string& type,const std::string& value);
std::string image_path(const Entry& entry,const char* side,bool pin_verified);
}

