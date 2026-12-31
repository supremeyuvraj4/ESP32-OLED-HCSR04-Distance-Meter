// ============================================================================
// ESP32 Ultrasonic Distance Meter (I2C SSD1306 128x64 OLED + HC-SR04)
// Zero external libraries required (uses built-in Wire.h + ssd1306_i2c.h).
//
// Features:
//   - Auto-detects SSD1306 OLED at I2C 0x3C or 0x3D
//   - Median-of-5 filtering + light smoothing for rock-steady readings
//   - Large numeric readout, secondary dual-unit line, and live bar graph
//   - BOOT button (GPIO 0):
//       * Short press: cycle unit (CM -> IN -> M -> MM)
//       * Long press (~0.8s): freeze / unfreeze (HOLD) current reading
//   - Serial monitor (115200 baud): live telemetry + commands:
//       * 'u' = cycle unit, 'h' = toggle HOLD, 'i' = I2C scan
//
// IMPORTANT WIRING NOTE:
//   Standard HC-SR04 ECHO outputs 5V. ESP32 GPIOs are 3.3V ONLY!
//   Use a voltage divider on ECHO (1k ohm to ECHO, 2k/2.2k ohm to GND).
// ============================================================================

#include <Arduino.h>
#include <Wire.h>
#include <algorithm>
#include "ssd1306_i2c.h"

// ---------------- Pin Configuration ----------------
static constexpr int OLED_SDA_PIN = 21;  // Default ESP32 I2C0 SDA (change to 26 for I2C1)
static constexpr int OLED_SCL_PIN = 22;  // Default ESP32 I2C0 SCL (change to 25 for I2C1)
static constexpr uint8_t OLED_ADDR = 0x3C;

static constexpr int TRIG_PIN     = 5;   // HC-SR04 TRIG (output)
static constexpr int ECHO_PIN     = 18;  // HC-SR04 ECHO (input, via 5V->3.3V divider!)
static constexpr int BOOT_BTN_PIN = 0;   // Onboard BOOT button (active-low)

// ---------------- Measurement Settings ----------------
static constexpr float MIN_RANGE_CM      = 2.0f;
static constexpr float MAX_RANGE_CM      = 400.0f;
static constexpr float BAR_MAX_CM        = 200.0f;   // Full-scale length of bar graph
static constexpr uint32_t ECHO_TIMEOUT_US = 30000;   // ~5.1 m round-trip timeout
static constexpr uint32_t PING_GAP_MS    = 60;       // HC-SR04 datasheet min cycle time
static constexpr int FILTER_SAMPLES      = 5;        // Median filter window
static constexpr float EMA_ALPHA         = 0.35f;    // Smoothing factor (0..1)
static constexpr uint32_t LONG_PRESS_MS  = 800;

enum DisplayUnit : uint8_t {
  UNIT_CM = 0,
  UNIT_IN,
  UNIT_M,
  UNIT_MM,
  UNIT_COUNT
};

static const char* UNIT_LABELS[UNIT_COUNT] = { "CM", "IN", "M", "MM" };

SSD1306_I2C oled;

static DisplayUnit currentUnit = UNIT_CM;
static bool holdMode = false;
static bool hasReading = false;
static bool heldValid = false;
static float filteredCm = 0.0f;
static float heldCm = 0.0f;

static float sampleBuf[FILTER_SAMPLES] = {0};
static int sampleCount = 0;
static int sampleIdx = 0;

static unsigned long lastPingMs = 0;
static unsigned long lastSerialMs = 0;
static unsigned long lastOledRetryMs = 0;

// BOOT button state
static bool btnDown = false;
static bool longFired = false;
static unsigned long btnDownAt = 0;

// ---------------- Helpers ----------------
static void runI2CScan() {
  Serial.printf("I2C scan on SDA=GPIO%d, SCL=GPIO%d...\n", OLED_SDA_PIN, OLED_SCL_PIN);
  int found = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    if (SSD1306_I2C::probeAddress(addr)) {
      Serial.printf("  Found device at 0x%02X\n", addr);
      found++;
    }
  }
  if (found == 0) {
    Serial.println("  No I2C devices found. Check VCC(3V3), GND, SDA, SCL wiring.");
  }
}

static float measureOnceCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(3);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  unsigned long durationUs = pulseIn(ECHO_PIN, HIGH, ECHO_TIMEOUT_US);
  if (durationUs == 0) return -1.0f;

  // Speed of sound at ~20 C: 343 m/s -> 0.0343 cm/us (divide by 2 for round trip)
  float cm = (durationUs * 0.0343f) * 0.5f;
  if (cm < MIN_RANGE_CM || cm > MAX_RANGE_CM) return -1.0f;
  return cm;
}

static void pushSample(float cm) {
  if (cm < 0.0f) {
    // Require a couple of misses before dropping reading
    if (sampleCount > 0) sampleCount--;
    if (sampleCount == 0) hasReading = false;
    return;
  }

  sampleBuf[sampleIdx] = cm;
  sampleIdx = (sampleIdx + 1) % FILTER_SAMPLES;
  if (sampleCount < FILTER_SAMPLES) sampleCount++;

  float sorted[FILTER_SAMPLES];
  for (int i = 0; i < sampleCount; i++) sorted[i] = sampleBuf[i];
  std::sort(sorted, sorted + sampleCount);
  float median = sorted[sampleCount / 2];

  if (!hasReading) {
    filteredCm = median;
    hasReading = true;
  } else {
    filteredCm = EMA_ALPHA * median + (1.0f - EMA_ALPHA) * filteredCm;
  }
}

static void cycleUnit() {
  currentUnit = static_cast<DisplayUnit>((currentUnit + 1) % UNIT_COUNT);
  Serial.printf("Unit -> %s\n", UNIT_LABELS[currentUnit]);
}

static void toggleHold() {
  holdMode = !holdMode;
  if (holdMode) {
    heldValid = hasReading;
    heldCm = filteredCm;
  }
  Serial.printf("Mode -> %s\n", holdMode ? "HOLD" : "LIVE");
}

static void pollButton() {
  bool pressed = (digitalRead(BOOT_BTN_PIN) == LOW);
  unsigned long now = millis();

  if (pressed && !btnDown) {
    btnDown = true;
    longFired = false;
    btnDownAt = now;
  } else if (pressed && btnDown && !longFired && (now - btnDownAt >= LONG_PRESS_MS)) {
    longFired = true;
    toggleHold();
  } else if (!pressed && btnDown) {
    if (!longFired && (now - btnDownAt >= 35)) {
      cycleUnit();
    }
    btnDown = false;
  }
}

static void pollSerial() {
  while (Serial.available()) {
    char c = tolower(Serial.read());
    if (c == 'u') cycleUnit();
    else if (c == 'h') toggleHold();
    else if (c == 'i') runI2CScan();
  }
}

static void drawSplash() {
  if (!oled.isReady()) return;
  oled.clear();
  oled.drawRect(0, 0, 128, 64, true);
  oled.drawRect(2, 2, 124, 60, true);
  oled.drawCenteredText(14, "HC-SR04", 2, true);
  oled.drawCenteredText(35, "DISTANCE METER", 1, true);
  oled.drawCenteredText(47, "ESP32 + OLED", 1, true);
  oled.display();
  delay(1200);
}

static void renderDisplay(bool valid, float cm) {
  if (!oled.isReady()) return;
  oled.clear();

  // ---- Top Header (yellow zone on dual-color OLEDs: y=0..12) ----
  oled.drawText(2, 2, "DISTANCE", 1, true);

  const char* badge = holdMode ? "HOLD" : UNIT_LABELS[currentUnit];
  int16_t badgeW = oled.textWidth(badge, 1) + 6;
  int16_t badgeX = 127 - badgeW;
  oled.fillRect(badgeX, 0, badgeW, 11, true);
  oled.drawText(badgeX + 3, 2, badge, 1, false);
  oled.drawHLine(0, 12, 128, true);

  // ---- Main Readout (y=17..38) ----
  if (!valid) {
    oled.drawCenteredText(20, "---", 3, true);
    oled.drawCenteredText(43, "OUT OF RANGE", 1, true);
  } else {
    char valBuf[16];
    char unitBuf[8];
    char subBuf[28];

    float inches = cm / 2.54f;
    float meters = cm / 100.0f;
    long mm = lroundf(cm * 10.0f);

    switch (currentUnit) {
      case UNIT_CM:
        snprintf(valBuf, sizeof(valBuf), "%.1f", cm);
        strcpy(unitBuf, "cm");
        snprintf(subBuf, sizeof(subBuf), "%.1f in  |  %ld mm", inches, mm);
        break;
      case UNIT_IN:
        snprintf(valBuf, sizeof(valBuf), "%.1f", inches);
        strcpy(unitBuf, "in");
        snprintf(subBuf, sizeof(subBuf), "%.1f cm  |  %.2f m", cm, meters);
        break;
      case UNIT_M:
        snprintf(valBuf, sizeof(valBuf), "%.2f", meters);
        strcpy(unitBuf, "m");
        snprintf(subBuf, sizeof(subBuf), "%.1f cm  |  %.1f in", cm, inches);
        break;
      case UNIT_MM:
      default:
        snprintf(valBuf, sizeof(valBuf), "%ld", mm);
        strcpy(unitBuf, "mm");
        snprintf(subBuf, sizeof(subBuf), "%.1f cm  |  %.1f in", cm, inches);
        break;
    }

    // Use scale 3 when it fits neatly with the unit label, else scale 2
    uint8_t scale = 3;
    int16_t vw = oled.textWidth(valBuf, scale);
    int16_t uw = oled.textWidth(unitBuf, 1);
    if (vw + 4 + uw > 124) {
      scale = 2;
      vw = oled.textWidth(valBuf, scale);
    }

    int16_t totalW = vw + 4 + uw;
    int16_t startX = (128 - totalW) / 2;
    int16_t valY = (scale == 3) ? 17 : 21;
    int16_t unitY = valY + (7 * scale) - 8;

    oled.drawText(startX, valY, valBuf, scale, true);
    oled.drawText(startX + vw + 4, unitY, unitBuf, 1, true);
    oled.drawCenteredText(41, subBuf, 1, true);
  }

  // ---- Bottom Bar Graph (0 .. BAR_MAX_CM) ----
  oled.drawRect(2, 51, 124, 9, true);
  if (valid) {
    float frac = constrain(cm / BAR_MAX_CM, 0.0f, 1.0f);
    int16_t fillW = (int16_t)lroundf(frac * 120.0f);
    if (fillW > 0) {
      oled.fillRect(4, 53, fillW, 5, true);
    }
  }
  // Subtle quarter scale ticks beneath bar
  oled.drawVLine(2, 61, 2, true);
  oled.drawVLine(32, 61, 2, true);
  oled.drawVLine(63, 61, 3, true);
  oled.drawVLine(94, 61, 2, true);
  oled.drawVLine(125, 61, 2, true);

  oled.display();
}

// ---------------- Arduino Entry Points ----------------
void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== ESP32 HC-SR04 + I2C OLED Distance Meter ===");
  Serial.printf("Pins -> OLED SDA:%d SCL:%d | HC-SR04 TRIG:%d ECHO:%d | BOOT:%d\n",
                OLED_SDA_PIN, OLED_SCL_PIN, TRIG_PIN, ECHO_PIN, BOOT_BTN_PIN);
  Serial.println("Commands: 'u' = cycle unit, 'h' = toggle HOLD, 'i' = I2C scan");

  pinMode(TRIG_PIN, OUTPUT);
  digitalWrite(TRIG_PIN, LOW);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);

  if (oled.begin(OLED_SDA_PIN, OLED_SCL_PIN, OLED_ADDR)) {
    Serial.printf("OLED initialized at I2C 0x%02X\n", oled.address());
    drawSplash();
  } else {
    Serial.println("ERROR: SSD1306 OLED not detected!");
    runI2CScan();
  }
}

void loop() {
  pollButton();
  pollSerial();

  unsigned long now = millis();

  // Retry OLED init every 2s if disconnected at boot
  if (!oled.isReady() && (now - lastOledRetryMs >= 2000)) {
    lastOledRetryMs = now;
    if (oled.begin(OLED_SDA_PIN, OLED_SCL_PIN, OLED_ADDR)) {
      Serial.printf("OLED connected at I2C 0x%02X\n", oled.address());
    }
  }

  if (now - lastPingMs >= PING_GAP_MS) {
    lastPingMs = now;

    if (!holdMode) {
      float rawCm = measureOnceCm();
      pushSample(rawCm);
    }

    float showCm = holdMode ? heldCm : filteredCm;
    bool valid = holdMode ? heldValid : hasReading;
    renderDisplay(valid, showCm);

    if (now - lastSerialMs >= 250) {
      lastSerialMs = now;
      if (valid) {
        Serial.printf("[%s] %.1f cm | %.1f in | %.2f m | %ld mm\n",
                      holdMode ? "HOLD" : "LIVE",
                      showCm, showCm / 2.54f, showCm / 100.0f, lroundf(showCm * 10.0f));
      } else {
        Serial.println("[LIVE] OUT OF RANGE");
      }
    }
  }

  delay(5);
}
