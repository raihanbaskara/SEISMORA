/* EduKit Simulasi Tsunami ESP32 — Firmware Terpadu (Web Dashboard + BTS7960 + Relay 5V + 1 Sensor HOME D4)
   Perubahan dari versi awal:
   1. Sensor HOME dipindah ke GPIO 4 (D4); sensor TOP dinonaktifkan (1 sensor saja).
   2. Motor Getar / Aerator 5V pakai Relay 1-Channel di GPIO 33 (ON/OFF digitalWrite, bukan PWM).
   3. HC-SR04 memakai filter median 5 sampel + kalibrasi 0% (21.5 cm) & 100% (18.0 cm air).
   4. WebServer Port 80 aktif via WiFi STA & mDNS http://tsunami.local/ (AP hotspot ESP32 dimatikan).
   5. Kalibrasi MS_PER_CM, EMPTY_DIST_CM, MAX_WATER_CM tersimpan permanen di Preferences (NVS).
   6. Mode WiFi Client (STA) + Broker MQTT Publik (hotspot AP ESP32 dimatikan):
      - Utama broker.emqx.io:1883, auto-fallback broker.hivemq.com:1883 (tanpa library MQTT eksternal).
      - WebServer lokal Port 80 tetap aktif pada IP WiFi STA & mDNS http://tsunami.local/.

   Library wajib: LiquidCrystal_I2C, MPU6050_tockn.
*/

#include <WiFi.h>
#include <WiFiClient.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <MPU6050_tockn.h>
#include "esp_timer.h"
#include "web_ui.h"

// ================= KREDENSIAL WIFI ROUTER / HOTSPOT =================
const char* WIFI_SSID     = "BASKARA";
const char* WIFI_PASSWORD = "12345678";

// ================= BROKER MQTT PUBLIK =================
const char* MQTT_BROKER_PRIMARY  = "broker.emqx.io";
const char* MQTT_BROKER_FALLBACK = "broker.hivemq.com";
const uint16_t MQTT_BROKER_PORT  = 1883;
const char* MQTT_TOPIC_STATUS    = "tsunami-edukit-amanda-2026/status";
const char* MQTT_TOPIC_CMD       = "tsunami-edukit-amanda-2026/cmd";

// ================= MAPPING PIN PCB FINAL =================
const int PB_KECIL  = 13;
const int PB_SEDANG = 12;
const int PB_BESAR  = 14;
const int PB_RESET  = 27;

const int MOTOR_RPWM = 26; // BTS7960 RPWM
const int MOTOR_LPWM = 25; // BTS7960 LPWM (R_EN & L_EN ke 3V3)

const int RELAY_VIBE_PIN   = 33;    // Relay 1-CH Aerator 5V
const bool RELAY_ACTIVE_HIGH = false; // Modul relay Aktif LOW (LOW = ON, HIGH = OFF)
const int VIBE_MOTOR_PIN   = 23;    // D23 — Modul Motor Getar 3-pin (IN->D23, VCC->5V, GND->GND, Aktif HIGH PWM)

const int BUZZER_PIN          = 5;     // Modul buzzer 3-pin
const bool BUZZER_ACTIVE_HIGH = false; // Modul buzzer Aktif LOW (LOW = bunyi, HIGH = mati)
const int LED_ESP_PIN     = 2;  // LED biru onboard ESP32 DevKit V1
const int TRIG_PIN        = 19; // HC-SR04 TRIG
const int ECHO_PIN        = 18; // HC-SR04 ECHO (via pembagi 1k & 2k/2.2k)
const int HOME_SENSOR_PIN = 4;  // D4 — Sensor batas bawah (aktif LOW)

// ================= PARAMETER DEFAULT =================
float emptyDistCm = 21.5f; // jarak kosong 0%
float maxWaterCm  = 18.0f; // tinggi air 100%
float msPerCm     = 160.0f;
int motorPwm      = 200;   // kecepatan motor katrol (80..255)
bool autoHome     = false;

const unsigned long HOME_TIMEOUT_MS = 20000;
const unsigned long JOG_SAFETY_MS   = 5000;
const bool INVERT_MOTOR_DIRECTION   = false;

// ================= OBJEK HARDWARE =================
WebServer server(80);
WiFiClient mqttTcp;
Preferences prefs;
LiquidCrystal_I2C lcd(0x27, 16, 2);
MPU6050 mpu6050(Wire);

bool staEnabledAtBoot = false;
bool mqttConnected = false;
int mqttBrokerIdx = 0; // 0 = broker.emqx.io, 1 = broker.hivemq.com
String mqttActiveBroker = "-";
unsigned long mqttLastReconnectAttempt = 0;
unsigned long mqttLastPublish = 0;
unsigned long mqttLastPing = 0;
unsigned long mqttLastRx = 0;
uint8_t mqttRxBuf[1024];
size_t mqttRxLen = 0;

enum RunState { NEED_HOME, READY, MOVING_UP, SIMULATION_ACTIVE, HOMING_DOWN, FAULT, MANUAL };
RunState runState = NEED_HOME;

struct Button {
  int pin;
  int rawLast;
  int stable;
  unsigned long changedAt;
};
Button buttons[4] = {
  {PB_KECIL,  HIGH, HIGH, 0},
  {PB_SEDANG, HIGH, HIGH, 0},
  {PB_BESAR,  HIGH, HIGH, 0},
  {PB_RESET,  HIGH, HIGH, 0}
};

String activeWarning = "Tekan RESET untuk homing";
String activeMode    = "Belum siap";
String temporaryWarning = "";
unsigned long temporaryWarningUntil = 0;

unsigned long motionStartedAt = 0, motionDurationMs = 0, buzzerUntil = 0, jogStartedAt = 0;
bool calTestActive = false;
unsigned long lastLcdUpdate = 0, lastLcdPage = 0, lastScrollUpdate = 0;
unsigned long lastMpuSample = 0, lastCrossing = 0, lastCrossingSeen = 0;
int lcdPage = 0, scrollOffset = 0;

// HC-SR04 Hardware-Interrupt Median + Smoothing Filter (tahan gangguan WiFi)
const int MEDIAN_SAMPLES = 9;
float distBuf[MEDIAN_SAMPLES] = {0};
int distCount = 0, distIdx = 0;
unsigned long lastUltrasonicMs = 0;
float distanceCm = -1.0f, smoothDistCm = -1.0f, waterLevelCm = 0.0f;
int waterPercent = 0;

volatile int64_t echoStartUs = 0;
volatile int64_t echoPulseUs = 0;
volatile bool echoDone = false;

void IRAM_ATTR onEchoChange() {
  int level = digitalRead(ECHO_PIN);
  int64_t t = esp_timer_get_time();
  if (level == HIGH) {
    echoStartUs = t;
  } else if (echoStartUs > 0) {
    int64_t dur = t - echoStartUs;
    if (dur >= 100 && dur <= 25000) {
      echoPulseUs = dur;
      echoDone = true;
    }
    echoStartUs = 0;
  }
}

// MPU6050
float vibrationHz = 0.0f, accX = 0.0f, accY = 0.0f, accZ = 0.0f;
float baseAx = 0.0f, previousHighPass = 0.0f;
bool mpuReady = false, hpReady = false;

bool buzzerRunning = false, relayOn = false;
int vibePwm = 0;

// ================= FUNGSI DASAR =================
bool sensorActive(int pin) { return digitalRead(pin) == LOW; }

void motorStop() {
  analogWrite(MOTOR_RPWM, 0);
  analogWrite(MOTOR_LPWM, 0);
}

void drivePulley(bool up, int pwm = -1) {
  int p = (pwm < 0) ? motorPwm : constrain(pwm, 80, 255);
  bool useRpwm = (up != INVERT_MOTOR_DIRECTION);
  if (useRpwm) {
    analogWrite(MOTOR_LPWM, 0);
    analogWrite(MOTOR_RPWM, p);
  } else {
    analogWrite(MOTOR_RPWM, 0);
    analogWrite(MOTOR_LPWM, p);
  }
}

void motorUp(int pwm = -1) { drivePulley(true, pwm); }

void motorDown(int pwm = -1) { drivePulley(false, pwm); }

unsigned long lcdRecoverAt = 0;
String lastLcdLine[2] = {"", ""};

void setRelay(bool on, int vibeStrength = 185) {
  bool changed = (relayOn != on);
  relayOn = on;
  bool level = RELAY_ACTIVE_HIGH ? on : !on;
  digitalWrite(RELAY_VIBE_PIN, level ? HIGH : LOW);
  vibePwm = on ? constrain(vibeStrength, 120, 255) : 0;
  analogWrite(VIBE_MOTOR_PIN, vibePwm);
  if (changed) {
    lcdRecoverAt = millis() + 150;
  }
}

bool buttonEvent(int i) {
  Button &b = buttons[i];
  int raw = digitalRead(b.pin);
  unsigned long now = millis();
  if (raw != b.rawLast) {
    b.rawLast = raw;
    b.changedAt = now;
  }
  if (now - b.changedAt >= 30 && raw != b.stable) {
    b.stable = raw;
    if (b.stable == LOW) return true;
  }
  return false;
}

String stateName(RunState st) {
  switch (st) {
    case NEED_HOME:         return "NEED_HOME";
    case READY:             return "READY";
    case MOVING_UP:         return "MOVING_UP";
    case SIMULATION_ACTIVE: return "SIMULATION_ACTIVE";
    case HOMING_DOWN:       return "HOMING_DOWN";
    case FAULT:             return "FAULT";
    case MANUAL:            return "MANUAL";
  }
  return "UNKNOWN";
}

String severityFor(int m) {
  if (m == 1) return "WASPADA";
  if (m == 2) return "BAHAYA";
  return "SANGAT BAHAYA, MENGUNGSI SECEPATNYA";
}

void printLine(int row, String s) {
  if (s.length() > 16) s = s.substring(0, 16);
  while (s.length() < 16) s += ' ';
  if (lastLcdLine[row] == s) return;
  lastLcdLine[row] = s;
  lcd.setCursor(0, row);
  lcd.print(s);
}

void scanI2C() {
  Serial.println("I2C scan:");
  int found = 0;
  for (uint8_t address = 1; address < 127; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  device found at 0x%02X\n", address);
      if (address == 0x68 || address == 0x69) mpuReady = true;
      found++;
    }
  }
  if (found == 0) Serial.println("  no I2C devices found - cek SDA(21)/SCL(22)");
}

void updateLCD() {
  unsigned long now = millis();
  bool needRecover = (lcdRecoverAt > 0 && now >= lcdRecoverAt);
  if (needRecover) {
    lcdRecoverAt = 0;
    lcd.init();
    lcd.backlight();
    lastLcdLine[0] = "";
    lastLcdLine[1] = "";
  }
  unsigned long lcdInterval = relayOn ? 400 : 250;
  if (!needRecover && now - lastLcdUpdate < lcdInterval) return;
  lastLcdUpdate = now;

  if (now - lastLcdPage >= 2500) {
    lastLcdPage = now;
    lcdPage = 1 - lcdPage;
  }

  char line[17];
  if (lcdPage == 0) {
    if (distanceCm >= 0) snprintf(line, sizeof(line), "Air:%4.1fcm %3d%%", waterLevelCm, waterPercent);
    else snprintf(line, sizeof(line), "Air: --.- cm");
  } else {
    snprintf(line, sizeof(line), "Frek:  %4.1f Hz", vibrationHz);
  }
  printLine(0, String(line));

  String msg = (temporaryWarning.length() > 0 && now < temporaryWarningUntil)
    ? temporaryWarning
    : (runState == MANUAL ? activeMode : activeWarning);
  if (now >= temporaryWarningUntil) temporaryWarning = "";
  if (msg.length() <= 16) {
    printLine(1, msg);
  } else {
    if (now - lastScrollUpdate >= 350) {
      lastScrollUpdate = now;
      scrollOffset++;
      if (scrollOffset >= (int)msg.length() + 4) scrollOffset = 0;
    }
    String padded = "    " + msg + "    ";
    if (scrollOffset + 16 > (int)padded.length()) scrollOffset = 0;
    printLine(1, padded.substring(scrollOffset, scrollOffset + 16));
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

void readWater() {
  unsigned long now = millis();
  if (now - lastUltrasonicMs < 80) return;
  lastUltrasonicMs = now;

  // Ambil hasil pantulan dari interrupt ping sebelumnya (non-blocking & bebas jeda WiFi)
  if (echoDone) {
    noInterrupts();
    int64_t us = echoPulseUs;
    echoDone = false;
    interrupts();

    float d = (float)us * 0.0343f / 2.0f;
    if (d >= 2.0f && d <= 250.0f) {
      distBuf[distIdx] = d;
      distIdx = (distIdx + 1) % MEDIAN_SAMPLES;
      if (distCount < MEDIAN_SAMPLES) distCount++;

      float med = calcMedian(distBuf, distCount);
      if (smoothDistCm < 0) smoothDistCm = med;
      else smoothDistCm = 0.45f * med + 0.55f * smoothDistCm;

      if (distanceCm < 0 || fabsf(smoothDistCm - distanceCm) >= 0.25f) {
        distanceCm = smoothDistCm;
      }

      float rawLevel = emptyDistCm - distanceCm;
      if (rawLevel < 0.35f) rawLevel = 0.0f;
      waterLevelCm = constrain(rawLevel, 0.0f, maxWaterCm);
      waterPercent = (maxWaterCm > 0.1f) ? (int)roundf((waterLevelCm / maxWaterCm) * 100.0f) : 0;
    }
  }

  // Kirim pulsa TRIG berikutnya (hasilnya akan ditangkap interrupt onEchoChange)
  noInterrupts();
  echoStartUs = 0;
  echoDone = false;
  interrupts();
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(3);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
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

inline void setBuzzerPin(bool on) {
  bool level = BUZZER_ACTIVE_HIGH ? on : !on;
  digitalWrite(BUZZER_PIN, level ? HIGH : LOW);
}

inline void stopBuzzer() {
  buzzerRunning = false;
  setBuzzerPin(false);
}

void startBuzzer(unsigned long ms) {
  buzzerUntil = millis() + ms;
  buzzerRunning = true;
}

void updateBuzzer() {
  if (!buzzerRunning || millis() >= buzzerUntil) {
    stopBuzzer();
    return;
  }
  setBuzzerPin(((millis() / 250) % 2) == 0);
}

void enterReady() {
  motorStop();
  calTestActive = false;
  setRelay(false); // Default getar & aerator mati saat standby
  stopBuzzer();
  runState = READY;
  activeMode = "Siap";
  activeWarning = "SEISMORA STANDBY";
  temporaryWarning = "SISTEM RESET";
  temporaryWarningUntil = millis() + 1500;
  scrollOffset = 0;
  lastLcdUpdate = millis() - 250;
  updateLCD();
}

void startHoming() {
  stopBuzzer();
  setRelay(false);
  calTestActive = false;
  activeMode = "RESET / HOMING";
  activeWarning = "Reset: kembali ke HOME";
  temporaryWarning = "";
  scrollOffset = 0;
  if (sensorActive(HOME_SENSOR_PIN)) {
    enterReady();
    return;
  }
  runState = HOMING_DOWN;
  motionStartedAt = millis();
  motorDown();
}

void startMode(int m) {
  if (runState != READY) return;
  calTestActive = false;
  float target = (m == 1) ? 4.0f : (m == 2) ? 8.0f : 12.0f;
  activeMode = (m == 1) ? "KECIL" : (m == 2) ? "SEDANG" : "BESAR";
  activeWarning = severityFor(m);
  temporaryWarning = "";
  scrollOffset = 0;
  int vibe = (m == 1) ? 175 : (m == 2) ? 215 : 255;
  setRelay(true, vibe); // Nyalakan relay aerator 5V + motor getar tambahan sesuai level mode
  stopBuzzer();
  lastLcdUpdate = millis() - 250;
  updateLCD();
  motionDurationMs = (unsigned long)(target * msPerCm);
  motionStartedAt = millis();
  runState = MOVING_UP;
  motorUp();
}

void finishUp() {
  motorStop();
  if (calTestActive) {
    calTestActive = false;
    runState = NEED_HOME;
    activeMode = "UKUR JARAK";
    activeWarning = "Ukur cm lalu isi di Web";
    return;
  }
  runState = SIMULATION_ACTIVE;
  unsigned long alarm = (activeMode == "KECIL") ? 5000UL : (activeMode == "SEDANG") ? 10000UL : 15000UL;
  startBuzzer(alarm);
}

void emergencyStop() {
  motorStop();
  calTestActive = false;
  setRelay(false);
  stopBuzzer();
  runState = NEED_HOME;
  activeMode = "STOP DARURAT";
  activeWarning = "Dihentikan - tekan RESET";
}

// ================= WEB SERVER & MQTT HANDLERS =================
String buildStatusJson() {
  String warnEsc = activeWarning;
  warnEsc.replace("\"", "'");
  String modeEsc = activeMode;
  modeEsc.replace("\"", "'");

  String json = "{";
  json += "\"state\":\"" + stateName(runState) + "\",";
  json += "\"mode\":\"" + modeEsc + "\",";
  json += "\"warning\":\"" + warnEsc + "\",";
  json += "\"distanceCm\":" + String(distanceCm, 1) + ",";
  json += "\"waterLevelCm\":" + String(waterLevelCm, 1) + ",";
  json += "\"waterPercent\":" + String(waterPercent) + ",";
  json += "\"vibrationHz\":" + String(vibrationHz, 1) + ",";
  json += "\"accX\":" + String(accX, 2) + ",";
  json += "\"accZ\":" + String(accZ, 2) + ",";
  json += "\"homeActive\":" + String(sensorActive(HOME_SENSOR_PIN) ? "true" : "false") + ",";
  json += "\"relayOn\":" + String(relayOn ? "true" : "false") + ",";
  json += "\"buzzerOn\":" + String(buzzerRunning ? "true" : "false") + ",";
  json += "\"mpuReady\":" + String(mpuReady ? "true" : "false") + ",";
  json += "\"wifiConnected\":" + String((WiFi.status() == WL_CONNECTED) ? "true" : "false") + ",";
  json += "\"staIp\":\"" + ((WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : String("--")) + "\",";
  json += "\"mqttConnected\":" + String(mqttConnected ? "true" : "false") + ",";
  json += "\"mqttBroker\":\"" + mqttActiveBroker + "\",";
  json += "\"msPerCm\":" + String(msPerCm, 1) + ",";
  json += "\"emptyDistCm\":" + String(emptyDistCm, 1) + ",";
  json += "\"maxWaterCm\":" + String(maxWaterCm, 1) + ",";
  json += "\"motorPwm\":" + String(motorPwm) + ",";
  json += "\"autoHome\":" + String(autoHome ? "true" : "false");
  json += "}";
  return json;
}

String executeCommand(const String& act, int val, bool hasVal) {
  String msg = "OK";

  if (act == "reset") {
    if (sensorActive(HOME_SENSOR_PIN)) enterReady();
    else startHoming();
    msg = "Homing ke sensor HOME (D4) dijalankan";
  } else if (act == "small" || act == "medium" || act == "large") {
    if (runState != READY) {
      msg = "Gagal: Tekan RESET dulu sampai HOME";
    } else {
      startMode(act == "small" ? 1 : (act == "medium" ? 2 : 3));
      msg = "Simulasi " + activeMode + " dimulai";
    }
  } else if (act == "stop") {
    emergencyStop();
    msg = "STOP DARURAT diaktifkan";
  } else if (act == "relay_toggle") {
    setRelay(!relayOn);
    msg = String("Getar / Relay 5V: ") + (relayOn ? "ON" : "OFF");
  } else if (act == "relay_on") {
    setRelay(true);
    msg = "Getar / Relay 5V: NYALA";
  } else if (act == "relay_off") {
    setRelay(false);
    msg = "Getar / Relay 5V: MATI";
  } else if (act == "set_pwm") {
    motorPwm = constrain(hasVal ? val : motorPwm, 80, 255);
    prefs.begin("tsunami", false);
    prefs.putInt("motorPwm", motorPwm);
    prefs.end();
    if (runState == MOVING_UP || (runState == MANUAL && activeMode == "PATAHAN NAIK")) motorUp(motorPwm);
    else if (runState == HOMING_DOWN || (runState == MANUAL && activeMode == "PATAHAN TURUN")) motorDown(motorPwm);
    msg = "Kecepatan katrol diset ke PWM " + String(motorPwm);
  } else if (act == "buzzer_toggle") {
    if (buzzerRunning) {
      stopBuzzer();
      msg = "Buzzer: OFF";
    } else {
      startBuzzer(5000UL);
      msg = "Buzzer Test: ON (5 detik)";
    }
  } else if (act == "auto_home_toggle") {
    autoHome = !autoHome;
    prefs.begin("tsunami", false);
    prefs.putBool("autoHome", autoHome);
    prefs.end();
    msg = String("Auto-Homing: ") + (autoHome ? "ON" : "OFF");
  } else if (act == "jog_up") {
    runState = MANUAL;
    activeMode = "PATAHAN NAIK";
    jogStartedAt = millis();
    motorUp(motorPwm);
    msg = "Patahan naik";
  } else if (act == "jog_down") {
    if (sensorActive(HOME_SENSOR_PIN)) {
      motorStop();
      msg = "Sudah di batas HOME (D4)";
    } else {
      runState = MANUAL;
      activeMode = "PATAHAN TURUN";
      jogStartedAt = millis();
      motorDown(motorPwm);
      msg = "Patahan turun";
    }
  } else if (act == "jog_stop") {
    motorStop();
    calTestActive = false;
    if (runState == MANUAL) {
      runState = sensorActive(HOME_SENSOR_PIN) ? READY : NEED_HOME;
      activeMode = (runState == READY) ? "Siap" : "Belum siap";
      activeWarning = (runState == READY) ? "SEISMORA STANDBY" : "Tekan RESET untuk homing";
    }
    msg = "Patahan berhenti";
  } else if (act == "cal_test_1s") {
    if (runState != READY) {
      msg = "Tekan RESET dulu sampai HOME (D4)!";
    } else {
      calTestActive = true;
      runState = MOVING_UP;
      activeMode = "UJI 1 DETIK";
      activeWarning = "Ukur tinggi naik (cm)";
      temporaryWarning = "";
      scrollOffset = 0;
      setRelay(false);
      stopBuzzer();
      motionDurationMs = 1000UL;
      motionStartedAt = millis();
      motorUp();
      msg = "Uji naik 1 detik dimulai — ukur pakai penggaris";
    }
  } else {
    msg = "Perintah tidak dikenal";
  }
  return msg;
}

void saveCalibrationValues(float newMsPerCm, float newEmptyDistCm, float newMaxWaterCm) {
  msPerCm     = constrain(newMsPerCm, 20.0f, 3000.0f);
  emptyDistCm = constrain(newEmptyDistCm, 5.0f, 200.0f);
  maxWaterCm  = constrain(newMaxWaterCm, 1.0f, 100.0f);

  prefs.begin("tsunami", false);
  prefs.putFloat("msPerCm", msPerCm);
  prefs.putFloat("emptyDistCm", emptyDistCm);
  prefs.putFloat("maxWaterCm", maxWaterCm);
  prefs.end();
}

// ================= KLIEN MQTT 3.1.1 BUILT-IN (TCP 1883) =================
size_t mqttEncodeRemLen(uint8_t* dst, size_t len) {
  size_t i = 0;
  do {
    uint8_t b = len % 128;
    len /= 128;
    if (len > 0) b |= 0x80;
    dst[i++] = b;
  } while (len > 0);
  return i;
}

bool mqttPublishRaw(const char* topic, const String& payload) {
  if (!mqttConnected || !mqttTcp.connected()) return false;
  size_t tLen = strlen(topic);
  size_t pLen = payload.length();
  size_t remLen = 2 + tLen + pLen;
  if (remLen > 1200) return false;

  uint8_t hdr[8];
  size_t hPos = 0;
  hdr[hPos++] = 0x30; // PUBLISH QoS 0
  hPos += mqttEncodeRemLen(hdr + hPos, remLen);

  uint8_t buf[1220];
  memcpy(buf, hdr, hPos);
  buf[hPos++] = (tLen >> 8) & 0xFF;
  buf[hPos++] = tLen & 0xFF;
  memcpy(buf + hPos, topic, tLen);
  hPos += tLen;
  memcpy(buf + hPos, payload.c_str(), pLen);
  hPos += pLen;
  if (mqttTcp.write(buf, hPos) != hPos) {
    mqttConnected = false;
    mqttActiveBroker = "-";
    mqttTcp.stop();
    return false;
  }
  return true;
}

void mqttSendSubscribe(const char* topic) {
  uint16_t tLen = strlen(topic);
  size_t remLen = 2 + 2 + tLen + 1;
  uint8_t buf[160];
  size_t pos = 0;
  buf[pos++] = 0x82; // SUBSCRIBE (QoS 1 header flag required)
  pos += mqttEncodeRemLen(buf + pos, remLen);
  buf[pos++] = 0x00;
  buf[pos++] = 0x01; // Packet ID = 1
  buf[pos++] = (tLen >> 8) & 0xFF;
  buf[pos++] = tLen & 0xFF;
  memcpy(buf + pos, topic, tLen);
  pos += tLen;
  buf[pos++] = 0x00; // QoS 0
  mqttTcp.write(buf, pos);
}

String jsonExtractString(const String& json, const String& key) {
  String pat = "\"" + key + "\"";
  int idx = json.indexOf(pat);
  if (idx < 0) return "";
  int colon = json.indexOf(':', idx + pat.length());
  if (colon < 0) return "";
  int q1 = json.indexOf('"', colon + 1);
  if (q1 < 0) return "";
  int q2 = json.indexOf('"', q1 + 1);
  if (q2 < 0) return "";
  return json.substring(q1 + 1, q2);
}

bool jsonHasKey(const String& json, const String& key) {
  return json.indexOf("\"" + key + "\"") >= 0;
}

float jsonExtractFloat(const String& json, const String& key, float fallback) {
  String pat = "\"" + key + "\"";
  int idx = json.indexOf(pat);
  if (idx < 0) return fallback;
  int colon = json.indexOf(':', idx + pat.length());
  if (colon < 0) return fallback;
  int s = colon + 1;
  while (s < (int)json.length() && (json[s] == ' ' || json[s] == '"')) s++;
  int e = s;
  while (e < (int)json.length() && (isDigit(json[e]) || json[e] == '.' || json[e] == '-')) e++;
  if (e <= s) return fallback;
  return json.substring(s, e).toFloat();
}

void handleMqttIncoming(const String& topic, const String& payload) {
  if (topic != MQTT_TOPIC_CMD) return;
  String msg = payload;
  msg.trim();
  if (msg.length() == 0) return;

  if (msg.startsWith("{")) {
    if (jsonHasKey(msg, "cal")) {
      float m = jsonExtractFloat(msg, "msPerCm", msPerCm);
      float e = jsonExtractFloat(msg, "emptyDistCm", emptyDistCm);
      float x = jsonExtractFloat(msg, "maxWaterCm", maxWaterCm);
      saveCalibrationValues(m, e, x);
      Serial.println("MQTT Cal saved");
    } else {
      String act = jsonExtractString(msg, "action");
      bool hasVal = jsonHasKey(msg, "val");
      int val = hasVal ? (int)roundf(jsonExtractFloat(msg, "val", motorPwm)) : motorPwm;
      if (act.length() > 0) {
        String res = executeCommand(act, val, hasVal);
        Serial.println("MQTT Cmd [" + act + "] -> " + res);
      }
    }
  } else {
    int colon = msg.indexOf(':');
    if (colon > 0) {
      String act = msg.substring(0, colon);
      int val = msg.substring(colon + 1).toInt();
      executeCommand(act, val, true);
    } else {
      executeCommand(msg, motorPwm, false);
    }
  }
  mqttPublishRaw(MQTT_TOPIC_STATUS, buildStatusJson());
  mqttLastPublish = millis();
}

bool mqttConnectBroker() {
  const char* host = (mqttBrokerIdx == 0) ? MQTT_BROKER_PRIMARY : MQTT_BROKER_FALLBACK;
  mqttTcp.stop();
  mqttRxLen = 0;

  Serial.printf("MQTT connecting to %s:%u...\n", host, MQTT_BROKER_PORT);
  if (!mqttTcp.connect(host, MQTT_BROKER_PORT, 2000)) {
    Serial.printf("MQTT TCP failed (%s)\n", host);
    mqttBrokerIdx = 1 - mqttBrokerIdx;
    return false;
  }

  String clientId = "tsunami-esp32-" + String((uint32_t)(ESP.getEfuseMac() & 0xFFFFFF), HEX);
  size_t idLen = clientId.length();
  size_t remLen = 10 + 2 + idLen;

  uint8_t pkt[128];
  size_t pos = 0;
  pkt[pos++] = 0x10; // CONNECT
  pos += mqttEncodeRemLen(pkt + pos, remLen);
  pkt[pos++] = 0x00; pkt[pos++] = 0x04;
  pkt[pos++] = 'M'; pkt[pos++] = 'Q'; pkt[pos++] = 'T'; pkt[pos++] = 'T';
  pkt[pos++] = 0x04; // MQTT 3.1.1
  pkt[pos++] = 0x02; // Clean session
  pkt[pos++] = 0x00; pkt[pos++] = 30; // KeepAlive = 30s
  pkt[pos++] = (idLen >> 8) & 0xFF;
  pkt[pos++] = idLen & 0xFF;
  memcpy(pkt + pos, clientId.c_str(), idLen);
  pos += idLen;

  mqttTcp.write(pkt, pos);

  unsigned long t0 = millis();
  while (mqttTcp.available() < 4 && millis() - t0 < 2000) delay(10);
  if (mqttTcp.available() < 4) {
    mqttTcp.stop();
    mqttBrokerIdx = 1 - mqttBrokerIdx;
    return false;
  }

  uint8_t ack[4];
  mqttTcp.read(ack, 4);
  if (ack[0] != 0x20 || ack[3] != 0x00) {
    mqttTcp.stop();
    mqttBrokerIdx = 1 - mqttBrokerIdx;
    return false;
  }

  mqttConnected = true;
  mqttActiveBroker = host;
  mqttLastRx = millis();
  mqttLastPing = millis();
  mqttSendSubscribe(MQTT_TOPIC_CMD);
  mqttPublishRaw(MQTT_TOPIC_STATUS, buildStatusJson());
  mqttLastPublish = millis();
  Serial.printf("MQTT connected: %s (topic %s)\n", host, MQTT_TOPIC_STATUS);
  return true;
}

void mqttLoop() {
  if (!staEnabledAtBoot) return;
  unsigned long now = millis();
  static unsigned long lastWifiRetry = 0;

  if (WiFi.status() != WL_CONNECTED) {
    mqttConnected = false;
    mqttActiveBroker = "-";
    if (now - lastWifiRetry >= 10000) {
      lastWifiRetry = now;
      WiFi.reconnect();
    }
    return;
  }

  if (!mqttConnected || !mqttTcp.connected()) {
    mqttConnected = false;
    mqttActiveBroker = "-";
    if (now - mqttLastReconnectAttempt >= 5000) {
      mqttLastReconnectAttempt = now;
      mqttConnectBroker();
    }
    return;
  }

  while (mqttTcp.available() && mqttRxLen < sizeof(mqttRxBuf)) {
    mqttRxBuf[mqttRxLen++] = (uint8_t)mqttTcp.read();
    mqttLastRx = now;
  }

  // Decode complete MQTT packets from buffer
  size_t consumed = 0;
  while (consumed + 2 <= mqttRxLen) {
    uint8_t hdr = mqttRxBuf[consumed];
    size_t remLen = 0, mul = 1, i = consumed + 1;
    bool lenOk = false;
    while (i < mqttRxLen) {
      uint8_t d = mqttRxBuf[i++];
      remLen += (size_t)(d & 0x7F) * mul;
      mul *= 128;
      if ((d & 0x80) == 0) { lenOk = true; break; }
      if (i - (consumed + 1) >= 4) { consumed = mqttRxLen; break; }
    }
    if (!lenOk || i + remLen > mqttRxLen) break;

    uint8_t pktType = hdr & 0xF0;
    if (pktType == 0x30 && remLen >= 2) {
      uint16_t tLen = ((uint16_t)mqttRxBuf[i] << 8) | mqttRxBuf[i + 1];
      size_t pStart = i + 2 + tLen;
      uint8_t qos = (hdr >> 1) & 0x03;
      if (qos > 0) pStart += 2;
      if (pStart <= i + remLen) {
        String topic;
        topic.reserve(tLen);
        for (size_t k = 0; k < tLen; k++) topic += (char)mqttRxBuf[i + 2 + k];
        if (qos == 1 && i + 2 + tLen + 2 <= i + remLen) {
          uint8_t puback[4] = {0x40, 0x02, mqttRxBuf[i + 2 + tLen], mqttRxBuf[i + 2 + tLen + 1]};
          mqttTcp.write(puback, 4);
        }
        String payload;
        size_t pLen = (i + remLen) - pStart;
        payload.reserve(pLen);
        for (size_t k = 0; k < pLen; k++) payload += (char)mqttRxBuf[pStart + k];
        handleMqttIncoming(topic, payload);
      }
    }
    consumed = i + remLen;
  }
  if (consumed > 0) {
    if (consumed < mqttRxLen) memmove(mqttRxBuf, mqttRxBuf + consumed, mqttRxLen - consumed);
    mqttRxLen -= consumed;
  }

  if (now - mqttLastPing >= 15000) {
    mqttLastPing = now;
    uint8_t ping[2] = {0xC0, 0x00};
    if (mqttTcp.write(ping, 2) != 2) {
      mqttConnected = false;
      mqttActiveBroker = "-";
      mqttTcp.stop();
      return;
    }
  }

  if (now - mqttLastRx > 45000) {
    mqttConnected = false;
    mqttActiveBroker = "-";
    mqttTcp.stop();
    return;
  }

  if (now - mqttLastPublish >= 600) {
    mqttLastPublish = now;
    mqttPublishRaw(MQTT_TOPIC_STATUS, buildStatusJson());
  }
}

void handleRoot() {
  server.sendHeader("Content-Encoding", "gzip");
  server.send_P(200, "text/html; charset=utf-8", (const char*)WEB_UI_GZ, WEB_UI_GZ_LEN);
}

void handleApiStatus() {
  server.send(200, "application/json", buildStatusJson());
}

void handleApiCmd() {
  String act = server.arg("action");
  bool hasVal = server.hasArg("val");
  int val = hasVal ? server.arg("val").toInt() : motorPwm;
  String msg = executeCommand(act, val, hasVal);
  mqttPublishRaw(MQTT_TOPIC_STATUS, buildStatusJson());
  server.send(200, "application/json", "{\"ok\":true,\"message\":\"" + msg + "\"}");
}

void handleApiCal() {
  float newMs  = server.hasArg("msPerCm")     ? server.arg("msPerCm").toFloat()     : msPerCm;
  float newEmp = server.hasArg("emptyDistCm") ? server.arg("emptyDistCm").toFloat() : emptyDistCm;
  float newMax = server.hasArg("maxWaterCm")  ? server.arg("maxWaterCm").toFloat()  : maxWaterCm;
  saveCalibrationValues(newMs, newEmp, newMax);
  mqttPublishRaw(MQTT_TOPIC_STATUS, buildStatusJson());
  server.send(200, "application/json", "{\"ok\":true,\"message\":\"Kalibrasi tersimpan permanen di ESP32\"}");
}

// ================= SETUP & LOOP =================
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nEduKit Tsunami ESP32 + Web Starting");

  pinMode(PB_KECIL,  INPUT_PULLUP);
  pinMode(PB_SEDANG, INPUT_PULLUP);
  pinMode(PB_BESAR,  INPUT_PULLUP);
  pinMode(PB_RESET,  INPUT_PULLUP);
  pinMode(MOTOR_RPWM, OUTPUT);
  pinMode(MOTOR_LPWM, OUTPUT);
  pinMode(RELAY_VIBE_PIN, OUTPUT);
  pinMode(VIBE_MOTOR_PIN, OUTPUT);
  setRelay(false); // Default aerator & motor getar mati saat alat hidup
  pinMode(BUZZER_PIN, OUTPUT);
  stopBuzzer();
  pinMode(LED_ESP_PIN, OUTPUT);
  digitalWrite(LED_ESP_PIN, HIGH); // Nyalakan LED biru ESP32
  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);
  attachInterrupt(digitalPinToInterrupt(ECHO_PIN), onEchoChange, CHANGE);
  pinMode(HOME_SENSOR_PIN, INPUT_PULLUP);

  motorStop();
  stopBuzzer();

  // Muat kalibrasi tersimpan
  prefs.begin("tsunami", true);
  msPerCm     = prefs.getFloat("msPerCm", 160.0f);
  emptyDistCm = prefs.getFloat("emptyDistCm", 21.5f);
  maxWaterCm  = prefs.getFloat("maxWaterCm", 18.0f);
  motorPwm    = constrain(prefs.getInt("motorPwm", 200), 80, 255);
  autoHome    = prefs.getBool("autoHome", false);
  prefs.end();

  // Beep singkat tanda alat menyala (1 detik)
  setBuzzerPin(true);
  delay(1000);
  setBuzzerPin(false);

  Wire.begin(21, 22);
  Wire.setClock(25000); // lebih tahan noise saat motor/aerator aktif
  scanI2C();

  lcd.init();
  lcd.backlight();
  printLine(0, "SEISMORA EDUKIT");
  printLine(1, "Konek WiFi...");

  if (mpuReady) {
    mpu6050.begin();
  } else {
    Serial.println("PERINGATAN: MPU6050 tidak terdeteksi.");
  }

  // Hotspot AP ESP32 dimatikan: hanya pakai mode client WiFi (WIFI_STA) untuk konek ke router/hotspot & MQTT publik
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(false); // cegah jitter interrupt akibat modem sleep
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 7000) delay(100);
  bool wifiConnected = (WiFi.status() == WL_CONNECTED);
  staEnabledAtBoot = true;

  if (wifiConnected) {
    Serial.printf("STA IP: %s\n", WiFi.localIP().toString().c_str());
    printLine(0, "WEB IP:");
    printLine(1, WiFi.localIP().toString());
  } else {
    Serial.printf("Menunggu WiFi SSID: %s ...\n", WIFI_SSID);
    printLine(0, "Menunggu WiFi:");
    printLine(1, String(WIFI_SSID));
  }
  delay(1500);

  if (MDNS.begin("tsunami")) {
    Serial.println("mDNS aktif: http://tsunami.local/");
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleApiStatus);
  server.on("/api/cmd", HTTP_POST, handleApiCmd);
  server.on("/api/cal", HTTP_POST, handleApiCal);
  server.onNotFound(handleRoot);
  server.begin();

  runState = NEED_HOME;
  activeWarning = "Tekan RESET untuk homing";

  if (wifiConnected) {
    mqttConnectBroker();
  }
}

void loop() {
  server.handleClient();
  mqttLoop();
  readWater();
  readMpu();
  updateBuzzer();
  updateLCD();

  unsigned long now = millis();

  // Kedip LED biru ESP32 (lambat 500ms saat standby, cepat 150ms saat simulasi/gerak)
  static unsigned long lastLedBlink = 0;
  static bool ledState = false;
  unsigned long blinkInterval = (runState == READY || runState == NEED_HOME) ? 500 : 150;
  if (now - lastLedBlink >= blinkInterval) {
    lastLedBlink = now;
    ledState = !ledState;
    digitalWrite(LED_ESP_PIN, ledState ? HIGH : LOW);
  }

  static unsigned long lastSerialLog = 0;
  if (now - lastSerialLog >= 1000) {
    lastSerialLog = now;
    Serial.printf("state=%s | dist=%.1f | water=%.1fcm (%d%%) | vib=%.1fHz | HOME=%d | RELAY=%d | VIBE=%d\n",
      stateName(runState).c_str(), distanceCm, waterLevelCm, waterPercent, vibrationHz,
      sensorActive(HOME_SENSOR_PIN), relayOn ? 1 : 0, vibePwm);
  }

  bool small  = buttonEvent(0);
  bool medium = buttonEvent(1);
  bool large  = buttonEvent(2);
  bool reset  = buttonEvent(3);

  if (reset) {
    if (sensorActive(HOME_SENSOR_PIN)) enterReady();
    else startHoming();
  }

  if (runState == HOMING_DOWN) {
    if (sensorActive(HOME_SENSOR_PIN)) {
      enterReady();
    } else if (now - motionStartedAt >= HOME_TIMEOUT_MS) {
      motorStop();
      runState = FAULT;
      activeWarning = "ERROR: cek sensor HOME D4";
    }
  }

  if (runState == READY) {
    if (small) startMode(1);
    else if (medium) startMode(2);
    else if (large) startMode(3);
  }

  if (runState == MOVING_UP) {
    if (now - motionStartedAt >= motionDurationMs) {
      finishUp();
    }
  }

  if (runState == SIMULATION_ACTIVE && autoHome && !buzzerRunning) {
    startHoming();
  }

  if (runState == MANUAL) {
    if (now - jogStartedAt >= JOG_SAFETY_MS || (activeMode == "PATAHAN TURUN" && sensorActive(HOME_SENSOR_PIN))) {
      motorStop();
      runState = sensorActive(HOME_SENSOR_PIN) ? READY : NEED_HOME;
      activeMode = (runState == READY) ? "Siap" : "Belum siap";
      activeWarning = (runState == READY) ? "SEISMORA STANDBY" : "Tekan RESET untuk homing";
    }
  }
}
