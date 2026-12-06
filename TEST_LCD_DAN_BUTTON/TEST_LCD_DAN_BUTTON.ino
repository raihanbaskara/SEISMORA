/* Sketch Tes LCD 16x2 I2C + 4 Push Button + HC-SR04 + MPU6050 + Buzzer
   (WiFi, Telegram, & Motor dinonaktifkan untuk tes PCB bertahap)

   Pin sesuai skematik PCB:
   - LCD I2C  : SDA = GPIO 21, SCL = GPIO 22 (Alamat: 0x27 atau 0x3F)
   - MPU6050  : SDA = GPIO 21, SCL = GPIO 22 (Alamat: 0x68 / 0x69)
   - PB1 (KECIL)  : GPIO 13 -> GND
   - PB2 (SEDANG) : GPIO 12 -> GND
   - PB3 (BESAR)  : GPIO 14 -> GND
   - PB4 (RESET)  : GPIO 27 -> GND
   - HC-SR04  : TRIG = GPIO 19, ECHO = GPIO 18 (lewat pembagi 1k & 2k/2.2k ke GND)
   - Buzzer   : GPIO 5 (aktif)
   - Relay    : GPIO 33 (Relay 1-CH Motor/Aerator 5V)
   - BTS7960  : RPWM = GPIO 26, LPWM = GPIO 25 (R_EN & L_EN ke 3V3)
   - Magnet   : Sensor HOME LM393 DO -> GPIO 4 (D4, aktif LOW)
   Library: LiquidCrystal_I2C, MPU6050_tockn
   Serial Monitor: 115200 baud
*/

#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <MPU6050_tockn.h>

const int PB_KECIL   = 13;
const int PB_SEDANG  = 12;
const int PB_BESAR   = 14;
const int PB_RESET   = 27;

const int MOTOR_RPWM      = 26; // BTS7960 RPWM
const int MOTOR_LPWM      = 25; // BTS7960 LPWM
const int MOTOR_TEST_PWM  = 180; // 0..255
const bool INVERT_MOTOR_DIRECTION = false;

const int BUZZER_PIN      = 5;
const int LED_ESP_PIN     = 2;  // LED biru onboard ESP32 DevKit V1
const int RELAY_VIBE_PIN  = 33; // Relay 1-CH Motor/Aerator 5V
const bool RELAY_ACTIVE_HIGH = false; // Modul relay Aktif LOW (LOW = ON, HIGH = OFF)
const int TRIG_PIN        = 19;
const int ECHO_PIN        = 18;
const int HOME_SENSOR_PIN = 4; // D4 (LM393 Reed Switch DO -> GPIO 4)

// Kalibrasi tangki:
// Jarak sensor ke air saat KOSONG (0%) = 21.5 cm
// Tinggi air saat PENUH (100%)         = 18.0 cm (jarak ke sensor = 3.5 cm)
// (Kalau maksudmu 100% saat Jarak terbaca = 18.0 cm, ubah MAX_WATER_CM menjadi 3.5f)
const float EMPTY_DIST_CM = 21.5f;
const float MAX_WATER_CM  = 18.0f;

// Ubah ke 0x3F jika hasil I2C scan di Serial Monitor menunjukkan 0x3F
LiquidCrystal_I2C lcd(0x27, 16, 2);
MPU6050 mpu6050(Wire);

struct ButtonTest {
  int pin;
  const char* nama;
  int rawLast;
  int stable;
  unsigned long changedAt;
  unsigned long count;
};

ButtonTest buttons[4] = {
  {PB_KECIL,  "PB1 KECIL",  HIGH, HIGH, 0, 0},
  {PB_SEDANG, "PB2 SEDANG", HIGH, HIGH, 0, 0},
  {PB_BESAR,  "PB3 BESAR",  HIGH, HIGH, 0, 0},
  {PB_RESET,  "PB4 RESET",  HIGH, HIGH, 0, 0}
};

String lastPressedText = "";
unsigned long showButtonUntil = 0;
unsigned long beepUntil = 0;
int homeRawLast = HIGH, homeStable = HIGH;
unsigned long homeChangedAt = 0;
bool relayOn = false;

unsigned long lcdRecoverAt = 0;
unsigned long lastPeriodicRecover = 0;
String lastLine[2] = {"", ""};

void setRelay(bool on) {
  bool changed = (relayOn != on);
  relayOn = on;
  bool level = RELAY_ACTIVE_HIGH ? on : !on;
  digitalWrite(RELAY_VIBE_PIN, level ? HIGH : LOW);
  if (changed) {
    lcdRecoverAt = millis() + 150;
    lastPeriodicRecover = millis();
  }
}

void motorStop() {
  analogWrite(MOTOR_RPWM, 0);
  analogWrite(MOTOR_LPWM, 0);
}
void drivePulley(bool up) {
  bool useRpwm = (up != INVERT_MOTOR_DIRECTION);
  if (useRpwm) {
    analogWrite(MOTOR_LPWM, 0);
    analogWrite(MOTOR_RPWM, MOTOR_TEST_PWM);
  } else {
    analogWrite(MOTOR_RPWM, 0);
    analogWrite(MOTOR_LPWM, MOTOR_TEST_PWM);
  }
}

void motorUp()   { drivePulley(true); }
void motorDown() { drivePulley(false); }

// Variabel HC-SR04
const int MEDIAN_SAMPLES = 5;
float distBuf[MEDIAN_SAMPLES] = {0};
int distCount = 0;
int distIdx = 0;
float distanceCm = -1.0f;
float waterLevelCm = 0.0f;
int waterPercent = 0;
unsigned long lastUltrasonicMs = 0;

// Variabel MPU6050 (algoritma sama dengan SIMULASI_TSUNAMI.ino)
bool mpuReady = false;
bool hpReady = false;
float accX = 0.0f, accY = 0.0f, accZ = 0.0f;
float baseAx = 0.0f, previousHighPass = 0.0f, vibrationHz = 0.0f;
unsigned long lastMpuSample = 0, lastCrossing = 0, lastCrossingSeen = 0;

// Bergantian halaman LCD baris 2 (HC-SR04 <-> MPU6050)
int lcdPage = 0;
unsigned long lastLcdPage = 0;

void printLine(int row, String s) {
  if (s.length() > 16) s = s.substring(0, 16);
  while (s.length() < 16) s += ' ';
  if (lastLine[row] == s) return; // jangan kirim I2C berulang jika teks sama
  lastLine[row] = s;
  lcd.setCursor(0, row);
  lcd.print(s);
}

void checkLcdRecover() {
  unsigned long now = millis();
  bool need = (lcdRecoverAt > 0 && now >= lcdRecoverAt);
  if (relayOn && now - lastPeriodicRecover >= 2000) {
    lastPeriodicRecover = now;
    need = true;
  }
  if (need) {
    lcdRecoverAt = 0;
    lcd.init();
    lcd.backlight();
    lastLine[0] = "";
    lastLine[1] = "";
  }
}

void scanI2C() {
  Serial.println("=== Scan I2C ===");
  int found = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  Ditemukan perangkat I2C di alamat: 0x%02X", addr);
      if (addr == 0x27 || addr == 0x3F) Serial.print(" (LCD I2C)");
      if (addr == 0x68 || addr == 0x69) {
        Serial.print(" (MPU6050)");
        mpuReady = true;
      }
      Serial.println();
      found++;
    }
  }
  if (found == 0) {
    Serial.println("  TIDAK ADA perangkat I2C terdeteksi! Cek 5V, GND, SDA(21), SCL(22).");
  }
}

float calcMedian(const float *arr, int n) {
  float tmp[MEDIAN_SAMPLES];
  for (int i = 0; i < n; i++) tmp[i] = arr[i];
  for (int i = 0; i < n - 1; i++) {
    for (int j = i + 1; j < n; j++) {
      if (tmp[j] < tmp[i]) {
        float t = tmp[i];
        tmp[i] = tmp[j];
        tmp[j] = t;
      }
    }
  }
  return tmp[n / 2];
}

void readUltrasonic() {
  unsigned long now = millis();
  if (now - lastUltrasonicMs < 60) return;
  lastUltrasonicMs = now;

  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(3);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long us = pulseIn(ECHO_PIN, HIGH, 25000);
  if (us == 0) {
    if (distCount == 0) distanceCm = -1.0f;
    return;
  }

  float d = us * 0.0343f / 2.0f;
  if (d < 2.0f || d > 400.0f) return;

  distBuf[distIdx] = d;
  distIdx = (distIdx + 1) % MEDIAN_SAMPLES;
  if (distCount < MEDIAN_SAMPLES) distCount++;

  float med = calcMedian(distBuf, distCount);
  if (distanceCm < 0 || fabsf(med - distanceCm) >= 0.2f) {
    distanceCm = med;
  }

  float rawLevel = EMPTY_DIST_CM - distanceCm;
  if (rawLevel < 0.3f) rawLevel = 0.0f;

  waterLevelCm = constrain(rawLevel, 0.0f, MAX_WATER_CM);
  waterPercent = (int)roundf((waterLevelCm / MAX_WATER_CM) * 100.0f);
}

void readMpu() {
  if (!mpuReady) return;
  unsigned long now = millis();
  if (now - lastMpuSample < 10) return;
  lastMpuSample = now;

  mpu6050.update();
  accX = mpu6050.getAccX();
  accY = mpu6050.getAccY();
  accZ = mpu6050.getAccZ();

  if (!hpReady) {
    baseAx = accX;
    previousHighPass = 0.0f;
    hpReady = true;
    return;
  }

  baseAx += 0.02f * (accX - baseAx);
  float hp = accX - baseAx;
  const float threshold = 0.04f;

  if (previousHighPass < threshold && hp >= threshold) {
    if (lastCrossing) {
      unsigned long period = now - lastCrossing;
      if (period >= 50 && period <= 3000) vibrationHz = 1000.0f / period;
    }
    lastCrossing = now;
    lastCrossingSeen = now;
  }
  previousHighPass = hp;
  if (lastCrossingSeen && now - lastCrossingSeen > 3000) vibrationHz = 0.0f;
}

void updateDisplay() {
  unsigned long now = millis();
  if (now - lastLcdPage >= 2500) {
    lastLcdPage = now;
    lcdPage = (lcdPage + 1) % 3;
  }

  char line0[17];
  snprintf(
    line0, sizeof(line0),
    "1:%d 2:%d 3:%d 4:%d",
    digitalRead(PB_KECIL)  == LOW ? 1 : 0,
    digitalRead(PB_SEDANG) == LOW ? 1 : 0,
    digitalRead(PB_BESAR)  == LOW ? 1 : 0,
    digitalRead(PB_RESET)  == LOW ? 1 : 0
  );
  printLine(0, String(line0));

  if (lastPressedText.length() > 0 && now < showButtonUntil) {
    printLine(1, lastPressedText);
    return;
  }

  if (lcdPage == 0) {
    if (distanceCm < 0) {
      printLine(1, "HCSR: Tidak ada!");
    } else {
      char line1[17];
      if (distanceCm < 100.0f) {
        snprintf(line1, sizeof(line1), "J%4.1f A%4.1f %3d%%", distanceCm, waterLevelCm, waterPercent);
      } else {
        snprintf(line1, sizeof(line1), "J%4.0f A%4.1f %3d%%", distanceCm, waterLevelCm, waterPercent);
      }
      printLine(1, String(line1));
    }
  } else if (lcdPage == 1) {
    if (!mpuReady) {
      printLine(1, "MPU: Tidak ada!");
    } else {
      char line1[17];
      snprintf(line1, sizeof(line1), "G:%4.1fHz X:%5.2f", vibrationHz, accX);
      printLine(1, String(line1));
    }
  } else {
    char line1[17];
    snprintf(line1, sizeof(line1), "HOME:%d RELAY:%s", (digitalRead(HOME_SENSOR_PIN) == LOW) ? 1 : 0, relayOn ? "ON" : "OFF");
    printLine(1, String(line1));
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== TES LCD + PB + HC-SR04 + MPU6050 ===");

  for (int i = 0; i < 4; i++) {
    pinMode(buttons[i].pin, INPUT_PULLUP);
  }
  pinMode(MOTOR_RPWM, OUTPUT);
  pinMode(MOTOR_LPWM, OUTPUT);
  motorStop();
  pinMode(LED_ESP_PIN, OUTPUT);
  digitalWrite(LED_ESP_PIN, HIGH); // Nyalakan LED biru ESP32
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  setRelay(false);
  pinMode(RELAY_VIBE_PIN, OUTPUT);
  setRelay(false);
  // Tes bunyi buzzer singkat saat alat baru menyala (2x beep)
  digitalWrite(BUZZER_PIN, HIGH); delay(120); digitalWrite(BUZZER_PIN, LOW);
  delay(80);
  digitalWrite(BUZZER_PIN, HIGH); delay(120); digitalWrite(BUZZER_PIN, LOW);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(HOME_SENSOR_PIN, INPUT_PULLUP);
  digitalWrite(TRIG_PIN, LOW);

  Wire.begin(21, 22);
  Wire.setClock(25000); // lebih tahan noise saat motor aktif
  scanI2C();

  lcd.init();
  lcd.backlight();
  printLine(0, "TES LCD+PB+SENS");
  printLine(1, mpuReady ? "MPU6050: OK" : "MPU6050: NO!");

  if (mpuReady) {
    mpu6050.begin();
  } else {
    Serial.println("PERINGATAN: MPU6050 (0x68) tidak ditemukan! Cek 5V, GND, SDA(21), SCL(22).");
  }

  delay(1000);
  readUltrasonic();
  readMpu();
  updateDisplay();
}

void loop() {
  unsigned long now = millis();
  bool changed = false;

  // Kedip LED biru ESP32 setiap 500 ms (indikator sistem berjalan)
  static unsigned long lastLedBlink = 0;
  static bool ledState = false;
  if (now - lastLedBlink >= 500) {
    lastLedBlink = now;
    ledState = !ledState;
    digitalWrite(LED_ESP_PIN, ledState ? HIGH : LOW);
  }

  for (int i = 0; i < 4; i++) {
    ButtonTest &b = buttons[i];
    int raw = digitalRead(b.pin);
    if (raw != b.rawLast) {
      b.rawLast = raw;
      b.changedAt = now;
    }
    if (now - b.changedAt >= 30 && raw != b.stable) {
      b.stable = raw;
      changed = true;
      if (b.stable == LOW) {
        b.count++;
        if (b.pin == PB_KECIL) {
          setRelay(!relayOn);
          lastPressedText = String("AERATOR: ") + (relayOn ? "ON" : "OFF");
        } else if (b.pin == PB_SEDANG) {
          lastPressedText = "BTS: MOTOR NAIK";
        } else if (b.pin == PB_BESAR) {
          lastPressedText = "BTS: MOTOR TURUN";
        } else if (b.pin == PB_RESET) {
          setRelay(false);
          motorStop();
          lastPressedText = "ALL STOP / OFF";
        }
        showButtonUntil = now + 2000;
        beepUntil = now + 80;
        digitalWrite(BUZZER_PIN, HIGH);
        Serial.printf("[TEKAN] %s (GPIO %d) | total=%lu | RELAY=%s\n", b.nama, b.pin, b.count, relayOn ? "ON" : "OFF");
      } else {
        Serial.printf("[LEPAS] %s (GPIO %d)\n", b.nama, b.pin);
      }
    }
  }

  // Jalankan BTS7960 hanya selama PB2 (naik) atau PB3 (turun) ditahan
  if (buttons[1].stable == LOW && buttons[2].stable == HIGH) {
    motorUp();
  } else if (buttons[2].stable == LOW && buttons[1].stable == HIGH) {
    if (digitalRead(HOME_SENSOR_PIN) == LOW) motorStop();
    else motorDown();
  } else {
    motorStop();
  }

  int homeRaw = digitalRead(HOME_SENSOR_PIN);
  if (homeRaw != homeRawLast) {
    homeRawLast = homeRaw;
    homeChangedAt = now;
  }
  if (now - homeChangedAt >= 30 && homeRaw != homeStable) {
    homeStable = homeRaw;
    changed = true;
    if (homeStable == LOW) {
      lastPressedText = "HOME: MAGNET OK!";
      showButtonUntil = now + 1800;
      beepUntil = now + 80;
      digitalWrite(BUZZER_PIN, HIGH);
      Serial.println("[SENSOR HOME D4] Magnet TERDETEKSI (LOW)");
    } else {
      Serial.println("[SENSOR HOME D4] Magnet LEPAS (HIGH)");
    }
  }

  if (beepUntil > 0 && now >= beepUntil) {
    beepUntil = 0;
    digitalWrite(BUZZER_PIN, LOW);
  }

  readUltrasonic();
  readMpu();

  static unsigned long lastSerialLog = 0;
  if (now - lastSerialLog >= 500) {
    lastSerialLog = now;
    if (distanceCm < 0) {
      Serial.print("HC-SR04: tidak terbaca");
    } else {
      Serial.printf("HC-SR04: Jarak=%.1fcm Water=%.1fcm (%d%%)", distanceCm, waterLevelCm, waterPercent);
    }
    if (mpuReady) {
      Serial.printf(" | MPU: Getar=%.1fHz Acc(X=%.2f, Y=%.2f, Z=%.2f)", vibrationHz, accX, accY, accZ);
    } else {
      Serial.print(" | MPU: tidak terdeteksi");
    }
    Serial.printf(" | HOME(D4)=%s | RELAY=%s\n",
      (digitalRead(HOME_SENSOR_PIN) == LOW) ? "ON" : "OFF",
      relayOn ? "ON" : "OFF");
  }

  static unsigned long lastRefresh = 0;
  bool forceRecover = (lcdRecoverAt > 0 && now >= lcdRecoverAt) || (relayOn && now - lastPeriodicRecover >= 2000);
  checkLcdRecover();
  unsigned long lcdInterval = relayOn ? 800 : 250;
  if (changed || forceRecover || now - lastRefresh >= lcdInterval) {
    lastRefresh = now;
    updateDisplay();
  }
}
