# Building the customer firmware

**Build with arduino-esp32 2.0.17, not 3.x.**

Core 3.x (3.3.12 / IDF 5.5.5) has a regression in the synchronous `WebServer` /
`NetworkClient`: a response much over ~700 B can come back as `HTTP 200` with an
empty body and then wedges the server for minutes. Measured on this clock, on
3.3.12: 90 requests across 9 pages gave dozens of failures; the *same sources*
built with 2.0.17 gave **90/90 successes**, plus 6 concurrent requests and
1.6 KB `/log.txt` windows all fine. Core 3.x builds also link ~200 KB larger and
leave ~40 KB heap where 2.0.17 leaves ~69 KB.

Core 2.x is also the generation the stock firmware was built with (PlatformIO,
IDF 4.x - its `mbedtls_md5_*_ret` references do not exist in IDF 5).

## One-time setup (isolated data dir, keeps a 3.x install intact)

```bash
mkdir -p /root/.arduino15-2x /root/Arduino-2x
cat > /root/.arduino15-2x/arduino-cli.yaml <<'YAML'
board_manager:
  additional_urls:
    - https://espressif.github.io/arduino-esp32/package_esp32_index.json
directories:
  data: /root/.arduino15-2x
  downloads: /root/.arduino15-2x/staging
  user: /root/Arduino-2x
YAML
arduino-cli --config-file /root/.arduino15-2x/arduino-cli.yaml core update-index
arduino-cli --config-file /root/.arduino15-2x/arduino-cli.yaml core install esp32:esp32@2.0.17
```

## Build

```bash
arduino-cli --config-file /root/.arduino15-2x/arduino-cli.yaml compile \
  --fqbn esp32:esp32:esp32 \
  --libraries /root/Arduino/libraries \
  --build-path /home/ics/custom_fw/build2x \
  /home/ics/custom_fw/hg6_customer/hg6_customer.ino
# -> /home/ics/custom_fw/build2x/hg6_customer.ino.bin  (~1.03 MB, 78 %)
```

Then flash app1 (the serial logger must be stopped first - it owns /dev/ttyUSB0):

```bash
/home/ics/hg6-log.sh stop
python3 /home/ics/custom_fw/tools/app1_tool.py deploy \
    /home/ics/custom_fw/build2x/hg6_customer.ino.bin --state valid \
    --esptool /tmp/esptool_nostub.sh
/home/ics/hg6-log.sh start
```

## Portability

The only 3.x-only API the sketch used was LEDC; both call sites are behind
`#if ESP_ARDUINO_VERSION_MAJOR >= 3` so the same source builds on 2.x and 3.x:

* `ledcAttachChannel(pin, 5000, 8, 1)` / `ledcWriteChannel(1, duty)`   (3.x)
* `ledcSetup(1, 5000, 8)` + `ledcAttachPin(pin, 1)` / `ledcWrite(1, duty)`  (2.x)

## Async server

Not needed on 2.x - the synchronous server is reliable there. The
ESPAsyncWebServer port lives on the `async-webserver` branch; it compiles but
never served requests on core 3.3.12.
