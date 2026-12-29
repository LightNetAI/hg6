# ESPAsyncWebServer port — state and findings (2026-12-29)

Build (required flags):

    arduino-cli compile --fqbn esp32:esp32:esp32 \
      --build-property "compiler.cpp.extra_flags=-DCONFIG_ASYNC_TCP_STACK_SIZE=8192" \
      --build-path /home/ics/custom_fw/build hg6_customer.ino

Libraries: ESP32Async/ESPAsyncWebServer **3.13.0** + ESP32Async/AsyncTCP **3.6.1**
cloned into `/root/Arduino/libraries` (the arduino-cli registry versions are too old:
ESPAsyncWebServer 3.1.0 fails to compile against core 3.3.12's mbedTLS 3 —
`mbedtls_md5_starts_ret` no longer exists).

## What works

* the whole web layer is converted (`AsyncWebServerRequest *r`, `r->send/arg/hasArg`,
  `send(LittleFS, path, type)` for static files, `onDisconnect` for /restart)
* hardware work is deferred out of the handlers into `loop()` via `pendFlags`
  (async handlers run in the TCP task and must not touch SPI/WiFi)
* the sketch boots, WiFi/NTP/panels/animation/MQTT all run

## Blockers

1. **Default async task stack is 16 KB (`CONFIG_ASYNC_TCP_STACK_SIZE = 8192*2`) and
   `xTaskCreate` fails with it** — the largest free heap block right before
   `server.begin()` is ~32 KB but fragmented by the 76.8 KB sprite band, and the task
   creation fails silently apart from `E async_tcp begin(): failed to start task`.
   With `-DCONFIG_ASYNC_TCP_STACK_SIZE=8192` the task starts
   (`D async_tcp async_task_main(): Task 'async_tcp' started on core 1`).

2. **With the task up, the app panics within ~10 s**:

       Guru Meditation Error: Core 1 panic'ed (LoadProhibited)
       strlen <- VFSFileImpl::VFSFileImpl <- VFSImpl::exists <- fs::FS::exists
              <- TJpg_Decoder::drawFsJpg <- drawSmallDigit <- drawDisplay <- loop()

   That is the *loop* task drawing a panel digit, i.e. the same code that has run for
   hours on the synchronous build. Not yet root-caused; candidates are stack depth in
   the loop task and re-entering TJpgDec after a failed decode (the `delay(20)` retry).

3. **HTTP then hangs**: connections are accepted but never answered (`curl` times out
   instead of getting "connection refused"), so the server is listening but the event
   loop is not servicing requests.

## Conclusion

Parked. `main` keeps the synchronous `WebServer`, whose only real limitation is that a
single response larger than the socket buffer (~5.7 KB, practically ~2 KB) can lose its
body. The UI is therefore split into pages under ~1.5 KB, and large content is fetched
in small windows (`/log.txt`, the `/serial` page) which works reliably.
