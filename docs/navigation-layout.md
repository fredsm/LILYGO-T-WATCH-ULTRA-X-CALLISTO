# Configurable navigation layout

This is a presentation layer for **already compiled, built-in screens**, not an
add-on loader or user-defined tool engine. It does not install or execute code,
start services at boot, or change the existing behavior of any tool.

## Configuration storage

There are two active layout sources:

| Location | File | Role |
|---|---|---|
| Firmware application flash | embedded `layout_default.txt` | Factory default |
| Internal FFat | `/Settings/layout.txt` | Customized layout |

[config/layout_default.txt](../config/layout_default.txt) is the single
canonical default; PlatformIO and CMake embed it at build time. On boot the
watch reads the internal layout, falls back to the last valid internal backup
if the primary is missing/corrupted, and otherwise uses the embedded default.
Missing keys in a custom layout inherit from the embedded default. SD files
are **never** consulted on boot; external SD is only a transfer workspace.

### Tools > Layout Manager

Layout Manager is a built-in tool in both standard and SDK-enabled firmware.
Layout Manager follows Tools Manager in the default Tools grid. SDK builds also include Add-on Manager.
The whole page scrolls vertically; physical Back returns to the screen that opened it.

- **Export current layout to SD** writes the active internal layout (or the
  embedded default if no custom layout is active) to SD `/Layouts/layout.txt`.
- **Export default layout to SD** writes the canonical firmware default to SD
  `/Layouts/layout_default.txt`.
- **Import layout from SD** lists TXT files directly inside `/Layouts`.
  Tap any filename (for example, `layout-power.txt`, `layout-travel.txt` or
  `layout_default.txt`) to validate, save a verified internal snapshot and apply
  it. The selected SD file is not modified. Back cancels without applying.
  The new layout persists across reboots and deep sleep even without SD.
  Older cards with `/Settings/layout.txt` show a separately labeled legacy
  entry; no automatic import or migration is performed. The list is bounded
  to 64 profiles, filenames up to 128 bytes, and 512 directory entries; nested
  directories and non-TXT files are ignored.
- **Restore default layout** requires two taps and removes only the layout
  manager's internal primary/backup/temp files. It immediately applies the
  embedded default. It does not erase SD or other internal files.

Export stages and verifies the new file before publication; an existing SD
editing copy is preserved under `/Layouts` as `layout_export.bak` (or `layout_default.bak`).
Rename/copy an exported file on your PC to keep multiple named profiles.
Keep your own backups before overwriting these paths. Eject the USB SD drive
before importing or exporting; the normal SD ownership guard refuses transfers
when USB owns the card.

FFat mounts without automatic formatting. If unformatted/unmountable, the
watch remains usable with the embedded default. Layout Manager shows **Initialize
internal storage** only when FFat is unavailable. This retries the mount;
after explicit two-tap confirmation it may format the internal FAT partition.
**Formatting can erase all internal FAT files**, so only confirm after backup
or on a new/unformatted device. The application, NVS, SD and voice-model
partitions are not formatted by this action. The legacy vendor MSC startup is
disabled because it can auto-format and expose FFat; the firmware's existing
SD-only USB reader remains enabled.

Manual import/export/initialization are explicit synchronous UI actions rather
than background polling. Native storage latency (especially formatting) is not
bounded by the byte limit. Remote downloads and their SD/FFat transactions run
in a background worker; only the UI owner applies the resulting layout.

## SD card directory structure

On initial mount, insertion and post-USB remount, the storage manager creates
any missing standard directories without overwriting files or formatting the
card. A card must already use a supported, mountable filesystem.

```text
/
├── Layouts/          # named layout profiles
├── Settings/         # existing settings and publisher public key
├── Addons/           # signed .twp packages
├── AddonData/        # SDK add-on data
├── Screenshots/
├── Recordings/
├── Meshtastic/
│   ├── Messages/
│   └── Nodes/
├── Wardrive/
├── APRS/
├── Pager/
├── PingSweeps/
├── AirTag/
├── Skimmers/
├── EvilTwin/
├── Flock/
├── Flipper/
├── meta/
├── frantic/
└── pwn/
```

Optional `/map` is not automatically created: it should only be present when
map tiles are installed, because existing navigation uses its presence to
identify map availability. All existing paths and user files are preserved.

### Remote configuration

1. Host a plain-text layout file at a direct URL (for GitHub, use the **Raw**
   file URL, not the HTML repository view).
2. Connect the watch to Wi-Fi, insert the SD card, and eject/stop USB SD mode.
3. Open Tools > Layout Manager > **Layout Source URL**, enter the URL
   (up to 512 characters), and tap Save URL. It is stored in internal NVS,
   independent of the SD card or the FFat partition. Save an empty field to
   clear the URL. Avoid putting credentials or access tokens in URLs.
4. **Download layout to SD** validates and replaces SD `/Layouts/layout.txt`
   without touching the active layout. Use Import layout from SD and select `layout.txt` when ready.
5. **Download & Apply Layout** performs the same verified SD transfer, then
   saves the validated bytes to internal FFat and applies the layout immediately.
   If the internal write fails, the downloaded SD copy remains available for
   retry with Import layout from SD; the previous active layout is retained.

HTTPS verifies the server certificate and hostname with the SDK's trusted CA
bundle (requires an accurate clock); HTTP is supported for trusted local
servers but is unencrypted. Redirects are rejected: use the final direct URL.
Only HTTP 200 and complete, nonempty bodies up to 8192 bytes are accepted
(content length or chunked framing required). The worker uses a five-second
socket timeout and checks a 20-second deadline between network operations.
No network request occurs on boot, and there are no scheduled downloads.
Other layout actions are disabled during a transfer. The existing radio
manager serializes downloads with other managed network services; a busy
radio or unavailable SD results in a visible retry message.

The desktop simulator exercises the same URL storage, validation, transfer and
application code with a synthetic HTTP response (`home.power=timer` by default).
It does not make real web requests. Regression tests inject invalid, oversized,
incomplete and failed responses.

```ini
home.swipe_left = time
home.swipe_right = meshtastic
home.swipe_up = tools
home.swipe_down = quick_controls
home.back = recent_apps
home.power = wifi_radio
tools.order = Time, Wardriver, Scanner
tools.hide =
quick.controls = wifi, bluetooth, gps, lora, nfc, brightness
quick.actions = settings, lock
```

The shorter example above reproduces the current default layout; the canonical
file lists the full Tools order. Direction names describe
the movement of the finger, not the side from which the swipe starts.

## Screen inventory

The canonical file includes two informational, comma-separated fields:
`available-screens` lists all built-in dedicated screens, including internal
screens, Home, onboarding and the PIN lock. `available-home-targets` lists
the supported direct Home mappings, including `none`. Changing these
reference lists does not register, unlock, hide or remap screens. Use
`tools.order` to arrange existing tool tiles and the Home keys to select
supported shortcuts. The inventory is checked by a regression test.

## Home destinations

Each of the six Home inputs accepts one value:

| ID | Opens |
|---|---|
| `none` | Nothing |
| `recent_apps` | Recent Tools grid (Home Back only) |
| `time` | Time menu |
| `meshtastic` | Meshtastic screen |
| `tools` | Built-in Tools menu |
| `quick_controls` | Quick Controls |
| `settings` | Settings |
| `gps` | GPS status |
| `lora` | LoRa status |
| `wifi_radio` | Wi-Fi radio status |
| `bluetooth` | Bluetooth status |
| `nfc` | NFC status |
| `calendar` | Calendar |
| `stopwatch` | Stopwatch |
| `timer` | Timer |
| `alarm` | Alarm |
| `diagnostics` | System Diagnostics |
| `task_manager` | Task Manager |

For example, swap the Time and Tools shortcuts, put diagnostics on Back, and
Settings on Power:

```ini
home.swipe_left = tools
home.swipe_up = time
home.back = diagnostics
home.power = settings
```

Home mappings remain configurable. The default Power chain is Home → Wi-Fi →
GPS → LoRa → Bluetooth → NFC → Home, with Back and left swipes stepping in reverse.
The previously installed GPS start is migrated once; subsequent explicit Home
mappings remain configurable. The radio and Meshtastic chains wrap at
their forward endpoints; reverse navigation, tool exits, editing, and cleanup
callbacks retain their existing behavior.
The default physical Back from Home opens the last-used available tools one
at a time (up to six), then returns Home. Back within a tool retains its
normal behavior until the tool exits; cycling does not change usage counts or
reorder the snapshot. If history is empty, Home stays visible. Settings remains
in Quick Controls and can participate in the history like any other application.
Legacy `home.back = settings` profiles use the new cycle when another Settings
path exists. Explicit alternative Back mappings (and recovery profiles with
Settings only on Back) are preserved. `recent_apps` is reserved for `home.back`.

Wake presses, PIN unlock, three-second shutdown/wake, and boot onboarding are
not configurable.

## Home tool shortcut pages

With the factory swipe-left mapping to Time, horizontal navigation from the
watch face now opens favorite tools first, then Time, then returns to the watch
face on the next forward swipe. The opposite direction steps back through the
same pages. Title-free pages use the configured grid: 2x2, 3x2, 3x3, 4x3,
or 4x4 (rows x columns). The default is 4x4; older profiles without a grid
key retain that default. Artwork is sized from the tile dimensions, with
larger native artwork on the lower-density pages.
Additional pages are generated automatically; empty lists skip the favorites
pages. The Power radio chain and Meshtastic gesture chain also wrap to the
watch face at their forward endpoints. Hold physical Back for 0.8 seconds to
return home via normal exit handlers, without bypassing the PIN lock. An
unlocked blank display consumes a short wake press as before; continuing to
hold Back returns Home. The three-second deep-sleep wake remains unchanged.

**Tools > Layout Manager > Configure home shortcuts** offers a grid selector
and checkbox list. Panel Layout Manager offers the same grid selector alongside
the ordered favorites list. Save shortcuts persists both preferences in internal
flash; physical Back cancels.
Existing selections keep their order, and new selections append in displayed
order. The same preference can be imported or exported as:

```ini
shortcuts.grid = 3x2
shortcuts.tools = Layout Manager, Time Tools, Wardriver, WiFi, Task Manager, Scanner, SD Manager, Pager
```

Use exact built-in tile labels, stable child tool references, or an enabled SDK add-on's
`addon:package.id/tool-id` reference (SDK builds also accept `Add-on Manager`).
Hidden or unavailable tools are skipped, and dormant references remain saved.
Use an empty list to disable pages. Changing `home.swipe_left` away from Time
retains the explicitly configured destination. Tapping a favorite dispatches
the original Tools action or registered tool action; normal tool exit
behavior remains unchanged (Back returns to the existing parent menu).

### Shared tool catalog and folders

The shortcut editor lists root tools and folders, and independently usable
child tools under their folder, for example **API Tools / ADS-B Radar**.
Choose a folder, a child tool, or both. Folders organize tools; features such
as Wardriver history, NFC write/compare, LoRa RX/TX/settings, BLE signatures,
WiFi Audit filters and SD Manager USB access remain internal to their tool.

```ini
shortcuts.tools = API Tools, tool:api/adsb, tool:gps/map, tool:ble-audit/gatt
```

The registry in `src/shortcut_registry_entries.inc` is the single source of
root tool/folder identities, child `tool:group/name` IDs, parent folders,
shortcut titles and existing entry actions. Root layout IDs and default order
are unchanged. The seven folders are Time, API Tools, GPS, NFC, BLE Audit,
BLE Spoof and WiFi. Existing Time/API/WiFi menus retain their presentation;
the GPS/NFC/BLE folders use a shared folder screen. Child tools are not
root Tools tiles or independent Tool Manager switches. Hiding/disabling the
parent suppresses child shortcuts without removing their selections.
GPS uses a distinct compass icon for the root and individual glyphs for all
six child tools, shared by folder rows, Favorites and Recent Tools. The
64px and 36px antialiased alpha masks are generated by
`tools/gen_gps_tool_icons.py`; they live in flash and need no runtime raster
cache. The GPS radio indicator remains unchanged.

Former `feature:group/name` references are migrated only for surviving child
tools. Removed internal feature references are ignored; saving the editor
writes canonical `tool:` references. Child IDs are valid only in
`shortcuts.tools`, never in `tools.order`, `tools.hide` or fixed home stacks.
SDK add-on tool references remain supported; nested add-on tool registration
requires a future manifest extension.

Both the root Tools grid and home favorites dispatch through the catalog.
Direct entry preserves existing ownership and confirmation requirements;
screens that start passive discovery on entry retain that behavior.

## Menus

- `tools.order`: exact, case-sensitive existing tile labels, comma separated.
  Listed items move to the front of the compact two-column grid. All unlisted built-in
  tools are appended at the end in the embedded default’s relative order, even
  when new built-in tools are added to the firmware. Only tools explicitly
  hidden by `tools.hide` are not shown. This lets a short list act as favorites.
- `tools.hide`: exact existing tile labels to hide from this grid. Does not
  disable a service or remove its implementation. An empty value hides none.
  Unknown or unavailable built-in tool names in order, hide and shortcut lists
  are skipped automatically. Update the layout file to use a renamed tool
  explicitly; there are no legacy name aliases. Well-formed add-on references
  remain dormant until installed. Firmware download mode is available only
  from Settings > USB Bootloader.
- `quick.controls`: exact order of visible large tiles. Available IDs:
  `wifi, bluetooth, gps, lora, nfc, brightness`. Unlisted tiles are hidden.
- `quick.actions`: exact order of visible bottom buttons: `settings, lock`.
  Unlisted buttons are hidden. The Settings and Lock behaviors are unchanged.

At least one Home mapping must open Settings directly, or open Quick Controls
with its Settings button visible. This avoids making the settings inaccessible.
If you hide an existing tool, its existing internal navigation remains intact;
this is not an access-control mechanism.

## Validation and recovery

The file is limited to 8192 bytes and accepts blank lines, spaces, comments
starting with `#`, CRLF/LF and a UTF-8 BOM. Missing keys inherit from the
embedded default. Invalid keys, destinations, duplicate keys or recognized list
entries, malformed syntax, read failures and unsafe Settings
reachability reject the entire candidate. Import never publishes an invalid
file. Internal saves use a verified temporary file plus a previous-good
backup; boot ignores an unfinished temporary file. If both internal files are
missing/invalid, embedded defaults remain usable.

Diagnostics reports effective source (Internal flash, Internal backup or
Embedded defaults), mount availability and invalid internal file recovery.
No layout is reloaded on SD insertion/removal or USB eject. Use explicit
import after editing, or Restore default layout to clear the internal override.

## Desktop simulator

The same parser, Layout Manager and persistence logic run against separate
virtual SD and internal FAT filesystems. Launch with an explicitly supplied
desktop fixture for testing:

```
twatch_desktop.exe --layout layout.txt
```

This validates and saves the file into virtual internal flash, not virtual SD.
Internal state survives simulated deep reboot and is session-only; the simulator
does not write to host files. The catalog remains a developer/testing
interface independent of the configured watch layout.

## Hardware acceptance

On the actual watch, check mounting FFat without auto-format; only initialize if
appropriate. Export the current or default layout, edit the SD copy on a PC,
eject USB SD, import and verify the layout changes immediately. Remove SD and
reboot/deep sleep; the custom layout should remain. Verify invalid import and
interrupted-write recovery, restore defaults, and confirm USB storage exposes
only SD, not internal flash. Real FFat/USB timing and failure behavior remain
physical-watch validation items.


### Tools Manager — execution policy

The Tools grid pins Tools Manager, Layout Manager, Add-on Manager (when the
SDK is enabled), Task Manager, Diagnostics, Memory Details and SD Manager, in that order.
The remaining tiles follow the active layout. Previous factory orders are
upgraded automatically, while custom non-management orders are preserved.
Old Time and Task Mgr references remain valid aliases for Time Tools and Task Manager.
Imported profiles retain their order for the remaining tiles and the normal
visibility policy still applies. Check a tool to enable it; uncheck it to stop its active work and
prevent new launches. Disabled tools are omitted from the Tools grid and Home
shortcuts, but their saved layout positions and shortcut selections are retained.
Changing profiles does not change the execution policy.

The policy is saved in device NVS, independently of SD-card layout files, and is
restored at boot. Add-on policy uses stable package/tool references and also blocks
background starts and auto-start. Re-enabling an add-on does not grant permissions,
approve a disabled package, or immediately restart a stopped task. Those operations
remain separate in Add-on Manager. Native ELF availability remains subject to the
existing experimental runtime restriction.

Time Tools, Task Manager, Diagnostics, Layout Manager, Tools Manager and Add-on Manager are always
enabled as recovery/control surfaces. Shared drivers and essential OS services
remain available; disabling a tool is not a firmware uninstall or radio kill
switch. Stopping a worker uses its existing cooperative cleanup mechanism.
The simulator uses session-local mock NVS, including during simulated reboots.

### Watch PIN

Open **Settings > Watch PIN**. On first setup, enter a four-digit PIN twice.
Until setup succeeds, the default PIN (5566) remains in effect.
For later changes, verify the current PIN and enter the new PIN twice. Wrong
current PINs, mismatched confirmation, or backing out do not modify the saved
PIN. Screen-off cancels in-progress setup and clears entered digits.

The keypad is masked; the physical Back button returns to Settings. Firmware
stores a salted PBKDF2-HMAC-SHA256 verifier in the internal watchlock NVS
namespace, not in SD settings or layout files. A successful change is used for
the next unlock and restored at boot. A four-digit PIN is intended for local
casual-access protection, not protection against an attacker with flash access.
The simulator uses its session-only Preferences mock and a mock verifier.

While locked, the unlock keypad displays the current local time. Back toggles
between the keypad and the protected watch face. Touch on the protected watch
face returns to the keypad. A short Power press on the keypad blanks the panel;
touch, Back or Power wakes directly to the keypad without entering a digit.
Leaving the keypad clears partial PIN entry. Explicit three-second power-off
and wake holds are unchanged, as are button navigation and wake policy when
unlocked.

### SD Manager

**Tools > SD Manager** is a built-in tool with a USB SD computer-access
subscreen. Select a directory, tap **Open folder**, and use **Create empty file**
or **Create folder** in that directory. Browse directories in pages of 40 entries, rename
files/folders, and delete files or empty folders after confirmation. Names
are bounded to 96 bytes and full paths to 255 bytes. Existing files are
never overwritten by Create or Rename.

Initialize T-Watch folders uses the same directory inventory as boot.
It does not delete existing files. Storage health reports capacity,
usage, driver/worker status and queue statistics, and offers a temporary
512-byte read/write verification (not a physical wear/SMART test).

Formatting requires a separate red **ERASE SD CARD** confirmation. It
formats the currently mounted microSD as FAT32, then creates the standard
folders. It never targets internal FFat. Back up the card first: all SD
data is lost. Stop tools that use the SD card and unmount USB SD.
An unreadable or unmounted card must first be formatted on a computer;
the watch intentionally does not guess a raw drive number. Format
failures are reported instead of silently erasing other storage.

Folder listing and non-overwriting creation run in the normal SD worker FIFO
alongside unrelated local handles and pending writes. Rename, delete,
initialize, health checks and format still require exclusive card ownership:
local handles and pending writes must finish before the operation is admitted.
The browser scrolls through each bounded 40-entry listing. Page navigation
appears at the bottom of the scrolling list only when another page exists.
USB takeover remains blocked while any local operation is active. Open
**USB SD (computer access)** to mount or unmount the card to a computer;
physical Back returns to SD Manager without automatically ejecting the drive.
The separate USB SD Tools entry is retired; old layout files still load
and skip obsolete USB SD tile references.
A media generation check invalidates stale selections after removal.
A started operation completes safely even if the UI is closed or the tool
is disabled. Simulator formatting affects only the virtual card.

## System edge gestures

Outside the watch face and Quick Controls, ordinary vertical content swipes
belong to the current tool, including when a list reaches its end. The global
Home swipe begins within the last 26 logical pixels (y=476-501 on the Ultra),
inside the middle three quarters of the display (x=51-358). It captures at
24 px and completes on release only after at least 75 px upward travel with
vertical displacement at least twice horizontal displacement. A short,
reversed or diagonal gesture does not leave the tool. The top-edge Quick
Controls gesture and its swipe-up dismissal retain their own thresholds.
Movement from the bottom-edge band is held at the original touch position
while Home navigation is a candidate; ordinary taps remain usable. A rejected
candidate returns movement to the tool, while a captured contact is cancelled
in LVGL before it can scroll the tool. An unfinished reserved movement beyond
10 px is cancelled rather than mistaken for a tap. Swipe dismissal of Quick Controls
restores the existing screen immediately, without an animation or timer.
Physical Back returns to the parent/origin and long Back returns to Home.
Watch-face layout mappings and horizontal stack navigation are unchanged.

### Recent Tools usage

Recent and Most Opened track explicit tool launches from Tools, Shortcuts,
tool folders and Recent Tools, plus the Settings button in Quick Controls.
Navigating Home swipe or Power stacks (including a Settings destination or
custom direct Home mapping) does not record a launch or change usage counts.
Home Back opens the Recent Tools launcher without recording a visit. Its
Last Opened and Most Opened sections each hold up to six tools, with artwork
sized by the same caption-aware native scale as Shortcuts. Tapping a tile
opens that tool; Back returns to the launcher and then Home. Opening the
launcher from Tools or Shortcuts preserves that origin instead.
