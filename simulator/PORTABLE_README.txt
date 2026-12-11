T-Watch Ultra desktop simulator (Windows x64)

Extract the entire ZIP, then double-click twatch_desktop.exe.
No compiler, SDL installation, watch or other hardware is required.

The original firmware screens, Layout Manager and task manager are available.
Startup shows the new circuit-security splash, then the watch face at 410 x 502 pixels.
Swipe left: favorite tool pages, then Time; right: Meshtastic; up: Tools; down: Quick Controls.
Forward navigation wraps to the clock at the end of each chain.
Layout Manager is first; Add-on Manager is next when SDK-enabled, followed by Time. Swipe down/Back from Time returns to Tools.
Use the touchscreen or hold the left mouse button and drag.
F1 opens the debug screen catalog; click a screen button to inspect it.
Mouse clicks act as touch. F4 returns directly to the watch face.
Power button: click below the watch, or F2 (P when not editing).
Back button: click below the watch, or F3 (B/Escape when not editing).
Hold Back for 1.5 seconds to return to the watch face.
Configure 4x4 favorite tool pages in Tools > Layout Manager > Configure home shortcuts.
F5 toggles the simulated display; F6 opens the hardware simulation panel.
Ctrl+Q or the window close button exits.

Tap a firmware text field or open its compose keyboard, then type normally.
UTF-8 input, Backspace, Delete, arrows, Home/End and Ctrl+V are supported.
Enter invokes the firmware keyboard confirmation; Escape cancels editing.
Letter shortcuts never run while a text field is active.
The 60-pixel button bar is outside the unchanged 410 x 502 watch display.

All data and hardware operations are simulated in memory. Virtual SD writes
are discarded when the program closes. Map tiles show a synthetic grid.
The separate hardware panel controls battery, charging, full-range brightness,
display power, GPS fix/satellites and virtual SD presence. Full brightness is the
default. Panel controls stay usable even when the watch is off. Close hides the
panel; F6 reopens it. Clock battery updates take about one second. GPS and SD
changes appear when the original screens refresh or reopen.

Double-click onboarding.cmd to include the original optional onboarding screen.
Acceptance is session-only; no email or install ID is collected or sent.
Run twatch_desktop.exe --skip-boot to skip the 1.5-second splash.

To automatically cycle all screen entries through the SDL renderer, double-click
smoke-test.cmd. It saves smoke-test.log and reports PASS or FAIL. The test uses
an invisible dummy video driver; run twatch_desktop.exe for interactive viewing.

CI also runs all desktop tests before publishing this package, including
screen reopening, navigation and sample NFC, BLE, portscan and voice workflows.

Double-click interaction-test.cmd for the SDL navigation, keyboard, touch-button
and hardware-panel regression checks. Results are saved in interaction-test.log.

Both simulator and physical firmware UI are English, including onboarding
and status messages. Auto is now Car; Credito is now consolidated into NFC.

Quick Controls toggles Wi-Fi, Bluetooth, GPS, LoRa and NFC. Brightness cycles
33%, 66%, 100% and saves through Settings. Swipe up, Back or Power closes it.
These navigation and control handlers are shared with the physical firmware.
Bluetooth/LoRa stay on while another tool owns them; the UI explains why.

System edge gestures: start in the middle half of the very top or bottom
26 pixels of the watch display, then swipe vertically at least 64 pixels.
Top-down opens Quick Controls; bottom-up returns directly to the watch face.
Ordinary swipes away from the edge still navigate/scroll as before (including
up from the clock to Tools). Edge navigation never bypasses the PIN lock,
onboarding or power-off. On the Power-button radio sequence, swipe right
to advance and left to go back; the physical buttons retain their behavior.

Quick Controls includes Settings and Lock shortcuts beneath the radio tiles.
Lock returns to the clock with a green padlock. Tap or press Power/Back to
open the numeric keypad; enter 5566 to unlock until you set your own PIN.
Settings > Watch PIN lets you set and confirm a 4-digit PIN. To change an
existing custom PIN, enter the current PIN first, then the new PIN twice.
The mock PIN is retained for simulated reboots during the same session.
The existing Back-from-home Settings shortcut remains available.

Wardriver follows Time, after the management tiles. Home swipe right-to-left opens
Time. Back or a rightward/downward swipe from Time returns to the screen that
opened it (home or Tools). Wardriver Back/right swipe returns to Tools.

Full power-off: hold Power (or F2) for five seconds until the watch blanks,
then release. Another five-second Power or Back hold wakes it, showing a simulated boot.
The hardware panel and F5 cannot wake a powered-off watch.
Screen Off Idle Timer defaults to 60 secs (60 / 300 / Never).
Auto Lock Idle Timer defaults to 300 secs (300 / 3600 / Never).
A short Power or Back press wakes normal screen-off without changing pages.

CPU Frequency: choose 80 / 160 / 240 MHz (default) or Auto in Settings. The simulated
hardware panel shows the current frequency; this does not change the host CPU
or emulate actual watch timing/current draw. Auto uses the Core 0/Core 1
demand sliders: >80% = 240 MHz, >50% = 160 MHz, otherwise 80 MHz.
Upward transitions are immediate; downward transitions wait five seconds.

System Diagnostics: open Tools > Diagnostics. F6 hardware panel
has "Simulate 30s SD stall" to test stall history without blocking the desktop.
CPU loads use the core demand sliders, and memory statistics are simulated.

Optional configurable layout: copy the included layout_default.txt to layout.txt,
edit layout.txt and launch
  twatch_desktop.exe --layout layout.txt
The simulator validates and saves this into its independent virtual internal
flash, retained across simulated deep reboot (session only).
On the real watch, Tools > Layout Manager (or Settings > Layout Manager > Open) can export the current or default
layout to SD, then use Import layout from SD to select any TXT file in /Layouts.
Exports and remote downloads use /Layouts/layout.txt (defaults: layout_default.txt).
SD is never used as an active layout source. The internal layout falls back to
its last valid backup, then to the embedded firmware default.

Layout Manager also supports a saved Layout Source URL and Download / Download
& Apply actions. Connect the simulated Wi-Fi first. Remote responses are
synthetic (default: home.power=timer), not real network requests.

The simulated display now masks rounded corners and rejects new taps there. All
text and numeric keyboards use the shared 350-pixel safe-width layout; the
physical corner radius is approximate and should be checked on the watch.


Add-on SDK: enabled by default in this portable build. Open Tools > Add-on Manager
(the second tile) or Settings > Add-on Manager > Open.
The F6 hardware simulation panel has an "Add-on SDK enabled" checkbox.
Unchecking it hides add-on tools and manager entry points, cancels pending
launches and stops active add-ons. Checking it restores access; stopped
services must be restarted. The switch is session-only and does not change
stored packages, permissions or auto-start preferences. JSON and Lua are
supported; native ELF execution remains experimental and unavailable here.

Physical firmware: use the optional PlatformIO twatch_ultra_addon_sdk target:
  pio run -e twatch_ultra_addon_sdk
  pio run -e twatch_ultra_addon_sdk -t upload
The Add-on contracts CI workflow publishes development-addon-sdk-firmware.
The standard twatch_ultra target remains SDK-free.

Maps testing (synthetic demo):
  twatch_desktop.exe --maps-demo
  twatch_desktop.exe --maps-demo --sd-root "%USERPROFILE%\CallistoSimSD"
Real map inputs:
  twatch_desktop.exe --maps --sd-root "D:\WatchSD" --gps 35 -80
  twatch_desktop.exe --maps --sd-root "D:\WatchSD" --gpx "D:\Trails\walk.gpx"
F6: hardware panel (scroll down for Maps GPS controls).
F7: toggle GPS fix. F8: play/pause. F9: rewind.
Ctrl+arrow: move 25 m, pausing playback. GPX playback uses fixed speed (slider 1-120 km/h), not recorded timestamps; first continuous track/route only.
Demo tiles and navigation are synthetic, not real geographic guidance. Use a dedicated empty SD folder for the demo. Generated map files persist under .sim-state only with --sd-root; original files are read-only. Non-map files and NVS remain volatile. See maps-simulator.md.
