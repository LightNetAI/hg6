# Original firmware restore kit — Luocute Glow Tube Clock / HG6

This directory contains a byte-for-byte backup of the clock's **entire 8 MB SPI flash**
and a script that writes it back.

The backup was taken before any modification:

| Item | Value |
|---|---|
| File | `8Mb_original.bin` |
| Size | **8,388,608 bytes** (8 MiB) |
| MD5 | `01f7bb059fbf5f346bd61c03393642a2` |
| SHA-256 | `e927974d302ecb69ea9cc8f935f97550164cb3c9673beb514e9a167ef05d9bff` |

The image includes:

| Offset | Contents |
|---|---|
| `0x001000` | ESP32 bootloader |
| `0x008000` | partition table |
| `0x009000` | NVS (Wi-Fi/AP settings, calibration, eeprom blob) |
| `0x00D000` | `otadata` (active OTA slot) |
| `0x00F000` | `phy_init` |
| `0x010000` | `app0` — original firmware |
| `0x200000` | `app1` — previous/alternate firmware |
| `0x400000` | LittleFS — web pages, themes, JPG/GIF assets |

Because the whole flash is captured, restoring it returns the clock to the exact
factory state, including settings, calibration, theme files and the OTA slot state.

## Important limits

- This restores **flash contents**. It does **not** change eFuses.
- If secure boot or flash encryption was enabled at the factory, restoring the
  original image still works because it is the original signed/encrypted image.
  A **custom** unsigned image would not boot in that case, so check first:

  ```bash
  espefuse.py --port /dev/ttyUSB0 summary
  ```

  Do **not** run any `espefuse.py burn` command.

- Restoring this image resets any settings or uploaded photos created *after*
  the backup. If you want to keep the clock's current state, the script first
  saves it as `current_state_YYYYmmdd-HHMMSS.bin`.
- An interrupted write is recoverable: put the ESP32 back in download mode and
  run the script again. The full 8 MB write covers every sector; no erase step
  is required.
- Keep at least **two copies** of `8Mb_original.bin` (e.g. this directory plus an
  external drive). A backup that exists in only one place is not a backup.

## Before you start

Install esptool if it is not already available:

```bash
python3 -m pip install --user esptool
```

On Linux, your user may need access to the serial port:

```bash
sudo usermod -aG dialout "$USER"   # log out and back in
# or, for a quick temporary test:
sudo chmod 666 /dev/ttyUSB0
```

You need a **data** USB cable, not a charge-only cable. If the clock's USB-C port
does not expose a serial port, you will need to connect to the UART pads inside
the clock (TX, RX, GND, 3V3) and hold the ESP32 in download mode.

## Check the backup without touching the clock

```bash
cd /home/ics/8Mb_restore
./restore.sh --check
```

This verifies the file size and SHA-256 and prints the exact commands it would
run. It does not open a serial port.

## Restore

```bash
cd /home/ics/8Mb_restore

# Linux
./restore.sh --port /dev/ttyUSB0

# macOS (example)
./restore.sh --port /dev/cu.usbserial-0001

# Windows (example, from Git Bash/WSL with esptool on PATH)
./restore.sh --port COM5
```

The script:

1. verifies the backup's size and SHA-256;
2. reads the clock's current 8 MB flash to `current_state_<timestamp>.bin`;
3. writes `8Mb_original.bin` at offset `0x0`;
4. reads it back with `verify_flash` and stops on any mismatch.

Typical time at 460800 baud is a few minutes. Do not unplug the clock or the USB
cable during the write. Use a stable powered USB port, not a hub that may drop
power.

### Manual restore (if you prefer not to use the script)

```bash
esptool.py --chip esp32 --port /dev/ttyUSB0 --baud 460800 \
  write_flash \
  --flash_mode dio --flash_freq 80m --flash_size 8MB \
  0x0 8Mb_original.bin

esptool.py --chip esp32 --port /dev/ttyUSB0 --baud 460800 \
  verify_flash 0x0 8Mb_original.bin
```

`esptool` v5 uses hyphens: `write-flash` and `verify-flash`. The script detects
which form your installed version supports.

## If the clock will not enter download mode

1. Hold the **BOOT** button (GPIO0) while tapping **EN/RST**, then release BOOT.
2. Try a slower baud rate: `--baud 115200`.
3. Check that TX/RX are crossed (clock TX → adapter RX, clock RX → adapter TX)
   and that GND is common.
4. If the stock firmware disables the UART or the USB-serial chip is not wired
   for auto-reset, you may need to press BOOT/EN manually for each operation.

## Development rule

Do not develop by overwriting the only copy of the original firmware. Keep
`8Mb_original.bin` read-only, work from a copy, and use the inactive `app1` slot
for test builds where possible. If a test build changes the partition table or
bootloader, restore the full image before the next experiment.

## Files in this kit

| File | Purpose |
|---|---|
| `8Mb_original.bin` | full 8 MB factory flash image |
| `SHA256SUMS`, `MD5SUMS` | checksums for the image |
| `restore.sh` | validated restore script |
| `partition_table_original.json` | decoded original partition table |
| `flash_layout_original.csv` | human-readable flash map |
