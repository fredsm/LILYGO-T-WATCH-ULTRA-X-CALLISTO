# Radio tools (SX1262 / 915 MHz)

The existing Mesh Radio status screen and Meshtastic application retain their
navigation and mesh settings. The two new Tools entries are independent radio
utilities, not additional physical radios.

* **LoRa Radio**: receive/monitor packets with RSSI, SNR and hex preview; manually
  transmit a single text/hex test payload (up to 32 bytes); configure frequency,
  spreading factor, bandwidth, coding rate and output power.
* **SX1262 Sub-GHz Radio**: FSK/GFSK packet receive and single-packet test transmit,
  configurable bitrate/deviation/RX bandwidth/shaping, a fixed-frequency RSSI
  monitor with baseline, min/max/average, and a stepped RSSI band scanner.
  The scanner replaces the LoRa Analyzer; the monitor replaces Sentinel. RSSI
  cannot identify a particular interference source or prove deliberate jamming.

Both tools admit a session only when the SX1262 is free. Stop Meshtastic or
Pager yourself first; an unsuccessful request does not interrupt the current
owner. Closing the tool, disabling it or shutting down releases the session.
Mesh, Pager and generic sessions always initialize their own modem parameters.
Idle On-Demand mode turns off the physical rail; On retains rail power without starting a modem consumer. See [radio policy](radio-control-policy.md).

Tuning is exposed within the SX1262's 150–960 MHz range; the actual watch's
matching network and antenna are designed for its installed 915 MHz module.
Off-band reception is experimental. Generic TX is restricted to 903–927 MHz,
2–10 dBm, a user-initiated single packet and an authorized test endpoint.
These bounds alone do not guarantee regulatory compliance. No OOK/ASK or SDR
capability is claimed. The scanner is a sequential RSSI sampler, not an FFT.

Tesla CP, TPMS, Printer and LoRa APRS are removed from firmware, simulator and
the default layout. Existing SD data is not deleted. Unknown names in custom
layouts continue to be ignored by the generic layout parser.

## Hardware validation

After the firmware build, validate on the 915 MHz watch with a second known
compatible endpoint. Test both modulation modes and packet settings, verify
the owner indicator and stop/restart across Mesh and Pager, and confirm that
radio IRQs cease when navigating away. Check off-band RX only with a known
signal and appropriate antenna. Simulator tests do not prove RF performance,
antenna matching or over-the-air interoperability.
