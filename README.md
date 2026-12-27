# HG6 nixie-tube clock — custom firmware

Customer firmware for the **HG6 / Luocute** six-panel nixie-tube clock
(ESP32, six ST7735 panels behind glass tubes), reverse-engineered from
the original 8 MiB flash dump.

![Customer firmware showing the time](docs/cust_redtab_crop.png)

## What it does

- Shows **HH:MM:SS** on the six panels using the stock digit artwork
  (`/jpg/mode1_*.jpg` from the clock's own LittleFS partition).
- Time source: **NTP** (Perth `AWST-8`) → DS3231 RTC → saved epoch.
  Wi-Fi SSID/password and NTP server are set from the web page
  (open AP `HG6CLOCK`, or the clock's LAN IP once connected).
- Display modes: time, temperature + humidity (SHT3x), date, GIF
  animation. Alarm, night mode, WS2812 RGB modes, buttons, stock
  web routes.
- Deploys to **app1 only** — the stock app0 stays as fallback.

## Build

See [`firmware/hg6_customer/README_BUILD.md`](firmware/hg6_customer/README_BUILD.md)
for the full build/deploy flow (Arduino IDE / CLI, ESP32 core 3.x,
TFT_eSPI, TJpg_Decoder, AnimatedGIF, Adafruit_NeoPixel). The sketch is
[`firmware/hg6_customer/hg6_customer.ino`](firmware/hg6_customer/hg6_customer.ino);
the TFT_eSPI setup is
[`firmware/hg6_customer/Setup99_HG6.h`](firmware/hg6_customer/Setup99_HG6.h).

## How the original firmware works

[`docs/HOW_IT_WORKS.md`](docs/HOW_IT_WORKS.md) is the decompiled
write-up: flash layout, boot flow, panel/CS mapping, backlight polarity,
the visible-window offset fix, and evidence grades for every fact.

## Data for other agents / reference

| Path | Contents |
|---|---|
| `data/8Mb.bin` | Original full 8 MiB flash dump (MD5 `01f7bb059fbf5f346bd61c03393642a2`) |
| `data/seg3_app0.dis` | Disassembly of app0's IROM segment (`0x400D0020`) |
| `data/app0_strings.txt`, `data/app1_strings.txt` | Strings of both app slots |
| `data/verify_bin.py` | Re-parses the dump: partition table, image headers, OTA |
| `data/littlefs_manifest.json` | All 123 LittleFS files with SHA-256 |
| `data/nvs_report.txt`, `data/otadata.txt`, `data/prior_partition_table.json` | Decoded NVS / OTA / partition table |
| `docs/HARDWARE_STATUS.md`, `docs/prior_README.md`, `docs/restore_README.md` | Earlier hardware bring-up notes |
| `firmware/diag/` | Diagnostic sketches used to pin down CS order, backlight polarity and the window offset |
| `scripts/app1_tool.py` | Verified app1-only deploy / otadata tool |
| `scripts/capture90.py`, `scripts/capture130.py` | Serial boot capture |

## Hardware notes (summary)

- ESP32-D0WD-V3, 8 MiB flash, no secure boot / flash encryption.
- Six ST7735 (NFP096B-02AF, 80×160) panels, physical position 1–6 =
  CS {13, 15, 5, 14, 27, 33}; shared SPI MOSI 23, SCLK 18, DC 25, RST 26.
- Visible window is RAM columns 24–103 — `ST7735_REDTAB160x80` in the
  TFT_eSPI setup is required (default BLACKTAB leaves a bar on the right).
- Backlight: GPIO4 LEDC PWM (inverted with I2C SDA on GPIO21) + GPIO21.
- I2C SDA 21 / SCL 22: SHT3x at `0x44`, DS3231 at `0x68`.
- WS2812 on pin 12 (6 LEDs), buzzer GPIO19, buttons 34/35/39/36.
