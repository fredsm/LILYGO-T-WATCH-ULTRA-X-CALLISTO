# Encryption Manager (opt-in)

Encryption is a shared, opt-in internal service. There is no standalone
Encryption tool; manual conversion lives under SD Manager. Vault owns key
records and enforces access. No unrelated tool or existing file is silently
migrated. Plain reads take the normal storage branch with a small header
check, not the Vault or cryptographic engine.

## Firmware consumers

Include `encryption_manager.h` for memory and generic streams, and
`encryption_sd.h` for SD access. A call takes an explicit `KeyView`:

- `Raw`: exactly 16 cryptographically random bytes; `generate_key()` can
  provide these after the firmware's early boot entropy initialization.
- `Passphrase`: 12–128 bytes, with UTF-8 used for watch/desktop text entry.
  Prefer a long, unique passphrase, not a PIN or a reused account password.
- `SessionKey`: caller-owned temporary copy, with explicit `reset()` and
  destructor wiping its internal buffer. Clear it at the end of the session;
  no persistent keys or recovery service exist. The caller is responsible
  for wiping any other copies of the secret.

Use `encrypt()` / `decrypt()` with distinct caller-owned input and output
buffers. `encrypted_size()` gives required ciphertext capacity. Successful
decrypt reports bytes written; failure clears previously produced plaintext
and sets written=0. `is_encrypted_header()` only identifies a candidate
container, not its authenticity.

`encrypt_stream()` and `decrypt_stream()` use exact-length read/write callbacks.
They take the known input size: unknown-length live streams are not supported
in v1. Data is processed in at most 4096-byte authenticated records; callers
must not commit a streaming read until whole-container success. A null output
on decrypt checks authentication without delivering plaintext. Stream
processing uses at most approximately 8 KiB in scratch buffers (large scratch
buffers in PSRAM on-device) plus backend overhead. Use only from an appropriate
worker for long data or passphrase operations.

`write_sd()` accepts a source callback and writes an encrypted container
directly; `read_sd()` authenticates the container before delivering records.
`encrypt_file()` / `decrypt_file()` convert existing files to a new path.
These synchronous functions take a storage lifecycle lease; consumers must
serialize access to source and destination paths, and not change the source
while converting. `start_sd_conversion()` / `poll_sd_conversion()` wrap the
exclusive SD worker for UI requests, with media-generation checks, key wiping
on success, failure, rejected request or cancellation, and no USB storage
takeover during conversion. The manual tool uses this path.

## Manual tool

Choose a file in SD Manager > **Encrypt / decrypt copy**. Encrypting creates
`original.ext.tenc`; decrypting creates `original.ext.tenc.decrypted`. Enter
a passphrase or a 32-hex-digit raw key; encryption requires confirmation.
The original is never overwritten or deleted. There is no automatic secure
erase on FAT/flash. Authentication is checked for the *entire* file before
starting decryption output. Temporary `.part` files are removed on detected
failures, but an interrupted SD write, removal, or power loss may leave an
incomplete file; a decrypted `.part` file contains plaintext. Remove such
files manually when appropriate. Do not mistake a plaintext original or
decrypted copy for protected content.

## SDK 1.3

The candidate C ABI appends `encrypt_payload(owner, key, input, output)` and
`decrypt_payload(owner, key, input, output)`. Check SDK minor and table extent
before calling. Distinct input/output, caller-owned 16-byte raw key, existing
private-storage grant, 968-byte maximum plaintext (1024-byte container).

Lua exposes `watch.encrypt_payload(rawKey, bytes)` and
`watch.decrypt_payload(rawKey, bytes)`, returning status and bytes on success.
An add-on can then use the existing private storage request API to save the
ciphertext. No direct SD permission or access is added. No auto-encryption is
applied to add-on data. No passphrase KDF on the bounded SDK callback thread;
the firmware worker API supports it. Lua strings and LVGL widget memory are
not secure-memory enclaves; avoid retaining secrets in scripts or UI state.
Native ABI remains experimental, not a new untrusted native loader.

## TENC v1 container specification

All integers big-endian. Header (40 bytes):

| Offset | Length | Value |
| --- | ---: | --- |
| 0 | 8 | ASCII TWENC, byte 1, two zero bytes |
| 8 | 1 | Key mode: 0 raw, 1 passphrase |
| 9 | 3 | Reserved, zero |
| 12 | 4 | PBKDF2 iteration count: 1 raw, 120000 passphrase |
| 16 | 16 | Random per-container salt |
| 32 | 8 | Exact plaintext length |

The file key is PBKDF2-HMAC-SHA256 with the supplied key bytes and salt,
output 16 bytes. The one-iteration raw mode is domain separation for a
high-entropy 128-bit raw key, **not** a password KDF. Passphrase mode uses
120,000 iterations as an embedded latency tradeoff; weak passphrases remain
vulnerable to offline guessing. Unsupported parameters are rejected rather
than permitting unbounded KDF work.

Each record consists of AES-128-GCM ciphertext followed by a 16-byte tag.
The nonce is the first eight salt bytes plus a 32-bit record index, starting
at zero. AAD is the complete 40-byte header plus the same index. The record
size is min(4096, remaining plaintext bytes); even an empty file has one
zero-length authenticated record. The container size must be exactly
40 + plaintext length + 16 * max(1, ceil(length/4096)). Limit records to
2^32-1; the SD writer further caps encoded size to FAT's 32-bit file limit.
Reordering, truncation, tampering and appending are rejected. The per-file
random salt separates keys and nonces even when a caller reuses a raw key.

Firmware uses ESP-IDF mbedTLS and a CTR-DRBG seeded from the hardware entropy
source at startup before radio/ADC initialization; entropy is disabled again
before normal hardware use. No radio activation, persistent key, recurring
crypto job or dedicated worker is required. The DRBG fails closed if its
initialization fails. Host builds use OpenSSL CSPRNG and AES-GCM.

## Vault-managed TENC v2

The version byte at offset 5 is 2. Raw-key mode only. The first 40 bytes
retain the v1 layout and a 16-byte opaque Vault record ID follows at offset
40. Each GCM record authenticates the entire 56-byte header plus record
index. The size formula uses 56 instead of 40 bytes. No raw key is stored
in a file. The key ID is a lookup hint until authentication succeeds.
V1 APIs and the desktop utility remain unchanged; they cannot decrypt v2.
The SD Manager **Decrypt Vault copy** action is an explicit plaintext export
requiring a grant to SD Manager and confirmation. It verifies the entire
file before writing any plaintext; original ciphertext remains.

## Selective storage integration

`secure_storage.h` provides bounded read/write operations with independent
dataset policies. To integrate another bounded SD dataset, register its
stable tool ID, file path, policy ID and size limit. Native tools that need
custom streams can use `vault::crypt_stream` without receiving raw keys.
Plain files are read directly (only a header probe and local NVS policy
check). Encrypted files request Vault access for the actual calling tool.
Malformed TENC, missing keys, denial, authentication failures and truncated
files are errors, never fallback plaintext. Buffered output is discarded on
any failure.

1. In Vault, create an **Encryption Key** record (automatically generated).
2. Grant its key to the desired tool(s) in **Permitted tools**.
3. Open Vault > Data Protection Manager > Dataset Encryption, select the
   desired dataset, select the key and enable encryption. GPS
   waypoints, NFC before/after captures and NFC saved NDEF profiles can be selected independently. NFC profiles remain in NVS; grant Saved Cards for writes, and Emulator if it should read them.
4. Existing plaintext stays readable until the next successful save. A new
   save is encrypted directly, with no plaintext staging. Cancelling an
   unused policy is possible under Data protection settings.
5. After the first protected save, internal NVS remembers the required key
   and refuses missing/plaintext/wrong-key replacements. Disabling or
   reassigning a sealed policy is rejected rather than silently converting
   existing data. Configured keys cannot be deleted.

GPS receiver backup is a separate bounded two-slot policy. Changing its
write policy retains former key IDs in a fixed-size internal NVS set;
deletion remains blocked even if the currently mounted card lacks those
older snapshots. The receiver may regenerate a backup in its new policy,
but never reinterprets a snapshot encrypted under another key as plaintext.
The general multi-file sealed policy is intentionally not relaxed by a
header-only mixed-storage check, which would permit plaintext substitution.

Replacement uses temporary and old recovery filenames. A power failure can
leave `.secure-part` or `.secure-old` files; the original may still be
plaintext following an interrupted first protected save. Inspect and recover
manually; FAT does not guarantee secure erase. A separate Vault backup and
copy of external encrypted files and protected internal FFat profiles are required for recovery; Vault's backup
does not include tool-owned files or their device-local policies. On a new
watch reapprove grants and reassign the policy to the existing v2 file.
The header and policy are not an anti-rollback database.

This integration is deliberately bounded; live append-only logs, audio,
maps and SDK add-on storage do not automatically encrypt.
Those need separate integration and, for live streams, a record/session
format with power-loss recovery rather than staging a plaintext recording.

## Desktop interoperability

Install on Windows/Linux/macOS with Python:

```sh
python -m pip install cryptography
python tools/tenc.py encrypt input.txt input.txt.tenc
python tools/tenc.py decrypt input.txt.tenc restored.txt
# For raw keys, supply --raw-key (prompted, never passed in command line):
python tools/tenc.py decrypt input.txt.tenc restored.txt --raw-key
```

Both directions use the same TENC v1 format. The utility never overwrites
existing paths and verifies every record before creating a decrypted file.
It does not make encrypted backups of old plaintext originals.

## Phase tracking

1. AES-GCM manager: implemented.
2. Raw key, salted passphrase KDF, session key: implemented.
3. Versioned container, memory and streaming SD interfaces: implemented.
4. SDK raw-key payload APIs: implemented; larger files use firmware stream APIs.
5. SD Manager contextual file action: implemented; standalone tile retired.
6. Selective automatic integration: bounded GPS waypoints, separate NFC before/after captures and saved profiles implemented; other data stores opt in separately.
7. Offline cross-platform utility: implemented.

Hardware validation still required: boot entropy initialization, firmware
footprint, PBKDF2 latency, low-heap behavior, large-file SD processing, and
operation with radios disabled.
