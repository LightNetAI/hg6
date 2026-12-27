# 8Mb.bin — ESP32 firmware extraction and analysis

This folder is a full extraction of `/home/ics/8Mb.bin`, an 8 MiB (0x800000)
dump of the external SPI flash of an ESP32 device. The dump is a *complete*
flash image, not a single OTA file: it contains the second-stage bootloader,
partition table, two application slots, OTA metadata, NVS, PHY calibration and
a 4 MiB LittleFS filesystem.

The firmware identifies itself as a **“Nixie” / “Smart Weather clock”** product
with the model/firmware tag **HG6**. It reports firmware **V1.0.9**, was built
with the Arduino-ESP32 core on top of **ESP-IDF v4.4.6** on **2023-10-04**, and
uses PlatformIO (build paths under `C:/Users/41288/.platformio/...`).

> The dump appears to be from a unit in **Wi-Fi access-point / setup mode**:
> NVS contains an open AP named `HG6`, no station (home Wi-Fi) credentials, and
> the 512-byte EEPROM settings area is mostly unset.

---

## 1. What is in this folder

| Path | Contents |
|---|---|
| `partitions/` | Every partition cut out of the dump at its exact offset, plus `00_bootloader_0x001000.bin` and `partition-table-0x008000.bin`. |
| `partition_table.json`, `flash_layout.csv` | Machine- and human-readable flash map. |
| `bootloader/` | Parsed bootloader image: `image.json`, `image_info.txt`, `segments/`, `strings.txt`. |
| `app0/` | Active application slot (`ota_0`): parsed image, segments, strings. |
| `app1/` | Previous OTA application slot (`ota_1`): same layout. |
| `littlefs/` | All 123 files from the LittleFS partition (web UI, 111 JPEGs, 6 GIFs) plus `manifest.json` and `strings.txt`. |
| `nvs/` | Decoded NVS (`nvs.json`, `nvs_report.txt`) and extracted blob payloads. |
| `otadata/` | Human-readable OTA slot-selection decode. |
| `previews/` | Contact sheets of the themes and GIF animations. |
| `tools/` | The parsers used for the extraction (see `tools/README.md`). |
| `checksums.sha256` | SHA-256 of every extracted file. |

The original dump is **not** copied here; it remains at `/home/ics/8Mb.bin`
(`md5 01f7bb059fbf5f346bd61c03393642a2`).

---

## 2. Flash layout

The partition table lives at `0x8000` and its MD5
(`1cf5b2d8d025c3b185edc49792de560a`) matches the bytes stored after the table,
so the table is intact.

| Label | Type | Subtype | Offset | Size | End | Meaning |
|---|---|---:|---:|---:|---:|---|
| `nvs` | data | 0x02 | `0x009000` | 16 KiB | `0x00D000` | Wi-Fi/PHY/app settings |
| `otadata` | data | 0x00 | `0x00D000` | 8 KiB | `0x00F000` | OTA slot selection |
| `phy_init` | data | 0x01 | `0x00F000` | 4 KiB | `0x010000` | PHY calibration |
| `app0` | app | 0x10 (`ota_0`) | `0x010000` | 0x1F0000 (1.94 MiB) | `0x200000` | application slot 0 |
| `app1` | app | 0x11 (`ota_1`) | `0x200000` | 0x1F0000 (1.94 MiB) | `0x3F0000` | application slot 1 |
| `spiffs` | data | 0x82 | `0x400000` | 4 MiB | `0x800000` | LittleFS (despite the `spiffs` label) |

The bootloader is at `0x1000` (outside the partition table), the partition table
at `0x8000`, and the first app at `0x10000` — the normal ESP32 layout. The
partition table spans the whole 8 MiB device.

`partitions/05_spiffs_0x400000.bin` starts with the LittleFS superblock
(`littlefs` magic), not a SPIFFS superblock. The label is historical; the
firmware uses LittleFS on that partition.

---

## 3. Boot flow

1. **ROM bootloader** runs from mask ROM, reads the bootloader at `0x1000`.
2. **Second-stage bootloader** (`00_bootloader_0x001000.bin`) is an ESP32 image
   configured for **8 MB flash, 80 MHz, DIO**. It initialises flash/clock,
   reads the partition table and the OTA metadata.
3. **OTA selection** (`otadata`):
   * sector 0: `ota_seq = 10`, state `VALID`
   * sector 1: `ota_seq = 11`, state `VALID`
   The bootloader picks the valid entry with the highest sequence number. The
   selection formula is `(ota_seq - 1) % number_of_app_slots`; with two slots,
   `(11 - 1) % 2 = 0`, so it boots **`ota_0` / `app0` at `0x10000`**.
   `app1` is the previous OTA image and is still valid.
4. **Application image** at `0x10000` is a plain ESP32 app image: 5 loadable
   segments, entry point `0x40083c08`, checksum `0xDB` and a valid appended
   SHA-256. Its app descriptor says:
   * project `arduino-lib-builder`
   * version `esp-idf: v4.4.6 3572900934` (the Arduino core build string)
   * build time `Oct  4 2023 16:50:20`
   * ESP-IDF `v4.4.6-dirty`
   * ELF SHA-256 `a4c46e2c…`
5. `app_main()` starts the Arduino runtime (`initArduino`, `setup()`, `loop()`)
   and the application tasks.

### Application segments (app0)

| # | Load address | Size | Region | What it is |
|---:|---:|---:|---|---|
| 0 | `0x3F400020` | `0xA0418` | DROM | constants, strings, web assets, app descriptor |
| 1 | `0x3FFBDB60` | `0x6470` | DRAM | initialised data / BSS-adjacent data |
| 2 | `0x40080000` | `0x9760` | IRAM | code and data that must run from IRAM |
| 3 | `0x400D0020` | `0xE1B54` | IROM | the main application code |
| 4 | `0x40089760` | `0xBD70` | IRAM | more IRAM code |

The app header itself advertises **4 MB / 40 MHz**, which is the Arduino build
default; the installed bootloader is configured for the actual 8 MB / 80 MHz
part and its settings win. This sort of mismatch is normal for Arduino builds.

Both app slots contain a valid image of the same app version and build date.
`app1` is slightly smaller/differently laid out (rebuilt), and is not the
currently selected slot.

**A previous V1.0.8 build is still visible in the unused tail of `app0`.**
The current image ends at `0x19D910`; the slot runs to `0x1F0000`, and at
`0x1B9640` there is a second copy of the application strings ending in
`V1.0.8`. OTA writes only the bytes of the new image and does not erase the
rest of the slot, so the tail of the older image survived. The current,
reachable app is V1.0.9; V1.0.8 is a partial forensic remnant, not a bootable
image.

---

## 4. What the firmware does

The application is a **Wi-Fi “Nixie tube” style clock / weather display** with
a colour TFT, addressable RGB LEDs, a temperature/humidity readout, an alarm,
a web configuration UI, BLE, and OTA updates.

### Display and graphics

* The nixie digit artwork is a **480 × 160 strip made of six 80 × 160 tiles**:
  * `littlefs/start.jpg` is exactly **480 × 160** (the boot/splash image, six
    glowing “nixie” digits).
  * `littlefs/jpg/modeX_Y.jpg` are **80 × 160** — theme `X`, digit `Y`.
  * This is the digit row of the UI. The panel is likely a 480 × 320 TFT (a
    common 3.5-inch size) with the nixie row in the upper half and the
    time/date/temperature or animation area below, but the exact panel model is
    not stored in strings, so 480 × 320 is an inference rather than a measured
    value.
* There are **11 theme image sets on disk** (`mode0` … `mode10`, 10 digit
  images each). The web UI lists `theme1` … `theme9` plus `custom`; the
  `mode10` set is the custom slot filled by the photo-upload page (`mode0` may
  be an unused/default set).
* Six **80 × 80 GIF** animations (`/gif/0.gif` … `/gif/5.gif`) are decoded by an
  AnimatedGIF-style decoder. The web UI lists `gif0` … `gif4` plus `custom`
  (the custom choice corresponds to the sixth file or an uploaded replacement).
* Libraries visible in the binary: **TFT_eSPI** (display driver), **LVGL**
  (on-device menus), JPEG/GIF decoders, and PSRAM image buffers
  (`CRITICAL ERROR: Failed to allocate PSRAM for image %d`).

### Main features (from the web UI, strings and settings)

| Feature | Behaviour |
|---|---|
| Clock | Time, date, 12/24-hour mode, MM/DD or DD/MM. Time is set through the web page (`/year`, `/month`, `/day`, `/Hour`, `/minute`, `/second`) and kept in the ESP32 RTC. No NTP client is evident in this build. |
| Weather/environment | Temperature in °C/°F and relative humidity are displayed (`Temperature in Celsius/Fahrenheit`, `Relative Humidity`). The exact sensor part cannot be identified from static strings — its driver is statically linked. |
| Themes | 10 built-in nixie digit sets plus a custom set; selected with `/themeselect`. |
| Animations | Six GIF files (five built-in choices plus a custom/uploaded slot); selected with `/giflist`. |
| Alarm | On/off, hour/minute, repeat; `AlarmClock` menu and alarm settings. The Arduino `Tone` library and `keysound` setting indicate a buzzer for key sounds/alarm. |
| Night mode | On/off with start/stop time and a separate night brightness. |
| Screen brightness | PWM dimming via `/updateLEDBrightness` (LEDC). |
| RGB LEDs | WS2812 LEDs: modes Off / Static / Breath / Rainbow, colour picker, brightness and speed (`/Ws2812`, `/Ws2812Speed`, `/sendColor0`). The binary contains the large FastLED-style effect/palette list (Larson Scanner, TwinkleFOX, Circus Combustus, etc.), so more effects exist internally than the simplified web UI exposes. |
| On-device menu | LVGL menu with `Time`, `Light`, `AlarmClock`, `theme`, `Animation` pages, driven by buttons (`menu`, `up/down/enter func_index`, `EXIT`). |
| Web UI | Async web server (AsyncTCP/AsyncWebServer) serving files from LittleFS: `index.html`, `indexwifi.html`, `indexkey.html`, `photo-setting.html`, `javascript.js`, `style.css`. |
| Wi-Fi setup | The unit starts an open AP named `HG6`. The filesystem includes a Wi-Fi setup page (`indexwifi.html`) with scan/connect forms, but the binary does not contain the page's `/scanwifi` or `/connect` route strings, so that page may be a leftover/shared asset or handled by a Wi-Fi provisioning library. The AP-mode configuration itself is clearly present in NVS. |
| BLE | NimBLE-Arduino GATT server with notification/indication callbacks (`Sending notification to clients`, `Client ID`, `Subscribed to …`). Likely used by a phone app for setup/status; the service UUIDs are built at runtime and are not stored as printable strings. |
| OTA | `/update_ota` upload endpoint. The uploaded filename must contain `HG6`, otherwise the update is rejected (`Error: Filename must contain 'HG6'`). It writes the inactive OTA slot, then reboots. |
| Licensing | `indexkey.html` asks for MAC + licence and posts to `/submit`; the firmware prints `Device Key:`. The string `active_hg6` suggests an activation flag. This is an application-level licence check, not a hardware security feature. |

### Web server routes seen in the app

`/home`, `/submit`, `/display`, `/themeselect`, `/giflist`, `/year`, `/month`,
`/day`, `/Hour`, `/minute`, `/second`, `/switch12_24`, `/timefromt`,
`/Celsius`, `/Alarmopen`, `/alarmhour`, `/alarmminute`, `/lightmode`,
`/Ws2812`, `/Ws2812Speed`, `/updateLEDBrightness`, `/sendColor0`, `/Nightmode`,
`/starttimeh`, `/starttimem`, `/stoptimeh`, `/stoptimem`, `/NightBrightness`,
`/upload`, `/Uploadgif`, `/update_ota`, `/photo-setting`, `/start.jpg`,
`/jpg/…`, `/gif/…`, `/style.css`, `/javascript.js`, `/littlefs`, `/startup`,
`/ledc`.

The bundled JavaScript and `indexwifi.html` reference a few fields/routes that
this binary does not contain (`/scanwifi`, `/connect`, `/updateCity`,
`/post-timezone-offset`, `openweathermapKey`, `ntp`). Those assets appear to be
shared with a newer/related firmware; on this build the implemented routes are
the list above. The `indexkey.html` licence page, by contrast, uses `/home` and
`/submit`, which *are* present. This drift is consistent with OTA updating only
the app partition: the LittleFS web assets can be older than the V1.0.9 app
(and the stale V1.0.8 app tail shows this slot has seen an older build).

---

## 5. LittleFS contents

The 4 MiB partition is formatted LittleFS with 4096-byte blocks and 1024 blocks.
It contains **123 files / 1,417,275 bytes** (about 1.4 MiB used, ~2.7 MiB free).

| Directory | Files | Notes |
|---|---:|---|
| `/html` | 6 | `index.html`, `indexwifi.html`, `indexkey.html`, `photo-setting.html`, `javascript.js`, `style.css` |
| `/jpg` | 110 | `mode0_0.jpg` … `mode10_9.jpg`, 80 × 160 each |
| `/gif` | 6 | `0.gif` … `5.gif`, 80 × 80 each |
| `/` | 1 | `start.jpg`, 480 × 160 splash |

`littlefs/manifest.json` lists every file with its size and SHA-256.
`previews/themes_contact_sheet.png` shows all theme/digit images, and
`previews/gifs_contact_sheet.png` shows the first frames of the six animations.

Uploading a new image or GIF overwrites files in `/jpg` or `/gif`; OTA updates
do not touch LittleFS.

---

## 6. NVS contents

NVS is 16 KiB, four 4 KiB pages. Page 0 is erased; page 1 is full (sequence 76)
and holds the PHY calibration and `opmode`; page 2 is a full but empty page;
page 3 is the active page (sequence 78).

Namespaces: `eeprom` (1), `misc` (2), `nvs.net80211` (3), `phy` (4).

Key findings:

* **`nvs.net80211`**
  * `opmode = 2` → Wi-Fi **AP mode**.
  * `ap.ssid` blob (36 bytes): a 32-bit length (`3`) followed by the 32-byte SSID
    buffer containing **`HG6`** — so the setup AP is **`HG6`**.
  * `ap.authmode = 0` → **open** authentication; `ap.passwd` is 65 zero bytes
    → **no password**.
  * `ap.chan = 1`, `ap.max.conn = 4`, `bcn.interval = 100`, `ap.hidden = 0`.
  * There are **no station (STA) SSID/password keys** in NVS. This unit has not
    been configured for a home network (or the credentials live only in the
    opaque EEPROM blob).
* **`phy`** — `cal_version = 4771`, `cal_data` (1904 bytes), `cal_mac` (6 bytes).
  This is normal RF calibration data; keep it if you clone the flash.
* **`eeprom`** — a 512-byte blob named `eeprom`, used by the Arduino EEPROM
  emulation library. It is the application's persistent settings area. The
  payload starts `01 07 01 00 00 01 00 16 1a 03 51 5d b0 ff 98 2a …` and is
  mostly `0xFF` after the first ~40 bytes. It is treated as opaque binary
  settings here; the activation/licence state may be encoded in it.

The full decode is in `nvs/nvs_report.txt` and `nvs/nvs.json`; blob payloads are
in `nvs/blobs/`. All blob CRCs validate, so the NVS data was extracted intact.

---

## 7. OTA, licensing and security observations

* **Dual OTA slots** with `otadata` and rollback state: the running slot is
  `app0` (`ota_0`), the other slot holds a valid previous image.
* **OTA is not cryptographically authenticated by the upload path**: the only
  check visible is that the filename contains `HG6`. The image itself is
  checksum/SHA-256 validated by the bootloader, but that only detects
  corruption, not authorship. Anyone who can reach the web UI can attempt to
  flash an arbitrary ESP32 image named `…HG6…`.
* **No secure-boot signature block is present** in the bootloader or app
  images, and the flash contents show no evidence of flash encryption. eFuse
  state cannot be read from this dump, so this is an observation about the
  flash contents, not a guarantee about the chip's eFuses.
* **NVS is not encrypted**: the namespace names, keys and values are readable.
* **The setup AP is open** (`HG6`, no password), so anyone nearby can connect
  and reach the configuration web server while the device is in setup mode.
* The licence/activation check (`/submit`, `Device Key`, `active_hg6`) is
  application-level; its strength cannot be judged from strings alone, but it
  is not tied to secure boot.
* Treat this dump as sensitive: it contains device-specific RF calibration,
  settings and possibly licence/activation data.

---

## 8. Reproducing the extraction

If you have another identical dump:

```bash
# read the whole flash from a device (adjust port)
esptool --chip esp32 -p /dev/ttyUSB0 read_flash 0 0x800000 dump.bin

# cut out the partitions (offsets/sizes from flash_layout.csv)
python3 tools/esp_image_parse.py partitions/03_app0_0x010000.bin app0
python3 tools/nvs_extract.py partitions/00_nvs_0x009000.bin nvs
python3 tools/littlefs_extract.py partitions/05_spiffs_0x400000.bin littlefs
```

To restore this exact image to a device:

```bash
esptool --chip esp32 -p /dev/ttyUSB0 write_flash 0x0 /home/ics/8Mb.bin
```

or write the pieces individually (this is what the layout means):

```bash
esptool --chip esp32 -p /dev/ttyUSB0 write_flash \
  0x1000  partitions/00_bootloader_0x001000.bin \
  0x8000  partitions/partition-table-0x008000.bin \
  0x9000  partitions/00_nvs_0x009000.bin \
  0xD000  partitions/01_otadata_0x00d000.bin \
  0xF000  partitions/02_phy_init_0x00f000.bin \
  0x10000 partitions/03_app0_0x010000.bin \
  0x200000 partitions/04_app1_0x200000.bin \
  0x400000 partitions/05_spiffs_0x400000.bin
```

A full-chip write at `0x0` is the safest restore because it also writes the
bootloader, partition table and any bytes outside the partitions.

---

## 9. Caveats / things that cannot be determined statically

* The exact **display panel** model and **temperature/humidity sensor** part are
  not named in strings; the 480 × 160 digit artwork and the sensor readout are
  strong evidence for the layout/function, but not for the exact hardware part
  numbers or the full panel resolution.
* The exact **BLE GATT service/characteristic UUIDs** are generated at runtime
  and are not printable strings in the image.
* The **EEPROM blob** is opaque; a full decode would require reversing the
  application's settings structure (or running the firmware and reading the
  values through its UI).
* The two app slots are both valid and nearly the same V1.0.9 build; `app1` is
  simply the non-selected previous OTA image.
* The web assets contain JS for features (NTP, OpenWeatherMap) that this binary
  does not implement; they are likely shared with another firmware revision.
