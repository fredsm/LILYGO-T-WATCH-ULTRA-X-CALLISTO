# BLE architecture – initial consolidation

BLE Audit continues to use the shared passive scanner and its existing privacy/pairing heuristics. Nearby advertisements enter a bounded queue and the signature engine evaluates raw advertising fields on the UI task before the discovery table can discard hits.

* In BLE Audit, open Signatures / Monitor, add rules, select individual rules or ALL/NONE, and tap MONITOR. A named discovery can prefill a rule using Save as signature.
* Rules combine a name match (exact/prefix/contains), optional AD-field prefix with hex bytes and whole-byte wildcards (??), and minimum RSSI. Fields are ANDed. Manufacturer/service IDs are represented by the leading bytes of their AD data in on-air byte order. A signature match is not a device identity or proof of a security issue.
* Up to 16 records persist locally in NVS. Alerts use a 30-second rule cooldown and bounded in-memory history; they vibrate while the watch is awake. Monitoring is opt-in and remains active until stopped, disabled in Tools Manager or killed in Task Manager. No GPS or cloud logging.
* BLE Spoof replaces the standalone RID Spoof tile. The existing RID screen is nested, not enhanced. Use it only for isolated authorized receiver tests. A new non-connectable TW-TEST lab beacon is clearly labeled, limited to 30 seconds, and uses an exclusive advertising lease so it cannot take over the phone-link advertiser or active scanners.
* SD JSON import/export, saved custom beacon profiles, iBeacon simulation, optional audio notifications and durable alert history are follow-up work. No protocol impersonation or flood features added.

Hardware validation: verify passive matches on known test advertisements, selection persistence after reboot, cooldown, stop and shutdown, and exclusive test beacon start/stop with a second receiver. Verify all features on the physical watch before relying on alerts.
