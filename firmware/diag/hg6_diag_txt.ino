/* hg6_diag_txt — text vs rectangle test.
 * Panels 1-3: black fill + white "8" via tft.print (size 6, cursor 22,56).
 * Panels 4-6: black fill + white rectangle (10,40,60,80) via fillRect.
 * Holds 30 s, then repeats. Tells us if the text path works.
 */
#include <Arduino.h>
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
static void drawAll() {
  for (int p = 0; p < 3; p++) {
    csSelectOne(CS[p]);
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(6);
    tft.setCursor(22, 56);
    tft.print('8');
    csSelectOne(-1);
    delay(500);
  }
  for (int p = 3; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillScreen(TFT_BLACK);
    tft.fillRect(10, 40, 60, 80, TFT_WHITE);
    csSelectOne(-1);
    delay(500);
  }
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
  Serial.println("DIAG_TXT: panels 1-3 text '8', panels 4-6 white rect");
  drawAll();
}
void loop() { delay(30000); drawAll(); }
