/* hg6_diag_bl — backlight/draw stage test for the HG6 customer build.
 * Stage 1: text digits, GPIO4+GPIO21 both LOW (hg6_clock behaviour).
 * Stage 2: + Wire.begin(21,22) I2C, text digits redrawn.
 * Stage 3: + LEDC PWM on GPIO4, duty 200, text digits redrawn.
 * Stage 4: + LEDC duty 0, then GPIO4 held LOW (both LOW again).
 * Each stage prints STAGE n and holds 20 s. Watch the glass.
 */
#include <Arduino.h>
#include <Wire.h>
#include <TFT_eSPI.h>

#define PIN_DC 25
#define PIN_RST 26
#define PIN_BL_A 4
#define PIN_BL_B 21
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
static void initPanels() {
  for (int i = 0; i < 6; i++) { pinMode(CS[i], OUTPUT); digitalWrite(CS[i], LOW); }
  pinMode(PIN_DC, OUTPUT); digitalWrite(PIN_DC, HIGH);
  pinMode(PIN_RST, OUTPUT); digitalWrite(PIN_RST, HIGH);
  hwReset();
  tft.begin(); tft.initDMA(); tft.setRotation(0);
  csReclaim();
  for (int p = 0; p < 6; p++) { csSelectOne(CS[p]); tft.fillScreen(TFT_WHITE); csSelectOne(-1); delay(3000); }
  for (int p = 0; p < 6; p++) { csSelectOne(CS[p]); tft.fillScreen(TFT_BLACK); csSelectOne(-1); delay(200); }
}
static void drawTextDigits() {
  for (int p = 0; p < 6; p++) {
    csSelectOne(CS[p]);
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(6);
    tft.setCursor(22, 56);
    tft.print((char)('0' + p)); // panel p shows its index digit
    csSelectOne(-1);
  }
}
void setup() {
  Serial.begin(115200); delay(300);
  setBl(PIN_BL_A, false); setBl(PIN_BL_B, false);
  Serial.println("DIAG_BL: panels init (white/black settle ~20s)");
  initPanels();

  Serial.println("STAGE 1: text digits, GPIO4 LOW + GPIO21 LOW - are digits visible?");
  drawTextDigits(); delay(20000);

  Serial.println("STAGE 2: + Wire.begin(21,22), text digits redrawn - visible?");
  Wire.begin(21, 22); Wire.setClock(100000);
  drawTextDigits(); delay(20000);

  Serial.println("STAGE 3: + LEDC GPIO4 duty 200, text digits redrawn - visible?");
  ledcAttachChannel(PIN_BL_A, 5000, 8, 1);
  ledcWriteChannel(1, 200);
  drawTextDigits(); delay(20000);

  Serial.println("STAGE 4: LEDC duty 0 then GPIO4 held LOW, text digits redrawn - visible?");
  ledcWriteChannel(1, 0);
  setBl(PIN_BL_A, false); // both LOW again
  drawTextDigits(); delay(20000);

  Serial.println("STAGE 5: GPIO4 HIGH + GPIO21 LOW - visible?");
  setBl(PIN_BL_A, true);
  drawTextDigits(); delay(20000);

  Serial.println("DIAG_BL done - looping stage 4");
}
void loop() {
  setBl(PIN_BL_A, false); setBl(PIN_BL_B, false);
  drawTextDigits();
  delay(10000);
}
