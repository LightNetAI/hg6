# HG6 customer firmware — build & deploy

## What it is

`hg6_customer.ino` — see the header comment in the sketch and
`hg6/HOW_IT_WORKS.md` for the full decompiled understanding. In short:
TFT_eSPI + DMA driver proven on hardware, stock LittleFS digit artwork,
plus NTP/DS3231, SHT3x, WS2812, buzzer, buttons, alarm, night mode, GIF
and stock-compatible web routes. Time priority: NTP > DS3231 >
saved epoch.

## Prerequisites (Arduino IDE 2.x / Arduino CLI)

- Board: **ESP32 Dev Module**, ESP32 core **3.x** (the sketch uses
  `ledcAttachChannel(pin, freq, resolution, channel)` from core 3).
  *Note:* the stock firmware was built with core 1.x / ESP-IDF v4.4.6;
  the customer build intentionally uses a modern core — it does not
  need to match the stock build.
- Libraries: **TFT_eSPI** (v2.5.43 or newer), **TJpg_Decoder**,
  **AnimatedGIF**, **Adafruit_NeoPixel**. (WiFi, WebServer, LittleFS,
  Preferences, Wire, ESP32 Arduino core — bundled.)
- TFT_eSPI setup: copy `Setup99_HG6.h` into the TFT_eSPI library's
  `User_Setups/` folder and set `User_Setup_Select.h` to
  `#include <User_Setups/Setup99_HG6.h>` (only one setup file).
- Partition scheme: **Custom** using the stock 8 MB layout
  (`nvs 0x9000/16K, otadata 0xD000/8K, phy_init 0xF000/4K,
  app0 0x10000/0x1F0000, app1 0x200000/0x1F0000, spiffs 0x400000/4M`),
  or build the `.bin` and flash it directly to `0x200000` (see below).
  Do not use the default 4 MB scheme.

## Build

```bash
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=custom \
  --build-property "build.extra_flags=-DARDUINO_PARTITION_8MB" \
  hg6_customer/hg6_customer.ino
# or in the Arduino IDE: Sketch > Upload, after selecting the board.
```

(If your custom partition CSV is named differently, set
`board_build.partitions` to it. The sketch itself never writes flash —
only the `app1` image you flash.)

## Deploy — app1 only, stock app0 stays as fallback

1. Power the clock from a **powered USB hub / 5 V supply**, not a laptop
   port. Keep the adapter VCC disconnected; GND common.
2. First run the stock clock's serial check: `esptool flash-id` must
   report manufacturer `68`, device `4017`, 8 MB. If it says `fe ffff`,
   power-cycle fully (30 s) — see `HARDWARE_STATUS.md`.
3. Flash the new image to **app1** with the existing tool (it writes
   only app1 + one otadata sector, verifies by readback, and backs up
   otadata first). Use `--state valid`: a PENDING_VERIFY entry can be
   turned ABORTED by the extra esptool reset before the app's 20 s
   panel settle finishes:

   ```bash
   python3 ~/custom_fw/tools/app1_tool.py deploy \
       ~/custom_fw/build/hg6_customer/hg6_customer.ino.bin --state valid
   ```

   (Built 2026-12-26 this way: seq 58, state 2, verified.)
4. Boot: expect on serial
   `stage: panels` → ~20 s of white/black settles → `LittleFS: mounted`
   → `I2C: SHT3x(0x44)=1 DS3231(0x68)=1` → `stage: first draw` →
   `HG6 customer firmware ready`.
5. Connect to the open AP **HG6CLOCK** (192.168.4.1) or your LAN, open
   the web page, set Wi-Fi + NTP, save.

## Wi-Fi + NTP

- **Existing network, no re-typing:** on first boot the firmware migrates
  `ssid`/`pass`/`ntp` from the `hg6clock` Preferences namespace (the
  previous hg6_clock build) into `hg6cust`. Verified 2026-12-27:
  `WiFi config: ssid='DarkNet-Legacy' …` → `WiFi STA: DarkNet-Legacy
  10.60.37.110` → `NTP synced`.
- **Web form** (`/` on the clock's IP, or `192.168.4.1` on the config
  AP `HG6CLOCK`): SSID, password, NTP server (default
  `au.pool.ntp.org`), Save and restart. Leave SSID blank for AP-only.
- **Endpoints:** `GET /wifi?ssid=X&pass=Y` (saves + restarts),
  `GET /ntp?server=HOST` (saves, syncs immediately if STA is up),
  `GET /scanwifi` (nearby networks), `GET /status` (JSON: `ssid`,
  `ntpServer`, `ip`, `ntp: synced/waiting`).
- **Fallbacks:** if STA does not join in 15 s the clock stays in
  AP+STA mode — the config AP remains up and STA keeps retrying
  (serial prints `WiFi STA: …` and syncs NTP on connect). If the
  configured NTP server times out, `au.pool.ntp.org` is tried.
  Re-sync every 6 h; every sync writes the DS3231 RTC. Timezone is
  fixed Perth `AWST-8` (no DST).

## First hardware checks (in order)

1. **All six panels** show digits (not just 1, 5, 6) — the 3 s init
   settle + `dmaWait()` should fix the old “corrupt” digits.
2. **I2C scan print**: if `SHT3x=0` and `DS3231=0`, try `0x45` for the
   sensor and re-check SDA (GPIO21 is also a backlight gate pin — if
   panels 2–4 go dark after `Wire.begin()`, SDA is not 21).
3. **Backlight dimming** via the web page / up-down buttons (GPIO4 PWM).
4. **WS2812** on pin 12 and **buzzer** on GPIO19 (alarm / button clicks).
5. **NTP**: `/status` should show `"ntp":"synced"`; DS3231 should then
   hold the right time with Wi-Fi off.

## Rollback

Re-flash the stock image (chunked 32 KiB writes + verify, as in
`HARDWARE_STATUS.md`) or simply re-select app0 in otadata. The stock
LittleFS partition is never touched by this firmware, so themes/GIFs
survive any app swap.
