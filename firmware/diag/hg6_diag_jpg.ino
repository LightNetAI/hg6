/* hg6_diag_jpg — draw stock digit JPG on all panels.
 * Prints fsOk, file existence and TJpgDec result per panel.
 * Panels 1-3: /jpg/mode1_8.jpg. Panels 4-6: /jpg/mode1_0.jpg.
 */
#include <Arduino.h>
#include <LittleFS.h>
#include <TJpg_Decoder.h>
#include <TFT_eSPI.h>

#define PIN_DC 25
#define PIN_RST 26
static const int CS[6] = {13, 15, 5, 14, 27, 33};
TFT_eSPI tft;

static void hwReset() {
  digitalWrite(PIN_RST, HIGH); delay(10);
  digitalWrite(PIN_RST, LOW);  delay(10);
  digitalWrite(PIN_RST, HIGH); delay(150);
}
static void csSelectOne(int pin) {
  tft.dmaWait();
  for (int i = 0; i < 6; i++) digitalWrite(CS[i], (CS[i] == pin) ? LOW : HIGH);
}
static void csReclaim() {
  for (int i = 0; i < 6; i++) {
    gpio_reset_pin((gpio_num_t)CS[i]); pinMode(CS[i], OUTPUT); digitalWrite(CS[i], HIGH);
  }
}
static void setBl(int pin, bool high) {
  gpio_reset_pin((gpio_num_t)pin); pinMode(pin, OUTPUT); digitalWrite(pin, high ? HIGH : LOW);
}
static bool jpgBlock(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap) {
  tft.pushImage(x, y, w, h, bitmap);
  return true;
}
static void drawJpg(int pos, const char *path) {
  Serial.printf("panel %d: %s exists=%d\n", pos, path, (int)LittleFS.exists(path));
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  tft.dmaWait(); // flush the black fill before the first JPG block
  TJpgDec.setCallback(jpgBlock);
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  int r = TJpgDec.drawFsJpg(0, 0, path, LittleFS);
  Serial.printf("panel %d: drawFsJpg -> %d (JDR_OK=%d)\n", pos, (int)r, (int)JDR_OK);
  csSelectOne(-1);
}
void setup() {
  Serial.begin(115200); delay(300);
  setBl(4, false); setBl(21, false);
  for (int i = 0; i < 6; i++) { pinMode(CS[i], OUTPUT); digitalWrite(CS[i], LOW); }
  pinMode(PIN_DC, OUTPUT); digitalWrite(PIN_DC, HIGH);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, HIGH);
  hwReset();
  tft.begin(); tft.initDMA(); tft.setRotation(0);
  csReclaim();
  Serial.printf("LittleFS.begin -> %d\n", (int)LittleFS.begin(false));
  Serial.println("DIAG_JPG v3: mode1_8 on panel 2 ONLY (CS 15)");
  drawJpg(1, "/jpg/mode1_8.jpg");
  delay(2000);
  Serial.println("DIAG_JPG v3: then mode1_0 on panel 6 ONLY (CS 33)");
  drawJpg(5, "/jpg/mode1_0.jpg");
}
void loop() { delay(30000); }
