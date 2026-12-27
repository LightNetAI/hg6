# HG6 nixie-tube clock — how the original firmware works

Fresh verification of `hg6/8Mb.bin` (2026-12-26), building on the earlier
extractions in `prior_README.md` / `HARDWARE_STATUS.md`. Where this document
and those differ, the newer evidence is quoted and the old claim is marked.

Evidence grades used below:

- **A — in the binary**: read directly from `8Mb.bin` (partition table, image
  headers, disassembly, DROM tables, strings).
- **B — on hardware**: confirmed by the diag1…18 / hg6_clock runs logged in
  `HARDWARE_STATUS.md`.
- **C — hypothesis**: plausible, from one sketch's assumption; not yet proven
  by a serial probe. Do not bet the first build on a C.

## 1. Identity

| Item | Value | Grade |
|---|---|---|
| Chip | ESP32-D0WD-V3 rev 3.1, 240 MHz, Wi-Fi + BT, 40 MHz crystal | B |
| Flash | 8 MiB, manufacturer `0x68`, device `0x4017`, 3.3 V | B |
| eFuses | secure boot off, flash encryption off, UART download on | B |
| Dump | 8,388,608 bytes, MD5 `01f7bb059fbf5f346bd61c03393642a2`, SHA-256 `e927974d302ecb69ea9cc8f935f97550164cb3c9673beb514e9a167ef05d9bff` | A (re-checked) |
| Firmware | “Nixie” / HG6, **V1.0.9**, built 2023-10-04 16:50:20, Arduino-ESP32 / ESP-IDF **v4.4.6-dirty**, PlatformIO, project `arduino-lib-builder` | A |
| Bootloader | ESP32 image at `0x1000`, 8 MB / 80 MHz / DIO (flash-size field `0x3f`) | A |

App header quirk: both app images advertise flash-size field `0x20` (4 MB) —
the Arduino default. The installed bootloader's 8 MB setting wins; harmless.

## 2. Flash map

Partition table at `0x8000`: 6 entries × 32 B, MD5 of the 192 entry bytes
(`1cf5b2d8…`) stored at table offset +208. Verified intact.

| Label | Type/Sub | Offset | Size | Meaning |
|---|---|---|---|---|
| `nvs` | data / 0x02 | `0x9000` | 16 KiB | Wi-Fi, PHY cal, 512-byte `eeprom` settings blob |
| `otadata` | data / 0x00 | `0xD000` | 8 KiB | OTA slot selection |
| `phy_init` | data / 0x01 | `0xF000` | 4 KiB | PHY calibration |
| `app0` | app / `ota_0` (0x10) | `0x10000` | 1.94 MiB | **active** application |
| `app1` | app / `ota_1` (0x11) | `0x200000` | 1.94 MiB | previous OTA image |
| `spiffs` | data / 0x82 | `0x400000` | 4 MiB | **LittleFS** (label is historical) |

OTA: sector 0 `seq=10, state=2 (VALID)`; sector 1 `seq=11, state=2`.
Highest valid seq wins: `(11-1) % 2 = 0` → boots **app0**. Both slots are
valid V1.0.9 builds with different ELF hashes (rebuilt images). A V1.0.8
string remnant survives in the unwritten tail of app0 — OTA only overwrites
the new image's bytes, so old tails persist. Not bootable.

App segments (app0, entry `0x40083c08`): DROM `0x3F400020` (0xA0418),
DRAM `0x3FFBDB60` (0x6470), IRAM `0x40080000` (0x9760), IROM `0x400D0020`
(0xE1B54), IRAM `0x40089760` (0xBD70).

## 3. Boot flow

1. ROM bootloader → second-stage bootloader at `0x1000` (flash/clock, reads
   partition table + otadata).
2. Bootloader selects app0 as above, jumps to entry `0x40083c08`.
3. `app_main()` (`0x400D9768`, verified in `seg3_app0.dis`):
   - mounts LittleFS/spiffs, prints free-space messages;
   - `ledcSetup(15, 5000 Hz, 8-bit)` then `ledcAttachPin(4, 15)` at
     `0x400D980A–0x400D981F` — **GPIO4 is a PWM backlight, channel 15,
     5 kHz, 8-bit** (A);
   - calls `gpio_seq` (`0x400D6904`, §4);
   - builds six 20-byte panel configs from a DROM source table
     (`0x3F42894C`, 6× 8-byte entries, stride 8) into BSS `0x3FFC41F8`,
     then configures each panel's CS pin;
   - allocates LVGL double draw buffers, prints `V1.0.9`, loads
     `/start.jpg`, opens a GIF, creates the **“LED Task”** scheduler.

## 4. Display: six ST7735 panels, one shared SPI bus

This is the heart of the clock, and the part that took 18 diag builds to
nail. Current best understanding:

| Fact | Evidence |
|---|---|
| Shared SPI: MOSI=23, SCLK=18, DC=25, RST=26 | A (TFT_eSPI low-level code) + B |
| CS active-LOW, one panel selected at a time | A + B |
| **Physical position 1→6 = CS {13, 15, 5, 14, 27, 33}** | A (DROM table `0x3F42894C` decodes to exactly `13,15,5,14,27,33`) + B (user-confirmed 2026-12-25) |
| Digit artwork: `/jpg/mode{0..10}_{0..9}.jpg`, **80×160** per panel; `/start.jpg` is 480×160 splash; GIFs are 80×80 | A |
| Colour order RGB (no BGR swap) | B |
| Drivers: TFT_eSPI (DMA), LVGL, TJpgDec-style JPEG decoder, AnimatedGIF-style decoder | A |
| Panel is an 80×160 ST7735-class panel per position (not 128×160, not one 480×320 panel) | B — diag fills reached all six only per-panel; earlier `prior_firmware.ino` guess of ST7796 480×320 was wrong |

### The `gpio_seq` quirk (verified, do not “fix” it)

`0x400D6904` drives/configures, in order: GPIO **4** (drive only, `a11`
stale), **27** config+drive, **33** config+drive, **5** config+drive,
**15** config then **21** drive (config 15 / drive 21 — real, not a bug),
**14** config+drive, **13** config+drive. So the boot set is
{4, 27, 33, 5, 15, 14, 13} + stray drive of 21. The CS set is a subset of
this; 4 and 21 are the only non-CS pins touched.

### Backlight: empirical, do not over-theorise

- GPIO4 is PWM (LEDC ch 15, 5 kHz, 8-bit) — A.
- On hardware, both pins LOW lights all six; both HIGH also lights all six;
  4 LOW + 21 HIGH lights only panels 1, 5, 6; 4 HIGH + 21 LOW lights none
  (diag14/16/17/18, grade B). Stock drives both LOW at boot.
- **Working rule (measured on the camera, 2026-12-27): with GPIO21 as
  SDA (idle high) the backlight is on when GPIO4 is *low*** — LEDC duty
  200 was dim, duty 255 was dark, so the customer build writes
  `ledcDuty = 255 - brightness`. Hold both LOW during init. The
  “both HIGH also works” result is probably a second driver rail, not a
  polarity you need.
- **Visible-window offset (fixed 2026-12-27):** the NFP096B-02AF glass
  is RAM columns 24..103, not 0..79. With the default BLACKTAB the
  right 24 px were stale content (the “weird bar” down the side of
  every image) and the digit was shifted left. `ST7735_REDTAB160x80`
  (colstart 24) in Setup99 fixes it: the line-grid test then shows all
  five lines evenly across the full panel, and stock firmware (same
  offset, no bar) confirms it. Stock panels 5–6 show seconds *smaller*
  plus temperature/humidity; the customer build still shows full-size
  seconds there.
- **Caveat:** GPIO21 may also be I2C SDA (see §6). If the I2C bus is
  initialised, its idle-HIGH pull-up could dim panels 2–4. First hardware
  test of the customer firmware should check this and, if needed, move SDA.

### The long-settle lesson

Filling a panel and moving on immediately only reaches panels 1, 5, 6
(CS 13, 27, 33). The stock-style long per-panel settle (≈3 s on init/fill,
diag14) reaches all six. The customer firmware keeps the 3 s settle on
init only, plus `tft.dmaWait()` before every CS change — the DMA tail
(`spi_device_queue_trans` is asynchronous; TFT_eSPI only waits at the
*next* transaction) is the likely cause of the “corrupt / half-drawn”
digits seen with the synchronous Adafruit build.

### The `initDMA()` lesson

`TFT_eSPI::init()` never calls `initDMA()`; without it `DMA_Enabled` stays
false and `pushPixels` is a silent no-op: backlight on, zero SPI traffic.
**Always call `tft.initDMA()` immediately after `tft.begin()`.** The
global `SPI.begin()` must *not* be called — TFT_eSPI owns VSPI; the
Arduino `SPI` object is HSPI on the same pins.

## 5. What the app does (features)

From strings, the web JS, NVS and disassembly (A unless noted):

- **Clock**: time/date, 12/24 h, DD/MM vs MM/DD, manual set via web
  (`/year`, `/month`, `/day`, `/Hour`, `/minute`, `/second`) into the
  ESP32 RTC. **No NTP client in stock** — the JS mentions NTP / weather,
  but the routes aren't in this binary; those assets are shared leftovers.
- **Weather**: temperature °C/°F + relative humidity on screen. Sensor part
  not named in strings (static driver). I2C bus present.
- **Themes**: `/jpg/mode0…mode10`, web lists theme1…theme9 + custom
  (`mode10` = uploaded custom set). `/themeselect`.
- **Animations**: `/gif/0.gif…5.gif` (80×80), `/giflist`.
- **Alarm**: on/off, hour/minute, repeat, buzzer on **GPIO19** (A: five
  queue xrefs, all pin 19), `keysound` setting.
- **Night mode**: start/stop time + separate night brightness.
- **Brightness**: PWM via `/updateLEDBrightness` (LEDC, §3).
- **RGB LEDs**: WS2812, modes Off / Static / Breath / Rainbow, colour
  picker, speed (`/Ws2812`, `/Ws2812Speed`, `/sendColor0`). A large
  FastLED-style effect/palette table exists internally (Larson Scanner,
  TwinkleFOX, Circus Combustus…).
- **On-device menu**: LVGL with Time / Light / AlarmClock / theme /
  Animation pages, driven by buttons (menu / up / down / enter).
- **Web UI**: AsyncWebServer serving LittleFS (`/html/index.html`,
  `indexwifi.html`, `indexkey.html`, `photo-setting.html`,
  `javascript.js`, `style.css`). Routes include `/home`, `/submit`,
  `/display`, `/themeselect`, `/giflist`, time/date setters,
  `/switch12_24`, `/timefromt`, `/Celsius`, `/Alarmopen`, `/alarmhour`,
  `/alarmminute`, `/lightmode`, `/Ws2812*`, `/updateLEDBrightness`,
  `/sendColor0`, `/Nightmode`, `/starttimeh`, `/starttimem`,
  `/stoptimeh`, `/stoptimem`, `/NightBrightness`, `/upload`, `/Uploadgif`,
  `/update_ota`, `/photo-setting`, `/start.jpg`, `/jpg/…`, `/gif/…`,
  `/littlefs`, `/startup`, `/ledc`.
- **Wi-Fi**: NVS `opmode=2` (AP), open AP named **`HG6`**, channel 1,
  no station credentials in this dump. Provisioning page exists in
  LittleFS; `/scanwifi` / `/connect` routes are not in the binary.
- **BLE**: NimBLE GATT server (notification/indication callbacks). UUIDs
  built at runtime, not printable strings.
- **OTA**: `/update_ota` — filename must contain `HG6`, writes the inactive
  slot, reboots. No secure-boot signature, no flash encryption, NVS plain.
- **Licence**: `indexkey.html` posts MAC + key to `/submit`; `Device Key:`,
  `active_hg6` — application-level only.

## 6. Sensors, I2C, buttons — the C-grade parts

`hg6_custom` / `prior_firmware` assume: **I2C SDA=21, SCL=22; SHT3x
(temp/humidity) at `0x44`; DS3231 RTC at `0x68`; WS2812 on pin 12, 6 LEDs;
buttons 34=up, 35=down, 36=enter, 39=menu (input-only pins).** The I2C
driver and GPIO19 buzzer are confirmed in the binary. **Verified on the
clock 2026-12-26: first `hg6_customer` boot printed
`I2C: SHT3x(0x44)=1 DS3231(0x68)=1`** — SDA=21, SCL=22 and both
addresses are right, and panels 2–4 still light with the bus active.
Pin 12 (WS2812) and the button pins remain unproven by a visual check.

## 7. LittleFS contents

4 MiB, 4096-byte blocks. 123 files / 1,417,275 bytes (see
`littlefs_manifest.json`): 6 HTML/JS/CSS assets, 110 digit JPGs
(`mode0_0` … `mode10_9`, 80×160), 6 GIFs (80×80), `/start.jpg`
(480×160 splash). Uploads overwrite `/jpg` / `/gif`; OTA never touches
this partition — so a customer build can reuse the stock artwork
unchanged by mounting this partition read-only.

## 8. Customer-firmware strategy

`hg6_customer/hg6_customer.ino` (in this folder) merges the two proven
halves that were developed separately:

- **Display driver from `hg6_clock`** (proven on hardware, otadata seq 52):
  TFT_eSPI + `initDMA()` + `dmaWait()` + physical CS {13,15,5,14,27,33} +
  backlight both LOW + 3 s init settle + stock JPG digits (themes 1–9,
  text fallback).
- **Features from `hg6_custom`**: WS2812 (pin 12), buzzer (GPIO19),
  buttons, SHT3x + DS3231, display modes (time / temp+humidity / date /
  GIF), alarm, night mode, stock-compatible web GET routes, Preferences
  persistence, OTA pending-verify confirm after first frame.
- **New**: NTP (Perth, `AWST-8`, `au.pool.ntp.org`) → write DS3231 →
  saved-epoch fallback. Stock had no NTP; this is the main customer
  upgrade, and it must not overwrite the stock `app0` (build for `app1`
  only, keep `esp_ota_mark_app_valid_cancel_rollback()`).

Build notes are in `hg6_customer/README_BUILD.md`. Do not write flash
from a laptop USB port without a powered hub — the original unit's flash
once aliased to `fe ffff` after a marginal write (see `HARDWARE_STATUS.md`
§“What went wrong”); always restore with chunked 32 KiB writes + verify.
