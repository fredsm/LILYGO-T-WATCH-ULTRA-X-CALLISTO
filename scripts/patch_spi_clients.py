"""Tag pinned SPI drivers at the transaction boundary; safe on repeat builds."""
from pathlib import Path

DECL = ('extern "C" void twatch_spi_begin_tagged(SPIClass*, SPISettings, uint8_t);\n'
        'extern "C" void twatch_spi_end_tagged(SPIClass*);\n')

def patch_source(path, anchor, replacements):
    src = path.read_text(encoding="utf-8")
    if DECL not in src:
        if src.count(anchor) != 1:
            raise RuntimeError(f"Unexpected SPI include in {path}")
        src = src.replace(anchor, anchor + "\n" + DECL)
    for old, new, count in replacements:
        if src.count(old) == count and src.count(new) == 0:
            src = src.replace(old, new)
        elif src.count(old) != 0 or src.count(new) != count:
            raise RuntimeError(f"Unexpected SPI transactions in {path}: {old}")
    path.write_text(src, encoding="utf-8")

def patch_clients(root):
    radio = root / "RadioLib/src/hal/Arduino/ArduinoHal.cpp"
    patch_source(radio, '#include "ArduinoHal.h"', [
        ("spi->beginTransaction(spiSettings);", "twatch_spi_begin_tagged(spi, spiSettings, 1);", 1),
        ("spi->endTransaction();", "twatch_spi_end_tagged(spi);", 1),
    ])
    candidates = list(root.glob("*/src/st25r3916_com.cpp"))
    if len(candidates) != 1:
        raise RuntimeError(f"Expected one ST25R3916 driver, found {candidates}")
    patch_source(candidates[0], '#include "rfal_rfst25r3916.h"', [
        ("dev_spi->beginTransaction(SPISettings(spi_speed, MSBFIRST, SPI_MODE1));",
         "twatch_spi_begin_tagged(dev_spi, SPISettings(spi_speed, MSBFIRST, SPI_MODE1), 2);", 11),
        ("dev_spi->endTransaction();", "twatch_spi_end_tagged(dev_spi);", 11),
    ])


def patch_sd_driver(path):
    """Restore SPI deselect clocks and allow raw reads to recover a lost card state."""
    src = path.read_text(encoding="utf-8")
    replacements = [
        ("""    digitalWrite(card->ssPin, HIGH);
}

bool sdSelectCard""",
         """    digitalWrite(card->ssPin, HIGH);
    // SD SPI requires clocks after releasing CS, including between retries.
    card->spi->transfer(0xFF);
}

bool sdSelectCard"""),
        ("""    return ff_sd_read(pdrv, buffer, sector, 1) == ESP_OK;""",
         """    // A command timeout sets STA_NOINIT. Raw reads bypass FAT's
    // initialization path, so retries would otherwise fail forever.
    if (pdrv >= FF_VOLUMES || !s_cards[pdrv]) return false;
    if (s_cards[pdrv]->status & STA_NOINIT) {
        const auto sectors = s_cards[pdrv]->sectors;
        if (ff_sd_initialize(pdrv) & STA_NOINIT) return false;
        // Never serve a different geometry under the host's existing mount.
        if (s_cards[pdrv]->sectors != sectors) {
            s_cards[pdrv]->sectors = sectors;
            s_cards[pdrv]->status |= STA_NOINIT;
            return false;
        }
    }
    return ff_sd_read(pdrv, buffer, sector, 1) == ESP_OK;"""),
    ]
    for old, new in replacements:
        if new in src:
            continue
        if src.count(old) != 1:
            raise RuntimeError(f"Unexpected SD driver anchor in {path}")
        src = src.replace(old, new, 1)
    path.write_text(src, encoding="utf-8")


def patch_sd_raw_api(root):
    """Raw-only SD session: never register a FAT/VFS mount for USB."""
    def replace(path, old, new):
        p = root / path
        src = p.read_text(encoding="utf-8")
        # Later patches extend these blocks. Detect the upgraded form rather
        # than reinserting the old block when its exact text has changed.
        upgraded = {
            "void SDFS::end()": "uint8_t SDFS::rawWriteToken()",
            "static ardu_sdcard_t* s_cards[FF_VOLUMES] = { NULL };":
                "uint8_t sdcard_raw_write_token() {",
        }
        marker = upgraded.get(old)
        if marker and marker in src:
            # Recover caches already damaged by the previous repeat-build bug:
            # the old complete block was inserted next to the upgraded block.
            if path == "SD.cpp":
                duplicate = new[:-len(old)]
                if duplicate in src:
                    src = src.replace(duplicate, "", 1)
            else:
                duplicate = new[len(old):]
                if duplicate in src:
                    src = src.replace(duplicate, "", 1)
            p.write_text(src, encoding="utf-8")
            return
        if new in src:
            return
        # The write-protocol upgrade inserts a token reset between the
        # original fault reset and the bounds check. Do not reapply the
        # older raw-write patch over the upgraded return statement.
        if old == "    return ff_sd_write(pdrv, buffer, sector, 1) == ESP_OK;" and (
            "    twatch_sd_fault = 0;\n    twatch_sd_write_token = 0xff;\n"
            "    if (pdrv >= FF_VOLUMES || !s_cards[pdrv]) return false;\n" + old
        ) in src:
            return
        if old.startswith('            if (token == 0x0A)') and 'preserve specific failure' in src:
            return
        if src.count(old) != 1:
            raise RuntimeError(f"Unexpected SD raw API anchor in {p}")
        p.write_text(src.replace(old, new, 1), encoding="utf-8")

    replace("SD.h", "    void end();", """    void end();
    bool beginRAW(uint8_t ssPin, SPIClass &spi, uint32_t frequency);
    bool syncRAW();
    uint8_t rawError();""")
    replace("sd_diskio.h", "uint8_t sdcard_unmount(uint8_t pdrv);", """uint8_t sdcard_unmount(uint8_t pdrv);
bool sdcard_initialize_raw(uint8_t pdrv);
bool sdcard_sync_raw(uint8_t pdrv);
uint8_t sdcard_raw_error();""")
    replace("SD.cpp", "void SDFS::end()", """bool SDFS::beginRAW(uint8_t ssPin, SPIClass &spi, uint32_t frequency)
{
    if (_pdrv != 0xFF) return false; // caller must close FAT first
    spi.begin();
    _pdrv = sdcard_init(ssPin, &spi, frequency);
    if (_pdrv == 0xFF) return false;
    if (!sdcard_initialize_raw(_pdrv)) {
        sdcard_uninit(_pdrv);
        _pdrv = 0xFF;
        return false;
    }
    return true;
}

bool SDFS::syncRAW() { return sdcard_sync_raw(_pdrv); }
uint8_t SDFS::rawError() { return sdcard_raw_error(); }

void SDFS::end()""")
    replace("sd_diskio.cpp", "static ardu_sdcard_t* s_cards[FF_VOLUMES] = { NULL };",
            """static ardu_sdcard_t* s_cards[FF_VOLUMES] = { NULL };
// Read by the same raw I/O worker after an operation; no logging from SPI.
static uint8_t twatch_sd_fault = 0;
uint8_t sdcard_raw_error() { return twatch_sd_fault; }""")
    replace("sd_diskio.cpp", '        log_w("Wait Failed");',
            '        twatch_sd_fault = 1; // busy timeout\n        log_w("Wait Failed");')
    replace("sd_diskio.cpp", '            log_w("no token received");',
            '            twatch_sd_fault = 2; // command timeout\n            log_w("no token received");')
    replace("sd_diskio.cpp", '            log_w("crc error");',
            '            twatch_sd_fault = 3; // command CRC\n            log_w("crc error");')
    replace("sd_diskio.cpp", '            log_w("token error [%u] 0x%x", cmd, token);',
            '            twatch_sd_fault = 4; // command rejected\n            log_w("token error [%u] 0x%x", cmd, token);')
    replace("sd_diskio.cpp", "    if (token != 0xFE) {\n        return false;",
            "    if (token != 0xFE) {\n        twatch_sd_fault = 5; // read data token\n        return false;")
    replace("sd_diskio.cpp", "    return (!card->supports_crc || crc == CRC16(buffer, length));",
            """    const bool ok = !card->supports_crc || crc == CRC16(buffer, length);
    if (!ok) twatch_sd_fault = 6; // data CRC
    return ok;""")
    # SPI data response is masked to five bits; only 0x05 means accepted.
    # Do not acknowledge a rejected or ambiguous write.
    replace("sd_diskio.cpp", """            if (token == 0x0A) {
                continue;
            } else if (token == 0x0C) {
                return false;
            }""",
            """            if (token != 0x05) {
                twatch_sd_fault = 7; // write data response rejected
                return false;
            }""")
    replace("sd_diskio.cpp", "bool sd_read_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)\n{",
            """bool sdcard_initialize_raw(uint8_t pdrv)
{
    twatch_sd_fault = 0;
    if (pdrv >= FF_VOLUMES || !s_cards[pdrv]) return false;
    return !(ff_sd_initialize(pdrv) & STA_NOINIT) &&
           s_cards[pdrv]->sectors != 0;
}
bool sdcard_sync_raw(uint8_t pdrv)
{
    twatch_sd_fault = 0;
    if (pdrv >= FF_VOLUMES || !s_cards[pdrv] ||
        (s_cards[pdrv]->status & STA_NOINIT)) return false;
    return ff_sd_ioctl(pdrv, CTRL_SYNC, nullptr) == RES_OK;
}

bool sd_read_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)
{
    twatch_sd_fault = 0;""")
    replace("sd_diskio.cpp", "    return ff_sd_write(pdrv, buffer, sector, 1) == ESP_OK;",
            """    twatch_sd_fault = 0;
    if (pdrv >= FF_VOLUMES || !s_cards[pdrv]) return false;
    return ff_sd_write(pdrv, buffer, sector, 1) == ESP_OK;""")

def patch_sd_bulk_api(root):
    """Expose small raw-only CMD18 reads; failed batches force card recovery."""
    def replace(path, old, new):
        p = root / path
        src = p.read_text(encoding="utf-8")
        if new in src:
            return
        if src.count(old) != 1:
            raise RuntimeError(f"Unexpected SD bulk API anchor in {p}")
        p.write_text(src.replace(old, new, 1), encoding="utf-8")

    replace("SD.h", "    bool readRAW(uint8_t* buffer, uint32_t sector);",
            """    bool readRAW(uint8_t* buffer, uint32_t sector);
    bool readRAWBlocks(uint8_t* buffer, uint32_t sector, uint32_t count);""")
    replace("sd_diskio.h", "bool sd_read_raw(uint8_t pdrv, uint8_t* buffer, uint32_t sector);",
            """bool sd_read_raw(uint8_t pdrv, uint8_t* buffer, uint32_t sector);
bool sd_read_raw_blocks(uint8_t pdrv, uint8_t* buffer, uint32_t sector, uint32_t count);""")
    replace("SD.cpp", "bool SDFS::writeRAW(uint8_t* buffer, uint32_t sector)",
            """bool SDFS::readRAWBlocks(uint8_t* buffer, uint32_t sector, uint32_t count)
{
    return sd_read_raw_blocks(_pdrv, buffer, sector, count);
}

bool SDFS::writeRAW(uint8_t* buffer, uint32_t sector)""")
    replace("sd_diskio.cpp", "bool sd_write_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)",
            """bool sd_read_raw_blocks(uint8_t pdrv, uint8_t* buffer, uint32_t sector, uint32_t count)
{
    twatch_sd_fault = 0;
    if (pdrv >= FF_VOLUMES || !s_cards[pdrv] || !buffer ||
        (reinterpret_cast<uintptr_t>(buffer) & 3) || count < 2 || count > 4) return false;
    auto* card = s_cards[pdrv];
    // USB read-ahead is raw-only and CRC-checked. Never batch a FAT/VFS
    // operation or publish speculative data without the driver's CRC.
    if (card->base_path || !card->supports_crc || (card->status & STA_NOINIT) ||
        sector >= card->sectors || count > card->sectors - sector) return false;
    if (ff_sd_read(pdrv, buffer, sector, count) == RES_OK) return true;
    // A failed CMD18/STOP can leave the command state unknown. The existing
    // sd_read_raw recovery path reinitializes and checks unchanged geometry.
    card->status |= STA_NOINIT;
    return false;
}

bool sd_write_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)""")



_LOCAL_WRITE_DISPATCH = """        if (local && count > 1) {
            // Mounted FAT only: acknowledge every sector before sending the next.
            // A rejected or ambiguous write ends this request without replay.
            for (UINT i = 0; i < count; ++i) {
                twatch_sd_write_token = 0xff;
                if (!sdWriteSector(pdrv, (const char*)buffer + i * 512U, (unsigned long long)sector + i)) {
                    res = RES_ERROR;
                    break;
                }
            }
        } else if (count > 1) {
            res = sdWriteSectors(pdrv, (const char*)buffer, sector, count) ? RES_OK : RES_ERROR;
        } else {"""


def patch_sd_write_protocol(root):
    """Bound CMD24 response and programming waits on both mounted and raw SD."""
    # Upgrade the previous raw-only patch before matching the complete block.
    disk = root / "sd_diskio.cpp"
    source = disk.read_text(encoding="utf-8")
    old_guard = "if (!card->base_path && token == 0xFE) {"
    # Migrate the previous local CMD25 dispatch even on a cached framework.
    previous = """        if (count > 1) {
            res = sdWriteSectors(pdrv, (const char*)buffer, sector, count) ? RES_OK : RES_ERROR;
        } else {"""
    if old_guard in source:
        if source.count(old_guard) != 1:
            raise RuntimeError(f"Duplicate SD write guards in {disk}")
        disk.write_text(source.replace(old_guard, "if (uint8_t(token) == 0xFE) {"), encoding="utf-8")

    def replace(name, old, new):
        p = root / name
        src = p.read_text(encoding="utf-8")
        if new in src or (previous in new and new.replace(previous, _LOCAL_WRITE_DISPATCH) in src):
            return
        if src.count(old) != 1:
            raise RuntimeError(f"Unexpected SD write anchor in {p}")
        p.write_text(src.replace(old, new, 1), encoding="utf-8")
    replace("SD.h", "    uint8_t rawError();", """    uint8_t rawError();
    uint8_t rawWriteToken();""")
    replace("sd_diskio.h", "uint8_t sdcard_raw_error();", """uint8_t sdcard_raw_error();
uint8_t sdcard_raw_write_token();""")
    replace("SD.cpp", "uint8_t SDFS::rawError() { return sdcard_raw_error(); }", """uint8_t SDFS::rawError() { return sdcard_raw_error(); }
uint8_t SDFS::rawWriteToken() { return sdcard_raw_write_token(); }""")
    replace("sd_diskio.cpp", "static uint8_t twatch_sd_fault = 0;", """static uint8_t twatch_sd_fault = 0;
static uint8_t twatch_sd_write_token = 0xff;
uint8_t sdcard_raw_write_token() { return twatch_sd_write_token; }""")
    # Cast explicitly: the vendor signature uses char, which may be signed.
    # Multi-block writes retain their own STOP and status handling.
    replace("sd_diskio.cpp", "    return (card->spi->transfer(0xFF) & 0x1F);", """    if (uint8_t(token) == 0xFE) {
        const uint32_t started = millis();
        uint8_t response = 0xff;
        do {
            response = uint8_t(card->spi->transfer(0xff));
        } while (response == 0xff && uint32_t(millis() - started) < 100);
        twatch_sd_write_token = response & 0x1f;
        if (response == 0xff) { twatch_sd_fault = 9; return 0x1f; }
        if (twatch_sd_write_token != 0x05) {
            twatch_sd_fault = twatch_sd_write_token == 0x0b ? 8 : 7;
            return twatch_sd_write_token;
        }
        // Wait for the card to release busy while CS is still asserted.
        const uint32_t programming = millis();
        do {
            if (uint8_t(card->spi->transfer(0xff)) == 0xff) return 0x05;
        } while (uint32_t(millis() - programming) < 1000);
        twatch_sd_fault = 10;
        return 0;
    }
    return (card->spi->transfer(0xFF) & 0x1F);""")
    replace("sd_diskio.cpp", "                twatch_sd_fault = 7; // write data response rejected", """                if (!twatch_sd_fault) twatch_sd_fault = 7; // preserve specific failure""")
    replace("sd_diskio.cpp", """            if (sdTransaction(pdrv, SEND_STATUS, 0, &resp) || resp) {
                return false;
            }
            return true;""", """            if (sdTransaction(pdrv, SEND_STATUS, 0, &resp) || resp) {
                if (!s_cards[pdrv]->base_path) twatch_sd_fault = 11;
                return false;
            }
            return true;""")
    replace("sd_diskio.cpp", """bool sd_write_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)
{
    twatch_sd_fault = 0;""", """bool sd_write_raw(uint8_t pdrv, uint8_t* buffer, DWORD sector)
{
    twatch_sd_fault = 0;
    twatch_sd_write_token = 0xff;""")

    replace("sd_diskio.cpp", '#include "sd_diskio.h"', """#include "sd_diskio.h"
extern "C" void twatch_local_sd_failure(bool, uint8_t) __attribute__((weak));""")
    # Record the last multi-block data response without changing CMD25 timing.
    replace("sd_diskio.cpp", "                token = sdWriteBytes(pdrv, currentBuffer, 0xFC);", """                token = sdWriteBytes(pdrv, currentBuffer, 0xFC);
                if (card->base_path) twatch_sd_write_token = uint8_t(token);""")
    # Capture failure details under the bus lock but report only after releasing
    # it. Never include a sector number or the contents of the write.
    replace("sd_diskio.cpp", """    AcquireSPI lock(card);

    if (count > 1) {
        res = sdWriteSectors(pdrv, (const char*)buffer, sector, count) ? RES_OK : RES_ERROR;
    } else {
        res = sdWriteSector(pdrv, (const char*)buffer, sector) ? RES_OK : RES_ERROR;
    }
    return res;""", """    uint8_t failure = 0xff;
    const bool local = card->base_path != nullptr;
    {
        AcquireSPI lock(card);
        if (local) {
            twatch_sd_fault = 0;
            twatch_sd_write_token = 0xff;
        }
        if (count > 1) {
            res = sdWriteSectors(pdrv, (const char*)buffer, sector, count) ? RES_OK : RES_ERROR;
        } else {
            res = sdWriteSector(pdrv, (const char*)buffer, sector) ? RES_OK : RES_ERROR;
        }
        if (local && res != RES_OK) {
            failure = twatch_sd_fault == 9 ? 32 : twatch_sd_fault == 10 ? 33 : twatch_sd_write_token;
        }
    }
    if (local && res != RES_OK) {
        if (twatch_local_sd_failure) twatch_local_sd_failure(count > 1, failure);
    }
    return res;""")
    source = disk.read_text(encoding="utf-8")
    if previous in source:
        if source.count(previous) != 1:
            raise RuntimeError(f"Ambiguous SD write dispatch in {disk}")
        disk.write_text(source.replace(previous, _LOCAL_WRITE_DISPATCH), encoding="utf-8")


try:
    Import("env")
except NameError:
    pass
else:
    patch_clients(Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env.subst("$PIOENV"))
    framework = env.PioPlatform().get_package_dir("framework-arduinoespressif32")
    if not framework:
        raise RuntimeError("Arduino framework package unavailable for SD patch")
    sd_root = Path(framework) / "libraries/SD/src"
    patch_sd_driver(sd_root / "sd_diskio.cpp")
    patch_sd_raw_api(sd_root)
    patch_sd_bulk_api(sd_root)
    patch_sd_write_protocol(sd_root)
