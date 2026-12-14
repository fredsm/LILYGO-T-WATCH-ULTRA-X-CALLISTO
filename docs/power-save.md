# Watch Power Save experiment

Build with `pio run -e twatch_ultra_pm`. Upload with `pio run -e twatch_ultra_pm -t upload`.
The default `twatch_ultra` build retains its original SDK and standby behavior.

## First build

The stock Arduino 2.0.17 ESP32-S3 SDK has power management compiled out.
The PM environment uses Docker with Linux containers and BuildKit to build
the ESP-IDF 4.4.7 QIO/QSPI SDK. The first run needs internet access for
the base image, packages and source repositories. Subsequent builds reuse
a private Arduino core and SDK under `.pio/pm`. Changes to the SDK recipe
select a new directory. Keep the normal PlatformIO package installed.

To build the SDK on a different machine, run this from the repository root.

```sh
docker build --output type=local,dest=pm-s3 scripts/pm_sdk
```

Copy the exported directory to the build machine. Set `CALLISTO_PM_SDK`
to its absolute path, the directory containing `lib`, `ld`, `include` and
`qio_qspi`. Use only trusted output from the matching recipe. The pre-script
checks configuration and files but cannot verify arbitrary binaries.

## Behavior

Tap the underlined Power Saving Mode label in Settings to expand or collapse the explanation. Use the switch to turn it on. The default is Off. The selection
is stored in internal NVS independently of CPU frequency and screen timers.
With Power Saving Mode off, the watch stays awake even when the display is off.
The screen and PIN timers run independently in both modes. Setting Screen Off Idle Timer
to Never suppresses automatic sleep. For deep sleep, hold Power for three seconds and release. Active Wi-Fi and GPS
can be left on when requesting shutdown. The firmware stops them and waits
for pending work to finish. Hold Power or Back for three seconds to wake.

After 15 minutes since the last input with the display blank, the watch
releases its no-light-sleep lock when safe. FreeRTOS can then sleep between
scheduled tasks. The existing fixed or automatic CPU selection controls the
active clock. Idle Wi-Fi station mode with modem sleep is allowed. Panel,
other radio sessions, scans, active jobs, BLE, powered GPS/LoRa/NFC,
USB power or USB SD, pending deadlines, and busy peripherals can defer sleep.
The next eligible check after Panel ends uses the existing idle time.
Power, Back, PIN-locked touch and enabled motion use the running input loop.
The simulator exercises the policy and settings without emulating silicon.

## Device checks

1. Unplug USB. Test once with Wi-Fi off and once connected in station mode.
   Leave the watch idle for 16 minutes. Wake it and check Diagnostics to
   Power Lifecycle. Auto sleeps and elapsed milliseconds should increase.
   The elapsed time includes sleep entry and exit overhead. The last hardware
   wake source can be a timer even when a button woke the display.
2. Verify the same station connection survives. Check Power, Back, locked
   touch and motion separately. Confirm that waking never bypasses the PIN.
3. Keep Panel connected through the threshold in LAN and AP modes. Verify
   uploads complete and automatic sleep counters stay flat during the session.
   Stop Panel and verify sleep resumes when eligible.
4. Repeat with each CPU setting, USB attached, an active timer and a storage
   job. Verify deep shutdown and hold-to-wake. Compare battery drain on
   identical workloads with the normal build before adopting this environment.
