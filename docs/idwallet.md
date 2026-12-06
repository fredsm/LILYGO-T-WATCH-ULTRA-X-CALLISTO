# IDWallet

IDWallet is an offline built-in tool near Vault. It does **not** use Vault,
Wi-Fi, Bluetooth or an internet service. Tools Manager, layout profiles and
shortcuts can control its visibility and placement.

## Cards

Use **Add card** to enter a name, category (e.g. membership, loyalty, insurance,
library, business, government ID), card number, independently stored exact
barcode value/type, expiry, notes and color. Favorites appear first. The card
number is not copied to the barcode field automatically when editing: a number
printed on a card and the encoded value can differ.

For a private card, enable **Sensitive – require Watch PIN**. First customize
the PIN in Settings; the factory default is not accepted. A sensitive card's
details, barcode, images, edit and delete operations are accessible only after
a fresh PIN challenge. Returning to the list, navigating away, locking or
switching off the screen, or one minute of inactivity closes the card.
Five failed challenge attempts impose a 30-second retry delay. Sensitivity is
stored in the index, not in the card data file.

**This is on-watch UI privacy, not encryption.** SD contents, SD Manager,
USB storage, copied backup files and screenshots are outside this boundary.
Use Vault for secrets that need encryption; do not assume that IDWallet makes
a stored government ID secure. Government ID images are reference copies, not
issuer-approved digital credentials.

## SD storage

The firmware creates these directories on an available SD card:

- `/IDWallet/index.csv`: stable card file ID, display name, sensitive (0/1),
  favorite (0/1), color (RGB hex). No card or barcode numbers.
- `/IDWallet/cards/00000001.csv` (example): category, card number, exact barcode
  value and symbology, notes, expiry and character encoding.
- `/IDWallet/cards/00000001-front.png`, `-back.png`, `-logo.png`: optional
  full-color pictures. JPG and BMP are also recognized. Each must be at most
  512 KiB, 1600 pixels per side, and 900,000 pixels total; resize on a computer
  if needed. The card detail screen shows the image file ID.
- `/IDWallet/import/`: local Catima import staging area.

To back up an IDWallet, copy its complete directory using SD/USB storage.
Restore to the same directory with the watch's SD access stopped. Do not edit
the index while the wallet is open. A remaining index.csv.bak indicates an
interrupted update; the tool refuses to open the index rather than falling back
to an old sensitive flag.

## Import from Catima

Catima's Android export produces a ZIP containing `catima.csv`, with optional
`card_<id>_front.png`, `card_<id>_back.png`, `card_<id>_icon.png` images.
IDWallet imports the v2 CSV and these images (the older flat CSV with the same
card headings is supported too). The parser uses header names, not fixed column
positions, and supports quoted commas, quoted newlines, and Unicode.

1. In Catima choose Import/Export and export a backup.
2. On a computer, extract the ZIP (including a password-protected ZIP with
   an appropriate AES ZIP utility when applicable). Copy `catima.csv` and
   the matching images to the SD card's `/IDWallet/import/`. Do not mix files
   from different exports. Alternatively, with an unencrypted ZIP and Python 3:

   ```sh
   python scripts/prepare_catima_import.py catima-backup.zip /path/to/sd-card
   ```

3. On the watch open **Tools → IDWallet → Import Catima → Import CSV**.
   The SD worker copies data and images; duplicate cards are skipped.
4. Review the result and mark private cards Sensitive. Remove the plaintext
   staging files from the SD when no longer needed.

Import preserves card number, barcode value, symbology, barcode encoding,
display color, favorite, note, expiry and supported image files. Catima groups,
balances, archive status and last-used history are not imported. Expiry is
stored verbatim (Catima exports epoch timestamps). Import is limited to 96 total
cards, 512 KiB CSV, 512 bytes each for card number and barcode (2048 bytes
each for PDF417, Aztec and Data Matrix), and 2048 bytes for a note. Larger images/unsupported fields may need preparation. Native
ZIP decompression on the watch and Web Panel management are not included.

## Barcodes

The display presents QR, Code 128 (raw ASCII), Code 39, Code 93 (full ASCII),
Codabar, UPC-A, UPC-E, EAN-13, EAN-8, ITF, PDF417, Aztec and Data Matrix with black-on-white
integral-pixel modules and quiet zones. Retail checksums and lengths are
validated; UPC-E accepts seven digits and calculates the missing check digit,
or verifies an eight-digit value. Code 93 adds both mandatory checksums.
Codabar accepts standard guards or their aliases and adds A/A guards when
none are supplied. Unsupported, oversized, or invalid values are not
converted into a different code. All 13 Catima barcode formats are now
rendered natively. Aztec supports compact and full symbols with binary
encoding, and Data Matrix supports square ECC200 symbols with ASCII and
Base256 encoding. Both use Reed-Solomon error correction and packed
monochrome matrices. PDF417 uses standard text/byte compaction,
Reed-Solomon error correction, full row indicators, two-module quiet zones
and three-module row heights. It fits the symbol at an integral pixel scale,
including one pixel per module for dense payloads. Imported multiline and
control-character data is preserved exactly; UTF-8, US-ASCII and ISO-8859-1
encodings are supported. Some very dense payloads cannot fit the display or
be reliably scanned; the app refuses to truncate the original data. For
government IDs, mark the card Sensitive and retain the original physical ID;
IDWallet is a reference copy, not an issuer-approved digital credential. Front/back images
can still be viewed. QR with non-ASCII data in an explicitly
unsupported character encoding is not rendered. The watch temporarily boosts
the display brightness while showing a supported barcode and restores it on
exit without modifying settings. Actual reader compatibility depends on scanner
hardware and requires testing on the physical watch.

Closing the barcode releases its canvas and restores the configured
brightness. Leaving IDWallet destroys its UI, clears temporary card data,
releases image cache entries and stops its refresh timer. Encoder scratch
memory is scoped to symbol generation. IDWallet does not start radios or
background services. Leaving or locking also cancels an outstanding import;
the SD worker finishes the current safe card transaction, retains already
committed cards and releases its temporary resources.

Format reference: [Catima Android exporter](https://github.com/CatimaLoyalty/Android/blob/main/app/src/main/java/protect/card_locker/importexport/CatimaExporter.java)
and [image filenames](https://github.com/CatimaLoyalty/Android/blob/main/app/src/main/java/protect/card_locker/Utils.java).

Aztec/Data Matrix encoding reference: [ZXing](https://github.com/zxing/zxing), Apache-2.0.

PDF417 symbol-pattern table: [Zint](https://github.com/zint/zint/blob/master/backend/pdf417_tabs.h), BSD-3-Clause. See [third-party notices](../THIRD_PARTY_NOTICES.txt).
