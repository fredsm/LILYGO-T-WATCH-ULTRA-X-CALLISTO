# Internal Vault and IDWallet storage

The existing 9.375 MiB FFat partition is shared with settings and API profiles.
Firmware does not repartition or automatically format internal flash.

## Authoritative local storage
The one-time legacy SD-primary upgrade has been retired. This firmware assumes
existing records have already been transferred by the previous firmware.
Fresh setups create their records directly in FFat without an SD card.
Existing initialization markers and mirror ownership IDs remain intact.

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
There is no automatic SD-to-flash fallback to prevent stale
records or permissions from being restored inadvertently. For Wallet retain
the SD mirror and original Catima export for disaster recovery.

If internal flash cannot mount with initialized records, Layout Manager will refuse to
format it. A full firmware erase may destroy both internal records and NVS;
use a non-erasing firmware update and export portable backups first.
