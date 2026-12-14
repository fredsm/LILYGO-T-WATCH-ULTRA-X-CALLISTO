# Power Saving Mode

## Standard watch firmware and simulator

Build the watch as usual with `pio run -e twatch_ultra`. This path uses the
installed Arduino SDK. No Docker or custom SDK is required. The add-on build
inherits the same policy. The simulator models the standard policy.

Power Saving Mode in Settings defaults to Off. Tap its underlined name for
help. Its switch persists in internal NVS independently of the CPU setting.
Off keeps the CPU awake even after the display goes dark. On starts evaluating
power saving after 15 minutes without input, with the display off. Screen Off
Idle Timer set to Never disables automatic power saving. PIN timing is separate.

- Panel and USB SD take priority. Radio jobs and exclusive sessions also defer
  the policy. After they finish, existing idle time still counts.
- For an idle connected Wi-Fi station, preserve any existing modem sleep or
  request minimum modem sleep temporarily. The CPU stays awake. Quiet Wi-Fi,
  Bluetooth or motion polling can use a 20 ms UI loop delay instead of 5 ms.
  Driver traffic, storage operations and other blockers can defer this change.
- GPS and LoRa keep their existing radio leases. Track Logger continues through
  screen blanking and automatic PIN lock with Power Saving Mode on. Reopen
  Track Logger and tap STOP to end recording. Leaving the logger normally,
  turning GPS off, or shutting down still stops it. No stationary-fix rule runs.
- Once blockers clear, use the existing explicit light sleep and wake paths.
  Motion brightens screen is enabled by default and requires polling. Disable
  it to test hardware sleep. USB power, timers, peripheral activity and bus
  ownership can also prevent sleep. Check Power Lifecycle in Diagnostics.
- Hold Power for three seconds and release for manual deep sleep. Hold Power
  or Back for three seconds to wake.

For a hardware check, unplug USB and test with motion sensing and all radios
off. Verify a light sleep and wake in Diagnostics after 16 idle minutes.
Repeat with Wi-Fi, Bluetooth, GPS logging and LoRa separately. Check network
continuity, track samples during lock and radio reception. Verify that Panel
uploads and USB SD transfers continue through the idle deadline. Compare
battery use under the same workload with the switch off and on.
