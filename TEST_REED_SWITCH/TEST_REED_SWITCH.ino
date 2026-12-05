/* =====================================================================
   TEST SCANNER REED SWITCH + PUSH BUTTON (PB1..PB4)
   Tujuan: Mengetahui apakah sensor magnet terbaca di D4 atau nyasar ke pin lain,
   sekaligus mengecek wiring DO vs AO modul LM393.
   - Buka Serial Monitor (115200 baud) dan lihat LCD 16x2.
   ===================================================================== */

#include <Wire.h>
#include <LiquidCrystal_I2C.h>

const int HOME_SENSOR_PIN = 4;   // D4 — Pin utama reed switch

const int PB1_PIN = 13;
const int PB2_PIN = 12;
const int PB3_PIN = 14;
const int PB4_PIN = 27;

const int MOTOR_RPWM = 26;
const int MOTOR_LPWM = 25;
const int RELAY_PIN  = 33;
const int BUZZER_PIN = 5;
const int LED_PIN    = 2;

// Pin GPIO yang punya internal INPUT_PULLUP (stabil, tidak floating)
const int SCAN_PINS[] = {4, 15, 16, 17, 23, 32};
const int SCAN_COUNT  = sizeof(SCAN_PINS) / sizeof(SCAN_PINS[0]);

LiquidCrystal_I2C lcd(0x27, 16, 2);

int lastScan[SCAN_COUNT];
int lastPb[4] = {-1, -1, -1, -1};
int detectedPin = -1;
unsigned long detectedUntil = 0;
unsigned long lastPrintMs = 0;

void lcdLine(int row, String text) {
  if (text.length() > 16) text = text.substring(0, 16);
  while (text.length() < 16) text += ' ';
  lcd.setCursor(0, row);
  lcd.print(text);
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== SCANNER REED SWITCH & PB 1..4 ===");

  pinMode(MOTOR_RPWM, OUTPUT); digitalWrite(MOTOR_RPWM, LOW);
  pinMode(MOTOR_LPWM, OUTPUT); digitalWrite(MOTOR_LPWM, LOW);
  pinMode(RELAY_PIN, OUTPUT);  digitalWrite(RELAY_PIN, HIGH);
  pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, HIGH);
  pinMode(LED_PIN, OUTPUT);    digitalWrite(LED_PIN, LOW);

  pinMode(PB1_PIN, INPUT_PULLUP);
  pinMode(PB2_PIN, INPUT_PULLUP);
  pinMode(PB3_PIN, INPUT_PULLUP);
  pinMode(PB4_PIN, INPUT_PULLUP);

  for (int i = 0; i < SCAN_COUNT; i++) {
    int p = SCAN_PINS[i];
    pinMode(p, INPUT_PULLUP);
    lastScan[i] = digitalRead(p);
  }

  Wire.begin(21, 22);
  Wire.setClock(25000);
  lcd.init();
  lcd.backlight();
  lcdLine(0, "SCAN REED SWITCH");
  lcdLine(1, "Tempel magnet...");
  delay(800);
}

void loop() {
  int d4 = digitalRead(HOME_SENSOR_PIN);
  int pb[4] = {
    digitalRead(PB1_PIN),
    digitalRead(PB2_PIN),
    digitalRead(PB3_PIN),
    digitalRead(PB4_PIN)
  };

  digitalWrite(LED_PIN, (d4 == LOW) ? HIGH : LOW);

  bool changed = false;
  for (int i = 0; i < SCAN_COUNT; i++) {
    int p = SCAN_PINS[i];
    int v = digitalRead(p);
    if (v != lastScan[i]) {
      lastScan[i] = v;
      changed = true;
      detectedPin = p;
      detectedUntil = millis() + 2500;
      Serial.printf(">>> PIN GPIO %d BERUBAH -> %s <<<\n",
                    p, v == LOW ? "LOW(0)" : "HIGH(1)");
    }
  }

  for (int i = 0; i < 4; i++) {
    if (pb[i] != lastPb[i]) changed = true;
  }

  unsigned long now = millis();
  if (changed || now - lastPrintMs >= 800) {
    lastPrintMs = now;
    bool adaMagnet = (d4 == LOW);
    if (changed || (detectedPin >= 0 && now >= detectedUntil)) {
      if (now >= detectedUntil) detectedPin = -1;
      for (int i = 0; i < 4; i++) lastPb[i] = pb[i];

      String row0 = adaMagnet ? "ADA MAGNET! (D4)" : "TDK ADA MAGNET  ";
      String row1;
      if (detectedPin >= 0 && detectedPin != HOME_SENSOR_PIN) {
        row1 = "PIN D" + String(detectedPin) + " BERUBAH!";
      } else {
        char buf[17];
        snprintf(buf, sizeof(buf), "1:%d 2:%d 3:%d 4:%d",
                 pb[0] == LOW ? 1 : 0,
                 pb[1] == LOW ? 1 : 0,
                 pb[2] == LOW ? 1 : 0,
                 pb[3] == LOW ? 1 : 0);
        row1 = String(buf);
      }
      lcdLine(0, row0);
      lcdLine(1, row1);
    }

    Serial.printf("%s (D4=%s) | PB1(13)=%d PB2(12)=%d PB3(14)=%d PB4(27)=%d\n",
                  adaMagnet ? ">>> ADA MAGNET" : "TIDAK ADA MAGNET",
                  adaMagnet ? "LOW" : "HIGH",
                  pb[0] == LOW ? 1 : 0,
                  pb[1] == LOW ? 1 : 0,
                  pb[2] == LOW ? 1 : 0,
                  pb[3] == LOW ? 1 : 0);
  }

  delay(20);
}
