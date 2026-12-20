# Vault Manager

## Access model

Vault is an independent top-level registered tool. Its shared manager is a
core service and does not depend on whether the Vault UI tile is visible.

| State | Tool requests | User administration | Persistence |
|---|---|---|---|
| Locked | Denied | Passphrase required | Across reboot |
| Permitted Lock (default) | Only recognized, enabled tools on the record allowlist | Passphrase required | Across reboot |
| Unlocked | Any recognized, enabled built-in tool (allowlist bypassed) | Allowed | RAM session only |

Initial setup accepts a 6-128-byte master passphrase (prefer a longer unique
passphrase). The watch returns to
Permitted Lock when exiting Vault, screen locking, screen off, or after five minutes
of Vault inactivity while the screen remains awake. Explicit full lock is persistent and automatic lock
events never turn it into Permitted Lock. An interrupted or stale UI unlock
request is rejected. Records / Search is visible in locked states, but opens
the master passphrase prompt before showing any metadata. A successful unlock
then opens the record list directly. The passphrase field has an explicit
show/hide control. Access requests are audited in a lazy 32-entry PSRAM ring
with monotonic time, stable tool reference, opaque record ID and outcome;
never password values or titles. The ring is not a persistent forensic log; if PSRAM is exhausted, the audit entry is dropped and the allocation failure is counted without changing the access decision.

The built-in API is for trusted firmware code, not a sandbox for arbitrary
native code. Tool identities resolve via the shared catalog; callers must
pass their actual identity, not a user-supplied label. SDK add-on access is
not exposed yet: it needs owner-bound identities and permission negotiation,
not an unchecked API accepting arbitrary ToolId values.

## Storage and keys

- Random 128-bit master key, wrapped by the passphrase using the existing
  Encryption Manager (AES-128-GCM / TENC, PBKDF2-SHA256 for passphrases).
- Random 128-bit unique device key stored in internal NVS namespace
  `vault_v1`, **never on the SD card**, allowing permitted access after reboot.
- Random unique record key per record. All record keys are wrapped by the
  master; only explicitly granted records also have a device-wrapped key.
- The authenticated, device-key-encrypted index contains opaque identifiers,
  tool ACLs, key wrappers and optional structured references, not clear
  usernames or secret values. WiFi references contain the SSID, but the
  entire index is encrypted; references are never used as filenames.
- Internal flash (FFat) is primary. `/Vault/index0.tenc`, `/Vault/index1.tenc`: alternating manifest slots.
  Each commit writes and authenticates a new index then publishes its random
  commit token and slot in NVS. Loading rejects an index whose token differs
  from internal NVS. Record updates write a new random blob, so the previous
  index remains valid until the new commit is published. Interrupted writes
  may leave orphan ciphertext; never automatically fall back to old ACLs.
- Internal FFat `/Vault/<random-blob-id>.tenc`: encrypted record payload or file data.
  All metadata and content, including titles, are encrypted independently.
- Ordinary Vault access takes the internal-flash gate, not an SD lease. The
  SD `/Vault/` directory is an automatically verified, device-owned mirror;
  it is not the live database or a portable backup. No SD card is needed to
  create, read, edit, delete or provision a record. Imports, exports, mirror
  sync and portable backups need SD StorageAccess. Long operations run on an
  on-demand background task, not the LVGL owner. Key copies and manager
  scratch buffers are wiped when released. UI text storage and caller-owned
  results are not secure-memory enclaves.

The initial device key backend uses ordinary internal NVS. This provides
protection against removing the SD card, **not** a guarantee against physical
flash extraction, malicious firmware, RAM inspection, or arbitrary trusted
native code. No eFuse, secure-boot, flash-encryption or partition settings
are changed. A hardware-backed key provider is future work. NVS loss makes
the live Vault inaccessible; preserve a portable encrypted backup.

The index format is v2 (previous v1 indexes and backups remain readable).
The record payload format is unchanged and bounded to 24 records, 4 allowed tools per record,
a 64-byte title/username, 512-byte secret, 128-byte detail, and three
32-byte-name/128-byte-value custom fields. WiFi SSID/password use existing
32/63-byte limits. File contents use chunked TENC independently of record
size. Grant revocation stops future access; it cannot recall values an
authorized consumer has already received.

## Use the Vault

Tools > Vault > Create Vault. Confirm the master passphrase. Select
New record and a category: Secure Note, Credential, WiFi Network, API Secret,
Access Code, Custom Record, Encryption Key. An Encryption Key uses its random
record key directly in the Vault-managed TENC v2 format; raw bytes are never
returned to tools. Grant the actual consumer through Permitted tools.
Vault > Data Protection Manager has separate Credential Requirements and
Dataset Encryption pages. Credential Requirements lists exact configured
references and known consumer constraints without displaying secret values.
Built-in provisioning requires an unlocked administrative session and grants
only the requesting tool; duplicates never overwrite existing records.
SDK and add-on bindings remain request-specific and use their special grants.
Dataset Encryption assigns an existing key or creates a named random key with
the dataset's grant; creating a key alone does not enable encryption. The
new-write policy, key availability and observed data format are separate.
The GPS backup format inspection is bounded to three slots; it does not
authenticate their contents. Other multi-file stores are explicitly unverified
in the overview. Existing sealed policies retain their anti-downgrade safeguards.
A key title is not a required identifier; a key can be reused
within its permitted-tool limit. GPS backup enablement stays in GPS Details. See
[Encryption Manager](encryption-manager.md) for selective storage and recovery. Add secure files via Import secure file. Browse,
search, edit, reveal/mask values, delete or manage permitted tools for each
record. Editing and permission changes require Unlocked mode. A new WiFi
record defaults to the WiFi grant; it can be revoked. All other records
default to no grants. No plaintext backup is generated.

File import creates an encrypted copy and leaves the original in place.
Export requires an explicit new plaintext destination and authenticates the
entire ciphertext before output. Interrupted exports can leave a plaintext
.part file after power loss or card removal; inspect and remove it manually.
No secure erase is promised on FAT.

Encrypted backup creates `/VaultBackups/<name>/` with encrypted blobs,
passphrase-wrapped master and master-encrypted catalog. The catalog is
published last. Copy the entire directory to a PC or spare card. Restore
from that folder on a **new/unconfigured** Vault with the original
passphrase. Restore does not overwrite an existing Vault or live index;
it provisions a device key and clears old tool grants for reapproval.
An interrupted setup/restore may leave orphan encrypted files; if an index
exists without an internal anchor, do not overwrite it. Recover from a
verified portable backup on a separate clean SD/installation.

## Structured record references

Each record has an immutable, random 32-hex-character ID used internally
for encryption and storage. It can also have a unique named reference:
`tool-feature-item`, for example `wifi-ssid-HomeWiFi`,
`assist-api-OpenAI`, or `nfc-key-card1`. The tool/feature naming convention
does not grant permission; only the actual calling tool identity, its
enabled policy and the record ACL determine permitted-lock access.

WiFi references are generated automatically from the exact SSID, including
case. Special bytes use uppercase percent escapes: `Home WiFi` becomes
`wifi-ssid-Home%20WiFi`; a literal percent becomes `%25`. Non-WiFi records
can have an optional user-assigned reference (up to 128 bytes); the
`wifi-ssid-` namespace is reserved. Duplicate references are rejected.
An SSID rename updates its reference; changing a non-WiFi reference does
not change the underlying ID, encryption key, or permissions.

Existing WiFi records are resolved even before their first admin unlock.
On unlock the authenticated index is upgraded transactionally; legacy
duplicate SSIDs retain their original IDs, with the first record assigned
the named reference. Portable restore also derives missing WiFi references.
No record payload re-encryption or new password migration is required.
New backups preserve references, and the prior v1 backup format is accepted.
Older firmware does not understand the new index; keep a pre-upgrade backup
if rollback is needed.

WiFi, GPS, Maps, Panel, API Client and the scoped SDK/add-on credential
resolvers use references. A title is not a lookup identifier (WiFi derives
its reference from the SSID); username and detail are consumer-specific
validation fields.

## WiFi

Before Vault setup, existing legacy NVS credentials continue to work so the
firmware update alone does not break connectivity. Plaintext /wifi.txt is
no longer auto-imported or used to overwrite the stored network.
Once Vault is configured, legacy NVS reads/writes are blocked for normal
connection use, even if SD is missing. While Unlocked choose
**Migrate previous WiFi** to transfer the previous saved network. Legacy
keys are removed only after the new encrypted record/index is committed.
Verify connectivity and retry migration if interrupted. This logically
removes legacy NVS entries, not a forensic secure erase of flash.

Add multiple WiFi records in Vault, title = SSID, secret = password.
The WiFi grant allows use during Permitted Lock. Mark a preferred WiFi
network for automatic connection; the existing global Auto-connect switch
remains OFF by default. If several are preferred, the first authorized
preferred record in index order is selected. Otherwise use the first
authorized network. Scanning and entering a password manually still works
in every state; after Vault setup manually entered network passwords are
session-only. To remember a new network, save it explicitly in Vault.
Fully Locked disables new automatic credential retrieval and driver
auto-reconnect; an already connected network is not forcibly disconnected.
New driver credential persistence is disabled at startup. Existing
plaintext SD files and pre-existing driver NVS remnants must be handled
separately, not assumed securely erased.

Generic legacy credential retrieval by other tools is denied after Vault
setup. Connect via WiFi Manager first for network tools such as T-Dongle-C5
(no hardcoded fallback), weather or ADS-B; separate Assist/companion-specific
configuration is not migrated automatically by this release.

## Firmware API

`vault::get(ToolId, id_or_reference, Record&)`,
`vault::read_file(ToolId, id_or_reference, callback, context)` and
`vault::crypt_stream` (ID or reference) check the lock state,
allowlist, effective tool policy and file authenticity. These APIs do not
give untrusted add-ons access and must be called by trusted built-in code
with the actual registry identity. File callbacks run with the manager lock
held and must not re-enter Vault; callers must discard partial output on
failure. Callers own output buffers and should wipe secrets after use.
Use `vault::make_reference("wifi", "ssid", ssid, ref)` to construct a
reference and `vault::get_preferred` for preferred network selection.
Audit entries retain the immutable opaque ID, not the named reference.
Administrative APIs create, unlock, list, read, add, update, remove, set
grants, import/export, backup and restore. Use an appropriate background
worker for storage/KDF operations. The physical watch still needs latency,
heap, SD-removal, flash/reboot and radio integration testing.
