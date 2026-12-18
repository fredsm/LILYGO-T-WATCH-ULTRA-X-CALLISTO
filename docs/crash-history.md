# Persistent crash diagnostics

Diagnostics > Crash History is a child screen, not a catalog tool. Ten checksummed NVS records in crashlog are written on abnormal boot, never in a panic handler. RTC retained UI and storage breadcrumbs may be lost on power failure, and identify last observed activity rather than a proven cause. Existing SD recovery policy is unchanged. Maps pauses automatic SD discovery for an interrupted Maps context; retry explicitly from Map Manager after restoring SD access. Normal boot does not write crash records. No sensitive path, URL, credentials or payload is recorded. Panel diagnostics JSON includes crash_history. Simulator NVS is session-only. Existing coredump partition is unchanged; enabling and decoding native dumps requires separate verification. Screen owner registrations use stable tool references and screen names, with Home/Lock exceptions, system management categories and dynamic shared PIN ownership. Unmapped is visible rather than silently attributing a screen to another tool.


## Interrupted startup trace

Independent of Crash History, the checksummed NVS namespace
`startup-trace` stores a small current attempt marker and the latest four
interrupted attempts. No SD, network, tool quarantine decision or LVGL screen
owner is involved. The marker is armed at the beginning of Arduino setup,
before ordinary diagnostics initialization. Each named setup stage and
first-loop service checkpoint is committed before execution; the normal
startup marker is not completed merely by displaying the Home frame.

After the first complete main-loop pass (including its scheduler wait),
the marker stays armed for a 30-second settling window. Detailed stage
checkpoints during that window use RTC retained RAM only; the flash fallback
indicates the settling phase if RTC is lost. The completion marker is written
only after another full loop pass crosses the window. A successful rescue
loop uses the same observation window; explicit Retry Safe Startup is marked
complete before its intentional restart. No recurring NVS writes or RTC
updates occur in normal steady-state operation. Flash writes are bounded by
the startup checkpoints (roughly forty small records per complete boot,
plus one history update on an interrupted boot).

On the next boot, an unfinished attempt is added to the bounded flash history
before replacing the current marker. The history includes boot number,
firmware build, startup mode (normal/recovery/safe/rescue), last stage,
checkpoint entry time and the following reset reason. A manual reset or
power cut during the observation window can also leave an unfinished marker;
this is not evidence of a firmware panic unless the reset reason supports it.
Normal completed boots do not erase interrupted history. A checksum rejects
invalid records and the screen indicates incomplete flash persistence.

Read **Diagnostics > Crash History > Interrupted Startups**, or the most recent
stage on Startup Recovery and the serial boot console. The marker identifies
the last entered stage, not the exact exception instruction or task. Failures
before Arduino setup/NVS access, flash hardware failure, and loss of RTC
during the settling window limit the precision. Existing tool quarantine,
Safe Mode, startup admission and Crash History policies are unchanged.

Validation: simulate power loss after SD admission (flash fallback), panic
after the first frame, watchdog during early loop service (RTC detail),
successful settling, intentional rescue retry, and more than four
interrupted attempts. On the watch, verify normal boot and manual restart;
capture the Interrupted Startups section and serial log if a genuine restart
loop recurs. Do not intentionally force crashes on a card with unsaved data.
