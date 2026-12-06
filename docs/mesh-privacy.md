# Meshtastic sharing controls

Open Meshtastic's Configuration screen. Three independent, opt-in controls
apply to locally originated mesh announcements:

| Setting | Default | Data transmitted | Interval |
| --- | --- | --- | --- |
| Announce Identity | Off | NodeInfo (configured names and device identity) | 1, 5, 10 or 15 minutes |
| Share device telemetry | Off | Battery/device metrics | 1, 5, 10 or 15 minutes |
| Share GPS Location | Off | Current position with a valid fresh GPS fix | Once, 30 seconds, 2, 5, 10, 20 or 60 minutes |

GPS sharing requires GPS and LoRa admission and a mesh GPS lease. It is the
only one of these three settings that acquires a GPS lease. Once is a single
broadcast, not a stored opt-in; periodic sharing can also answer position
requests. Turning GPS mode Off disables and clears the sharing preference.
No position reply is emitted while sharing is disabled.

Privacy preferences are saved independently of SD in internal NVS
(`mesh_privacy/sharing_v1`). Missing or invalid preferences default to all
Off. On upgrade, old/imported SD sharing flags are ignored: explicitly
re-enable only the sharing you want. Names, relay and vibration preferences
remain in the SD configuration. A save failure disables sharing for the
current session and displays a warning; retry saving before rebooting,
because a previous NVS preference might remain.

These controls do not prevent reception, manual messages or permitted mesh
relaying. Mesh packet headers still identify the transmitting node; disabling
announcements is not anonymity. A receiving node may retain past announcements.
