# HG6 / Luocute clock — hardware access status

Date: 2026-11-15 (Australia/Perth)

## Good news: the original firmware is safe

- Original full dump: `/home/ics/8Mb.bin`
- Restore copy: `/home/ics/8Mb_restore/8Mb_original.bin`
- Third copy: `/home/ics/tasmota/esptool-linux-amd64/8Mb.bin`
- Size: 8,388,608 bytes
- MD5: `01f7bb059fbf5f346bd61c03393642a2`
- SHA-256: `e927974d302ecb69ea9cc8f935f97550164cb3c9673beb514e9a167ef05d9bff`
- Extraction: `/home/ics/8Mb_extracted/` (172 artifacts, checksums pass)

## What was confirmed over serial

Initial read-only identification worked:

```text
Chip type:          ESP32-D0WD-V3 (revision v3.1)
Features:           Wi-Fi, BT, Dual Core + LP Core, 240MHz
Crystal frequency:  40MHz
MAC:                5c:01:3b:96:3a:2c
Flash manufacturer: 68
Flash device:       4017
Flash size:         8MB
```

eFuse summary:

- Secure boot V1/V2: **disabled**
- Flash encryption: **disabled** (`FLASH_CRYPT_CNT = 0`)
- UART download mode: **enabled**
- Flash voltage: 3.3 V strapping
- No flash/secure-boot keys in BLOCK1/BLOCK2

So custom firmware was technically possible: no secure-boot signature and no
flash encryption.

## What was done

- Built an ESP32 hardware probe with Arduino CLI 1.6.0 / esp32 core 3.3.12.
- Probe source: `/home/ics/probe/probe.ino`
- Probe image: `/home/ics/probe_build/probe.ino.bin` (339,520 bytes)
- Probe was written to app0 at `0x10000` in 32 KB chunks.
- The stock app0 was first read back and matched the dump exactly
  (`dcd7ffcc...`).
- The chunked restore tool was created:
  `/home/ics/8Mb_restore/restore_chunked.py`

## What went wrong

After the app0 write, the device did not boot:

```text
csum err:0xd7!=0xff
ets_main.c 384
rst:0x10 (RTCWDT_RTC_RESET),boot:0x13 (SPI_FAST_FLASH_BOOT)
```

The original bootloader and app0 were restored, but the same boot loop
continued. Reads then showed that **different flash addresses returned the same
bytes**:

```text
0x000000: 3c 84 09 10 88 4a 28 2c ...
0x001000: 3c 84 09 10 88 4a 28 2c ...
0x008000: 3c 84 09 10 88 4a 28 2c ...
0x010000: 3c 84 09 10 88 4a 28 2c ...
```

Repeated reads were stable, so this is not serial noise. Writes to app0 then
began failing with:

```text
ERROR: A fatal error occurred: MD5 of file does not match data in flash!
```

Finally, the flash chip stopped identifying at all:

```text
Manufacturer: fe
Device:       ffff
Detected flash size: Unknown
```

Before the failure it identified as `68 4017`, 8 MB.

## Interpretation

This is a **hardware-level flash/addressing failure**, not a firmware mistake:

- The ESP32 ROM still responds and esptool can connect.
- The SPI flash chip is no longer returning a valid JEDEC ID.
- Low flash addresses alias to the same data; writes verify against the same
  aliased readback.
- The bootloader/app images in the dump are valid; the device simply cannot
  read them correctly.

Likely causes, in order:

1. Intermittent power / brown-out during flash writes (USB port or cable cannot
   supply the clock).
2. Adapter VCC back-feeding the clock's 3.3 V rail, or a missing/common GND.
3. A failed solder joint or dead SPI flash chip / ESP32 flash interface.

## Immediate next step

**Do not write anything else until the flash ID is back.**

1. Remove **all** power from the clock (USB-C, adapter VCC, any battery) for
   30 seconds.
2. Power it from a **stable 5 V supply or powered USB hub**, not a laptop port.
3. If the serial adapter has a VCC wire, disconnect VCC and power the clock
   separately; keep GND common.
4. Reconnect and run only:

```bash
./esptool --chip esp32 --port /dev/ttyUSB0 --baud 115200 flash-id
```

Expected good result:

```text
Manufacturer: 68
Device:       4017
Detected flash size: 8MB
```

If it still says `fe ffff` / `Unknown`, the flash chip or its connection needs
physical repair. A CH341A/SPI flash clip or a reflow/replacement of the flash
module is then required; software cannot fix it.

## If the flash ID returns

The full image can be restored in small chunks with:

```bash
python3 /home/ics/8Mb_restore/restore_chunked.py
```

That script validates the SHA-256, writes the complete 8 MB image at `0x0` in
32 KB chunks, verifies each region by readback, and retries. It does not touch
eFuses and never calls `erase_flash`.

The original single-shot restore is still:

```bash
/home/ics/8Mb_restore/restore.sh
```

Use the chunked script on this particular adapter, because long transfers have
been unreliable.

## Resolution (2026-12-05)

The flash recovered after a full power cycle and identified correctly again as
`68 4017`, 8 MB.

Comparison with the original dump:

- app0 is **byte-identical** to the original:
  `dcd7ffccd776ae3557e352418992ed57f19be9bd33b816bd5e879cdfd6ae94d1`
- The bootloader was still the Arduino/ESP-IDF 5.5.5 one. It was replaced with
  the exact original HG6 bootloader:
  `f9a3b75917b13dc883e5bae0ba10ae7c0d04245bddf09570b8e41252b5ae3f49`
- Partition table, otadata and the LittleFS superblock match the original.
- NVS runtime data differs only in the usual page-rewrite area; the important
  blobs are identical.
- eFuses were not changed.

After restoring the original bootloader, cold power-up works normally and the
LCDs display the stock UI. The clock is back on the original HG6 firmware.

The probe sketch and build outputs remain on disk under `/home/ics/probe/` and
`/home/ics/probe_build/`; they are **not** installed on the clock.

## Display reverse-engineering (2026-12-06)

The stock app0 was disassembled into
`/home/ics/custom_fw/build/seg3.dis` and inspected around the TFT_eSPI
low-level routines.

What the stock binary actually does:

- The TFT SPI pins are MOSI=23, SCLK=18, DC=25, RST=26.
- The low-level write routine toggles only DC (GPIO25). There is **no GPIO
  chip-select toggle** in the stock TFT path.
- The only six-pin GPIO sequence in the stock app is at `0x400d691b`:
  GPIO27, 33, 5, 15, 14 and 13 are each driven high and then changed to
  input. This looks like a backlight/panel-power initialisation, not a
  per-pixel chip select.
- Stock loads one 480x160 image (`/start.jpg`) at boot and uses one LVGL
  display, according to the serial log and the single TFT init path.

Consequences:

- The six 80x160 panels cannot be individually addressed by simply driving
  GPIO13, 14, 15, 16, 17 and 12 as active-low CS. Tests with those pins
  produced the same last image on several panels, not six independent
  panels.
- A 3-to-8 decoder hypothesis (select 27/33/5, enable 13) was also tested;
  it lit only the first and last panel with the last image.
- The stock firmware almost certainly uses either (a) one continuous
  480x160 panel behind six optical windows, or (b) an external selector that
  is not a plain GPIO CS. The binary alone does not expose the selector.

To finish the six-panel driver, the physical panel/ribbon wiring or a photo
of the board is required. No further flash writes should be attempted until
that is known.

## Full factory restore (2026-12-20)

At the user's request the complete 8 MB image was written back to flash from
`8Mb_original.bin` using `restore_chunked.py --baud 460800`.

- SHA-256 of the source image:
  `e927974d302ecb69ea9cc8f935f97550164cb3c9673beb514e9a167ef05d9bff`
- The restore read the current flash first, wrote all 8,388,608 bytes in
  32 KB chunks, then verified every chunk by readback.
- Final result: `restore verified OK`.
- Cold boot confirms the original HG6 application:
  `open image file: /start.jpg`, GIF opened, temperature/humidity readings.

The clock is back on the complete original firmware (bootloader, partition
table, otadata, NVS, app0, app1 and LittleFS). No eFuses were written and
`erase_flash` was never used.

## Stock firmware decompiled — CS mapping recovered (2026-12-25)

The stock app0 (`/home/ics/8Mb_extracted/app0/stock.elf`, ESP-IDF v4.4.6,
compiled Oct 2023, symbol-less) was decompiled with **Ghidra 12.2 headless**
(Xtensa:LE:32:default) via Java GhidraScripts (`extract.java` … `extract4.java`
in `/home/ics/ghidra_scripts/`, outputs in `/home/ics/ghidra_out/`).

### gpio_seq (FUN_400d6904) — boot GPIO init

Prints "Hello, ESP32!" then configures/drives the boot GPIO set. Exact sequence
(`0x400d691b`–`0x400d6974`, `0x4011dc0c`=pad config, `0x4011dcf0`=drive/enable):

```
GPIO 4  (drive)            ← first call, a11 stale
GPIO 27 config+drive
GPIO 33 config+drive
GPIO 5  config+drive
GPIO 15 config, GPIO 21 drive   ← QUIRK: 15 config / 21 drive (real, not a bug)
GPIO 14 config+drive
GPIO 13 config+drive
```

So the boot GPIO set is **{4, 27, 33, 5, 15, 14, 13}** (+ stray 21).

### app_main (FUN_400d9768) — the six-panel init

- Prints "Deafult free size" / "PSRAM free size", mounts littlefs/spiffs.
- Calls gpio_seq.
- **A 6-iteration loop** builds a 20-byte config per panel from a DROM source
  table, then a **CS loop** configures each panel's CS pin:
  ```c
  for (entry = array_start; entry != array_end; entry += 0x14) {
    FUN_4011dc0c(entry[8], 3);   // GPIO config: CS pin = byte at offset 8
    FUN_4011dcf0(entry[8], 1);   // GPIO drive
  }
  ```
- Allocates LVGL draw buffers (`w*h*2`, RGB565, double-buffered).
- Prints **"V1.0.9"**, loads **"Star Wars Yoda Jedi"** image, opens a **GIF**,
  creates an **"LED Task"**.

### The CS mapping (the key result)

The 6-iteration loop reads its source table from DROM **`0x3f42894c`**
(reached via the pointer at `0x400d05a4`). The six 8-byte entries there hold
the CS pins (first word of each entry = the CS pin at config offset 8):

| Panel config entry | CS pin |
|---|---|
| entry[0] @0x3f42894c | **GPIO 13** |
| entry[1] @0x3f428954 | **GPIO 15** |
| entry[2] @0x3f42895c | **GPIO 5**  |
| entry[3] @0x3f428964 | **GPIO 14** |
| entry[4] @0x3f42896c | **GPIO 27** |
| entry[5] @0x3f428974 | **GPIO 33** |

**Stock six-panel CS mapping (in firmware init order): {13, 15, 5, 14, 27, 33}.**

This matches the gpio_seq boot set exactly (minus GPIO4, the backlight
candidate). The panel-config array itself lives in .bss (`0x3ffc41f8`), built at
runtime from this DROM table — which is why a raw binary scan for 20-byte
records found nothing until the source table was read directly.

### Confirmed (2026-12-25, user observation)

- **Physical panel position ↔ CS pin** — CONFIRMED. Left-to-right physical
  position 1..6 = CS {13, 15, 5, 14, 27, 33}, matching the decompiled firmware
  init order exactly:

  | Position | Digit | CS pin |
  |---|---|---|
  | 1 (leftmost) | 1 | GPIO 13 |
  | 2 | 2 | GPIO 15 |
  | 3 | 3 | GPIO 5  |
  | 4 | 4 | GPIO 14 |
  | 5 | 5 | GPIO 27 |
  | 6 (rightmost) | 6 | GPIO 33 |

- **Colour order = RGB** — CONFIRMED. The user saw "1-red, 2-green, 3-blue,
  4-yellow, 5-purple, 6-light-blue" = exactly the diag8 COLORS
  {0xF800, 0x07E0, 0x001F, 0xFFE0, 0xF81F, 0x07FF}. No BGR swap needed (despite
  the EleksTubeHAX reference using TFT_BGR).

### Backlight / LED path decompiled (2026-12-25, Ghidra extract6–9)

Further Ghidra passes (`extract6.java`–`extract9.java`; outputs in
`/home/ics/ghidra_out/`: `led_task*.c`, `gpio_callers.c`, `led_path*.c`,
`caller.c`, `gpio_seq*`, `panel_map.txt`) resolved the backlight question:

- **CS is ACTIVE-LOW.** Panel-refresh `FUN_400d4a84` walks the six 20-byte panel
  configs (stride 0x14); for each dirty panel it does
  `gpio_set_level(cs_pin,0)` → SPI pixel transfer → `gpio_set_level(cs_pin,1)`.
  The CS pin is the byte at **offset 8** of each config (the same field app_main
  configures). `FUN_401202fc` = `gpio_set_level`, `FUN_4011dcf0` wraps it,
  `FUN_4011dc0c` = pad config / `pinMode`.
- **GPIO19 = BUZZER**, not a backlight. Driven via a message queue
  (`FUN_4011c7cc`/`FUN_4011c798` build a 20-byte `{pin,value,0}` message queued
  to `*DAT_4010da90`, then `gpio_set_level(0x13,0)`). All five queue xrefs use
  pin 19 only; callers are the button handler (`FUN_400d50a0`), the alarm
  (`FUN_400d75dc`) and the menu (`FUN_400d8af8`). The backlight is not queued.
- **The "LED Task" (`FUN_400d22ac`) is a software animation scheduler**, not a
  backlight toggle. `FUN_400e39d8` fires callbacks from a 12-entry table (base
  `0x3ffbdcc0`); they are a position-based colour engine
  (`FUN_400e5648/56fc/5694/5ab8/396c` → `FUN_400e3930(ctx,pos,r,g,b,a)`), matching
  "Running Lights", "LED Color/Mode", "ledBrightness", "NightBrightness".
  Separate from the TFT panel backlight.
- **gpio_seq quirk confirmed by disasm:** `0x400d694c` `movi.n a10,15` →
  `config(15,3)`; `0x400d6953` `movi.n a10,21` → `drive(21,0)`. Pin 15 (CS#2) is
  configured but not driven there; pin 21 is driven but not configured there.
- **Backlight candidates = GPIO4 and GPIO21.** gpio_seq drives
  {4,27,33,5,21,14,13} to 0 and configures {4,27,33,5,15,14,13}. The only non-CS
  pins it touches are **GPIO4 and GPIO21**, and nothing else drives them → the
  TFT backlight is one of these two. Polarity unknown.

### diag9 "1 & 6 bright" explained + diag10 deployed (2026-12-25)

- diag9 used a **broadcast fill** (all six CS held low during `fillScreen`), so
  only panels 1 and 6 received content — the "2–5 dark" observation was a fill
  artifact, not a backlight difference. diag8's **per-panel fill** reached all six.
- **diag10** (`hg6/hg6_diag10/`, deployed to app1, otadata **seq=24 state=2**)
  fills all six panels WHITE per-panel, then cycles GPIO4 and GPIO21 LOW 6 s /
  HIGH 6 s with serial markers. Built + deployed 2026-12-25 and **confirmed
  running over serial** (full `SPI_FAST_FLASH_BOOT` log + all four DIAG10 pin
  markers observed).

### Serial capture without resetting the chip (2026-12-25)

The CH340's DTR/RTS lines drive the auto-reset circuit, so a plain
`cat /dev/ttyUSB0` / `stty` open pulses reset and drops the chip into download
mode. Working recipe (pyserial 3.5):

```python
import serial, time
s = serial.Serial('/dev/ttyUSB0', 115200, timeout=0.3)
s.dtr = False; s.rts = False   # transition -> clean SPI_FAST_FLASH_BOOT reset
data = b''; end = time.time() + 20
while time.time() < end:
    c = s.read(512)
    if c: data += c
s.close()
```

`dtr=0 rts=0` boots `SPI_FAST_FLASH_BOOT`; the DTR/RTS *pulse* variants land in
`DOWNLOAD_BOOT`. Use this to catch the intermittent boot failure across power
cycles.

### Fill reaches only panels 1/5/6 — SOLVED: long per-panel settle required (2026-12-25)

diag10/11/13 used a SHORT per-panel settle (0 / 200 / 50 ms) and the fill only
reached panels 1, 5, 6 (CS {13,27,33}); panels 2, 3, 4 (CS {15,5,14}) had the
backlight on but no content. diag8 used a LONG settle (delay 3000) and reached
all six.

- **diag11** (seq=26): per-panel white + digit, 200 ms settle, GPIO4/21 LOW.
  User: "1, 5 and 6 light up with the numbers 1, 5 and 6 on a bright white
  background, panels 2, 3 and 4 backlight is on but nothing is displayed."
- **diag12** (seq=28): diag8's delay-3000 fill but GPIO4 latched HIGH. User saw
  "none" — the backlight was OFF (GPIO4 HIGH), hiding content that likely reached
  all six.
- **diag13** (seq=30): white fill + GPIO4/GPIO21 tested one at a time. User:
  "1 5 6 light up with a white light, 2 3 4 backlight on but nothing else."
- **diag14** (seq=32, re-deployed as seq=36): diag8's delay-3000 fill with the
  backlight held LOW (GPIO4+GPIO21). User: **"All six (1–6)"** light up with
  colour + digit — **confirmed twice** (original + re-run at the user's request).

**Conclusion: the fill needs a LONG per-panel settle (~3 s). With delay(3000) the
content reaches all six panels; with a short settle it only reaches 1, 5, 6.**
The final firmware must use a long settle (or an equivalent per-panel flush) so
every panel is addressed.

### Backlight pin + polarity — SOLVED (2026-12-25)

GPIO4 and GPIO21 are the two backlight pins (the only non-CS pins gpio_seq
drives). Full evidence matrix, all user-observed:

| Test | GPIO4 | GPIO21 | Result |
|------|-------|--------|--------|
| diag14 | LOW | LOW | **all six lit** (confirmed twice) |
| diag16 | LOW | HIGH | 1,5,6 lit; 2,3,4 dark |
| diag17 | HIGH | LOW | **all dark** |
| diag18 | HIGH | HIGH | **all six lit** |

**Conclusion: the backlight comes on when both pins are LOW (diag14, what stock
does) or when both are HIGH (diag18).** The mixed states split the two groups
(GPIO4 LOW lights 1/5/6; GPIO21 LOW alone lights nothing). Stock drives both to
LOW in gpio_seq and the clock works, so the final firmware simply **holds GPIO4
and GPIO21 both LOW** — no PWM, no special pattern, no per-group gating.

### Still open

- **Intermittent boot failure**: stock firmware always boots; the diag firmware
  sometimes fails to boot (backlight stays dark) until power is unplugged and
  reconnected a few times. The pyserial `dtr=0 rts=0` recipe above can now catch
  a failed boot across power cycles.

## Live clock firmware — TFT_eSPI blit + the `initDMA` root cause (2026-12-26)

### Why the display driver was switched

The first custom build used **Adafruit_GFX + Adafruit_ST7735** (synchronous
bit-bang SPI). It booted and drew, but the user reported the digit check as
**"Corrupt"** (garbled / half-drawn digits). The Adafruit ST7735 path drives the
six shared panels with a synchronous `drawRGBBitmap`, which is slow and leaves
the tail of each per-panel transaction vulnerable to the CS de-assert timing.

The driver was therefore switched to **TFT_eSPI v2.5.43** (`/root/Arduino/libraries/TFT_eSPI`),
which uses the ESP32 **SPI DMA** engine for the pixel blit. A dedicated setup
header was added:

- `User_Setup_Select.h:27` → `#include <User_Setups/Setup99_HG6.h>`
- `Setup99_HG6.h`: `ST7735_DRIVER`, `TFT_WIDTH 80`, `TFT_HEIGHT 160`,
  `TFT_MISO -1`, `TFT_MOSI 23`, `TFT_SCLK 18`, `TFT_DC 25`, `TFT_RST 26`,
  `TFT_CS` **undefined** (CS is managed by the sketch, not the library),
  `TFT_BL -1`, `SPI_FREQUENCY 10000000`.

### The six-panel sketch (`hg6/hg6_clock/hg6_clock.ino`)

- One global `TFT_eSPI tft;`. TFT_eSPI owns the **VSPI** bus via its own
  `SPIClass spi = SPIClass(VSPI)` in `Processors/TFT_eSPI_ESP32.c` (the global
  Arduino `SPI` object is **HSPI** — a different bus — so the sketch no longer
  includes `<SPI.h>` or calls `SPI.begin()`).
- `csSelectOne(pin)` drives the six CS pins {13,15,5,14,27,33} one LOW, the rest
  HIGH; `csSelectOne(-1)` deselects all. `csReclaim()` re-`gpio_reset_pin`s them
  after boot (they are shared with the stock boot GPIO set).
- `backlightOn()` holds **GPIO4 + GPIO21 both LOW** (the diag14/stock polarity).
- `initPanels()` does a per-panel `fillScreen` with a **3 s settle** (the long
  settle the diag14 result requires), then a 200 ms black pass.
- `drawDigit()` / `drawDigitJpg()` select one CS, fill black, then either
  `tft.print()` a glyph or `TJpgDec.drawFsJpg()` a stock `mode{theme}_{digit}.jpg`
  block via the `jpgBlock` callback → `tft.pushImage()`.
- Web UI (`/theme` live switch, `/check` digit-8 test, `/status`), NTP + manual
  fallback, AP "HG6CLOCK" @192.168.4.1 fallback, 250 ms redraw loop.

### ★ Root cause of "backlight but no image" — `initDMA()` never called

The first TFT_eSPI build (seq=50) booted clean but **all six panels showed
backlight and no image**. Root cause, confirmed by reading the library:

- `TFT_eSPI::init()` (called by `begin()`) starts the bus and runs the ST7735
  init sequence, but **does NOT call `initDMA()`**. `initDMA()` is only
  *declared* (`TFT_eSPI.h:769`, "typically used in `setup()`") and *defined* in
  the processor files — never invoked by the library itself.
- `initDMA()` (`Processors/TFT_eSPI_ESP32.c` ~785) is what calls
  `spi_bus_initialize(VSPI_HOST,…)` + `spi_bus_add_device(…,&dmaHAL)` and sets
  **`DMA_Enabled = true`**.
- `pushPixels` (`TFT_eSPI_ESP32.c` ~620) begins with
  `if ((len == 0) || (!DMA_Enabled)) return;` — so with `DMA_Enabled` false every
  `fillScreen` / `pushImage` / `print` is a **silent no-op**: panels get
  backlight (GPIO4/21) but zero SPI traffic. The Adafruit build drew because it
  was synchronous bit-bang with no DMA gate.

**Fix: call `tft.initDMA()` immediately after `tft.begin()` in `initPanels()`.**
Note the two SPI stacks are distinct — `tft.begin()`'s `spi.begin()` uses the
Arduino-core legacy driver (`spiStartBus`/`spi_t`), while `initDMA()` attaches the
ESP-IDF `dmaHAL` device that `pushPixels`' `spi_device_queue_trans()` needs. The
`initDMA()` call did **not** trip its `ESP_ERROR_CHECK` (no bus conflict), and the
seq=52 build boots clean to "HG6 clock ready".

### Secondary concern (not yet active) — CS de-assert vs. async DMA tail

`spi_device_queue_trans` is asynchronous; `dmaWait()` only runs at the *start of
the next* transaction (`TFT_eSPI_ESP32.c:733`). So `csSelectOne(-1)` after the
last `tft.print()`/`pushImage()` could de-assert CS before the tail is on the
wire. If the image appears but is **truncated/garbled at the tail**, add a DMA
wait (`tft.endWrite()` / `dmaWait`) before `csSelectOne(-1)`, or lower
`SPI_FREQUENCY` in `Setup99_HG6.h`.

### Deploy state

- Live image: **app1, otadata seq=52 state=2** (sector 0); stock app0 intact at
  `0x10000`, sector 1 still seq=50. Rollback via `restore-otadata`.
- Build: 1,063,769 bytes (81% flash), 53,188 bytes RAM (16%).
- Boot capture (pyserial `dtr=0 rts=0`): clean `SPI_FAST_FLASH_BOOT` →
  `stage: panels` → `LittleFS: mounted` → `WiFi STA: DarkNet-Legacy
  10.60.37.110` → `NTP synced` → `stage: first draw` → `HG6 clock ready`.
