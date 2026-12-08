# Internal Vault and IDWallet storage

The existing 9.375 MiB FFat partition is shared with settings and API profiles.
Firmware does not repartition or automatically format internal flash.

## Migration
On the first boot with a usable SD card, the existing storage worker migrates
Vault and IDWallet separately. The Vault manifest is the authenticated
NVS-anchored index plus its referenced encrypted records/attachments. Wallet
copies its validated index, card details and supported photos. Import source
files and historical portable Vault backups remain on SD. Each file is copied
and verified before the NVS primary marker is published. Failed migration leaves
the legacy SD store authoritative; the worker retries when the card is available.
Do not remove SD until both tools report internal flash.

## After migration
Internal flash is authoritative. Normal Vault access (including permitted
credentials) and Wallet record CRUD do not need the SD. Secure file imports,
explicit exports, Catima imports and portable backups still need their source
or destination SD. The same Vault encryption and passphrase/key wrappers are
used; IDWallet retains its existing PIN-gated UI and unencrypted card format.

The SD worker reconciles the authoritative manifest after changes, boot and SD
remount, or when Sync to SD is requested. Copies are staged and read back before
publication; index files are copied last, then obsolete managed records removed.
No plaintext Vault records are copied. A per-store owner identifier protects
unrelated existing SD data; a blank replacement card is automatically populated.
Do not delete the mirror-owner file. An interrupted or failed sync is retried.
Sync is eventually consistent, not an atomic cross-device transaction. While
a large file is being copied, another flash operation may return busy and can
be retried. USB ownership pauses synchronization, not primary storage access.

The SD mirror uses the current device-bound encrypted Vault index. Keep using
Vault's existing portable encrypted backup operation for recovery following NVS
loss or on another watch. The NVS anchor and device key are never exported.
There is no automatic SD-to-flash fallback after migration, to prevent stale
records or permissions from being restored inadvertently. For Wallet retain
the SD mirror and original Catima export for disaster recovery.

If internal flash cannot mount after migration, Layout Manager will refuse to
format it. A full firmware erase may destroy both internal records and NVS;
use a non-erasing firmware update and export portable backups first.
