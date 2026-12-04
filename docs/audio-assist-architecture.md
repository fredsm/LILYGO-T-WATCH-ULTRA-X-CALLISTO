# Audio and Assist services

The existing **Mouse**, **Mic Rec**, **Assist**, **Radar**, **ESP-NOW** and
**Panel** tiles keep their names and placements. This revision changes the
audio implementation only. No new audio tool category is needed.

## Audio Manager

`audio_manager.h` is the hardware gateway for the microphone and speaker.
Obtain a token with `audio_acquire(client)` and retain it until all I/O has
finished; release with `audio_release(client, token)`. A stale token cannot
access or release a newer session. Capture (16 kHz mono signed 16-bit PCM)
and playback use separate hardware controllers, but each direction permits
one owner. Recorder, Assist and WakeWord compete for capture; Chime and
Playback compete for the speaker. Read/write operations have bounded timeouts.
The caller must not release its lease from another task during I/O.

For playback, the UI task enables the amplifier using
`audio_enable_speaker`, then the owner configures and writes PCM using
`audio_configure_speaker` / `audio_write_pcm`. After release, the main
loop's `audio_service` powers the amplifier down and permits another owner.
No other playback client can take over during rail cleanup. Audio I/O
statistics remain available in Diagnostics.

Mic Rec continues to record local WAV files to /Recordings using the existing
bounded buffering and SD writer. It cannot stop Assist's capture. Wake-word
capture and alarm/timer chimes share the same gateway. No feature automatically
activates the microphone.

## Assist Manager

`assist_manager.h` exposes a single foreground request with a nonzero token.
Any built-in tool on the main task can call it without opening the Assist UI.

1. `assist_start()` starts capture after checking configuration and ownership.
2. `assist_finish(token)` ends capture early; capture also ends after 8 seconds.
3. The manager's main-loop tick waits for WAV finalization and starts the
   background upload. It never accesses LVGL.
4. Poll `assist_result(token, result)` for state, input level, elapsed time,
   transcript, response and status. Results are returned by value and remain
   available until the next successfully admitted request.
5. `assist_cancel(token)` cancels cooperatively; no next admission is allowed
   until the audio/network worker has finished cleanup.

The Assist UI uses this API. Closing it cancels its own request; lock,
screen-off, shutdown and disabling Assist cancel all foreground requests.
An in-flight HTTP request may need to finish or time out before WiFi is
released. A cancellation cannot recall audio already sent to the server.

### Configure a local companion server

On SD create /assist.txt with one line containing the server's private IPv4
address and port, for example:

    192.168.4.20:8082

Create /wifi2.txt with the explicit network SSID and password on separate
lines (blank password for an intentionally open local lab network). These
files are read only on Start, not at boot. No compiled-in hotspot, password
or companion address remains. The request requires WiFi initially off; the
capture runs without WiFi, the upload connects to the configured network
and returns WiFi to off. Existing radio owners are not interrupted.

The server implements the prior local HTTP contract:
POST /api/voice?format=text with the WAV file as application/octet-stream;
return a text response with Content-Length <= 4096, optionally using a
line containing --- to separate transcript and answer. The manager exposes
bounded text fields (255 and 599 characters). This is a local unencrypted
HTTP interface, not an internet/HTTPS or authenticated cloud assistant.
Use a trusted network and companion. WAV recordings remain on the SD;
the manager does not play server responses or delete recordings automatically.
No wake-word activation or new network connection occurs in the background
without explicit request.

Physical mic/speaker and companion-server interoperability still require
device testing. A configurable HTTPS provider, UI configuration editor and
additional output formats are separate improvements.
