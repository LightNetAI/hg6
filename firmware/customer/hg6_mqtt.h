/* MQTT + Home Assistant discovery for the HG6 clock.
 *
 * Include AFTER the sketch has defined prefs, cfg*, forceRedraw(), applyBacklight()
 * and initPanels(), and BEFORE setup() so mqttBegin()/mqttLoop() are declared.
 *
 * Topics (base topic configurable, default "hg6"):
 *   <base>/state/<key>   retained state, one per entity
 *   <base>/cmd/<key>     commands
 *   homeassistant/<component>/<base>_<key>/config   retained discovery payload
 */
#pragma once
#include <PubSubClient.h>

static WiFiClient   mqttNet;
static PubSubClient mqtt(mqttNet);

static char     mqttHost[64] = "";
static uint16_t mqttPort = 1883;
static char     mqttUser[32] = "";
static char     mqttPass[32] = "";
static char     mqttBase[24] = "hg6";
static bool     mqttHaveBroker = false;
static bool     mqttWasUp = false;
static uint32_t mqttLastTry = 0;
static uint32_t mqttLastState = 0;
static uint32_t mqttRetryMs = 15000;        // grows while the broker is unreachable
static uint16_t mqttFailCount = 0;
static int      mqttDiscNext = -1;          // -1 idle, 0..N publishing, N done

// ------------------------------------------------------------------ helpers
static void mqttPrefsLoad() {
  String h = prefs.getString("mqhost", "");
  String u = prefs.getString("mquser", "");
  String p = prefs.getString("mqpass", "");
  String b = prefs.getString("mqbase", "hg6");
  snprintf(mqttHost, sizeof(mqttHost), "%s", h.c_str());
  snprintf(mqttUser, sizeof(mqttUser), "%s", u.c_str());
  snprintf(mqttPass, sizeof(mqttPass), "%s", p.c_str());
  snprintf(mqttBase, sizeof(mqttBase), "%s", b.length() ? b.c_str() : "hg6");
  mqttPort = prefs.getUShort("mqport", 1883);
  if (mqttPort == 0) mqttPort = 1883;
  mqttHaveBroker = strlen(mqttHost) > 0;
}

static void mqttPub(const String &topic, const String &payload, bool retain) {
  if (!mqtt.connected()) return;
  mqtt.publish(topic.c_str(), (const uint8_t *)payload.c_str(), payload.length(), retain);
}
static void mqttPub(const char *key, const char *val) {
  mqttPub(String(mqttBase) + "/state/" + key, String(val), true);
}

// ------------------------------------------------------------------ options
static const char *DISP_OPTS[] = {"Only time", "Time + dashboard", "Time + digital"};
static const int   DISP_VALS[] = {0, 4, 5};
static const char *THEME_OPTS[] = {"theme1", "theme2", "theme3", "theme4", "theme5",
                                   "theme6", "theme7", "theme8", "theme9", "theme10"};
static const char *ANIM_OPTS[] = {"gif0", "gif1", "gif2", "gif3", "gif4", "gif5",
                                 "greyhound", "greyhound b", "gif8", "close"};
static const char *PASS_OPTS[] = {"2 s", "3 s", "5 s", "8 s", "12 s", "20 s"};
static const int   PASS_MS[]   = {2000, 3000, 5000, 8000, 12000, 20000};
static const char *LED_OPTS[] = {"Off", "Solid", "Breathe", "Rainbow"};

static int optIndex(const String &s, const char *const *opts, int n) {
  for (int i = 0; i < n; i++) if (s.equalsIgnoreCase(opts[i])) return i;
  return -1;
}
static int passIndexFromMs(int ms) {
  for (int i = 0; i < 6; i++) if (PASS_MS[i] == ms) return i;
  return 2;                                    // default 5 s
}
static const char *animState() {
  if (!cfgGifOn) return "close";
  int g = prefs.getUChar("gif", 1);
  if (g > 5) g = 1;
  return ANIM_OPTS[g];
}

// ------------------------------------------------------------------ state
static void mqttPublishStates() {
  if (!mqtt.connected()) return;
  char b[24];
  // Publish in the unit the clock is showing, so HA and the panels agree.
  if (!isnan(lastTempC)) {
    float tv = cfgCelsius ? lastTempC : (lastTempC * 9.0f / 5.0f + 32.0f);
    snprintf(b, sizeof(b), "%.1f", tv);
    mqttPub("temperature", b);
  }
  if (!isnan(lastHum))   { snprintf(b, sizeof(b), "%.1f", lastHum);   mqttPub("humidity", b); }
  snprintf(b, sizeof(b), "%d", (int)cfgBrightness); mqttPub("brightness", b);
  mqttPub("pass_time", PASS_OPTS[passIndexFromMs(cfgGifPassMs)]);
  int di = 1; for (int i = 0; i < 3; i++) if (DISP_VALS[i] == cfgDisplayMode) di = i;
  mqttPub("display", DISP_OPTS[di]);
  int ti = cfgTheme - 1; if (ti < 0 || ti > 9) ti = 0;
  mqttPub("theme", THEME_OPTS[ti]);
  mqttPub("animation", animState());
  mqttPub("gif_rand", cfgGifRand ? "ON" : "OFF");
  snprintf(b, sizeof(b), "%u", (unsigned)cfgGifLoops);
  mqttPub("gif_loops", b);
  snprintf(b, sizeof(b), "%u", (unsigned)(cfgGifGapMs / 1000));
  mqttPub("gif_gap", b);
  mqttPub("gif_pos", cfgGifPos == 0 ? "top" : (cfgGifPos == 1 ? "middle" : "bottom"));
  mqttPub("page", pageActive ? pageUrl.c_str() : "clock");
  mqttPub("ticker", tickerActive ? tickerText.c_str() : "off");
  if (textActive) {
    String tl = textL1 + "|" + textL2;
    mqttPub("text", tl.c_str());
  } else {
    mqttPub("text", "off");
  }
  snprintf(b, sizeof(b), "%u", (unsigned)tickerStepMs);
  mqttPub("ticker_speed", b);
  snprintf(b, sizeof(b), "%u", (unsigned)tickerSize);
  mqttPub("ticker_size", b);
  snprintf(b, sizeof(b), "#%02X%02X%02X",
           (unsigned)((tickerColour >> 11) & 0x1F) * 255 / 31,
           (unsigned)((tickerColour >> 5) & 0x3F) * 255 / 63,
           (unsigned)(tickerColour & 0x1F) * 255 / 31);
  mqttPub("ticker_colour", b);
  mqttPub("night_mode", cfgNightMode ? "ON" : "OFF");
  mqttPub("alarm", cfgAlarmOn ? "ON" : "OFF");
  mqttPub("temp_unit", cfgCelsius ? "C" : "F");
  // LED strip as a JSON-schema HA light: state + brightness + RGB colour.
  {
    char led[112];
    snprintf(led, sizeof(led),
             "{\"state\":\"%s\",\"brightness\":%u,\"color\":{\"r\":%u,\"g\":%u,\"b\":%u}}",
             cfgLedMode ? "ON" : "OFF", (unsigned)cfgLedBrightness,
             (unsigned)((cfgLedColour >> 16) & 0xFF),
             (unsigned)((cfgLedColour >> 8) & 0xFF),
             (unsigned)(cfgLedColour & 0xFF));
    mqttPub("led", led);
  }
  snprintf(b, sizeof(b), "#%06X", (unsigned)(cfgLedColour & 0xFFFFFF));
  mqttPub("led_colour", b);
  mqttPub("led_effect", LED_OPTS[cfgLedMode > 3 ? 0 : cfgLedMode]);
  snprintf(b, sizeof(b), "%u", (unsigned)cfgLedSpeed);
  mqttPub("led_speed", b);
  mqttPub("ip", (wifiSta ? WiFi.localIP().toString() : WiFi.softAPIP().toString()).c_str());
  mqttLastState = millis();
}

// ------------------------------------------------------------------ discovery
#define MQTT_DEV "\"device\":{\"identifiers\":[\"hg6clock\"],\"name\":\"HG6 Clock\"," \
                 "\"manufacturer\":\"HG6\",\"model\":\"six-panel clock\"}"

static bool mqttDiscoveryOne(int idx) {
  char topic[96], pl[640];
  String st = String(mqttBase) + "/state/";
  String cm = String(mqttBase) + "/cmd/";
  const char *uid = mqttBase;
  switch (idx) {
    case 0:
      snprintf(topic, sizeof(topic), "homeassistant/sensor/%s_temperature/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Temperature\",\"unique_id\":\"%s_temperature\","
               "\"state_topic\":\"%stemperature\",\"unit_of_measurement\":\"%s\","
               "\"device_class\":\"temperature\",\"state_class\":\"measurement\"," MQTT_DEV "}",
               // HA only accepts "\u00b0C"/"\u00b0F" for device_class temperature;
               // a bare "C" makes it reject the entity (humidity still worked).
               uid, st.c_str(), cfgCelsius ? "\\u00b0C" : "\\u00b0F");
      break;
    case 1:
      snprintf(topic, sizeof(topic), "homeassistant/sensor/%s_humidity/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Humidity\",\"unique_id\":\"%s_humidity\","
               "\"state_topic\":\"%shumidity\",\"unit_of_measurement\":\"%%\","
               "\"device_class\":\"humidity\",\"state_class\":\"measurement\"," MQTT_DEV "}",
               uid, st.c_str());
      break;
    case 2:
      snprintf(topic, sizeof(topic), "homeassistant/number/%s_brightness/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Brightness\",\"unique_id\":\"%s_brightness\","
               "\"state_topic\":\"%sbrightness\",\"command_topic\":\"%sbrightness\","
               "\"min\":8,\"max\":247,\"step\":1," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 3:
      snprintf(topic, sizeof(topic), "homeassistant/select/%s_display/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Display content\",\"unique_id\":\"%s_display\","
               "\"state_topic\":\"%sdisplay\",\"command_topic\":\"%sdisplay\","
               "\"options\":[\"%s\",\"%s\",\"%s\"]," MQTT_DEV "}", uid, st.c_str(), cm.c_str(),
               DISP_OPTS[0], DISP_OPTS[1], DISP_OPTS[2]);
      break;
    case 4:
      snprintf(topic, sizeof(topic), "homeassistant/select/%s_theme/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Theme\",\"unique_id\":\"%s_theme\","
               "\"state_topic\":\"%stheme\",\"command_topic\":\"%stheme\","
               "\"options\":[\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\"],"
               MQTT_DEV "}", uid, st.c_str(), cm.c_str(),
               THEME_OPTS[0], THEME_OPTS[1], THEME_OPTS[2], THEME_OPTS[3], THEME_OPTS[4],
               THEME_OPTS[5], THEME_OPTS[6], THEME_OPTS[7], THEME_OPTS[8], THEME_OPTS[9]);
      break;
    case 5:
      snprintf(topic, sizeof(topic), "homeassistant/select/%s_animation/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Animation\",\"unique_id\":\"%s_animation\","
               "\"state_topic\":\"%sanimation\",\"command_topic\":\"%sanimation\","
               "\"options\":[\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\","
               "\"%s\",\"%s\",\"%s\",\"%s\"]," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str(), ANIM_OPTS[0], ANIM_OPTS[1], ANIM_OPTS[2],
               ANIM_OPTS[3], ANIM_OPTS[4], ANIM_OPTS[5], ANIM_OPTS[6], ANIM_OPTS[7],
               ANIM_OPTS[8], ANIM_OPTS[9]);
      break;
    case 6:
      snprintf(topic, sizeof(topic), "homeassistant/select/%s_pass_time/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Animation pass time\",\"unique_id\":\"%s_pass_time\","
               "\"state_topic\":\"%spass_time\",\"command_topic\":\"%spass_time\","
               "\"options\":[\"%s\",\"%s\",\"%s\",\"%s\",\"%s\",\"%s\"]," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str(), PASS_OPTS[0], PASS_OPTS[1], PASS_OPTS[2],
               PASS_OPTS[3], PASS_OPTS[4], PASS_OPTS[5]);
      break;
    case 7:
      snprintf(topic, sizeof(topic), "homeassistant/switch/%s_night_mode/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Night mode\",\"unique_id\":\"%s_night_mode\","
               "\"state_topic\":\"%snight_mode\",\"command_topic\":\"%snight_mode\"," \
               MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 8:
      snprintf(topic, sizeof(topic), "homeassistant/switch/%s_alarm/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Alarm\",\"unique_id\":\"%s_alarm\","
               "\"state_topic\":\"%salarm\",\"command_topic\":\"%salarm\"," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str());
      break;
    case 9:
      snprintf(topic, sizeof(topic), "homeassistant/button/%s_repaint/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Repaint display\",\"unique_id\":\"%s_repaint\","
               "\"command_topic\":\"%srepaint\"," MQTT_DEV "}", uid, cm.c_str());
      break;
    case 10:
      snprintf(topic, sizeof(topic), "homeassistant/button/%s_reinit/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Re-init display\",\"unique_id\":\"%s_reinit\","
               "\"command_topic\":\"%sreinit\"," MQTT_DEV "}", uid, cm.c_str());
      break;
    case 11:
      snprintf(topic, sizeof(topic), "homeassistant/button/%s_restart/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Restart\",\"unique_id\":\"%s_restart\","
               "\"command_topic\":\"%srestart\"," MQTT_DEV "}", uid, cm.c_str());
      break;
    case 12:
      snprintf(topic, sizeof(topic), "homeassistant/select/%s_temp_unit/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Temperature unit\",\"unique_id\":\"%s_temp_unit\","
               "\"state_topic\":\"%stemp_unit\",\"command_topic\":\"%stemp_unit\","
               "\"options\":[\"C\",\"F\"]," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 13:
      snprintf(topic, sizeof(topic), "homeassistant/light/%s_led/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"LED strip\",\"unique_id\":\"%s_led\",\"schema\":\"json\","
               "\"command_topic\":\"%sled\",\"state_topic\":\"%sled\","
               "\"brightness\":true,\"supported_color_modes\":[\"rgb\"]," MQTT_DEV "}",
               uid, cm.c_str(), st.c_str());
      break;
    case 14:
      snprintf(topic, sizeof(topic), "homeassistant/select/%s_led_effect/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"LED effect\",\"unique_id\":\"%s_led_effect\","
               "\"state_topic\":\"%sled_effect\",\"command_topic\":\"%sled_effect\","
               "\"options\":[\"%s\",\"%s\",\"%s\",\"%s\"]," MQTT_DEV "}", uid, st.c_str(), cm.c_str(),
               LED_OPTS[0], LED_OPTS[1], LED_OPTS[2], LED_OPTS[3]);
      break;
    case 28:
      snprintf(topic, sizeof(topic), "homeassistant/button/%s_defaults/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Restore defaults\",\"unique_id\":\"%s_defaults\","
               "\"command_topic\":\"%srestore_defaults\"," MQTT_DEV "}", uid, cm.c_str());
      break;
    case 27:
      snprintf(topic, sizeof(topic), "homeassistant/text/%s_text/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Panel text (line1|line2)\",\"unique_id\":\"%s_text\","
               "\"state_topic\":\"%stext\",\"command_topic\":\"%stext\","
               "\"min\":0,\"max\":84," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 26:
      snprintf(topic, sizeof(topic), "homeassistant/text/%s_led_colour/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"LED colour\",\"unique_id\":\"%s_led_colour\","
               "\"state_topic\":\"%sled_colour\",\"command_topic\":\"%sled_colour\","
               "\"min\":0,\"max\":16," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 24:
      snprintf(topic, sizeof(topic), "homeassistant/number/%s_ticker_size/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Ticker text size\",\"unique_id\":\"%s_ticker_size\","
               "\"state_topic\":\"%sticker_size\",\"command_topic\":\"%sticker_size\","
               "\"min\":2,\"max\":7,\"step\":1," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 25:
      snprintf(topic, sizeof(topic), "homeassistant/text/%s_ticker_colour/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Ticker colour\",\"unique_id\":\"%s_ticker_colour\","
               "\"state_topic\":\"%sticker_colour\",\"command_topic\":\"%sticker_colour\","
               "\"min\":0,\"max\":16," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 22:
      snprintf(topic, sizeof(topic), "homeassistant/text/%s_ticker/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Ticker message\",\"unique_id\":\"%s_ticker\","
               "\"state_topic\":\"%sticker\",\"command_topic\":\"%sticker\","
               "\"min\":0,\"max\":200," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 23:
      snprintf(topic, sizeof(topic), "homeassistant/number/%s_ticker_speed/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Ticker speed\",\"unique_id\":\"%s_ticker_speed\","
               "\"state_topic\":\"%sticker_speed\",\"command_topic\":\"%sticker_speed\","
               "\"min\":50,\"max\":2000,\"step\":10,\"unit_of_measurement\":\"ms\"," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str());
      break;
    case 20:
      snprintf(topic, sizeof(topic), "homeassistant/text/%s_page/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Panel page URL\",\"unique_id\":\"%s_page\","
               "\"state_topic\":\"%spage\",\"command_topic\":\"%spage\","
               "\"min\":0,\"max\":128," MQTT_DEV "}", uid, st.c_str(), cm.c_str());
      break;
    case 21:
      snprintf(topic, sizeof(topic), "homeassistant/button/%s_page_off/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Back to clock\",\"unique_id\":\"%s_page_off\","
               "\"command_topic\":\"%spage_off\"," MQTT_DEV "}", uid, cm.c_str());
      break;
    case 19:
      snprintf(topic, sizeof(topic), "homeassistant/select/%s_gif_pos/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Animation position\",\"unique_id\":\"%s_gif_pos\","
               "\"state_topic\":\"%sgif_pos\",\"command_topic\":\"%sgif_pos\","
               "\"options\":[\"top\",\"middle\",\"bottom\"]," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str());
      break;
    case 18:
      snprintf(topic, sizeof(topic), "homeassistant/number/%s_gif_gap/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Pause between sweeps\",\"unique_id\":\"%s_gif_gap\","
               "\"state_topic\":\"%sgif_gap\",\"command_topic\":\"%sgif_gap\","
               "\"min\":0,\"max\":30,\"step\":1,\"unit_of_measurement\":\"s\"," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str());
      break;
    case 16:
      snprintf(topic, sizeof(topic), "homeassistant/switch/%s_gif_rand/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Randomise animation\",\"unique_id\":\"%s_gif_rand\","
               "\"state_topic\":\"%sgif_rand\",\"command_topic\":\"%sgif_rand\"," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str());
      break;
    case 17:
      snprintf(topic, sizeof(topic), "homeassistant/number/%s_gif_loops/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"Passes per animation\",\"unique_id\":\"%s_gif_loops\","
               "\"state_topic\":\"%sgif_loops\",\"command_topic\":\"%sgif_loops\","
               "\"min\":1,\"max\":50,\"step\":1," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str());
      break;
    case 15:
      snprintf(topic, sizeof(topic), "homeassistant/number/%s_led_speed/config", uid);
      snprintf(pl, sizeof(pl), "{\"name\":\"LED effect speed\",\"unique_id\":\"%s_led_speed\","
               "\"state_topic\":\"%sled_speed\",\"command_topic\":\"%sled_speed\","
               "\"min\":200,\"max\":5000,\"step\":100,\"unit_of_measurement\":\"ms\"," MQTT_DEV "}",
               uid, st.c_str(), cm.c_str());
      break;
    default:
      return false;
  }
  mqttPub(topic, pl, true);
  return true;
}

// ------------------------------------------------------------------ commands
// Minimal JSON field readers for the HA light payload (no JSON library on board).
static String jsonField(const String &s, const char *key) {
  int i = s.indexOf(key);
  if (i < 0) return "";
  i = s.indexOf(':', i + strlen(key));
  if (i < 0) return "";
  int a = s.indexOf('"', i), b = s.indexOf('"', a + 1);
  if (a < 0 || b < 0) return "";
  return s.substring(a + 1, b);
}
static int jsonNum(const String &s, const char *key, int def) {
  int i = s.indexOf(key);
  if (i < 0) return def;
  i = s.indexOf(':', i + strlen(key));
  if (i < 0) return def;
  return s.substring(i + 1, i + 12).toInt();   // toInt stops at the first non-digit
}

// #RRGGBB (or a name) -> 24-bit RGB for the WS2812 strip
static uint32_t parseColourRGB(const String &in) {
  String v = in;
  v.trim();
  if (v.startsWith("#")) v = v.substring(1);
  if (v.length() == 6) return (uint32_t)strtoul(v.c_str(), nullptr, 16) & 0xFFFFFF;
  if (v.equalsIgnoreCase("white"))   return 0xFFFFFF;
  if (v.equalsIgnoreCase("red"))     return 0xFF0000;
  if (v.equalsIgnoreCase("green"))   return 0x00FF00;
  if (v.equalsIgnoreCase("blue"))    return 0x0000FF;
  if (v.equalsIgnoreCase("cyan"))    return 0x00FFFF;
  if (v.equalsIgnoreCase("magenta")) return 0xFF00FF;
  if (v.equalsIgnoreCase("yellow"))  return 0xFFFF00;
  if (v.equalsIgnoreCase("orange"))  return 0xFF8000;
  if (v.equalsIgnoreCase("amber"))   return 0xFFBF00;
  if (v.equalsIgnoreCase("warm"))    return 0xFFD9A0;
  if (v.equalsIgnoreCase("off"))     return 0x000000;
  return (uint32_t)strtoul(v.c_str(), nullptr, 16) & 0xFFFFFF;
}

static void ledStore() {
  prefs.putUChar("ledmode", cfgLedMode);
  prefs.putUChar("ledbright", cfgLedBrightness);
  prefs.putUInt("ledcolour", cfgLedColour);
  prefs.putUShort("ledspeed", cfgLedSpeed);
  updateRgb();
}

static void mqttApplyCommand(const String &cmd, String val) {
  val.trim();
  if (cmd == "brightness") {
    int v = val.toInt();
    if (v >= 8 && v <= 247) { cfgBrightness = (uint8_t)v; prefs.putUChar("bright", cfgBrightness); }
    applyBacklight(nullptr);
  } else if (cmd == "display") {
    int i = optIndex(val, DISP_OPTS, 3);
    if (i < 0) { int v = val.toInt(); for (int k = 0; k < 3; k++) if (DISP_VALS[k] == v) i = k; }
    if (i >= 0) { cfgDisplayMode = (uint8_t)DISP_VALS[i]; prefs.putUChar("displaymode", cfgDisplayMode); forceRedraw(); }
  } else if (cmd == "theme") {
    int i = optIndex(val, THEME_OPTS, 10);
    if (i < 0) i = val.toInt() - 1;
    if (i >= 0 && i <= 9) { cfgTheme = (uint8_t)(i + 1); prefs.putInt("theme", cfgTheme); forceRedraw(); }
  } else if (cmd == "animation") {
    if (val.equalsIgnoreCase("close") || val == "9") {
      stopGifOverlay();
      prefs.putBool("gifon", false);
    } else {
      int i = optIndex(val, ANIM_OPTS, 9);
      if (i < 0) i = val.toInt();
      if (i >= 0 && i <= 8) {
        prefs.putUChar("gif", (uint8_t)i);
        cfgGifOn = true; prefs.putBool("gifon", true);
        if (gifOpen) { gif.close(); gifOpen = false; }
        gifIdxOpen = -1;
        forceRedraw();
      }
    }
  } else if (cmd == "pass_time") {
    int i = optIndex(val, PASS_OPTS, 6);
    if (i < 0) { int secs = val.toInt(); for (int k = 0; k < 6; k++) if (PASS_MS[k] == secs * 1000) i = k; }
    if (i < 0 && val.toInt() >= 1000) { cfgGifPassMs = (uint16_t)constrain(val.toInt(), 1000, 30000); }
    else if (i >= 0) { cfgGifPassMs = (uint16_t)PASS_MS[i]; }
    prefs.putUShort("gifpass", cfgGifPassMs);
  } else if (cmd == "night_mode") {
    cfgNightMode = val.equalsIgnoreCase("ON") || val == "1" || val.equalsIgnoreCase("true");
    prefs.putBool("nightmode", cfgNightMode);
    applyBacklight(nullptr);
  } else if (cmd == "alarm") {
    cfgAlarmOn = val.equalsIgnoreCase("ON") || val == "1" || val.equalsIgnoreCase("true");
    prefs.putBool("alarmon", cfgAlarmOn);
  } else if (cmd == "temp_unit") {
    cfgCelsius = !(val.equalsIgnoreCase("F") || val.equalsIgnoreCase("Fahrenheit") || val == "0");
    prefs.putBool("celsius", cfgCelsius);
    mqttDiscNext = 0;                 // unit changed: refresh the HA sensor
    lastDashKey[0] = lastDashKey[1] = -100000;
    forceRedraw();
  } else if (cmd == "gif_rand") {
    cfgGifRand = val.equalsIgnoreCase("ON") || val == "1" || val.equalsIgnoreCase("true");
    prefs.putBool("gifrand", cfgGifRand);
    gifPassCount = 0;
  } else if (cmd == "gif_loops") {
    cfgGifLoops = (uint8_t)constrain(val.toInt(), 1, 50);
    prefs.putUChar("gifloops", cfgGifLoops);
    gifPassCount = 0;
  } else if (cmd == "restore_defaults") {
    restoreDefaults();
  } else if (cmd == "text") {
    String t = val;
    t.trim();
    if (t.length() == 0 || t.equalsIgnoreCase("off") || t.equalsIgnoreCase("clock")) textPageStop();
    else textPageStart(t);
  } else if (cmd == "ticker") {
    String t = val;
    t.trim();
    if (t.length() == 0 || t.equalsIgnoreCase("off") || t.equalsIgnoreCase("clock")) tickerStop();
    else tickerStart(t);
  } else if (cmd == "ticker_speed") {
    tickerStepMs = (uint16_t)constrain(val.toInt(), 50, 2000);
    prefs.putUShort("tickms", tickerStepMs);
  } else if (cmd == "ticker_size") {
    tickerSize = (uint8_t)constrain(val.toInt(), 2, 7);
    prefs.putUChar("ticksz", tickerSize);
  } else if (cmd == "ticker_colour") {
    tickerColour = parseColour565(val);
    prefs.putUShort("tickcol", tickerColour);
  } else if (cmd == "page") {
    String u = val;
    u.trim();
    if (u.length() == 0 || u.equalsIgnoreCase("off") || u.equalsIgnoreCase("clock")) {
      pageOffRequest = true;
    } else {
      if (!u.startsWith("http://") && !u.startsWith("https://")) u = "http://" + u;
      pageUrl = u;
      pageRequest = true;
    }
  } else if (cmd == "page_off") {
    pageOffRequest = true;
  } else if (cmd == "gif_pos") {
    if (val.equalsIgnoreCase("top") || val == "0") cfgGifPos = 0;
    else if (val.equalsIgnoreCase("middle") || val == "1") cfgGifPos = 1;
    else cfgGifPos = 2;
    prefs.putUChar("gifpos", cfgGifPos);
    gifY = (cfgGifPos == 0) ? 0 : (cfgGifPos == 1 ? 40 : 80);
    gifDrawnPos = -1;
    forceRedraw();
  } else if (cmd == "gif_gap") {
    cfgGifGapMs = (uint16_t)constrain(val.toInt() * 1000, 0, 30000);
    prefs.putUShort("gifgap", cfgGifGapMs);
  } else if (cmd == "led") {
    // JSON light payload: {"state":"ON","brightness":128,"color":{"r":..,"g":..,"b":..}}
    String st = jsonField(val, "state");
    if (st.length()) cfgLedMode = (st.indexOf("ON") >= 0) ? (cfgLedMode ? cfgLedMode : 1) : 0;
    int br = jsonNum(val, "brightness", -1);
    if (br >= 0) cfgLedBrightness = (uint8_t)constrain(br, 0, 255);
    int r = jsonNum(val, "\"r\"", -1), g = jsonNum(val, "\"g\"", -1), b = jsonNum(val, "\"b\"", -1);
    if (r >= 0 && g >= 0 && b >= 0)
      cfgLedColour = ((uint32_t)constrain(r, 0, 255) << 16) |
                     ((uint32_t)constrain(g, 0, 255) << 8) | (uint32_t)constrain(b, 0, 255);
    ledStore();
  } else if (cmd == "led_colour" || cmd == "led_color") {
    cfgLedColour = parseColourRGB(val);
    if (cfgLedMode == 0) cfgLedMode = 1;      // turn the strip on so the colour shows
    ledStore();
  } else if (cmd == "led_effect") {
    int i = optIndex(val, LED_OPTS, 4);
    if (i < 0) i = constrain(val.toInt(), 0, 3);
    cfgLedMode = (uint8_t)i;
    ledStore();
  } else if (cmd == "led_speed") {
    cfgLedSpeed = (uint16_t)constrain(val.toInt(), 200, 5000);
    ledStore();
  } else if (cmd == "repaint") {
    forceRedraw(); applyBacklight(nullptr);
  } else if (cmd == "reinit") {
    initPanels(); forceRedraw();
  } else if (cmd == "restart") {
    delay(200); ESP.restart();
  }
  mqttPublishStates();
}

static void mqttCallback(char *topic, byte *payload, unsigned int len) {
  String t(topic);
  String v;
  for (unsigned i = 0; i < len && i < 96; i++) v += (char)payload[i];
  int slash = t.lastIndexOf('/');
  String cmd = (slash >= 0) ? t.substring(slash + 1) : t;
  logf("mqtt cmd %s = %s\n", cmd.c_str(), v.c_str());
  mqttApplyCommand(cmd, v);
}

// ------------------------------------------------------------------ loop
static bool mqttConnect() {
  char id[28];
  snprintf(id, sizeof(id), "hg6clock-%06X", (uint32_t)(ESP.getEfuseMac() & 0xFFFFFF));
  bool ok;
  if (strlen(mqttUser) > 0)
    ok = mqtt.connect(id, mqttUser, mqttPass);
  else
    ok = mqtt.connect(id);
  if (!ok) {
    logf("mqtt connect failed rc=%d\n", mqtt.state());
    return false;
  }
  logf("mqtt connected to %s:%u as %s\n", mqttHost, mqttPort, id);
  mqtt.subscribe((String(mqttBase) + "/cmd/#").c_str());
  mqttDiscNext = 0;                       // (re)publish discovery
  mqttLastState = 0;
  return true;
}

static void mqttLoop() {
  if (!mqttHaveBroker) return;
  if (!wifiSta) {
    if (mqtt.connected()) mqtt.disconnect();
    mqttNet.stop();
    return;
  }

  if (!mqtt.connected()) {
    if (millis() - mqttLastTry < mqttRetryMs) return;
    mqttLastTry = millis();
    // Release any socket a previous failed attempt left behind: repeated failed
    // connects exhaust the lwIP socket pool, and then HTTP/status stops being
    // served at all (the web UI "goes offline after setting MQTT").
    mqttNet.stop();
    if (mqttConnect()) {
      mqttWasUp = true;
      mqttRetryMs = 15000;
      mqttFailCount = 0;
    } else {
      mqttNet.stop();
      if (mqttFailCount < 1000) mqttFailCount++;
      mqttRetryMs = (mqttRetryMs < 300000) ? mqttRetryMs * 2 : 300000;   // 15s -> 5min
      logf("mqtt retry in %lus (fails=%u)\n",
                    (unsigned long)(mqttRetryMs / 1000), mqttFailCount);
    }
    return;
  }
  mqtt.loop();

  // The web page can change the temperature unit too: refresh the HA sensor
  // config so its unit_of_measurement matches what we publish.
  static bool lastUnitC = true;
  if (lastUnitC != cfgCelsius) {
    lastUnitC = cfgCelsius;
    mqttDiscNext = 0;
  }

  // discovery, one entity per call so no single publish blocks the loop
  if (mqttDiscNext >= 0) {
    if (!mqttDiscoveryOne(mqttDiscNext)) {
      mqttDiscNext = -1;
      logln("mqtt discovery published");
      mqttLastState = 0;
    } else {
      mqttDiscNext++;
    }
    return;
  }
  if (millis() - mqttLastState > 60000) mqttPublishStates();
}

static void mqttBegin() {
  mqttPrefsLoad();
  mqtt.setServer(mqttHost, mqttPort);
  mqtt.setBufferSize(1024);
  mqtt.setKeepAlive(30);
  mqtt.setSocketTimeout(3);
  mqtt.setCallback(mqttCallback);
  logf("mqtt: %s (broker '%s:%u', base '%s')\n",
                mqttHaveBroker ? "enabled" : "no broker configured", mqttHost, mqttPort, mqttBase);
}

// ------------------------------------------------------------------ web config
static void handleMqttCfg() {
  String s = String("<!doctype html><html><head><meta charset=\"utf-8\">");
  s += "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">";
  s += "<title>MQTT</title><link rel=\"icon\" href=\"data:,\">";
  s += "<link rel=\"stylesheet\" href=\"/s.css\"></head><body>";
  s += "<b>MQTT</b><p class=\"m\" id=\"m\">";
  s += mqtt.connected() ? "connected" : (mqttHaveBroker ? "not connected" : "no broker set");
  s += "</p>";
  s += "<input id=\"h\" value=\"" + String(mqttHost) + "\" placeholder=\"broker\">";
  s += "<input id=\"p\" value=\"" + String(mqttPort) + "\" placeholder=\"port\">";
  s += "<input id=\"u\" value=\"" + String(mqttUser) + "\" placeholder=\"user (blank = keep)\">";
  s += "<input id=\"w\" type=\"password\" placeholder=\"password (blank = keep)\">";
  s += "<input id=\"b\" value=\"" + String(mqttBase) + "\" placeholder=\"base topic\">";
  s += "<button onclick=\"sv()\">Save</button><a href=\"/\">back</a>";
  s += "<script>function sv(){var m=document.getElementById('m');m.textContent='saving...';";
  s += "var q='/mqtt?host='+encodeURIComponent(document.getElementById('h').value)";
  s += "+'&port='+encodeURIComponent(document.getElementById('p').value)";
  s += "+'&user='+encodeURIComponent(document.getElementById('u').value)";
  s += "+'&pass='+encodeURIComponent(document.getElementById('w').value)";
  s += "+'&base='+encodeURIComponent(document.getElementById('b').value);";
  s += "fetch(q).then(function(r){return r.text()}).then(function(t){m.textContent=t})";
  s += ".catch(function(){m.textContent='failed'})}</script></body></html>";
  server.client().setTimeout(1200);
  server.send(200, "text/html", s);
}

static void saveMqttCfg() {
  if (server.hasArg("host")) prefs.putString("mqhost", server.arg("host"));
  if (server.hasArg("port")) prefs.putUShort("mqport", (uint16_t)constrain(server.arg("port").toInt(), 1, 65535));
  // Blank user/password means "keep the stored one" (same rule as the password)
  // so re-pointing the broker at a new host cannot silently drop credentials.
  if (server.hasArg("user") && server.arg("user").length()) prefs.putString("mquser", server.arg("user"));
  if (server.hasArg("pass") && server.arg("pass").length()) prefs.putString("mqpass", server.arg("pass"));
  if (server.hasArg("clear")) { prefs.putString("mquser", ""); prefs.putString("mqpass", ""); }
  if (server.hasArg("base"))
    prefs.putString("mqbase", server.arg("base").length() ? server.arg("base") : String("hg6"));
  mqttPrefsLoad();
  if (mqtt.connected()) mqtt.disconnect();
  mqttNet.stop();
  mqtt.setServer(mqttHost, mqttPort);
  mqttLastTry = 0;
  mqttRetryMs = 15000;          // a config change retries promptly
  mqttFailCount = 0;
  server.client().setTimeout(300);
  server.send(200, "text/plain", String("saved; broker '") + mqttHost + ":" + String(mqttPort) + "'");
}
