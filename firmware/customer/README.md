# HG6 customer firmware (app1)

Built with `arduino-cli` for `esp32:esp32:esp32` and flashed to the **app1**
partition (0x200000); the stock firmware in app0 stays untouched as a fallback.

    /home/ics/arduino-cli compile --fqbn esp32:esp32:esp32 --build-path /home/ics/custom_fw/build \
        /home/ics/custom_fw/hg6_customer/hg6_customer.ino

## Files

| file | purpose |
|---|---|
| `hg6_customer.ino` | the firmware: 6x ST7735 panels, digit JPEGs from LittleFS, GIF sprite overlay, sensors, web server, buttons |
| `hg6_compact_ui.h` | web UI pages, each kept under ~2 KB (see note below) |
| `hg6_mqtt.h` | MQTT + Home Assistant discovery (PubSubClient) |
| `hg6_app0_css.h` | style.css extracted from the stock app0 image |

## Notes learned the hard way

* **Flash writes**: `app1_tool.py deploy --esptool /tmp/esptool_nostub.sh` (ROM
  loader). The stub flasher wedges on this USB link and produces `fe ffff` reads.
* **Never flash the Arduino bootloader** — the default 4 MB scheme rejects the
  stock 8 MB partition table. The stock bootloader from `8Mb.bin` is the right one.
* **Web responses must stay small.** The synchronous `WebServer` writes a body in
  one `write()` and ignores a short write, so on this unit's link anything above
  ~2 KB can come back as HTTP 200 with an empty body. The UI is therefore split
  into several small pages (`/`, `/disp`, `/net`, `/led`, `/mqttcfg`).
* **MQTT**: discovery is published one entity per loop pass; state on change and
  every 60 s. Credentials are kept when the form field is left blank.
