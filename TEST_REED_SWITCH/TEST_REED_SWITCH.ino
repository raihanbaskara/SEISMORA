/* =====================================================================
   TEST KHUSUS REED SWITCH (D4) + 4 PUSH BUTTON (PB1..PB4)
   - Motor katrol, relay aerator, WiFi, & MQTT DINONAKTIFKAN (aman diuji).
   - Buka Serial Monitor (115200 baud) DAN lihat layar LCD 16x2:
     * Baris 1 LCD : Status raw pin D4 (GPIO 4) -> HIGH(1) atau LOW(0)
     * Baris 2 LCD : Status raw 4 tombol PB1(13), PB2(12), PB3(14), PB4(27)
     * LED biru ESP32 (GPIO 2) : MENYALA otomatis saat D4 membaca LOW
   ===================================================================== */

#include <Wire.h>
#include <LiquidCrystal_I2C.h>

const int HOME_SENSOR_PIN = 4;   // D4 — Reed switch / sensor magnet

const int PB1_PIN = 13; // PB1
const int PB2_PIN = 12; // PB2
const int PB3_PIN = 14; // PB3
const int PB4_PIN = 27; // PB4

const int MOTOR_RPWM = 26;
const int MOTOR_LPWM = 25;
const int RELAY_PIN  = 33;
const int BUZZER_PIN = 5;
const int LED_PIN    = 2;

// Pin cadangan dipantau pasif di Serial untuk mendeteksi kalau kabel reed masuk pin lain
const int EXTRA_PINS[] = {15, 32, 34, 35};
const int EXTRA_COUNT  = sizeof(EXTRA_PINS) / sizeof(EXTRA_PINS[0]);

LiquidCrystal_I2C lcd(0x27, 16, 2);

int lastD4 = -1;
int lastPb[4] = {-1, -1, -1, -1};
int lastExtra[4] = {-1, -1, -1, -1};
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
  Serial.println("\n=== TEST REED SWITCH (D4) & PB 1..4 ===");

  // Pastikan semua aktuator MATI aman
  pinMode(MOTOR_RPWM, OUTPUT); digitalWrite(MOTOR_RPWM, LOW);
  pinMode(MOTOR_LPWM, OUTPUT); digitalWrite(MOTOR_LPWM, LOW);
  pinMode(RELAY_PIN, OUTPUT);  digitalWrite(RELAY_PIN, HIGH); // Relay aktif-LOW -> MATI
  pinMode(BUZZER_PIN, OUTPUT); digitalWrite(BUZZER_PIN, HIGH); // Buzzer aktif-LOW -> MATI
  pinMode(LED_PIN, OUTPUT);    digitalWrite(LED_PIN, LOW);

  pinMode(HOME_SENSOR_PIN, INPUT_PULLUP);
  pinMode(PB1_PIN, INPUT_PULLUP);
  pinMode(PB2_PIN, INPUT_PULLUP);
  pinMode(PB3_PIN, INPUT_PULLUP);
  pinMode(PB4_PIN, INPUT_PULLUP);

  for (int i = 0; i < EXTRA_COUNT; i++) {
    pinMode(EXTRA_PINS[i], INPUT);
    lastExtra[i] = digitalRead(EXTRA_PINS[i]);
  }

  Wire.begin(21, 22);
  Wire.setClock(25000);
  lcd.init();
  lcd.backlight();
  lcdLine(0, "TEST REED D4");
  lcdLine(1, "Tempelkan magnet");
  delay(900);
}

void loop() {
  int d4 = digitalRead(HOME_SENSOR_PIN);
  int pb[4] = {
    digitalRead(PB1_PIN),
    digitalRead(PB2_PIN),
    digitalRead(PB3_PIN),
    digitalRead(PB4_PIN)
  };

  // Nyalakan LED biru onboard ESP32 jika D4 membaca LOW
  digitalWrite(LED_PIN, (d4 == LOW) ? HIGH : LOW);

  bool changed = (d4 != lastD4);
  for (int i = 0; i < 4; i++) {
    if (pb[i] != lastPb[i]) changed = true;
  }

  for (int i = 0; i < EXTRA_COUNT; i++) {
    int v = digitalRead(EXTRA_PINS[i]);
    if (v != lastExtra[i]) {
      lastExtra[i] = v;
      Serial.printf("[INFO] Pin cadangan GPIO %d berubah menjadi %s\n",
                    EXTRA_PINS[i], v == LOW ? "LOW(0)" : "HIGH(1)");
    }
  }

  unsigned long now = millis();
  if (changed || now - lastPrintMs >= 800) {
    lastPrintMs = now;
    bool adaMagnet = (d4 == LOW);
    if (changed) {
      lastD4 = d4;
      for (int i = 0; i < 4; i++) lastPb[i] = pb[i];

      // Update LCD baris 1 & 2 hanya saat ada perubahan
      String row0 = adaMagnet ? "ADA MAGNET! (D4)" : "TDK ADA MAGNET  ";
      char row1[17];
      snprintf(row1, sizeof(row1), "1:%d 2:%d 3:%d 4:%d",
               pb[0] == LOW ? 1 : 0,
               pb[1] == LOW ? 1 : 0,
               pb[2] == LOW ? 1 : 0,
               pb[3] == LOW ? 1 : 0);
      lcdLine(0, row0);
      lcdLine(1, String(row1));
    }

    // Cetak status jelas ke Serial Monitor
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
