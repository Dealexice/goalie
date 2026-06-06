# Motorized Goalkeeper — Firmware Guide

**Board:** ESP32-S3 (Arduino framework)
**Motor driver:** DRV8833 (dual-PWM H-bridge)
**Display:** GM009605 0.96" OLED (SSD1306, 128×64, I2C)
**Language:** C++ (.ino / .cpp)
**Required Libraries:** `U8g2lib.h`, `Wire.h`

This document covers the system operation workflow and complete firmware. The full sketch in §2 is the authoritative copy and matches `goalkeeper/goalkeeper.ino`.

---

## Bill of Materials

| # | Component | Qty | Notes |
|:--|:----------|:----|:------|
| 1 | ESP32-S3 DevKitC | 1 | GPIO 4–9 are general-purpose on the S3 (on a classic WROOM-32, 6–11 are flash pins and won't work). |
| 2 | HC-SR04 Ultrasonic Sensor | 2 | One for tracking, one for goal detection |
| 3 | DRV8833 motor driver carrier | 1 | Dual H-bridge; only channel A used. Inputs are 3.3 V-compatible. |
| 4 | DC Motor (HP Deskjet carriage) | 1 | Small brushed motor from a salvaged inkjet printer |
| 5 | GM009605 0.96" OLED (SSD1306, 128×64, I2C) | 1 | Default address 0x3C (some modules 0x3D). Powered from **3.3 V**. |
| 6 | Microswitch (lever-type) | 2 | Normally-open, for left and right endstop limits (GPIO 18 and 19) |
| 7 | 10 kΩ resistor | 2 | ECHO voltage dividers (upper leg) |
| 8 | 20 kΩ resistor | 2 | ECHO voltage dividers (lower leg) |
| 9 | 100 µF electrolytic capacitor | 1 | Bulk decoupling across the DRV8833 motor supply (VM) |
| 10 | Full-size breadboard (830 tie-point) | 1 | — |
| 11 | Jumper wires (M-M, M-F) | ~30 | Assorted lengths |
| 12 | 5 V power source | 1 | Powers ESP32-S3 and both HC-SR04 sensors directly |
| 13 | DSN6000AUD buck step-up module (5 V → 9 V) | 1 | Boosts 5 V input to 9 V to power the DRV8833 VM rail and DC motor |

> **⚠️ DRV8833 limits.** Motor supply (VM): **2.7–10.8 V**. Current: **1.5 A continuous /
> 2 A peak** per channel. If the motor stalls above ~1.5 A the driver's protection cuts out —
> the firmware brakes at the endstops and homes gently to avoid this.

---

## 1. System Operation Workflow

### Step 1 — System Boot and Hardware Initialization

1. **Power step-up:** The 5 V source feeds the DSN6000AUD buck step-up converter, which boosts the supply to 9 V. This 9 V rail powers the DRV8833 motor driver VM pin and the DC motor.
2. **Logic boot:** The original 5 V source also powers the ESP32-S3 directly (via its 5V/VIN pin) and supplies the VCC lines of both HC-SR04 ultrasonic sensors.
3. **Display initialization:** The GM009605 OLED is connected to the ESP32-S3 I2C bus (SDA → GPIO 8, SCL → GPIO 9) and powered from the ESP32's 3.3 V pin. On boot it displays `GOALKEEPER / Goals: 0`.
4. **Safety verification:** The firmware configures internal pull-up resistors on GPIO 18 (left limit switch) and GPIO 19 (right limit switch). These asynchronous hardware safety overrides cut motor drive instantly if the carriage reaches either rail end, protecting the timing belt.

### Step 2 — Environmental Sensing (Ball Tracking)

1. **Sonic emission:** The ESP32-S3 drops the tracking sensor TRIG pin (GPIO 4) low, pulses it high for 10 µs, then sets it low again to emit an ultrasonic burst.
2. **Echo capture:** The sensor's ECHO pin returns a 5 V pulse whose duration equals the sound wave flight time. This 5 V signal passes through a 10 kΩ / 20 kΩ resistor voltage divider, dividing it safely to 3.3 V before reaching ESP32-S3 GPIO 5.

   `5V × 20kΩ / (10kΩ + 20kΩ) = 3.33V`

3. **Timeout protection:** `pulseIn()` is called with a bounded timeout (capped at ~6 ms, corresponding to ~1 m round-trip). This prevents the main loop from freezing when the ball leaves the sensor's field of view.

### Step 3 — Kinematic and Control Math

1. **Position acquisition:** The carriage-mounted tracking sensor reading establishes the goalie's coordinate position relative to the ball's position on the goalie's travel axis.
2. **Error evaluation:** The firmware computes spatial error: `Error = Xtarget − Xcurrent`. A velocity estimate from the measured loop `dt` projects the ball's position a fixed look-ahead horizon (`PREDICT_MS`) into the future, giving `predicted` as the actual setpoint.
3. **Dead-zone evaluation:** The error is evaluated symmetrically against `DEAD_ZONE_CM` (±1.5 cm). If the error falls within this band, the motor command drops to a hard brake, eliminating endless jittering around the target.

### Step 4 — Actuation and High-Frequency PWM

1. **Safety switch intercept:** Before issuing any motor command, `setMotor()` reads both limit switches. If the commanded direction would drive the carriage into a triggered endstop, the direction is instantly overwritten to 0 (brake), protecting the timing belt.
2. **Direction phase selection:** For a positive error, the ESP32-S3 sets DRV8833 AIN1 = PWM, AIN2 = LOW to drive in one direction. For a negative error it swaps to AIN1 = LOW, AIN2 = PWM for the opposite direction.
3. **Inductive speed scaling:** An 8-bit `ledcWrite()` duty cycle (0–255, scaled proportionally to error magnitude) is applied at 20 kHz to the active DRV8833 input. The driver switches the full 9 V supply to the motor at this frequency; the motor's natural inductance smooths the pulses into variable rotational speed without generating human-audible motor hum.

### Step 5 — Score Tracking and Display Refresh

1. **Staggered goal ping:** After the tracking ping completes, the code waits 2 ms before triggering the goal-line HC-SR04 (TRIG → GPIO 6, ECHO → GPIO 7). This stagger prevents ultrasonic crosstalk between the two sensors.
2. **Debounced goal event:** If the beam is broken (reading drops below `GOAL_THRESHOLD_CM`), the code checks a `goalActive` software flag and a millisecond debounce timer (`GOAL_DEBOUNCE_MS`). If both conditions pass, the score increments and `goalActive` is set to prevent double-counting.
3. **OLED frame-buffer push:** A score change triggers `updateDisplay()`. The ESP32-S3 clears the U8g2 frame buffer, draws the new `Goals: X` string with an enlarged font, and transmits the full 128×64 bitmask over I2C to the OLED panel.
4. **Loop timing:** The loop measures its own elapsed time. If all operations finish in under 10 ms, the microcontroller sleeps for the remainder to maintain a strict, deterministic 100 Hz (10 ms) execution cycle.

### Serial distance test (sensor bring-up)

With `DEBUG_SERIAL` enabled, every `DIAG_INTERVAL_MS` (250 ms) the firmware prints **both**
ultrasonic readings to the Serial Monitor at **115200 baud** — use this to verify and calibrate
each sensor before tuning the control loop:

```
Track = 23.4 cm  (pred 22.1, err 7.1)   |   Goal = 41.2 cm
Track = --.- cm (OOR)                    |   Goal = 6.5 cm
```

- **Track** shows the EMA-filtered tracking distance (with the predicted position and control
  error) when a ball is in range, or the raw reading / `OOR` (out of range) otherwise.
- **Goal** shows the raw goal-line distance; it drops below `GOAL_THRESHOLD_CM` as the ball
  crosses the line.
- `OOR` means no echo returned within `ECHO_TIMEOUT_US` (nothing within ~1 m).

---

## 2. Full Firmware Sketch

Compile and upload `goalkeeper/goalkeeper.ino`. This listing is identical to that file.

```cpp
// ═══════════════════════════════════════════════════════════════
//  MOTORIZED GOALKEEPER — ESP32 Firmware
//
//  Board    : ESP32-S3 (Arduino framework)
//  Driver   : DRV8833 (dual-PWM in/in control; nSLEEP tied HIGH in hardware)
//  Display  : GM009605 0.96" OLED (SSD1306, 128x64, I2C @ 0x3C)
//  Libraries: U8g2lib.h, Wire.h
//
//  Control model (1-D):
//    The tracking HC-SR04 reads the ball's position on the goalie's
//    axis. The loop drives the carriage so that reading converges to
//    TARGET_CM (the reading when the paddle is aligned with the ball).
//    Limit switches + a power-on homing routine establish the rail ends.
//
//  NOTE on the LEDC API: this targets the Arduino-ESP32 *v3.x* pin-based
//  API (ledcAttach(pin, freq, res) + ledcWrite(pin, duty)). On core v2.x
//  use ledcSetup(ch,...) + ledcAttachPin(pin, ch) + ledcWrite(ch, duty).
//
//  SERIAL DISTANCE TEST: with DEBUG_SERIAL on, both ultrasonic sensors are
//  printed to the Serial Monitor (115200 baud) every DIAG_INTERVAL_MS so you
//  can verify/calibrate the tracking and goal-line sensors live.
// ═══════════════════════════════════════════════════════════════

#include <U8g2lib.h>
#include <Wire.h>

// ─── Pin Definitions (ESP32-S3) ──────────────────────────────
#define TRIG_TRACK    4
#define ECHO_TRACK    5       // 5V->3.3V divider on ECHO
#define TRIG_GOAL     6
#define ECHO_GOAL     7       // 5V->3.3V divider on ECHO
#define AIN1          15      // DRV8833 AIN1 (PWM)
#define AIN2          16      // DRV8833 AIN2 (PWM)
// DRV8833 nSLEEP is tied HIGH in hardware (see wiring guide). The driver's
// internal pulldowns hold AIN1/AIN2 LOW (coast) during boot, so the motor
// stays still until setup() configures PWM.
#define LIMIT_LEFT    18      // INPUT_PULLUP, LOW = pressed
#define LIMIT_RIGHT   19      // INPUT_PULLUP, LOW = pressed
#define I2C_SDA       8
#define I2C_SCL       9

// ─── Tunable Constants ───────────────────────────────────────
#define TARGET_CM         15.0f   // reading when ball is aligned w/ paddle (CALIBRATE)
#define DEAD_ZONE_CM      1.5f    // |error| below this -> brake (threshold only)
#define BALL_MAX_CM       55.0f   // ignore readings beyond this
#define PREDICT_MS        40.0f   // fixed look-ahead horizon (ms)
#define KP_DUTY           14.0f   // PWM duty per cm of error
#define GOAL_THRESHOLD_CM 8.0f
#define GOAL_DEBOUNCE_MS  1500
#define LOOP_MS           10
#define MIN_PWM_DUTY      90
#define MAX_PWM_DUTY      255
#define EMA_ALPHA         0.4f
#define HOMING_CENTER_MS  800     // ms from left endstop to center @ MIN_PWM_DUTY
#define HOMING_TIMEOUT_MS 8000    // abort homing if endstop never trips
#define ECHO_TIMEOUT_US   6000    // ~1m round-trip; bounds idle-loop blocking

// ─── PWM Configuration (v3.x pin-based LEDC) ─────────────────
#define PWM_FREQ      20000
#define PWM_BITS      8
#define PWM_FULL      (1 << PWM_BITS)   // 256 = solid 100% duty (for brake)

// ─── Direction Inversion ─────────────────────────────────────
// Set true if the goalie moves AWAY from the ball during testing.
#define INVERT_DIRECTION false

// ─── Debug / Serial distance test ────────────────────────────
#define DEBUG_SERIAL      true
#define DIAG_INTERVAL_MS  250     // how often to print the sensor distances

// ─── OLED Display (GM009605 / SSD1306) ───────────────────────
#define OLED_ADDR     0x3C    // SSD1306 default; some modules use 0x3D
// Full-buffer (_F_) hardware-I2C driver for a 128x64 SSD1306 on the Wire bus.
U8G2_SSD1306_128X64_NONAME_F_HW_I2C display(U8G2_R0, /* reset=*/ U8X8_PIN_NONE);

// ─── Global State ────────────────────────────────────────────
float         filteredDist  = TARGET_CM;
float         prevDist       = TARGET_CM;
int           score          = 0;
bool          goalActive     = false;
unsigned long lastGoalMs     = 0;
unsigned long lastLoopUs     = 0;
unsigned long lastDiagMs     = 0;
bool          ballWasLost    = true;

// ─── Sensor Functions ────────────────────────────────────────
float ping(uint8_t trigPin, uint8_t echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  long us = pulseIn(echoPin, HIGH, ECHO_TIMEOUT_US);
  if (us == 0) return BALL_MAX_CM + 1.0f;
  return (float)us / 58.0f;
}

float emaFilter(float newVal, float prevEma) {
  return EMA_ALPHA * newVal + (1.0f - EMA_ALPHA) * prevEma;
}

// Print a distance in cm, or "out-of-range" when ping() returned its no-echo
// sentinel (> BALL_MAX_CM). Used by the serial distance test.
void printCm(float cm) {
  if (cm > BALL_MAX_CM) {
    Serial.print("--.- cm (OOR)");
  } else {
    Serial.print(cm, 1);
    Serial.print(" cm");
  }
}

// ─── Motor Control ───────────────────────────────────────────
// Low-level drive in LOGICAL (field) coordinates:
//   +1 = toward LEFT endstop, -1 = toward RIGHT endstop, 0 = brake.
// INVERT_DIRECTION remaps the H-bridge wiring ONLY; it does not change which
// endstop a logical direction heads toward, so the safety guard stays valid.
void driveRaw(int logicalDir, int duty) {
  int phys = INVERT_DIRECTION ? -logicalDir : logicalDir;
  int d = constrain(duty, 0, MAX_PWM_DUTY);
  switch (phys) {
    case  1:
      ledcWrite(AIN1, d);
      ledcWrite(AIN2, 0);
      break;
    case -1:
      ledcWrite(AIN1, 0);
      ledcWrite(AIN2, d);
      break;
    default: // brake (both inputs HIGH -> DRV8833 short-brake)
      ledcWrite(AIN1, PWM_FULL);
      ledcWrite(AIN2, PWM_FULL);
      break;
  }
}

void setMotor(int direction, int duty) {
  // Guard on the LOGICAL direction BEFORE inversion, so enabling
  // INVERT_DIRECTION can't make the endstop check read the wrong switch.
  bool leftHit  = (digitalRead(LIMIT_LEFT)  == LOW);
  bool rightHit = (digitalRead(LIMIT_RIGHT) == LOW);
  if ((direction == 1 && leftHit) || (direction == -1 && rightHit)) {
    direction = 0;
  }
  driveRaw(direction, duty);
}

// ─── OLED ────────────────────────────────────────────────────
// U8g2 cursor Y is the text BASELINE (bottom of the glyph), not the top.
void updateDisplay() {
  display.clearBuffer();

  display.setFont(u8g2_font_ncenB10_tr);
  display.setCursor(2, 14);
  display.print("GOALKEEPER");

  display.setCursor(2, 44);
  display.print("Goals:");

  display.setFont(u8g2_font_ncenB18_tr);   // big score
  display.setCursor(80, 52);
  display.print(score);

  display.sendBuffer();
}

// ─── Homing ──────────────────────────────────────────────────
void homeCarriage() {
  // Phase 1: drive toward the LEFT endstop (logical +1; respects inversion).
  unsigned long t0 = millis();
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    driveRaw(1, MIN_PWM_DUTY);
    if (millis() - t0 > HOMING_TIMEOUT_MS) break;   // watchdog, no infinite loop
    delay(5);
  }
  driveRaw(0, 0);                                   // brake
  delay(200);

  // Phase 2: drive toward the RIGHT for a fixed duration to approximate center.
  unsigned long startMs = millis();
  while ((millis() - startMs) < HOMING_CENTER_MS) {
    if (digitalRead(LIMIT_RIGHT) == LOW) break;     // safety
    driveRaw(-1, MIN_PWM_DUTY);
    delay(5);
  }
  driveRaw(0, 0);                                   // brake at center
}

// ─── Setup ───────────────────────────────────────────────────
void setup() {
  if (DEBUG_SERIAL) Serial.begin(115200);

  pinMode(TRIG_TRACK, OUTPUT);
  pinMode(ECHO_TRACK, INPUT);
  pinMode(TRIG_GOAL,  OUTPUT);
  pinMode(ECHO_GOAL,  INPUT);
  pinMode(LIMIT_LEFT,  INPUT_PULLUP);
  pinMode(LIMIT_RIGHT, INPUT_PULLUP);

  ledcAttach(AIN1, PWM_FREQ, PWM_BITS);
  ledcAttach(AIN2, PWM_FREQ, PWM_BITS);
  ledcWrite(AIN1, 0);
  ledcWrite(AIN2, 0);

  Wire.begin(I2C_SDA, I2C_SCL);
  display.setI2CAddress(OLED_ADDR << 1);   // U8g2 uses the 8-bit address form
  display.begin();
  updateDisplay();

  homeCarriage();

  lastLoopUs = micros();
  if (DEBUG_SERIAL) Serial.println("Goalkeeper ready.");
}

// ─── Main Loop ───────────────────────────────────────────────
void loop() {
  unsigned long loopStart = millis();

  // dt in milliseconds, from measured elapsed time.
  unsigned long nowUs = micros();
  float dt = (float)(nowUs - lastLoopUs) / 1000.0f;
  lastLoopUs = nowUs;
  if (dt < 0.1f) dt = 0.1f;

  // ── Track the ball ──
  float rawDist     = ping(TRIG_TRACK, ECHO_TRACK);
  bool  ballInRange = (rawDist < BALL_MAX_CM);
  float predicted   = 0.0f;
  float error       = 0.0f;

  if (ballInRange) {
    filteredDist = emaFilter(rawDist, filteredDist);

    if (ballWasLost) {
      prevDist    = filteredDist;   // zero velocity on re-acquisition
      ballWasLost = false;
    }

    // Real fixed-horizon prediction (dt does not cancel out).
    float rate = (filteredDist - prevDist) / dt;   // cm/ms
    predicted  = filteredDist + rate * PREDICT_MS;

    // Drive toward the aligned setpoint, not the dead-zone radius.
    error = predicted - TARGET_CM;

    if (error > DEAD_ZONE_CM) {
      int duty = constrain((int)(error * KP_DUTY), MIN_PWM_DUTY, MAX_PWM_DUTY);
      setMotor(-1, duty);   // move toward RIGHT
    } else if (error < -DEAD_ZONE_CM) {
      int duty = constrain((int)(-error * KP_DUTY), MIN_PWM_DUTY, MAX_PWM_DUTY);
      setMotor(1, duty);    // move toward LEFT
    } else {
      setMotor(0, 0);       // within dead zone -> brake
    }

    prevDist = filteredDist;
  } else {
    setMotor(0, 0);
    ballWasLost = true;
  }

  // ── Check the goal line ──
  // Spacing reduces ultrasonic crosstalk between the two sensors.
  delayMicroseconds(2000);
  float goalDist = ping(TRIG_GOAL, ECHO_GOAL);
  unsigned long now = millis();

  if (goalDist < GOAL_THRESHOLD_CM) {
    if (!goalActive && (now - lastGoalMs) > GOAL_DEBOUNCE_MS) {
      score++;
      lastGoalMs = now;
      goalActive = true;
      updateDisplay();
      if (DEBUG_SERIAL) Serial.printf("GOAL #%d\n", score);
    }
  } else if (goalDist <= BALL_MAX_CM) {
    // Only re-arm on a real "ball cleared" reading, not on a no-echo timeout.
    goalActive = false;
  }

  // ── Serial distance test (throttled) ──────────────────────────
  // Live readout of BOTH ultrasonic sensors for bench testing/calibration.
  // Tracking sensor shows the EMA-filtered value plus prediction/error when a
  // ball is in range; otherwise the raw reading (or OOR). Goal sensor shows raw.
  if (DEBUG_SERIAL && (now - lastDiagMs) >= DIAG_INTERVAL_MS) {
    lastDiagMs = now;
    Serial.print("Track = ");
    printCm(ballInRange ? filteredDist : rawDist);
    if (ballInRange) {
      Serial.print("  (pred ");
      Serial.print(predicted, 1);
      Serial.print(", err ");
      Serial.print(error, 1);
      Serial.print(")");
    }
    Serial.print("   |   Goal = ");
    printCm(goalDist);
    Serial.println();
  }

  // ── Maintain loop timing ──
  long elapsed = (long)(millis() - loopStart);
  if (elapsed < LOOP_MS) {
    delay(LOOP_MS - elapsed);
  }
}
```

---

## Component Summary

| Component | Code Function | Core Mechanism |
|:----------|:--------------|:---------------|
| **HC-SR04 Sensors** | `ping()` | 10 µs trigger pulse, echo timed via `pulseIn()` with a bounded timeout |
| **EMA Filter** | `emaFilter()` | Exponential Moving Average smooths noisy distance readings |
| **DRV8833 Driver** | `driveRaw()` | Dual-PWM in/in: PWM on one input = speed; both HIGH = brake |
| **ESP32-S3 PWM** | `ledcWrite()` | Two 20 kHz LEDC channels, one per DRV8833 input |
| **Motor Safety** | `setMotor()` | Endstop guard in logical coords *before* `INVERT_DIRECTION` |
| **Prediction** | `loop()` | Velocity from measured `dt`, projected a fixed `PREDICT_MS` ahead |
| **OLED Display** | `updateDisplay()` | SSD1306 frame buffer via U8g2 (`clearBuffer`/`sendBuffer`), redrawn on score change |
| **Homing** | `homeCarriage()` | Drive to left endstop then center on power-up, with a watchdog |
| **Direction Config** | `INVERT_DIRECTION` | Compile-time wiring flip that preserves endstop safety |
| **Serial Distance Test** | `printCm()` / `loop()` | Throttled (`DIAG_INTERVAL_MS`) readout of both ultrasonic distances to the Serial Monitor |

---

## Known Limitations

- **Single forward axis.** The tracking sensor is carriage-mounted; its reading must map to the ball's position along the goalie's travel axis. Confirm on the bench (print `filteredDist` while moving a ball) — if it reads forward distance instead, the control won't track.
- **HC-SR04 update rate** is ~20–50 Hz; a hard-kicked ball can alias the goal sensor. An IR break-beam at the goal line is a more dependable counter.
- **DRV8833 limits:** VM ≤ 10.8 V, ~1.5 A continuous per channel. Keep motor supply and stall current within these or the driver's protection cuts out.
