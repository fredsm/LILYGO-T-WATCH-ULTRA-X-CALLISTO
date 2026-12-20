#pragma once
#include <stdint.h>
#include <stddef.h>
#include "shortcut_registry.h"
#include "encryption_manager.h"

namespace vault {
enum class State:uint8_t { Locked, PermittedLock, Unlocked };
enum class Kind:uint8_t { Note, Credential, Wifi, Api, Code, Custom, File, Key };
enum class Result:uint8_t { Ok, Locked, Denied, Invalid, Authentication, Io, Missing, Exists, Limit, Busy };
constexpr unsigned max_records=24,max_grants=4;
constexpr size_t id_size=33, ref_size=65, reference_size=129;
struct CustomField {char name[33]{};char value[129]{};};
struct Record {
    char title[65]{};
    char user[65]{};
    char secret[513]{};
    char detail[129]{};
    CustomField fields[3]{};
    Kind kind=Kind::Note;
    uint8_t preferred=0;
};
struct Entry {char id[id_size]{};char title[65]{};Kind kind=Kind::Note;char reference[reference_size]{};};
struct Grants {char refs[max_grants][ref_size]{};};
struct Audit {uint32_t time_ms=0;char tool[ref_size]{},id[id_size]{};Result result=Result::Denied;};
void init(); // read boot state and detect orphan index; never provisions keys without setup
bool configured();
State state();
const char* text(Result);
const char* kind_text(Kind);
// Auto-lock never changes a persistent manual full lock. Immediately revokes
// unlocked access even during a pending background operation.
void auto_lock();
Result set_locked(); // persistent full lock
Result set_permitted(); // requires unlocked state
uint32_t session_epoch();
// Changes when a validated grant edit is about to commit. Consumers may
// invalidate already-produced sensitive results without another SD read.
uint32_t grant_revision();
Result create(const char* passphrase,uint32_t expected_epoch=UINT32_MAX);
Result unlock(const char* passphrase,uint32_t expected_epoch=UINT32_MAX);
// Reauthenticate an unlocked Vault and rewrap its existing master key.
// Historical backups retain their original passphrases.
Result change_passphrase(const char* current,const char* replacement,uint32_t expected_epoch=UINT32_MAX);
Result list(Entry* out,size_t capacity,size_t& count);
Result read_user(const char* id,Record&,char* reference=nullptr); // optional reference_size buffer
Result get_grants(const char* id,Grants&);
Result set_grants(const char* id,const Grants&);
Result add(const Record&,const Grants&,char out_id[id_size],const char* reference=nullptr);
// User-approved provisioning for a trusted built-in consumer. Only creates
// a missing named record, grants that consumer alone, never edits an existing
// record, and requires the normal administrative session.
Result provision(ToolId caller,const Record&,char out_id[id_size],const char* reference);
Result update(const char* id,const Record&,const char* reference=nullptr); // nullptr preserves existing reference
Result remove(const char* id);
// For trusted built-in calling code only. ToolId is always resolved against
// the live registry and enabled policy; do not expose enum/string as an
// untrusted addon API. In Unlocked mode the allowlist is bypassed.
// Exact lookup by opaque ID or structured reference; references never grant access.
Result get(ToolId caller,const char* id_or_reference,Record&);
// Host-only SDK HTTP credential resolver; always requires explicit SDK HTTPS
// grant, exact add-on identity, origin and header name, even while unlocked.
constexpr char sdk_https_grant[]="SDK HTTPS";
constexpr char addon_download_grant[]="Add-on Manager";
// Dedicated host-only GitHub release token, scoped to an exact owner/repository.
Result get_addon_token(const char* repository,char (&out)[513]);
Result get_http_header(const char* package,const char* tool,const char* origin,
                       const char* header,const char* reference,char (&out)[513]);
// Build a case-sensitive reference with percent-encoded item bytes.
bool make_reference(const char* tool,const char* feature,const char* item,char out[reference_size]);
bool valid_named_reference(const char* reference); // excludes reserved WiFi namespace
// Prefer the first authorized preferred record in a reference namespace;
// otherwise the first authorized match. Used for automatic WiFi connection.
Result get_preferred(ToolId caller,const char* prefix,Kind kind,Record&);
using FileConsumer=bool(*)(void*,const uint8_t*,size_t);
// Authenticates the whole file first; callback must not re-enter Vault.
Result read_file(ToolId caller,const char* id,FileConsumer,void*);
// Operate using a dedicated Vault key record without exporting raw key bytes.
// The calling consumer must discard output unless the result is Ok.
Result crypt_stream(ToolId caller,const char* id,bool encrypt,uint64_t size,
    encryption::Read,void*,encryption::Write,void*);
// Explicit administrative save; migrations use replace_existing=false.
Result wifi_save(const char* ssid,const char* password); // unlocked only
Result wifi_save(const char* ssid,const char* password,bool replace_existing);
size_t audit(Audit* out,size_t capacity);
Result import_file(const char* path,const char* title,const Grants&,char out_id[id_size],const char* reference=nullptr);
Result export_file(const char* id,const char* path);
Result backup(const char* name);
Result restore(const char* name,const char* phrase,uint32_t expected_epoch=UINT32_MAX); // new/unconfigured vault only
}
