/* hg6_diag_grid2 — find the visible window offset.
 * All panels: black fill, then white vertical lines 2px wide at
 * driver x = 0, 20, 40, 60, 79, plus a white top/bottom frame line.
 * Measure where the lines land on the glass: if x=0 line is missing
 * and x=79 is at the right edge, offset is 0; if lines land shifted
 * (e.g. first visible line is x=20's, at the left edge), the window
 * is offset by ~20-24 columns.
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
static void drawGrid(int pos) {
  csSelectOne(CS[pos]);
  tft.fillScreen(TFT_BLACK);
  tft.drawFastHLine(0, 0, 80, TFT_WHITE);
  tft.drawFastHLine(0, 159, 80, TFT_WHITE);
  for (int x : {0, 20, 40, 60, 79}) tft.drawFastVLine(x, 0, 160, TFT_WHITE);
  csSelectOne(-1);
  delay(500);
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
  Serial.println("DIAG_GRID2: white lines at driver x 0,20,40,60,79 + top/bottom frame");
  for (int p = 0; p < 6; p++) drawGrid(p);
}
void loop() { delay(30000); for (int p = 0; p < 6; p++) drawGrid(p); }
