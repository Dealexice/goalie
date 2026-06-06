# Motorized Goalkeeper — Build & Firmware Guide

**Platform:** ESP32 (Arduino framework)
**Language:** C++ (.ino / .cpp)
**Required Libraries:** `Wire.h`, `LiquidCrystal_I2C.h`

This document covers the complete build process: breadboard circuit construction followed by the firmware for each hardware component.

---

## Bill of Materials

| # | Component | Qty | Notes |
|:--|:----------|:----|:------|
| 1 | ESP32 DevKit V1 (30-pin) | 1 | Any ESP32 dev board with exposed GPIO |
| 2 | HC-SR04 Ultrasonic Sensor | 2 | One for tracking, one for goal detection |
| 3 | L298N Motor Driver Module | 1 | Dual H-bridge; only one channel used |
| 4 | DC Motor (HP Deskjet carriage) | 1 | ~6–12V, from a salvaged inkjet printer |
| 5 | 1602A LCD + I2C Backpack (PCF8574) | 1 | Default address 0x27 |
| 6 | Microswitch (lever-type) | 2 | Normally-open, for endstop limits |
| 7 | 10 kΩ resistor | 2 | For ECHO voltage dividers (upper leg) |
| 8 | 20 kΩ resistor | 2 | For ECHO voltage dividers (lower leg) |
| 9 | 100 µF electrolytic capacitor | 1 | Bulk decoupling across motor supply |
| 10 | Full-size breadboard (830 tie-point) | 1 | — |
| 11 | Half-size breadboard (400 tie-point) | 1 | Optional, for sensor breakout |
| 12 | Jumper wires (M-M, M-F) | ~30 | Assorted lengths |
| 13 | 9–12V battery pack | 1 | 8×AA (12V) or 3S LiPo (11.1V) recommended |
| 14 | 5V buck step-down module (e.g., LM2596) | 1 | Powers ESP32 + sensors + L298N logic |

---

## Breadboard Circuit Construction

### Overview — Power Architecture

The system uses a **split power rail** design:

```
                    ┌─────────────┐
  9–12V Battery ───►│  L298N Vs   │───► Motor (high-current)
                    │             │
                    │  L298N 5V*  │  ← NOT used (see note below)
                    └─────────────┘
                    
  9–12V Battery ───► 5V Buck ───► ESP32 VIN/5V
                     Module       HC-SR04 VCC (×2)
                                  LCD VCC
                                  L298N +5V logic
```

> **⚠️ Important:** The L298N module has an onboard 7805 regulator that outputs 5V when the jumper on the board is installed and Vs > 7V. However, that regulator can only supply ~500 mA, and two HC-SR04s + LCD + ESP32 can peak above that. **Use a dedicated 5V buck converter instead.** Remove the L298N's 5V jumper so it doesn't back-feed.

---

### Step 1 — Set Up the Power Rails

**What you're doing:** Creating a clean 5V logic rail and keeping the high-current motor supply separate to prevent brownouts.

1. Place the **5V buck converter module** on the breadboard
2. Connect the battery **positive (+)** terminal to the buck module input **VIN+**
3. Connect the battery **negative (−)** terminal to the buck module input **GND**
4. Adjust the buck module's potentiometer (if present) to output **5.0V** — verify with a multimeter before connecting anything else
5. Run the buck module's **VOUT+** to the breadboard's **upper red (+) power rail**
6. Run the buck module's **GND** to the breadboard's **upper blue (−) power rail**
7. Bridge the upper and lower power rails with jumper wires so both sides of the breadboard carry 5V and GND

**After this step:** Both breadboard power rails should read 5.0V when measured with a multimeter. The battery is also available at full voltage (9–12V) for the motor driver, which we'll wire separately.

---

### Step 2 — Place the ESP32

**What you're doing:** Seating the ESP32 so all GPIO pins are accessible on both sides of the breadboard's center channel.

1. Place the **ESP32 DevKit** straddling the center channel of the breadboard, with the **USB port facing the edge** (for easy programming access)
2. Connect **ESP32 VIN** (or 5V pin) → breadboard **+5V rail**
3. Connect **ESP32 GND** (any GND pin) → breadboard **GND rail**
4. The ESP32 is now powered via the buck converter's clean 5V

> **Pin map for this project (ESP32 DevKit V1):**
>
> | ESP32 GPIO | Function | Connected To |
> |:-----------|:---------|:-------------|
> | GPIO 25 | TRIG_TRACK | Tracking HC-SR04 TRIG |
> | GPIO 34 | ECHO_TRACK | Tracking HC-SR04 ECHO (via voltage divider) |
> | GPIO 26 | TRIG_GOAL | Goal HC-SR04 TRIG |
> | GPIO 35 | ECHO_GOAL | Goal HC-SR04 ECHO (via voltage divider) |
> | GPIO 27 | IN1 | L298N IN1 |
> | GPIO 14 | IN2 | L298N IN2 |
> | GPIO 32 | ENA (PWM) | L298N ENA |
> | GPIO 18 | LIMIT_LEFT | Left microswitch |
> | GPIO 19 | LIMIT_RIGHT | Right microswitch |
> | GPIO 21 | SDA | LCD I2C data |
> | GPIO 22 | SCL | LCD I2C clock |

---

### Step 3 — Wire the L298N Motor Driver

**What you're doing:** Connecting the high-current motor supply and the ESP32 control signals to the L298N module.

1. **Remove the 5V jumper** on the L298N board (the small jumper near the power terminals). We're supplying 5V logic externally
2. Connect the **L298N +12V/Vs terminal** → battery **positive (+)** directly (not through the breadboard rail — use a separate wire to handle current)
3. Connect the **L298N GND terminal** → battery **negative (−)** AND also to breadboard **GND rail** (common ground is critical)
4. Connect the **L298N +5V terminal** → breadboard **+5V rail** (this feeds the L298N's internal logic now that the jumper is removed)
5. Place a **100 µF electrolytic capacitor** between the L298N's Vs and GND terminals (observe polarity — the stripe side is negative). This absorbs motor back-EMF spikes

**Control signal wiring:**

6. **L298N ENA** → **GPIO 32** (this carries the 20 kHz PWM signal)
7. **L298N IN1** → **GPIO 27**
8. **L298N IN2** → **GPIO 14**
9. **L298N OUT1** → Motor wire A
10. **L298N OUT2** → Motor wire B

> **Note:** If the motor spins the wrong direction during testing, swap the OUT1/OUT2 wires at the motor, or set `INVERT_DIRECTION` to `true` in firmware. Don't swap IN1/IN2 — that would break the limit switch safety logic.

---

### Step 4 — Wire the HC-SR04 Sensors (With Voltage Dividers)

**What you're doing:** Connecting two ultrasonic sensors and protecting the ESP32 from the 5V ECHO output.

> **⚠️ Critical voltage issue:** The HC-SR04 ECHO pin outputs a **5V logic HIGH**, but ESP32 GPIO pins are rated for **3.3V maximum**. Feeding 5V directly into GPIO 34 or 35 will damage the ESP32 over time. You **must** use a resistor voltage divider on each ECHO line.

#### Voltage Divider Circuit (build one per sensor)

```
HC-SR04 ECHO ──┬── 10kΩ ──┬── 20kΩ ──┬── GND
               │          │          │
               │          └──► ESP32 GPIO (ECHO pin)
               │
            (5V signal in)    (3.3V signal out)
```

The divider outputs: `5V × 20kΩ / (10kΩ + 20kΩ) = 3.33V` — safe for the ESP32.

#### Tracking Sensor (mounted on carriage)

1. **VCC** → breadboard **+5V rail**
2. **GND** → breadboard **GND rail**
3. **TRIG** → **GPIO 25** (3.3V output from ESP32 — sufficient to trigger the HC-SR04)
4. **ECHO** → through **voltage divider** (10 kΩ + 20 kΩ) → **GPIO 34**

#### Goal Sensor (fixed across goal line)

5. **VCC** → breadboard **+5V rail**
6. **GND** → breadboard **GND rail**
7. **TRIG** → **GPIO 26**
8. **ECHO** → through **voltage divider** (10 kΩ + 20 kΩ) → **GPIO 35**

> **Why GPIO 34 and 35?** These are input-only pins on the ESP32 (no internal pull-up/pull-down). That's perfect for ECHO — we only ever read them, never write. Using input-only pins here frees up general-purpose GPIOs for other functions.

---

### Step 5 — Wire the Limit Switches (Endstops)

**What you're doing:** Connecting normally-open microswitches that ground the GPIO when the carriage hits the rail ends.

The firmware uses `INPUT_PULLUP`, so the wiring is simple — each switch connects the GPIO to GND when pressed:

```
ESP32 GPIO 18 ────┐
                  │
              [Microswitch NO + COM]
                  │
GND rail ─────────┘
```

1. **Left microswitch:** One terminal → **GPIO 18**, other terminal → **GND rail**
2. **Right microswitch:** One terminal → **GPIO 19**, other terminal → **GND rail**

> **How it works:** When the switch is open (carriage not at limit), the ESP32's internal pull-up holds the pin HIGH. When the carriage presses the switch, the pin is pulled LOW. The firmware reads `LOW` as "endstop triggered" and forces a brake.

> **Mounting tip:** Position the microswitches so the carriage's lever or body presses the switch lever ~2–3 mm before the physical hard stop. This gives the brake time to decelerate before a mechanical collision.

---

### Step 6 — Wire the I2C LCD Display

**What you're doing:** Connecting the 1602A LCD via its I2C backpack, using only 2 data pins.

1. **LCD VCC** → breadboard **+5V rail**
2. **LCD GND** → breadboard **GND rail**
3. **LCD SDA** → **GPIO 21** (ESP32 default I2C data)
4. **LCD SCL** → **GPIO 22** (ESP32 default I2C clock)

> **I2C address:** The firmware assumes `0x27`. If your LCD doesn't respond, run an I2C scanner sketch to find the actual address — some PCF8574 backpacks use `0x3F`.

> **Pull-ups:** The ESP32's internal pull-ups on GPIO 21/22 are weak (~45 kΩ). For long wires (>15 cm), add external **4.7 kΩ pull-up resistors** from SDA → 3.3V and SCL → 3.3V. For short breadboard jumpers, the internals are usually sufficient.

---

### Step 7 — Final Checks Before Power-On

Run through this checklist **with the battery disconnected**:

- [ ] **Common ground:** L298N GND, ESP32 GND, buck converter GND, sensor GNDs, and LCD GND all connect to the same ground rail
- [ ] **No 5V on ESP32 inputs:** Both ECHO lines pass through voltage dividers (measure with multimeter — should read 0V with no signal, never above 3.3V)
- [ ] **L298N 5V jumper removed:** Confirmed the onboard 7805 is bypassed
- [ ] **Capacitor polarity:** The 100 µF cap's stripe (negative) faces the GND terminal on the L298N
- [ ] **Motor wires secure:** OUT1/OUT2 to motor are not loose (a disconnecting motor wire under PWM creates voltage spikes)
- [ ] **Limit switches test:** Use a multimeter in continuity mode — pressing each switch should beep (short to GND)
- [ ] **Buck converter output:** Reads 5.0V ± 0.1V with multimeter

#### Power-On Sequence

1. Connect the battery
2. Verify the ESP32 powers up (onboard LED or serial monitor)
3. The homing routine should activate — the carriage should slowly drive to the left endstop, stop, then center
4. If the carriage drives the **wrong direction**, set `INVERT_DIRECTION = true` in firmware and re-upload
5. Wave your hand in front of the tracking sensor — the motor should respond

---

### Wiring Summary Diagram

```
  9-12V BATTERY
    (+) ─────────────────────────► L298N Vs (+12V terminal)
    (+) ───► [5V Buck] VOUT ────► Breadboard +5V rail
    (−) ───► [5V Buck] GND  ────► Breadboard GND rail
    (−) ─────────────────────────► L298N GND terminal
                                   (also jumper to breadboard GND rail)

  BREADBOARD +5V RAIL ──► ESP32 VIN
                       ──► HC-SR04 #1 VCC
                       ──► HC-SR04 #2 VCC
                       ──► LCD VCC
                       ──► L298N +5V logic

  ESP32 GPIO 25 ────────► HC-SR04 #1 TRIG
  ESP32 GPIO 34 ◄── [voltage divider 10k/20k] ◄── HC-SR04 #1 ECHO
  ESP32 GPIO 26 ────────► HC-SR04 #2 TRIG
  ESP32 GPIO 35 ◄── [voltage divider 10k/20k] ◄── HC-SR04 #2 ECHO

  ESP32 GPIO 27 ────────► L298N IN1
  ESP32 GPIO 14 ────────► L298N IN2
  ESP32 GPIO 32 ────────► L298N ENA
  L298N OUT1/OUT2 ──────► DC Motor

  ESP32 GPIO 18 ────────► Left  Microswitch ────► GND
  ESP32 GPIO 19 ────────► Right Microswitch ────► GND

  ESP32 GPIO 21 ────────► LCD SDA
  ESP32 GPIO 22 ────────► LCD SCL
```

---

## 3. Coding the Sensors (HC-SR04)

The HC-SR04 ultrasonic sensors require microsecond-precise timing to trigger a ping and measure the echo return time.

### Ping Function

Instead of relying on heavy external libraries, the firmware uses a custom, low-latency function. It sends a 10-microsecond high pulse to the TRIG pin and uses `pulseIn()` to measure the ECHO pin duration.

```cpp
float ping(uint8_t trigPin, uint8_t echoPin) {
  // Trigger the sensor
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  // Measure response with a 25000 microsecond timeout
  long us = pulseIn(echoPin, HIGH, 25000);

  // Return a maximum out-of-bounds value if timeout occurs
  if (us == 0) return BALL_MAX_CM + 1.0f;

  // Convert microseconds to centimeters
  return (float)us / 58.0f;
}
```

### Distance Filtering (EMA)

Raw HC-SR04 readings jitter ±1–3 cm depending on surface material and incidence angle. A single noisy sample can corrupt the velocity estimate. An Exponential Moving Average (EMA) smooths readings at near-zero computational cost.

```cpp
// EMA smoothing factor: 0.0 = ignore new data, 1.0 = no filtering
#define EMA_ALPHA 0.4f

float emaFilter(float newVal, float prevEma) {
  return EMA_ALPHA * newVal + (1.0f - EMA_ALPHA) * prevEma;
}
```

> **Tuning note:** `EMA_ALPHA = 0.4` balances responsiveness vs. smoothing. Increase toward `0.7` if the goalie feels sluggish; decrease toward `0.2` if it jitters.

---

## 4. Coding the Motor & Driver (L298N)

Motor control requires handling both direction logic (via standard GPIO) and speed control (via hardware PWM).

### Direction Logic

The ESP32 dictates polarity to the L298N using two pins (IN1 and IN2). Setting both to **HIGH** creates a regenerative (short-circuit) brake that stops the motor quickly. We also integrate software checks for physical limit switches to prevent the motor from driving past the rail ends.

> **L298N truth table:**
> | IN1 | IN2 | Mode |
> |:----|:----|:-----|
> | HIGH | LOW | Forward |
> | LOW | HIGH | Reverse |
> | HIGH | HIGH | **Brake** (regenerative) |
> | LOW | LOW | Coast (high-impedance, motor freewheels) |

### PWM Speed Control

The ESP32 uses the `ledc` API to generate a high-frequency (20 kHz) PWM signal. This high frequency prevents audible motor whine. The duty cycle scales from 0 to 255.

### Direction Inversion

Because the mapping of `direction = 1` → physical movement depends on motor wiring and sensor orientation, a compile-time flag allows inversion without rewiring:

```cpp
// Set to true if the goalie moves AWAY from the ball. Flip after testing.
#define INVERT_DIRECTION false
```

### Motor Control Function

```cpp
void setMotor(int direction, int duty) {
  // Apply direction inversion if needed
  if (INVERT_DIRECTION) direction = -direction;

  // Read limit switches (LOW = pressed due to INPUT_PULLUP)
  bool leftHit  = (digitalRead(LIMIT_LEFT)  == LOW);
  bool rightHit = (digitalRead(LIMIT_RIGHT) == LOW);

  // Safety override: force brake if endstop is triggered in that direction
  if ((direction == 1 && leftHit) || (direction == -1 && rightHit)) {
    direction = 0;
  }

  // Direction control
  switch (direction) {
    case  1:   // Spin Left
      digitalWrite(IN1, HIGH);
      digitalWrite(IN2, LOW);
      break;
    case -1:   // Spin Right
      digitalWrite(IN1, LOW);
      digitalWrite(IN2, HIGH);
      break;
    default:   // Regenerative Brake (motor terminals shorted)
      digitalWrite(IN1, HIGH);
      digitalWrite(IN2, HIGH);
      duty = 0;
      break;
  }

  // Apply speed
  ledcWrite(PWM_CHANNEL, duty);
}
```

---

## 5. Coding the Display (1602A LCD)

The display uses an I2C backpack (PCF8574 chip) to minimize required ESP32 pins. The `LiquidCrystal_I2C` library handles the communication over the ESP32's default SDA and SCL pins.

```cpp
// Initialization (run in setup)
LiquidCrystal_I2C lcd(0x27, 16, 2);

void setupLCD() {
  lcd.init();
  lcd.backlight();
}

// Update function (called when a goal is scored)
void updateLCD() {
  lcd.setCursor(0, 0);
  lcd.print("  GOALKEEPER    ");
  lcd.setCursor(0, 1);
  lcd.print("  Goals: ");
  lcd.print(score);
  lcd.print("       "); // Trailing spaces clear old digits
}
```

---

## 6. Homing Routine

On power-up the carriage position is unknown. Without homing, the first velocity calculation uses an arbitrary `prevDist` and can produce a violent phantom correction. The homing sequence drives slowly toward the left endstop, marks that as position zero, then drives to the center of the rail.

```cpp
void homeCarriage() {
  // Phase 1: Drive left slowly until the left endstop is hit
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    // Bypass setMotor to avoid its endstop guard during homing
    digitalWrite(IN1, HIGH);
    digitalWrite(IN2, LOW);
    ledcWrite(PWM_CHANNEL, MIN_PWM_DUTY);
    delay(5);
  }

  // Phase 2: Brake
  digitalWrite(IN1, HIGH);
  digitalWrite(IN2, HIGH);
  ledcWrite(PWM_CHANNEL, 0);
  delay(200);

  // Phase 3: Drive right for a fixed duration to reach approximate center
  unsigned long startMs = millis();
  while ((millis() - startMs) < HOMING_CENTER_MS) {
    if (digitalRead(LIMIT_RIGHT) == LOW) break;  // Safety
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, HIGH);
    ledcWrite(PWM_CHANNEL, MIN_PWM_DUTY);
    delay(5);
  }

  // Phase 4: Brake at center
  digitalWrite(IN1, HIGH);
  digitalWrite(IN2, HIGH);
  ledcWrite(PWM_CHANNEL, 0);
}
```

> **Calibration:** Measure the time it takes to travel from the left endstop to center at `MIN_PWM_DUTY` and set `HOMING_CENTER_MS` to that value.

---

## 7. Full Firmware Sketch

Compile and upload this file to the ESP32 using the Arduino IDE.

```cpp
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ─── Pin Definitions ─────────────────────────────────────────
#define TRIG_TRACK    25
#define ECHO_TRACK    34
#define TRIG_GOAL     26
#define ECHO_GOAL     35
#define IN1           27
#define IN2           14
#define ENA           32
#define LIMIT_LEFT    18
#define LIMIT_RIGHT   19

// ─── Tunable Constants ───────────────────────────────────────
#define DEAD_ZONE_CM      1.5f
#define BALL_MAX_CM       55.0f
#define GOAL_THRESHOLD_CM 8.0f
#define GOAL_DEBOUNCE_MS  1500
#define LOOP_MS           10
#define MIN_PWM_DUTY      90
#define MAX_PWM_DUTY      255
#define EMA_ALPHA         0.4f
#define HOMING_CENTER_MS  800    // ms to drive from left endstop to center

// ─── PWM Configuration ──────────────────────────────────────
#define PWM_CHANNEL   0
#define PWM_FREQ      20000
#define PWM_BITS      8

// ─── Direction Inversion ─────────────────────────────────────
// Set to true if the goalie moves AWAY from the ball during testing.
#define INVERT_DIRECTION false

// ─── Global State ────────────────────────────────────────────
LiquidCrystal_I2C lcd(0x27, 16, 2);

float         filteredDist  = 30.0f;   // EMA-filtered tracking distance
float         prevDist      = 30.0f;   // Previous filtered distance (for velocity)
int           score         = 0;
bool          goalActive    = false;
unsigned long lastGoalMs    = 0;
unsigned long lastLoopUs    = 0;       // For dt calculation
bool          ballWasLost   = true;    // Guards against phantom velocity on re-entry

// ─── Sensor Functions ────────────────────────────────────────
float ping(uint8_t trigPin, uint8_t echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  long us = pulseIn(echoPin, HIGH, 25000);
  if (us == 0) return BALL_MAX_CM + 1.0f;
  return (float)us / 58.0f;
}

float emaFilter(float newVal, float prevEma) {
  return EMA_ALPHA * newVal + (1.0f - EMA_ALPHA) * prevEma;
}

// ─── Motor Control ───────────────────────────────────────────
void setMotor(int direction, int duty) {
  if (INVERT_DIRECTION) direction = -direction;

  bool leftHit  = (digitalRead(LIMIT_LEFT)  == LOW);
  bool rightHit = (digitalRead(LIMIT_RIGHT) == LOW);

  if ((direction == 1 && leftHit) || (direction == -1 && rightHit)) {
    direction = 0;
  }

  switch (direction) {
    case  1:
      digitalWrite(IN1, HIGH);
      digitalWrite(IN2, LOW);
      break;
    case -1:
      digitalWrite(IN1, LOW);
      digitalWrite(IN2, HIGH);
      break;
    default:   // Regenerative Brake
      digitalWrite(IN1, HIGH);
      digitalWrite(IN2, HIGH);
      duty = 0;
      break;
  }
  ledcWrite(PWM_CHANNEL, duty);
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
  // Drive left until endstop
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    digitalWrite(IN1, HIGH);
    digitalWrite(IN2, LOW);
    ledcWrite(PWM_CHANNEL, MIN_PWM_DUTY);
    delay(5);
  }
  // Brake
  digitalWrite(IN1, HIGH);
  digitalWrite(IN2, HIGH);
  ledcWrite(PWM_CHANNEL, 0);
  delay(200);

  // Drive right to center
  unsigned long startMs = millis();
  while ((millis() - startMs) < HOMING_CENTER_MS) {
    if (digitalRead(LIMIT_RIGHT) == LOW) break;
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, HIGH);
    ledcWrite(PWM_CHANNEL, MIN_PWM_DUTY);
    delay(5);
  }
  // Brake at center
  digitalWrite(IN1, HIGH);
  digitalWrite(IN2, HIGH);
  ledcWrite(PWM_CHANNEL, 0);
}

// ─── Setup ───────────────────────────────────────────────────
void setup() {
  pinMode(TRIG_TRACK, OUTPUT);
  pinMode(ECHO_TRACK, INPUT);
  pinMode(TRIG_GOAL,  OUTPUT);
  pinMode(ECHO_GOAL,  INPUT);
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);

  pinMode(LIMIT_LEFT,  INPUT_PULLUP);
  pinMode(LIMIT_RIGHT, INPUT_PULLUP);

  ledcSetup(PWM_CHANNEL, PWM_FREQ, PWM_BITS);
  ledcAttachPin(ENA, PWM_CHANNEL);
  ledcWrite(PWM_CHANNEL, 0);

  lcd.init();
  lcd.backlight();
  updateLCD();

  homeCarriage();

  // Initialize timing
  lastLoopUs = micros();
}

// ─── Main Loop ───────────────────────────────────────────────
void loop() {
  unsigned long loopStart = millis();

  // ── Calculate dt in milliseconds ──
  unsigned long nowUs = micros();
  float dt = (float)(nowUs - lastLoopUs) / 1000.0f;  // ms
  lastLoopUs = nowUs;
  if (dt < 0.1f) dt = 0.1f;   // Guard against division issues

  // ── Track the ball ──
  float rawDist = ping(TRIG_TRACK, ECHO_TRACK);

  if (rawDist < BALL_MAX_CM) {
    // Apply EMA filter to smooth noisy readings
    filteredDist = emaFilter(rawDist, filteredDist);

    if (ballWasLost) {
      // First valid reading after out-of-range: zero the velocity
      prevDist    = filteredDist;
      ballWasLost = false;
    }

    // Velocity in cm/ms, normalized by actual elapsed time
    float velocity  = (prevDist - filteredDist) / dt;

    // Predict position one tick ahead to compensate for motor lag
    float predicted = filteredDist - velocity * dt;

    // Intentional offset: goalie biases 1.5 cm toward the approaching side
    // to compensate for mechanical response delay
    float error = predicted - DEAD_ZONE_CM;

    if (error > DEAD_ZONE_CM) {
      int duty = constrain((int)(error * 14.0f), MIN_PWM_DUTY, MAX_PWM_DUTY);
      setMotor(-1, duty); // Move Right
    } else if (error < -DEAD_ZONE_CM) {
      int duty = constrain((int)(-error * 14.0f), MIN_PWM_DUTY, MAX_PWM_DUTY);
      setMotor(1, duty);  // Move Left
    } else {
      setMotor(0, 0);     // Brake — ball is within dead zone
    }

    // Update previous distance (only when ball is in range)
    prevDist = filteredDist;
  } else {
    // Ball out of range — brake and mark as lost
    setMotor(0, 0);
    ballWasLost = true;
  }

  // ── Check the goal line ──
  // 2ms delay to prevent ultrasonic crosstalk between the two HC-SR04 sensors.
  // The tracking sensor's transducer rings for ~1-2ms after a ping; firing
  // the goal sensor too soon causes false echoes.
  delayMicroseconds(2000);
  float goalDist = ping(TRIG_GOAL, ECHO_GOAL);
  unsigned long now = millis();

  if (goalDist < GOAL_THRESHOLD_CM) {
    if (!goalActive && (now - lastGoalMs) > GOAL_DEBOUNCE_MS) {
      score++;
      lastGoalMs  = now;
      goalActive  = true;
      updateLCD();
    }
  } else {
    goalActive = false;
  }

  // ── Maintain consistent loop timing ──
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
| **HC-SR04 Sensors** | `ping()` | Triggering a 10 µs pulse and timing the echo using `pulseIn()` |
| **EMA Filter** | `emaFilter()` | Exponential Moving Average to smooth noisy distance readings |
| **DC Motor Driver** | `setMotor()` | Switching IN1/IN2 for direction; IN1=HIGH, IN2=HIGH for regenerative brake |
| **ESP32 PWM** | `ledcWrite()` | Generating a 20 kHz signal to control the ENA pin smoothly |
| **LCD Display** | `updateLCD()` | Sending I2C strings via `LiquidCrystal_I2C` upon score increment |
| **Safety Switches** | `digitalRead()` | Reading `INPUT_PULLUP` limit switches to override motor direction |
| **Homing** | `homeCarriage()` | Drive to left endstop then center on power-up |
| **Direction Config** | `INVERT_DIRECTION` | Compile-time flag to flip motor direction without rewiring |