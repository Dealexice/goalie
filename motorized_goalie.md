# Motorized Goalkeeper — Build & Firmware Guide

**Board:** ESP32-S3 (Arduino framework)
**Motor driver:** DRV8833 (dual-PWM H-bridge)
**Language:** C++ (.ino / .cpp)
**Required Libraries:** `Wire.h`, `LiquidCrystal_I2C.h`

This document covers the complete build: breadboard circuit construction followed by the
firmware. The full sketch in §7 is the authoritative copy and matches `goalkeeper/goalkeeper.ino`.

---

## Bill of Materials

| # | Component | Qty | Notes |
|:--|:----------|:----|:------|
| 1 | ESP32-S3 DevKitC | 1 | GPIO 4–9 are general-purpose on the S3 (on a classic WROOM-32, 6–11 are flash pins and won't work). |
| 2 | HC-SR04 Ultrasonic Sensor | 2 | One for tracking, one for goal detection |
| 3 | DRV8833 motor driver carrier | 1 | Dual H-bridge; only channel A used. Inputs are 3.3 V-compatible. |
| 4 | DC Motor (HP Deskjet carriage) | 1 | Small brushed motor from a salvaged inkjet printer |
| 5 | 1602A LCD + I2C Backpack (PCF8574) | 1 | Default address 0x27 |
| 6 | Microswitch (lever-type) | 2 | Normally-open, for endstop limits |
| 7 | 10 kΩ resistor | 2 | ECHO voltage dividers (upper leg) |
| 8 | 20 kΩ resistor | 2 | ECHO voltage dividers (lower leg) |
| 9 | 100 µF electrolytic capacitor | 1 | Bulk decoupling across the DRV8833 motor supply (VM) |
| 10 | Full-size breadboard (830 tie-point) | 1 | — |
| 11 | Jumper wires (M-M, M-F) | ~30 | Assorted lengths |
| 12 | **Motor battery, ≤ 10.8 V** | 1 | **6×AA (~9 V) or 2S LiPo (7.4 V).** ⚠️ DRV8833 VM max is **10.8 V** — never use a 12 V/3S pack. |
| 13 | 5V buck step-down module (e.g., LM2596) | 1 | Powers ESP32-S3 + sensors + LCD |

> **⚠️ DRV8833 limits.** Motor supply (VM): **2.7–10.8 V**. Current: **1.5 A continuous /
> 2 A peak** per channel. If the motor stalls above ~1.5 A the driver's protection cuts out —
> the firmware brakes at the endstops and homes gently to avoid this.

---

## Breadboard Circuit Construction

### Overview — Power Architecture

A **split power rail**: a low-voltage rail straight to the motor driver, and a regulated 5 V
rail for all logic.

```
  ≤10.8V Battery ──┬──────────────► DRV8833 VM ──► Motor (channel A)
  (6xAA / 2S LiPo) │
                   └──► 5V Buck ──► ESP32 5V/VIN
                        Module      HC-SR04 VCC (x2)
                                    LCD VCC
            (common GND across battery, buck, DRV8833, ESP32, sensors, LCD)
```

> **Logic levels:** the DRV8833's AIN1/AIN2/nSLEEP inputs are driven directly by the
> ESP32-S3's 3.3 V GPIO — no level shifter needed. Only the HC-SR04 **ECHO** outputs (5 V)
> must be divided down (Step 4).

---

### Step 1 — Set Up the Power Rails

1. Place the **5V buck converter module** on the breadboard.
2. Battery **(+)** → buck **VIN+**; battery **(−)** → buck **GND**.
3. Adjust the buck potentiometer to **5.0 V** — verify with a multimeter before connecting
   anything else.
4. Buck **VOUT+** → breadboard **+5V rail**; buck **GND** → **GND rail**.
5. Bridge both breadboard rails so 5 V and GND are available on both sides.

**After this step:** both rails read 5.0 V. The raw battery (≤ 10.8 V) is also available for
the motor driver, wired separately in Step 3.

---

### Step 2 — Place the ESP32-S3

1. Seat the **ESP32-S3 DevKitC** straddling the center channel, USB port to the edge.
2. **ESP32 5V/VIN** → breadboard **+5V rail**; **ESP32 GND** → **GND rail**.

> **Pin map (ESP32-S3):**
>
> | ESP32-S3 GPIO | Function | Connected To |
> |:--------------|:---------|:-------------|
> | GPIO 4  | TRIG_TRACK  | Tracking HC-SR04 TRIG |
> | GPIO 5  | ECHO_TRACK  | Tracking HC-SR04 ECHO (via divider) |
> | GPIO 6  | TRIG_GOAL   | Goal HC-SR04 TRIG |
> | GPIO 7  | ECHO_GOAL   | Goal HC-SR04 ECHO (via divider) |
> | GPIO 15 | AIN1 (PWM ch 0) | DRV8833 AIN1 |
> | GPIO 16 | AIN2 (PWM ch 1) | DRV8833 AIN2 |
> | GPIO 17 | LIMIT_LEFT  | Left microswitch |
> | GPIO 18 | LIMIT_RIGHT | Right microswitch |
> | GPIO 8  | SDA | LCD I2C data |
> | GPIO 9  | SCL | LCD I2C clock |
>
> All general-purpose on the S3. If you re-map, avoid GPIO 0/3/45/46 (strapping), 19/20
> (native USB), and 26–37 (flash/PSRAM).

---

### Step 3 — Wire the DRV8833 Motor Driver

1. **DRV8833 VM** → battery **(+)** directly (dedicated wire — carries motor current).
   **Keep ≤ 10.8 V.**
2. **DRV8833 GND** → battery **(−)** AND breadboard **GND rail** (common ground is critical).
3. **DRV8833 nSLEEP (SLP)** → **+3.3 V** (or the 5 V rail — the input tolerates it). This
   permanently enables the driver. The DRV8833's internal pulldowns hold AIN1/AIN2 LOW
   (coast) during boot, so the motor stays still until the firmware drives them.
4. **100 µF capacitor** between DRV8833 **VM** and **GND** (stripe = negative) for back-EMF.
5. **DRV8833 AIN1** → **GPIO 15**
6. **DRV8833 AIN2** → **GPIO 16**
7. **DRV8833 AOUT1 / AOUT2** → Motor wires A / B
8. The B channel (BIN/BOUT) is unused — leave it open.

> **Direction:** if the goalie moves the wrong way, set `INVERT_DIRECTION = true` in firmware
> (or swap AOUT1/AOUT2 at the motor). `INVERT_DIRECTION` is safe — the firmware checks the
> limit switches in *logical* coordinates *before* applying the inversion, so the endstop
> guard stays correct.
>
> **Optional e-stop:** if you'd rather cut the motor in software (fault/estop), wire nSLEEP to
> a spare GPIO instead of a fixed rail and drive it LOW to disable. Not required for normal use.

---

### Step 4 — Wire the HC-SR04 Sensors (With Voltage Dividers)

> **⚠️ Critical voltage issue:** the HC-SR04 ECHO pin outputs **5 V**, but ESP32-S3 GPIO are
> **3.3 V max**. Feeding 5 V into GPIO 5 or 7 will damage the chip. You **must** divide each
> ECHO line. TRIG can be driven at 3.3 V directly.

#### Voltage Divider (build one per sensor)

```
HC-SR04 ECHO ──┬── 10kΩ ──┬── 20kΩ ──┬── GND
               │          │          │
               │          └──► ESP32 GPIO (ECHO pin)
               │
            (5V signal in)    (3.3V signal out)
```

`5V × 20kΩ / (10kΩ + 20kΩ) = 3.33V` — safe for the ESP32-S3.

#### Tracking Sensor (mounted on carriage)
1. **VCC** → **+5V rail**, **GND** → **GND rail**
2. **TRIG** → **GPIO 4**
3. **ECHO** → divider (10 kΩ + 20 kΩ) → **GPIO 5**

#### Goal Sensor (fixed across goal line)
4. **VCC** → **+5V rail**, **GND** → **GND rail**
5. **TRIG** → **GPIO 6**
6. **ECHO** → divider (10 kΩ + 20 kΩ) → **GPIO 7**

> **Why these pins?** On the ESP32-S3 these are all ordinary bidirectional GPIO (the S3 has no
> "input-only" pin range like the classic ESP32's 34–39). The dividers — not the pin choice —
> are what protect the inputs.

---

### Step 5 — Wire the Limit Switches (Endstops)

The firmware uses `INPUT_PULLUP`, so each normally-open switch just grounds its GPIO when
pressed:

```
ESP32 GPIO 17 ────┐
                  │
              [Microswitch NO + COM]
                  │
GND rail ─────────┘
```

1. **Left microswitch:** one terminal → **GPIO 17**, other → **GND rail**
2. **Right microswitch:** one terminal → **GPIO 18**, other → **GND rail**

> **How it works:** the internal pull-up holds the pin HIGH; pressing the switch pulls it LOW.
> The firmware reads `LOW` as "endstop triggered" and forces a brake.

> **Mounting tip:** position each switch so the carriage trips it ~2–3 mm *before* the hard
> stop, giving the brake room to decelerate.

---

### Step 6 — Wire the I2C LCD Display

1. **LCD VCC** → **+5V rail**, **LCD GND** → **GND rail**
2. **LCD SDA** → **GPIO 8**
3. **LCD SCL** → **GPIO 9**

> **I2C address:** firmware assumes `0x27`; some PCF8574 backpacks use `0x3F`. Run an I2C
> scanner if the display is blank.

> **Pull-ups:** the internal pull-ups on GPIO 8/9 are weak (~45 kΩ). For long wires (>15 cm)
> add external **4.7 kΩ** pull-ups from SDA → 3.3 V and SCL → 3.3 V; short jumpers are usually
> fine on the internals.

---

### Step 7 — Final Checks Before Power-On

With the battery **disconnected**:

- [ ] **Common ground:** DRV8833 GND, ESP32 GND, buck GND, sensor GNDs, LCD GND share one rail
- [ ] **Motor voltage ≤ 10.8 V** at the battery / DRV8833 VM
- [ ] **ECHO dividers present:** both ECHO lines read 0 V idle, never above 3.3 V
- [ ] **nSLEEP tied high:** DRV8833 SLP → 3.3 V (or 5 V)
- [ ] **Cap polarity:** 100 µF stripe (−) faces DRV8833 GND
- [ ] **Motor wires secure:** AOUT1/AOUT2 not loose
- [ ] **Limit switches:** continuity beeps when each is pressed
- [ ] **Buck output:** 5.0 V ± 0.1 V

#### Power-On Sequence
1. Connect the battery.
2. Confirm the ESP32-S3 boots (serial @ 115200 prints `Goalkeeper ready.`).
3. Homing runs: the carriage drives slowly to the **left** endstop, stops, then centers.
4. If it drives the **wrong way**, set `INVERT_DIRECTION = true` and re-upload.
5. Wave a hand in front of the tracking sensor — the motor should respond.

---

### Wiring Summary Diagram

```
  ≤10.8V BATTERY
    (+) ───────────────────────────► DRV8833 VM
    (+) ───► [5V Buck] VOUT ───────► Breadboard +5V rail
    (−) ───► [5V Buck] GND  ───────► Breadboard GND rail
    (−) ───────────────────────────► DRV8833 GND (also jumper to GND rail)

  BREADBOARD +5V RAIL ──► ESP32 5V/VIN, HC-SR04 #1 VCC, HC-SR04 #2 VCC, LCD VCC
  +3.3V (or +5V)       ──► DRV8833 nSLEEP

  ESP32 GPIO 4  ────────► HC-SR04 #1 TRIG
  ESP32 GPIO 5  ◄── [divider 10k/20k] ◄── HC-SR04 #1 ECHO
  ESP32 GPIO 6  ────────► HC-SR04 #2 TRIG
  ESP32 GPIO 7  ◄── [divider 10k/20k] ◄── HC-SR04 #2 ECHO

  ESP32 GPIO 15 ────────► DRV8833 AIN1
  ESP32 GPIO 16 ────────► DRV8833 AIN2
  DRV8833 AOUT1/AOUT2 ──► DC Motor

  ESP32 GPIO 17 ────────► Left  Microswitch ──► GND
  ESP32 GPIO 18 ────────► Right Microswitch ──► GND

  ESP32 GPIO 8  ────────► LCD SDA
  ESP32 GPIO 9  ────────► LCD SCL
```

---

## 3. Coding the Sensors (HC-SR04)

A custom, low-latency `ping()` triggers a 10 µs pulse and times the echo with `pulseIn()`.

```cpp
float ping(uint8_t trigPin, uint8_t echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  long us = pulseIn(echoPin, HIGH, ECHO_TIMEOUT_US);  // bounded timeout
  if (us == 0) return BALL_MAX_CM + 1.0f;             // no echo / out of range
  return (float)us / 58.0f;
}
```

> **Bounded timeout:** `pulseIn` blocks for the *full* timeout when there's no echo (the common
> idle case). `ECHO_TIMEOUT_US = 6000` (~1 m round-trip) caps that — we ignore anything past
> `BALL_MAX_CM` anyway. A 25 ms timeout would stall two idle pings for ~50 ms.

### Distance Filtering (EMA)

Raw HC-SR04 readings jitter ±1–3 cm. An Exponential Moving Average smooths them cheaply.

```cpp
#define EMA_ALPHA 0.4f
float emaFilter(float newVal, float prevEma) {
  return EMA_ALPHA * newVal + (1.0f - EMA_ALPHA) * prevEma;
}
```

> **Tuning:** raise `EMA_ALPHA` toward 0.7 if the goalie feels sluggish; lower toward 0.2 if
> it jitters.

---

## 4. Coding the Motor & Driver (DRV8833)

The DRV8833 drives one H-bridge from two inputs. Speed is the PWM duty on the active input;
the other input stays LOW. Both inputs HIGH is a short brake.

> **DRV8833 channel-A behaviour (nSLEEP = HIGH):**
> | AIN1 | AIN2 | Mode |
> |:-----|:-----|:-----|
> | PWM  | LOW  | Forward (speed = duty) |
> | LOW  | PWM  | Reverse (speed = duty) |
> | HIGH | HIGH | **Brake** (outputs shorted) |
> | LOW  | LOW  | Coast (outputs Hi-Z) |

Two design points:

1. **`INVERT_DIRECTION` is applied at the wiring layer only.** The endstop guard runs in
   logical/field coordinates *before* inversion, so flipping the motor direction can never
   desync the limit-switch safety.
2. **Brake uses `PWM_FULL = 1 << PWM_BITS` (256), not 255.** At 8-bit resolution a duty of 255
   leaves a ~0.4 % low notch each period; 256 is a solid 100 % HIGH — a cleaner brake.

```cpp
void driveRaw(int logicalDir, int duty) {
  int phys = INVERT_DIRECTION ? -logicalDir : logicalDir;   // wiring inversion only
  int d = constrain(duty, 0, MAX_PWM_DUTY);
  switch (phys) {
    case  1: ledcWrite(PWM_CH_AIN1, d);        ledcWrite(PWM_CH_AIN2, 0);        break;
    case -1: ledcWrite(PWM_CH_AIN1, 0);        ledcWrite(PWM_CH_AIN2, d);        break;
    default: ledcWrite(PWM_CH_AIN1, PWM_FULL); ledcWrite(PWM_CH_AIN2, PWM_FULL); break; // brake
  }
}

void setMotor(int direction, int duty) {
  // Guard on the LOGICAL direction, BEFORE inversion.
  bool leftHit  = (digitalRead(LIMIT_LEFT)  == LOW);
  bool rightHit = (digitalRead(LIMIT_RIGHT) == LOW);
  if ((direction == 1 && leftHit) || (direction == -1 && rightHit)) {
    direction = 0;
  }
  driveRaw(direction, duty);
}
```

> **PWM API note:** this uses the Arduino-ESP32 **v2.x** channel-based LEDC API
> (`ledcSetup` / `ledcAttachPin` / `ledcWrite(channel, …)`). On core **v3.x** switch to
> `ledcAttach(pin, freq, res)` and the pin-based `ledcWrite(pin, …)`.

---

## 5. Coding the Display (1602A LCD)

```cpp
LiquidCrystal_I2C lcd(0x27, 16, 2);

void updateLCD() {
  lcd.setCursor(0, 0);
  lcd.print("  GOALKEEPER    ");
  lcd.setCursor(0, 1);
  lcd.print("  Goals: ");
  lcd.print(score);
  lcd.print("       "); // trailing spaces clear old digits
}
```

---

## 6. The Control Algorithm & Homing

### Control loop, each tick

1. **Ping** the tracking sensor, **EMA-filter** → `filteredDist`.
2. **Velocity** from the *measured* `dt`: `rate = (filteredDist − prevDist) / dt` (cm/ms).
3. **Predict** a fixed horizon ahead: `predicted = filteredDist + rate × PREDICT_MS`.
4. **Error vs. setpoint:** `error = predicted − TARGET_CM`, where `TARGET_CM` is the reading
   when the paddle is aligned with the ball (a calibrated value — *not* the dead zone).
5. **Command:** outside the dead zone, drive toward the setpoint with duty ∝ error; inside it,
   brake.

> **Why a fixed `PREDICT_MS` horizon?** Computing `velocity × dt` cancels the `dt` and collapses
> to a single-tick extrapolation regardless of timing. Predicting a *fixed* time ahead is what
> actually compensates for the motor's mechanical lag.
>
> **Why `TARGET_CM`, not the dead-zone radius?** The loop must converge the reading to the
> ball-aligned value. Using `error = predicted − DEAD_ZONE_CM` would instead park the paddle at
> 1.5 cm. `DEAD_ZONE_CM` is only the "close enough, brake" threshold.

### Homing

On power-up the carriage position is unknown. Homing drives to the left endstop, then to
approximate center. It routes through `driveRaw()` (so it honors `INVERT_DIRECTION`) and a
watchdog prevents an infinite loop if a switch never trips.

```cpp
void homeCarriage() {
  unsigned long t0 = millis();
  while (digitalRead(LIMIT_LEFT) == HIGH) {     // toward LEFT endstop
    driveRaw(1, MIN_PWM_DUTY);
    if (millis() - t0 > HOMING_TIMEOUT_MS) break;   // watchdog
    delay(5);
  }
  driveRaw(0, 0);                               // brake
  delay(200);

  unsigned long startMs = millis();
  while ((millis() - startMs) < HOMING_CENTER_MS) {  // toward center
    if (digitalRead(LIMIT_RIGHT) == LOW) break;      // safety
    driveRaw(-1, MIN_PWM_DUTY);
    delay(5);
  }
  driveRaw(0, 0);                               // brake at center
}
```

> **Calibration:** time the travel from the left endstop to center at `MIN_PWM_DUTY` and set
> `HOMING_CENTER_MS`.

---

## 7. Full Firmware Sketch

Compile and upload `goalkeeper/goalkeeper.ino`. This listing is identical to that file.

```cpp
// ═══════════════════════════════════════════════════════════════
//  MOTORIZED GOALKEEPER — ESP32 Firmware
//
//  Board    : ESP32-S3 (Arduino framework)
//  Driver   : DRV8833 (dual-PWM in/in control; nSLEEP tied HIGH in hardware)
//  Libraries: Wire.h, LiquidCrystal_I2C.h
//
//  Control model (1-D):
//    The tracking HC-SR04 reads the ball's position on the goalie's
//    axis. The loop drives the carriage so that reading converges to
//    TARGET_CM (the reading when the paddle is aligned with the ball).
//    Limit switches + a power-on homing routine establish the rail ends.
//
//  NOTE on the LEDC API: this uses the Arduino-ESP32 *v2.x* channel-based
//  API (ledcSetup / ledcAttachPin / ledcWrite(channel,...)). On core v3.x
//  replace with ledcAttach(pin, freq, res) + ledcWrite(pin, duty).
// ═══════════════════════════════════════════════════════════════

#include <Wire.h>
#include <LiquidCrystal_I2C.h>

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
#define LIMIT_LEFT    17      // INPUT_PULLUP, LOW = pressed
#define LIMIT_RIGHT   18      // INPUT_PULLUP, LOW = pressed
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

// ─── PWM Configuration ──────────────────────────────────────
#define PWM_CH_AIN1   0
#define PWM_CH_AIN2   1
#define PWM_FREQ      20000
#define PWM_BITS      8
#define PWM_FULL      (1 << PWM_BITS)   // 256 = solid 100% duty (for brake)

// ─── Direction Inversion ─────────────────────────────────────
// Set true if the goalie moves AWAY from the ball during testing.
#define INVERT_DIRECTION false

// ─── Debug ───────────────────────────────────────────────────
#define DEBUG_SERIAL  true

// ─── Global State ────────────────────────────────────────────
LiquidCrystal_I2C lcd(0x27, 16, 2);   // try 0x3F if blank

float         filteredDist  = TARGET_CM;
float         prevDist       = TARGET_CM;
int           score          = 0;
bool          goalActive     = false;
unsigned long lastGoalMs     = 0;
unsigned long lastLoopUs     = 0;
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
      ledcWrite(PWM_CH_AIN1, d);
      ledcWrite(PWM_CH_AIN2, 0);
      break;
    case -1:
      ledcWrite(PWM_CH_AIN1, 0);
      ledcWrite(PWM_CH_AIN2, d);
      break;
    default: // brake (both inputs HIGH -> DRV8833 short-brake)
      ledcWrite(PWM_CH_AIN1, PWM_FULL);
      ledcWrite(PWM_CH_AIN2, PWM_FULL);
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

// ─── LCD ─────────────────────────────────────────────────────
void updateLCD() {
  lcd.setCursor(0, 0);
  lcd.print("  GOALKEEPER    ");
  lcd.setCursor(0, 1);
  lcd.print("  Goals: ");
  lcd.print(score);
  lcd.print("       ");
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

  ledcSetup(PWM_CH_AIN1, PWM_FREQ, PWM_BITS);
  ledcAttachPin(AIN1, PWM_CH_AIN1);
  ledcWrite(PWM_CH_AIN1, 0);

  ledcSetup(PWM_CH_AIN2, PWM_FREQ, PWM_BITS);
  ledcAttachPin(AIN2, PWM_CH_AIN2);
  ledcWrite(PWM_CH_AIN2, 0);

  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  updateLCD();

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
  float rawDist = ping(TRIG_TRACK, ECHO_TRACK);

  if (rawDist < BALL_MAX_CM) {
    filteredDist = emaFilter(rawDist, filteredDist);

    if (ballWasLost) {
      prevDist    = filteredDist;   // zero velocity on re-acquisition
      ballWasLost = false;
    }

    // Real fixed-horizon prediction (dt does not cancel out).
    float rate      = (filteredDist - prevDist) / dt;   // cm/ms
    float predicted = filteredDist + rate * PREDICT_MS;

    // Drive toward the aligned setpoint, not the dead-zone radius.
    float error = predicted - TARGET_CM;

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

    if (DEBUG_SERIAL) {
      Serial.printf("dist=%.1f pred=%.1f err=%.1f\n", filteredDist, predicted, error);
    }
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
      updateLCD();
      if (DEBUG_SERIAL) Serial.printf("GOAL #%d\n", score);
    }
  } else if (goalDist <= BALL_MAX_CM) {
    // Only re-arm on a real "ball cleared" reading, not on a no-echo timeout.
    goalActive = false;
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
| **LCD Display** | `updateLCD()` | I2C strings via `LiquidCrystal_I2C` on score change |
| **Homing** | `homeCarriage()` | Drive to left endstop then center on power-up, with a watchdog |
| **Direction Config** | `INVERT_DIRECTION` | Compile-time wiring flip that preserves endstop safety |

---

## Known Limitations

- **Single forward axis.** The tracking sensor is carriage-mounted; its reading must map to
  the ball's position along the goalie's travel axis. Confirm on the bench (print `filteredDist`
  while moving a ball) — if it reads forward distance instead, the control won't track.
- **HC-SR04 update rate** is ~20–50 Hz; a hard-kicked ball can alias the goal sensor. An IR
  break-beam at the goal line is a more dependable counter.
- **DRV8833 limits:** VM ≤ 10.8 V, ~1.5 A continuous per channel. Keep motor supply and stall
  current within these or the driver's protection cuts out.
