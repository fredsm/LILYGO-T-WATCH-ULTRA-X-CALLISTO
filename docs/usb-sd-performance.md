# USB SD performance experiment

Hardware-verified reliability baseline: branch `baseline/usb-sd-stable`,
commit `f5883fbc5370d68f2f9133dc4eda889aee369cd8`.
The baseline must remain unchanged during performance experiments.

The development build starts USB-only SPI at 8 MHz (previously 4 MHz).
Read failures or inconsistent boot-sector samples reduce the clock to
4, 2 and finally 1 MHz. The local FAT clock is unchanged. The existing
raw ownership, power cycling, storage leases, eject draining and radio
isolation are unchanged.

A four-sector, word-aligned PSRAM read window detects consecutive LBAs.
On a sequential miss it tries a bounded, CRC-checked raw CMD18 read;
random reads and single-sector tails retain the original single-sector
path. A failed batch is never published: the session disables batching,
recovers the driver if necessary, and retries the demanded sector
using the existing single-sector path. The window and boot cache are
invalidated before writes. Writes remain single-sector and synchronous;
no write-back caching, speculative writes or write retries were added.

## USB SD screen

The SD Manager dashboard separates File Browser, USB SD and Card Maintenance.
USB SD keeps mount/unmount, status, capacity, rates and safe-eject guidance on
the main page. Open USB Diagnostics for the detailed counters below; returning
from either view does not unmount the host drive.

- R/W/Err/Late retain their existing meaning (callback counts).
- Ready: milliseconds from MOUNT to advertising the medium.
- First read: milliseconds from MOUNT to the first successful host
  READ callback. Host filesystem recognition is not directly observable.
- R/W KiB/s: session average payload processing rate inside successful
  read/write callbacks, including worker waits, excluding host idle time.
  This is not end-to-end USB file-copy throughput.
- C: sectors served from the boot cache or the read window.
- B: successful multi-sector reads; "(off)" indicates a batch failure
  disabled read-ahead for the rest of that session.

## Hardware acceptance

Safely eject the host filesystem first, then UNMOUNT/CONFIRM on the watch
if needed. Verify Ready and local SD browsing. Repeat five or more times
without disconnecting or rebooting. Test a non-sensitive file read and
write and compare its content before and after. On both builds measure
wall-clock time until the drive appears and a representative file-copy
time. Record SPI clock, R/W/Err/Late, Ready, First read, C and B. A failed
batch alone is not an SD transport error; a failed demand read is.
If reliability regresses, flash the known-good baseline.

## Mounted SD write validation

The mounted filesystem now uses the same bounded single-block response and programming waits as raw USB. The driver holds chip select while waiting up to 100 ms for a response and up to 1,000 ms for busy release after acceptance. Failure returns to the caller without a second write attempt. For mounted FAT writes spanning multiple sectors, the driver sends one checked 512-byte write at a time and stops at the first failure. This can lower sustained write throughput. Raw USB transfers, clock ceilings and ownership rules are unchanged.

Verify on a backed-up card. Test root and nested folder creation after cold boot, run the small SD Manager read/write check and the 1 MiB benchmark, then repeat after a clean USB eject and watch remount. Check device logs and verify persistence after reboot. Record results separately from simulator tests.
