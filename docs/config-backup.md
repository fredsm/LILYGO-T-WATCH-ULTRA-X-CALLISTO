# Firmware versioning and configuration backups

Firmware release version is defined in src/firmware_version.h (initial versioned
release: 1.1.0). The build includes a SHA-256 source fingerprint computed from
the firmware sources, SDK, build configuration, pinned vendor sources and build
scripts. The standard and SDK editions are distinguished independently.
Build artifacts contain firmware-version.txt; the watch Settings screen, boot
serial banner and Panel dashboard expose the identity. Bump the semantic version
for new release cuts. The fingerprint also changes between development builds
even when the semantic version has not changed.

## Backup & Restore
- Watch: Settings > Backup & Restore. Create an SD backup, choose a file to
  inspect, then restore it with the configured watch PIN.
- Panel: Configure > Backup & Restore in management mode. Create on the watch,
  download to the browser, upload .twb files, inspect or request restore.
  It works over Direct AP or LAN. Restore is approved on the physical watch:
  Panel intentionally disconnects before applying, so radio/network settings
  cannot tear down a live HTTP request. Return to Panel and start a new session
  after restore.
- Both use the same bounded 12 KiB file format, /Backups/*.twb, with an explicit
  schema, firmware version, edition, exact source fingerprint, payload size and
  CRC32. The CRC detects accidental damage; it is not an authenticity signature.
  Only import files you trust. No password or encryption key is stored.
- New files are published after writing and read-back verification. Existing
  backups are never silently overwritten. All known fields and layout are
  parsed before mutation. Version, edition, build or schema mismatch and
  malformed or corrupted contents are refused; there is no forced restore.
  Keep the matching binary with each backup if you may need it later.
- Before restoring, the current configuration is written to a separate
  recovery-*.twb backup. On a reported persistence failure, the previous
  configuration is reapplied and the watch reports whether rollback succeeded.
  Restore spans independent NVS, internal flash and SD managers: it is not a
  single power-fail-atomic flash transaction. If power is interrupted or
  rollback fails, use the recovery backup with the matching firmware.
  An interrupted SD settings-file rename is recovered on load.
- Backup creates transient buffers only; low memory, missing SD or busy SD
  prevents the operation. Both interfaces page the backup list. Normal
  storage permissions and a configured watch PIN remain required.

## Scope
Included: watch preferences (display/brightness, timers, CPU, screenshot and
motion), active layout (order, visibility, shortcuts and gestures), built-in
tool policy, radio modes, Internet Access, WiFi auto-connect preference, time
source/timezone/NTP configuration.

Excluded: firmware image/rollback, raw NVS, PIN, Vault secrets and encryption
keys, WiFi credentials, API profiles and automation payloads, mesh identity,
keys and sharing consent, add-on packages and private data, IDWallet cards,
NFC dumps, logs, recordings and other user SD content. These are separate data
and security boundaries, not restored by a portable configuration backup.
