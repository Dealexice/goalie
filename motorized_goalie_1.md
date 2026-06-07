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
| 1 | ESP32-S3 DevKitC | 1 | GPIO 4–11 are general-purpose on the S3 (on a classic WROOM-32, 6–11 are flash pins and won't work). |
| 2 | HC-SR04 Ultrasonic Sensor | 3 | Two for differential tracking (left + right, mounted ~7 cm apart on the carriage), one for goal detection |
| 3 | DRV8833 motor driver carrier | 1 | Dual H-bridge; only channel A used. Inputs are 3.3 V-compatible. |
| 4 | DC Motor (HP Deskjet carriage) | 1 | Small brushed motor from a salvaged inkjet printer |
| 5 | GM009605 0.96" OLED (SSD1306, 128×64, I2C) | 1 | Default address 0x3C (some modules 0x3D). Powered from **3.3 V**. |
| 6 | Microswitch (lever-type) | 2 | Normally-open, for left and right endstop limits (GPIO 18 and 19) |
| 7 | 10 kΩ resistor | 3 | ECHO voltage dividers (upper leg) — one per HC-SR04 |
| 8 | 20 kΩ resistor | 3 | ECHO voltage dividers (lower leg) — one per HC-SR04 |
| 9 | 100 µF electrolytic capacitor | 1 | Bulk decoupling across the DRV8833 motor supply (VM) |
| 10 | Full-size breadboard (830 tie-point) | 1 | — |
| 11 | Jumper wires (M-M, M-F) | ~35 | Assorted lengths |
| 12 | 5 V power source | 1 | Powers ESP32-S3 and all three HC-SR04 sensors directly |
| 13 | DSN6000AUD buck step-up module (5 V → 9 V) | 1 | Boosts 5 V input to 9 V to power the DRV8833 VM rail and DC motor |

> **⚠️ Tracking sensor mounting.** The two tracking HC-SR04 sensors must be mounted **side-by-side** on the carriage, both facing forward, with approximately **6–8 cm** centre-to-centre spacing. The spacing doesn't need to be exact — the differential algorithm adapts — but both sensors must have an unobstructed forward view of the playing field.

> **⚠️ DRV8833 limits.** Motor supply (VM): **2.7–10.8 V**. Current: **1.5 A continuous /
> 2 A peak** per channel. If the motor stalls above ~1.5 A the driver's protection cuts out —
> the firmware brakes at the endstops and homes gently to avoid this.

---

## 1. System Operation Workflow

### State Machine Overview

The main control loop operates as a 5-state machine to intelligently handle tracking loss, wall contact, and scoring:

1. **SEARCHING:** Ball not detected. Goalkeeper performs a slow left-right sweep to find the ball. Transitions to TRACKING the moment a valid distance is read. The sweep reverses direction on a limit switch rather than pinning against the wall.
2. **TRACKING:** Ball is in the cone. Goalkeeper holds position and records consecutive valid readings to build a velocity/drift estimate. If the ball exits the cone (distance jumps to OOR), transitions to COMMITTED. If a limit switch fires while tracking (e.g. the goalie was already at the wall when the ball appeared), immediately transitions to RECOVERING.
3. **COMMITTED:** Ball left the cone. Goalkeeper drives hard in the direction it last saw the ball drifting. If the ball re-enters the cone it transitions back to TRACKING. The instant a limit switch is hit *or* `COMMIT_TIMEOUT_MS` elapses without re-finding the ball, it transitions to RECOVERING instead of passively sweeping — so the goalie actively returns to centre and is ready for the next shot.
4. **RECOVERING:** A limit switch was pressed. The goalie brakes briefly (`RECOVER_PAUSE_MS`), then drives back toward centre at a gentle duty until it reaches the middle of the rail (estimated from encoder counts, or by time if the encoder is unavailable). Then transitions to SEARCHING. This prevents the goalie from sitting idle in a corner waiting for a ball that will never be seen from that position.
5. **GOAL:** Ball detected behind the line by the goal sensor. Motor stops and the OLED shows "GOAAAL!" in large text for `GOAL_DISPLAY_MS`, then the goalkeeper automatically returns to SEARCHING for the next shot. The score is preserved and increments on every goal.

### Step 1 — System Boot and Hardware Initialization

1. **Power step-up:** The 5 V source feeds the DSN6000AUD buck step-up converter, which boosts the supply to 9 V. This 9 V rail powers the DRV8833 motor driver VM pin and the DC motor.
2. **Logic boot:** The original 5 V source also powers the ESP32-S3 directly (via its 5V/VIN pin) and supplies the VCC lines of all three HC-SR04 ultrasonic sensors.
3. **Display initialization:** The GM009605 OLED is connected to the ESP32-S3 I2C bus (SDA → GPIO 8, SCL → GPIO 9) and powered from the ESP32's 3.3 V pin. On boot it displays `GOALKEEPER / Goals: 0`.
4. **Safety verification:** The firmware configures internal pull-up resistors on GPIO 18 (left limit switch) and GPIO 19 (right limit switch). These asynchronous hardware safety overrides cut motor drive instantly if the carriage reaches either rail end, protecting the timing belt.

### Step 2 — Environmental Sensing (Differential Ball Tracking)

The carriage carries **two HC-SR04 sensors** mounted side-by-side, spaced approximately 7 cm apart, both facing forward (Z-axis). Each sensor measures the straight-line radial distance to the ball:

$$d_L = \sqrt{(X_{ball} - X_{sensorL})^2 + Z_{ball}^2}$$
$$d_R = \sqrt{(X_{ball} - X_{sensorR})^2 + Z_{ball}^2}$$

Because the two sensors sit at different X positions on the carriage, the ball creates **unequal path lengths** to each sensor whenever it is not perfectly centred. The differential:

$$d_L^2 - d_R^2 = 2 \, x_{ball} \, S$$

— the forward-distance terms ($Z^2$) **cancel exactly** — which rearranges to the ball's **exact lateral offset in real centimetres**, independent of how far away it is:

$$\text{error} = x_{ball} = \frac{d_L^2 - d_R^2}{2S}$$

Positive means the ball is to the right, negative to the left, zero means the carriage is centred on it. This eliminates the ambiguity of a single radial distance measurement, removes sweep-and-minimize hunting, and — because `error` is in true centimetres — lets `DEAD_ZONE_CM` and `KP_DUTY` keep their physical meaning at every range.

> **Why the squares, not the raw difference.** The plain difference `d_L − d_R` is direction-correct but tiny and range-dependent (≈ `x·S / Z`): at `S = 7 cm`, `Z = 30 cm`, a ball 3.5 cm off-centre yields only ~0.8 cm — below a 1.5 cm dead zone. Differencing the squares removes the `Z` dependence entirely. The residual cost is noise: `error` sensitivity to each reading is ≈ `d / S`, so HC-SR04 jitter is amplified ~`d/S`× (≈4× at 30 cm with `S = 7`) — hence the lowered `EMA_ALPHA` and the case for a wider arm span.

1. **Left tracking ping:** The ESP32-S3 triggers the left tracking sensor (TRIG → GPIO 4), captures the echo via the voltage divider (ECHO → GPIO 5), and converts the pulse duration to centimetres.
2. **Stagger delay:** A 2 ms pause (`TRACK_STAGGER_US`) prevents the right sensor from hearing the left sensor's echo (ultrasonic crosstalk avoidance).
3. **Right tracking ping:** The ESP32-S3 triggers the right tracking sensor (TRIG → GPIO 10), captures the echo via its own voltage divider (ECHO → GPIO 11), and converts to centimetres.
4. **Timeout protection:** Both `pulseIn()` calls use a bounded timeout (capped at ~6 ms each, corresponding to ~1 m round-trip). This prevents the main loop from freezing when the ball leaves the sensors' field of view.

### Step 3 — Kinematic and Control Math

1. **Error acquisition (difference of squares):** The ball's exact lateral offset is computed as `error = (dL² − dR²) / (2 · SENSOR_SPACING_CM)`, in real centimetres and independent of forward distance, then smoothed through an Exponential Moving Average (EMA) filter to produce `filteredError`. Because `error` is a true distance, `DEAD_ZONE_CM`/`KP_DUTY` stay in real-world units regardless of how far away the ball is.
2. **Velocity prediction (filtered):** The firmware estimates the rate of change of the error from the measured loop `dt`, smooths that derivative with its own EMA (`RATE_ALPHA`) — the raw derivative of a noisy differential signal is the dominant jitter source — then projects it a fixed look-ahead horizon (`PREDICT_MS`) into the future: `predicted = filteredError + filteredRate × PREDICT_MS`. This predicted error becomes the control setpoint.
3. **Hysteretic dead-zone evaluation:** The predicted error is evaluated against `DEAD_ZONE_CM`. Once the carriage is aligned (braked), it will not re-engage the motor until the error grows past `DEAD_ZONE_CM + DEAD_ZONE_HYST`. This hysteresis band absorbs sensor noise and overshoot so the goalie holds still instead of hunting/chattering around centre.

### Step 4 — Actuation and High-Frequency PWM

1. **Safety switch intercept and active recovery:** `setMotor()` reads both limit switches before every motor command. If a switch is pressed in the commanded direction, the direction is overwritten to 0 (brake). Additionally, `checkLimitRecovery()` runs every loop tick and detects the *rising edge* of a limit press — the transition from not-pressed to pressed — so the RECOVERING state is entered exactly once per wall contact rather than on every tick while the carriage sits against the switch. On entry to RECOVERING, the goalie brakes for `RECOVER_PAUSE_MS`, then drives back toward the centre of the rail so it is in a useful position for the next shot.
2. **Direction phase selection:** For a positive error (ball to the right), the ESP32-S3 sets DRV8833 AIN1 = LOW, AIN2 = PWM to drive toward the right. For a negative error (ball to the left) it swaps to AIN1 = PWM, AIN2 = LOW for the opposite direction.
3. **Inductive speed scaling:** An 8-bit `ledcWrite()` duty cycle (0–255, scaled proportionally to error magnitude) is applied at 20 kHz to the active DRV8833 input. The driver switches the full 9 V supply to the motor at this frequency; the motor's natural inductance smooths the pulses into variable rotational speed without generating human-audible motor hum.

### Step 5 — Score Tracking and Display Refresh

1. **Staggered goal ping:** After the tracking pings complete, the code waits 2 ms before triggering the goal-line HC-SR04 (TRIG → GPIO 6, ECHO → GPIO 7). This stagger prevents ultrasonic crosstalk between the tracking pair and the goal sensor.
2. **Confirmed, debounced goal event:** A goal only registers when the goal-line reading stays below `GOAL_THRESHOLD_CM` for `GOAL_CONFIRM_COUNT` consecutive loop iterations (rejecting single spurious short pings from motor vibration or ultrasonic crosstalk while driving hard in COMMITTED) *and* at least `GOAL_DEBOUNCE_MS` has elapsed since the last goal. When both conditions pass, the score increments, the goalie shows "GOAAAL!" for `GOAL_DISPLAY_MS`, then automatically resumes play with the score preserved.
3. **OLED frame-buffer push:** A score change triggers `updateDisplay()`. The ESP32-S3 clears the U8g2 frame buffer, draws the new `Goals: X` string with an enlarged font, and transmits the full 128×64 bitmask over I2C to the OLED panel.
4. **Loop timing:** The loop measures its own elapsed time. If all operations finish in under 10 ms, the microcontroller sleeps for the remainder to maintain a strict, deterministic 100 Hz (10 ms) execution cycle.

### Serial distance test (sensor bring-up)

With `DEBUG_SERIAL` enabled, every `DIAG_INTERVAL_MS` (250 ms) the firmware prints **all three**
ultrasonic readings to the Serial Monitor at **115200 baud** — use this to verify and calibrate
each sensor before tuning the control loop:

```
Track L=23.4 cm  R=22.1 cm  x=+5.6 cm (pred +7.4)   |   Goal = 41.2 cm
Track L=--.- cm (OOR)  R=--.- cm (OOR)  (OOR)        |   Goal = 6.5 cm
```

- **Track L / R** show the raw distances from the left and right tracking sensors.
- **x** is the estimated lateral offset in cm (normalized, smoothed differential): positive
  means the ball is to the right, negative to the left. **pred** is the look-ahead projection
  used as the control setpoint.
- **Goal** shows the raw goal-line distance; it drops below `GOAL_THRESHOLD_CM` as the ball
  crosses the line.
- `OOR` means no echo returned within `ECHO_TIMEOUT_US` (nothing within ~1 m).

---

## 2. Limit Switch Wiring Guide

The two microswitches are the primary boundary guards for the rail. When the goalie carriage slides too far in either direction, its actuator arm depresses a switch, the firmware detects it, brakes, and drives the goalie back to centre.

### How the circuit works

The ESP32-S3 configures both switch pins as `INPUT_PULLUP`. The internal pull-up resistor holds the GPIO pin at a steady 3.3 V (logic HIGH) when the switch is open. When the carriage presses the lever and closes the switch, the pin is pulled directly to GND (logic LOW). The firmware reads LOW as "limit hit".

```
ESP32 GPIO 18 ──────────────────┐
(internal pull-up to 3.3 V)     │
                            [SW COM ── NO]
                                 │
GND rail ────────────────────────┘
```

The same circuit applies to GPIO 19 for the right switch.

> **Use COM and NO, not COM and NC.** Lever-type microswitches have three terminals: Common (COM), Normally Open (NO), and Normally Closed (NC). Wire between COM and NO only. If you accidentally wire COM-NC, the pin reads LOW at all times and the goalie will refuse to move in that direction even with nothing touching the switch.

### Step-by-step wiring (both switches are identical)

**Left limit switch → GPIO 18**

1. Identify the two terminals on your microswitch: COM and NO.
2. Run a jumper wire from the COM terminal to the breadboard **GND rail**.
3. Run a second jumper wire from the NO terminal to the **GPIO 18 row** on the breadboard.
4. Run a short bridge from that row to the ESP32-S3 GPIO 18 pin.
5. No resistor is needed — the internal pull-up in the firmware handles it.

**Right limit switch → GPIO 19**

Repeat steps 1–5, connecting NO to GPIO 19 instead.

```
Left  switch  COM ──► GND rail
              NO  ──► GPIO 18

Right switch  COM ──► GND rail
              NO  ──► GPIO 19
```

### Mounting position

Mount each switch so the carriage actuator arm (a small tab or bracket fixed to the sliding carriage) presses the lever **2–3 mm before the hard mechanical stop**. This gives the motor's inertia room to coast to a halt without crashing into the end of the rail. If the switch is mounted too far inward, the goalie's usable travel range shrinks unnecessarily; too close to the end and the carriage hits the hard stop before the switch trips.

> **Lever orientation.** The lever must be oriented so the carriage actuator arm presses it cleanly in a straight line, not at an angle that could cause the lever to flex sideways and miss. A 90° rotary lever or straight lever both work — choose whichever clears the belt and carriage geometry cleanly.

### Verifying the switches before power-on

With the ESP32-S3 powered via USB and `DEBUG_SERIAL true`, the live diagnostic line printed every 250 ms includes:

```
lim L=1 R=1   (both open — normal)
lim L=0 R=1   (left switch pressed)
lim L=1 R=0   (right switch pressed)
```

Press each switch by hand before connecting the motor. Confirm `lim L` drops to 0 when you press the left switch, and `lim R` drops to 0 for the right. If a switch reads 0 at all times without being pressed, it is wired COM-NC — swap to COM-NO. If it never changes, check the wire is seated in the correct breadboard row.

### Common wiring mistakes

| Symptom | Likely cause | Fix |
|:--------|:------------|:----|
| Goalie won't move in one direction at all | Switch wired COM-NC; pin stuck LOW | Rewire using NO terminal |
| Goalie ignores the switch and hits the hard stop | Switch wired to 3.3 V instead of GND | Wire COM/NO to GND, not 3.3 V |
| Goalie stutters in short bursts near one wall | Switch lever at wrong angle; intermittent contact | Re-aim lever so actuator hits it squarely |
| `lim` field missing in serial output | `DEBUG_SERIAL false` | Set `DEBUG_SERIAL true` and re-upload |

---

## 3. Full Firmware Sketch

Compile and upload `goalkeeper/goalkeeper.ino`. This listing is identical to that file.

```cpp
// ═══════════════════════════════════════════════════════════════
//  MOTORIZED GOALKEEPER — ESP32 Firmware
//
//  Board    : ESP32-S3 (Arduino framework)
//  Driver   : DRV8833 (dual-PWM in/in control; nSLEEP tied HIGH in hardware)
//  Display  : GM009605 0.96" OLED (SSD1306, 128x64, I2C @ 0x3C)
//  Libraries: U8g2lib.h, Wire.h, ESP32Encoder.h, Preferences.h
//
//  Control model (1-D differential):
//    Two HC-SR04 sensors are mounted side-by-side on the carriage,
//    spaced SENSOR_SPACING_CM apart, both facing forward (Z-axis).
//    The control error is (dLeft − dRight): positive means the ball
//    is to the right, negative means it is to the left, zero means
//    centered.  This eliminates the ambiguity of a single radial
//    distance reading and provides an instant directional vector.
//
//  NOTE on the LEDC API: this targets the Arduino-ESP32 *v3.x* pin-based
//  API (ledcAttach(pin, freq, res) + ledcWrite(pin, duty)). On core v2.x
//  use ledcSetup(ch,...) + ledcAttachPin(pin, ch) + ledcWrite(ch, duty).
//
//  SERIAL DISTANCE TEST: with DEBUG_SERIAL on, both tracking sensors and
//  the goal sensor are printed to the Serial Monitor (115200 baud) every
//  DIAG_INTERVAL_MS so you can verify/calibrate all three sensors live.
//
//  POSITION MEMORY (mark / reset): a quadrature encoder on the motor shaft
//  tracks carriage position in counts from a left-endstop datum (re-zeroed
//  every boot by homeCarriage()). Serial 'm' saves the current position to
//  NVS flash; the RESET button (or serial 'r') zeroes the score and drives
//  back to the saved position. Serial 'a'/'d' jog left/right for positioning.
//
// ── State Machine (4 active states + GOAL) ───────────────────
//
//  SEARCHING   Ball not detected. Goalkeeper performs a slow
//              left-right sweep to find the ball. Transitions to
//              TRACKING the moment a valid distance is read.
//
//  TRACKING    Ball is in the cone. Goalkeeper tracks the ball
//              using differential sensing and records consecutive
//              valid readings to build a velocity/drift estimate.
//              If the ball exits the cone (distance jumps to OOR),
//              transitions to COMMITTED. If a limit switch fires
//              while tracking, transitions to RECOVERING so the
//              goalie actively returns to a useful centre position.
//
//  COMMITTED   Ball left the cone. Goalkeeper drives hard in the
//              direction it last saw the ball drifting. If the ball
//              re-enters the cone it returns to TRACKING. On a
//              limit switch hit OR COMMIT_TIMEOUT_MS without
//              re-finding the ball, transitions to RECOVERING
//              (active centre return) instead of passive sweep.
//
//  RECOVERING  A limit switch was pressed. Goalie brakes for
//              RECOVER_PAUSE_MS, then drives toward the centre of
//              the rail at RECOVER_DUTY until it reaches the
//              midpoint (encoder) or RECOVER_TIMEOUT_MS elapses,
//              then transitions to SEARCHING.
//
//  GOAL        Ball detected behind the line by the goal sensor.
//              Motor stops and the OLED shows "GOAAAL!" in large text
//              for GOAL_DISPLAY_MS, then the goalkeeper automatically
//              returns to SEARCHING for the next shot. The score is
//              preserved and increments on every goal.
// ═══════════════════════════════════════════════════════════════

#include <U8g2lib.h>
#include <Wire.h>
#include <ESP32Encoder.h>
#include <Preferences.h>

// ─── Pin Definitions (ESP32-S3) ──────────────────────────────
// Tracking sensors (differential pair, both face forward)
#define TRIG_TRACK_L  4        // Left tracking sensor trigger
#define ECHO_TRACK_L  5        // Left tracking sensor echo (5V->3.3V divider)
#define TRIG_TRACK_R  10       // Right tracking sensor trigger
#define ECHO_TRACK_R  11       // Right tracking sensor echo (5V->3.3V divider)
// Goal-line sensor
#define TRIG_GOAL     6
#define ECHO_GOAL     7        // 5V->3.3V divider on ECHO
// Motor driver
#define AIN1          15       // DRV8833 AIN1 (PWM)
#define AIN2          16       // DRV8833 AIN2 (PWM)
// DRV8833 nSLEEP is tied HIGH in hardware (see wiring guide). The driver's
// internal pulldowns hold AIN1/AIN2 LOW (coast) during boot, so the motor
// stays still until setup() configures PWM.
#define LIMIT_LEFT    18       // INPUT_PULLUP, LOW = pressed
#define LIMIT_RIGHT   19       // INPUT_PULLUP, LOW = pressed
#define I2C_SDA       8
#define I2C_SCL       9
// Position memory (rotary encoder on motor shaft + RESET button)
#define ENC_A         1        // encoder channel A (3.3 V; divide A/B if 5 V)
#define ENC_B         2        // encoder channel B
#define RESET_BTN     21       // RESET push-button: INPUT_PULLUP, LOW = pressed

// ─── Tunable Constants ───────────────────────────────────────
#define SENSOR_SPACING_CM 7.0f    // arm span S: centre-to-centre L<->R spacing; set to the MEASURED value
#define DEAD_ZONE_CM      2.0f    // |error| below this -> brake (carriage is "aligned")
#define DEAD_ZONE_HYST    2.0f    // once aligned, error must exceed DEAD_ZONE_CM+this to re-engage
                                  // (hysteresis kills the chatter/limit-cycle around centre)
#define BALL_MAX_CM       55.0f   // ignore readings beyond this
#define PREDICT_MS        25.0f   // fixed look-ahead horizon (ms); applied to the FILTERED rate
#define RATE_ALPHA        0.20f   // EMA on the derivative — raw d(error)/dt is very noisy
#define KP_DUTY           14.0f   // PWM duty per cm of error
#define GOAL_THRESHOLD_CM 5.0f
#define GOAL_DEBOUNCE_MS  1500
#define GOAL_DISPLAY_MS   2500    // how long to show "GOAAAL!" before resuming play
#define GOAL_CONFIRM_COUNT 3      // consecutive sub-threshold pings required to count a goal
                                  // (rejects single spurious HC-SR04 spikes from motor noise)
#define LOOP_MS           10
#define MIN_PWM_DUTY      90
#define MAX_PWM_DUTY      255
#define EMA_ALPHA         0.25f   // lower than a single-sensor build: the normalized differential is noisier
#define HOMING_CENTER_MS  800     // ms from left endstop to center @ MIN_PWM_DUTY
#define HOMING_TIMEOUT_MS 8000    // abort homing if endstop never trips
#define ECHO_TIMEOUT_US   6000    // ~1m round-trip; bounds idle-loop blocking
#define TRACK_STAGGER_US  2000    // µs gap between L and R pings (avoids crosstalk)

// ─── State Machine Constants ─────────────────────────────────
#define SWEEP_DUTY        MIN_PWM_DUTY  // slow sweep speed in SEARCHING state
#define COMMIT_DUTY       200           // aggressive drive in COMMITTED state (~78% duty)
#define COMMIT_TIMEOUT_MS 900           // give up the commit after this long without re-finding
                                        // the ball, so it never pins/stalls at an endstop

// ─── Limit switch recovery ────────────────────────────────────
// When a limit switch fires (in any active state), the goalie enters
// RECOVERING: it brakes briefly, then drives back toward the centre
// of the rail so it is in a useful position for the next shot rather
// than sitting idle in a corner.
#define RECOVER_PAUSE_MS   150          // ms to hold the brake before driving back
#define RECOVER_DUTY       MIN_PWM_DUTY // gentle speed for the return-to-centre drive
#define RECOVER_TIMEOUT_MS 3000         // watchdog: give up and go to SEARCHING after this long
                                        // even if the centre position hasn't been reached

// ─── Position memory (encoder reposition + NVS) ──────────────
#define ENCODER_INVERT    false   // flip if the encoder counts DOWN when moving RIGHT
#define ENC_TOLERANCE     8       // counts within target that count as "arrived"
#define GOTO_KP           1.5f    // reposition duty per count of error
#define GOTO_TIMEOUT_MS   6000    // ms watchdog on a reposition move
#define JOG_MS            120     // nudge duration for serial 'a'/'d' jogging
#define BTN_DEBOUNCE_MS   40      // RESET button debounce
#define ENC_MIN_HEALTH_COUNTS 5   // min |counts| expected during a real homing travel;
                                  // fewer than this after driving => encoder likely dead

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

// ─── State Machine ──────────────────────────────────────────
enum State { SEARCHING, TRACKING, COMMITTED, RECOVERING, GOAL_SCORED };
State state      = SEARCHING;
int   sweepDir   = -1;        // SEARCHING sweep direction: +1 = left, -1 = right
int   commitDir  = 0;         // COMMITTED drive direction (logical motor dir)
int   recoverDir = 0;         // RECOVERING drive direction (toward centre, away from the limit hit)

// ─── Global State ────────────────────────────────────────────
float         filteredError  = 0.0f;
float         prevError      = 0.0f;
float         filteredRate   = 0.0f;  // EMA-smoothed d(error)/dt, cm/ms
bool          aligned        = false; // true while inside the hysteretic dead zone (motor braked)
int           score          = 0;
unsigned long lastGoalMs     = 0;
unsigned long goalScoredMs   = 0;     // when the current goal was scored (drives the celebration timeout)
unsigned long commitStartMs  = 0;     // when COMMITTED was entered (drives the commit timeout)
int           goalBelowCount = 0;     // consecutive frames the goal sensor read below threshold
unsigned long lastLoopUs     = 0;
unsigned long lastDiagMs     = 0;
unsigned long recoverStartMs = 0;     // when RECOVERING was entered (drives the recovery watchdog)
bool          prevLimitLeft  = false; // previous debounced state of the left switch (edge detect)
bool          prevLimitRight = false; // previous debounced state of the right switch (edge detect)
bool          ballWasLost    = true;
int           lastMotorDir   = 0;     // last direction sent to driveRaw (+1 L, -1 R, 0 brake)
int           lastMotorDuty  = 0;     // last PWM duty actually applied (0 = braked/idle)

ESP32Encoder  encoder;                  // quadrature encoder on the motor shaft
Preferences   prefs;                    // NVS storage for the marked position
long          markedCount    = 0;       // saved home position (counts from left datum)
bool          encoderHealthy = true;    // set by homeCarriage() self-test; gates closed-loop reset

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

// State name for serial diagnostics.
const char* stateName() {
  switch (state) {
    case SEARCHING:   return "SEARCH";
    case TRACKING:    return "TRACK";
    case COMMITTED:   return "COMMIT";
    case RECOVERING:  return "RECOVER";
    case GOAL_SCORED: return "GOAL";
    default:          return "?";
  }
}

// ─── Limit switch edge detection + recovery trigger ──────────
// Detects the RISING EDGE of a limit press (not-pressed → pressed) so
// RECOVERING is entered exactly once per wall contact, not on every loop
// tick while the carriage sits against the switch.
//
// Called once per loop, before the state machine, in all active states.
// Does nothing if already in RECOVERING or GOAL_SCORED (those states
// manage their own exit conditions).
//
// recoverDir is set AWAY from the wall that was hit:
//   left  switch hit → drive RIGHT (+1 is left, so -1 here)
//   right switch hit → drive LEFT  (+1)
void checkLimitRecovery() {
  if (state == RECOVERING || state == GOAL_SCORED) return;

  bool leftNow  = (digitalRead(LIMIT_LEFT)  == LOW);
  bool rightNow = (digitalRead(LIMIT_RIGHT) == LOW);

  bool leftEdge  = leftNow  && !prevLimitLeft;
  bool rightEdge = rightNow && !prevLimitRight;

  prevLimitLeft  = leftNow;
  prevLimitRight = rightNow;

  if (leftEdge || rightEdge) {
    setMotor(0, 0);                        // brake immediately
    recoverDir    = leftEdge ? -1 : +1;   // drive away from the wall that was hit
    recoverStartMs = millis();
    state         = RECOVERING;
    commitDir     = 0;
    ballWasLost   = true;
    aligned       = false;
    updateDisplay();
    if (DEBUG_SERIAL)
      Serial.printf("Limit %s hit → RECOVERING (dir %+d)\n",
                    leftEdge ? "LEFT" : "RIGHT", recoverDir);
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
  // Record what was actually applied so the diagnostics can show whether the
  // firmware is commanding motion (vs. braking) at any instant.
  lastMotorDir  = logicalDir;
  lastMotorDuty = (logicalDir == 0) ? 0 : d;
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

// ─── OLED (state-aware) ─────────────────────────────────────
// U8g2 cursor Y is the text BASELINE (bottom of the glyph), not the top.
// Called on every state transition and score change — NOT every loop.
void updateDisplay() {
  display.clearBuffer();

  if (state == GOAL_SCORED) {
    // ── GOAL layout: big "GOAAAL!" centred + score below ──
    display.setFont(u8g2_font_ncenB18_tr);
    display.setCursor(12, 32);
    display.print("GOAAAL!");
    display.setFont(u8g2_font_ncenB10_tr);
    display.setCursor(30, 56);
    display.print("Goals: ");
    display.print(score);
  } else {
    // ── Normal layout: state name + score ──
    display.setFont(u8g2_font_ncenB10_tr);
    display.setCursor(2, 14);
    switch (state) {
      case SEARCHING:
        display.print("SEARCHING...");
        break;
      case TRACKING:
        display.print("TRACKING");
        break;
      case COMMITTED:
        display.print("COMMITTED ");
        display.print(commitDir == -1 ? ">" : "<");
        break;
      case RECOVERING:
        display.print("RECOVERING");
        break;
      default: break;
    }

    display.setCursor(2, 44);
    display.print("Goals:");

    display.setFont(u8g2_font_ncenB18_tr);   // big score
    display.setCursor(80, 52);
    display.print(score);
  }

  display.sendBuffer();
}

// Show a one-line status message on the OLED (e.g. "MARK SAVED").
void displayMessage(const char *msg) {
  display.clearBuffer();
  display.setFont(u8g2_font_ncenB10_tr);
  display.setCursor(2, 38);
  display.print(msg);
  display.sendBuffer();
}

// ─── Position memory: encoder reposition + mark / reset ──────
// Encoder count with the configured sign; increases when moving RIGHT.
long readPos() {
  long c = (long)encoder.getCount();
  return ENCODER_INVERT ? -c : c;
}

// Closed-loop move to an absolute encoder target (counts from the left datum).
// Endstop-guarded (via setMotor) and watchdog-limited so it can never run away.
void gotoCount(long target) {
  unsigned long t0 = millis();
  while (true) {
    long err = target - readPos();
    if (labs(err) <= ENC_TOLERANCE) break;                 // arrived

    int dir = (err > 0) ? -1 : +1;   // need more counts -> move RIGHT (setMotor -1)
    bool leftHit  = (digitalRead(LIMIT_LEFT)  == LOW);
    bool rightHit = (digitalRead(LIMIT_RIGHT) == LOW);
    if ((dir == 1 && leftHit) || (dir == -1 && rightHit)) break;  // can't go further

    int duty = constrain((int)(labs(err) * GOTO_KP), MIN_PWM_DUTY, MAX_PWM_DUTY);
    setMotor(dir, duty);

    if (millis() - t0 > GOTO_TIMEOUT_MS) break;            // watchdog
    delay(2);
  }
  setMotor(0, 0);   // brake at target
}

// Save the carriage's current position as the new home and persist it to NVS.
void markPosition() {
  markedCount = readPos();
  prefs.putLong("markCount", markedCount);
  if (DEBUG_SERIAL) Serial.printf("MARK saved: %ld counts\n", markedCount);
  displayMessage("MARK SAVED");
  delay(800);
  updateDisplay();
}

// Forward declarations: resetGame() uses both before their definitions appear.
void homeCarriage();
void centerByTime();

// Full game reset: zero the score, return to SEARCHING, drive back to the mark.
// Re-homes first so an encoder datum that drifted during play (stalls, missed
// counts) is re-zeroed before the reposition — otherwise the absolute target is
// stale and the carriage stops in the wrong place.
void resetGame() {
  if (DEBUG_SERIAL) Serial.println("RESET: score=0, recentering...");
  score = 0;
  commitDir = 0;
  recoverDir = 0;
  ballWasLost = true;
  aligned = false;
  filteredError = 0.0f;
  prevError = 0.0f;
  filteredRate = 0.0f;
  prevLimitLeft  = false;
  prevLimitRight = false;
  state = SEARCHING;
  sweepDir = -1;
  displayMessage("RESET...");
  homeCarriage();                       // re-establish the zero datum (and refresh encoder health)
  if (encoderHealthy) gotoCount(markedCount);   // closed-loop to the saved centre
  else                centerByTime();           // encoder unusable -> approximate centre
  updateDisplay();
}

// Nudge the carriage for serial positioning before marking.
//   dir +1 = toward LEFT, -1 = toward RIGHT (logical/field coords).
void jog(int dir) {
  setMotor(dir, MIN_PWM_DUTY);
  delay(JOG_MS);
  setMotor(0, 0);
  if (DEBUG_SERIAL) Serial.printf("pos = %ld counts\n", readPos());
}

// Drive one direction for a short burst as part of the motor self-test.
// Endstop-guarded for safety; reports the encoder delta so you can confirm
// motion even without watching the carriage.
void driveTest(int dir, const char *label) {
  if (DEBUG_SERIAL) Serial.printf("  MOTOR TEST %-5s (dir %+d, duty 200): ", label, dir);
  long c0 = (long)encoder.getCount();
  unsigned long t0 = millis();
  bool blocked = false;
  while (millis() - t0 < 600) {
    if ((dir == 1  && digitalRead(LIMIT_LEFT)  == LOW) ||
        (dir == -1 && digitalRead(LIMIT_RIGHT) == LOW)) { blocked = true; break; }
    driveRaw(dir, 200);
    delay(10);
  }
  driveRaw(0, 0);
  delay(250);
  long delta = (long)encoder.getCount() - c0;
  if (DEBUG_SERIAL) {
    if (blocked) Serial.printf("blocked by limit switch (encoder delta %ld)\n", delta);
    else         Serial.printf("encoder delta %ld\n", delta);
  }
}

// Motor self-test ('t'): exercises the full ESP32 -> DRV8833 -> motor chain
// directly, independent of the ultrasonic sensors. Watch BOTH the serial encoder
// delta AND the carriage itself:
//   * Carriage MOVES  -> driver, motor and 9V VM rail are fine; any "won't move"
//                        in normal play is upstream (control logic, a stuck limit
//                        switch, or the sensors gating it — see the live lim/mot
//                        fields in the diagnostic line).
//   * Carriage STILL  -> hardware fault: 9V VM rail, DRV8833 nSLEEP (must be HIGH),
//                        AIN1/AIN2 wires (GPIO15/16), common ground, or the motor.
void motorSelfTest() {
  if (DEBUG_SERIAL)
    Serial.printf("== MOTOR SELF-TEST ==  limits now: L=%d R=%d (1=open/normal, 0=pressed)\n",
                  digitalRead(LIMIT_LEFT), digitalRead(LIMIT_RIGHT));
  driveTest(+1, "LEFT");
  driveTest(-1, "RIGHT");
  if (DEBUG_SERIAL)
    Serial.println("== done == If it did NOT move: check 9V VM rail, nSLEEP=HIGH, "
                   "AIN1/AIN2 (GPIO15/16), common GND, motor leads.");
}

// Serial console: m=mark, r=reset, a=jog left, d=jog right, t=motor self-test.
void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    switch (c) {
      case 'm': case 'M': markPosition(); break;
      case 'r': case 'R': resetGame();    break;
      case 'a': case 'A': jog(+1);        break;   // toward LEFT
      case 'd': case 'D': jog(-1);        break;   // toward RIGHT
      case 't': case 'T': motorSelfTest(); break;  // full motor-chain test
      default: break;
    }
  }
}

// Debounced press detect on the RESET button (active LOW, INPUT_PULLUP).
// Canonical settle debounce: the raw reading must hold steady for BTN_DEBOUNCE_MS
// before the stable state updates, so contact bounce can't drop or double a press.
// Returns true once per HIGH->LOW (press) transition.
bool resetButtonPressed() {
  static bool          stable       = HIGH;   // last debounced state
  static bool          lastRaw      = HIGH;   // last raw sample
  static unsigned long lastChangeMs = 0;      // when the raw sample last changed
  bool raw = digitalRead(RESET_BTN);
  if (raw != lastRaw) {                        // bouncing — restart the settle timer
    lastRaw = raw;
    lastChangeMs = millis();
  }
  if ((millis() - lastChangeMs) > BTN_DEBOUNCE_MS && raw != stable) {
    stable = raw;                              // accept the settled level
    if (stable == LOW) return true;            // confirmed press
  }
  return false;
}

// ─── Homing ──────────────────────────────────────────────────
// Drive to the LEFT endstop and zero the encoder there: this is the absolute
// position datum, re-established on every boot so the NVS-saved mark is valid.
//
// The homing travel doubles as an ENCODER SELF-TEST: we record the position
// before and after the move. A healthy encoder must register many counts; and
// because we drive LEFT, readPos() must DECREASE (it increases moving right).
// If neither holds, reset-to-center cannot work and we say so on the serial log.
void homeCarriage() {
  long startPos = readPos();                         // position before homing travel
  unsigned long t0 = millis();
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    driveRaw(1, MIN_PWM_DUTY);                       // toward LEFT
    if (millis() - t0 > HOMING_TIMEOUT_MS) break;    // watchdog, no infinite loop
    delay(5);
  }
  driveRaw(0, 0);                                    // brake
  delay(200);

  unsigned long droveMs = millis() - t0;             // how long we actually drove
  long delta = readPos() - startPos;                 // signed travel in counts

  // Classify encoder health. A healthy encoder registers many counts AND, because
  // we drove LEFT, readPos() must DECREASE (delta < 0). Disconnected or inverted
  // => the closed-loop reset can't work, so fall back to time-based centering.
  if (droveMs < 300) {
    // Too little travel to judge (already at the endstop) — keep prior verdict.
    if (DEBUG_SERIAL)
      Serial.printf("Encoder check skipped (homing travel only %lu ms). Use 'a'/'d' to verify.\n", droveMs);
  } else if (labs(delta) < ENC_MIN_HEALTH_COUNTS) {
    encoderHealthy = false;
    if (DEBUG_SERIAL)
      Serial.printf("**WARNING** encoder read %ld counts over %lu ms of travel — likely "
                    "DISCONNECTED. Using time-based centering. Check ENC_A=GPIO%d, "
                    "ENC_B=GPIO%d wiring/power.\n", delta, droveMs, ENC_A, ENC_B);
  } else if (delta > 0) {
    encoderHealthy = false;
    if (DEBUG_SERIAL)
      Serial.printf("**WARNING** encoder counted UP (%+ld) while homing LEFT — sign is "
                    "INVERTED. Using time-based centering; flip ENCODER_INVERT (currently %s) "
                    "for closed-loop reset.\n", delta, ENCODER_INVERT ? "true" : "false");
  } else {
    encoderHealthy = true;
    if (DEBUG_SERIAL)
      Serial.printf("Encoder OK: %+ld counts during homing (sign correct).\n", delta);
  }

  encoder.clearCount();                              // left endstop = position 0
}

// Time-based centering fallback (encoder unusable): from the LEFT endstop, drive
// RIGHT for a fixed time to an approximate centre. Assumes the carriage is already
// homed left (call homeCarriage() first).
void centerByTime() {
  unsigned long s = millis();
  while ((millis() - s) < HOMING_CENTER_MS) {
    if (digitalRead(LIMIT_RIGHT) == LOW) break;
    driveRaw(-1, MIN_PWM_DUTY);                       // toward RIGHT
    delay(5);
  }
  driveRaw(0, 0);
}

// ─── Setup ───────────────────────────────────────────────────
void setup() {
  if (DEBUG_SERIAL) Serial.begin(115200);

  pinMode(TRIG_TRACK_L, OUTPUT);
  pinMode(ECHO_TRACK_L, INPUT);
  pinMode(TRIG_TRACK_R, OUTPUT);
  pinMode(ECHO_TRACK_R, INPUT);
  pinMode(TRIG_GOAL,    OUTPUT);
  pinMode(ECHO_GOAL,    INPUT);
  pinMode(LIMIT_LEFT,   INPUT_PULLUP);
  pinMode(LIMIT_RIGHT,  INPUT_PULLUP);
  pinMode(RESET_BTN,    INPUT_PULLUP);

  ledcAttach(AIN1, PWM_FREQ, PWM_BITS);
  ledcAttach(AIN2, PWM_FREQ, PWM_BITS);
  ledcWrite(AIN1, 0);
  ledcWrite(AIN2, 0);

  // Quadrature encoder on the motor shaft (hardware PCNT via ESP32Encoder).
  ESP32Encoder::useInternalWeakPullResistors = puType::up;
  encoder.attachHalfQuad(ENC_A, ENC_B);

  Wire.begin(I2C_SDA, I2C_SCL);
  display.setI2CAddress(OLED_ADDR << 1);   // U8g2 uses the 8-bit address form
  display.begin();

  // Establish the absolute datum: home to the left endstop and zero the encoder.
  homeCarriage();

  // Load the saved home position from NVS, or fall back to a timed centre.
  prefs.begin("goalie", false);
  if (prefs.isKey("markCount")) {
    markedCount = prefs.getLong("markCount", 0);
    if (DEBUG_SERIAL) Serial.printf("Loaded mark: %ld counts\n", markedCount);
    if (encoderHealthy) gotoCount(markedCount);   // closed-loop to the saved centre
    else                centerByTime();           // encoder unusable -> approximate centre
  } else {
    // No mark yet: drive right for a fixed time to an approximate centre and
    // adopt that as the default home until the user marks a new one.
    centerByTime();
    markedCount = readPos();
    if (DEBUG_SERIAL) Serial.println("No saved mark; using centre default. Send 'm' to set one.");
  }

  state = SEARCHING;
  updateDisplay();

  lastLoopUs = micros();
  if (DEBUG_SERIAL) {
    Serial.println("Goalkeeper ready.  Serial: m=mark  r=reset  a=jog left  d=jog right  t=motor test.");
  }
}

// ─── Main Loop (state-machine driven) ────────────────────────
void loop() {
  // ── GOAL state: celebrate the goal, then resume play (score persists). ──
  if (state == GOAL_SCORED) {
    // Still service operator input so a reset works mid-celebration.
    handleSerial();
    if (resetButtonPressed()) { resetGame(); return; }

    if (millis() - goalScoredMs >= GOAL_DISPLAY_MS) {
      // Return to play. Score is kept; the next goal increments it again.
      state         = SEARCHING;
      sweepDir      = -1;
      commitDir     = 0;
      recoverDir    = 0;
      ballWasLost   = true;
      aligned       = false;
      filteredError = 0.0f;
      prevError     = 0.0f;
      filteredRate  = 0.0f;
      prevLimitLeft  = false;
      prevLimitRight = false;
      lastGoalMs    = millis();   // fresh debounce window so a lingering ball isn't re-counted
      updateDisplay();
      if (DEBUG_SERIAL) Serial.println("Resuming play after goal.");
    } else {
      delay(LOOP_MS);
    }
    return;
  }

  unsigned long loopStart = millis();

  // dt in milliseconds, from measured elapsed time.
  unsigned long nowUs = micros();
  float dt = (float)(nowUs - lastLoopUs) / 1000.0f;
  lastLoopUs = nowUs;
  if (dt < 0.1f) dt = 0.1f;

  // ── Operator input (disabled in GOAL state — already returned above) ──
  handleSerial();
  if (resetButtonPressed()) resetGame();

  // ── Limit switch edge detection — must run before the state machine ──
  // Transitions to RECOVERING on a fresh wall contact from any active state.
  checkLimitRecovery();

  // ── Ping all three sensors ──
  float dL = ping(TRIG_TRACK_L, ECHO_TRACK_L);
  delayMicroseconds(TRACK_STAGGER_US);              // avoid ultrasonic crosstalk
  float dR = ping(TRIG_TRACK_R, ECHO_TRACK_R);

  bool leftOk      = (dL < BALL_MAX_CM);
  bool rightOk     = (dR < BALL_MAX_CM);
  bool ballInRange = (leftOk && rightOk);

  delayMicroseconds(2000);                           // stagger before goal ping
  float goalDist = ping(TRIG_GOAL, ECHO_GOAL);
  unsigned long now = millis();

  // ── Check goal line (in all active states) ──
  // Require GOAL_CONFIRM_COUNT consecutive sub-threshold readings so a single
  // spurious short ping (motor vibration / ultrasonic crosstalk while driving
  // hard in COMMITTED) can't be mistaken for a real goal.
  if (goalDist < GOAL_THRESHOLD_CM) {
    if (goalBelowCount < GOAL_CONFIRM_COUNT) goalBelowCount++;
  } else {
    goalBelowCount = 0;
  }

  if (goalBelowCount >= GOAL_CONFIRM_COUNT && (now - lastGoalMs) > GOAL_DEBOUNCE_MS) {
    score++;
    lastGoalMs = now;
    goalScoredMs = now;
    goalBelowCount = 0;
    state = GOAL_SCORED;
    setMotor(0, 0);
    updateDisplay();
    if (DEBUG_SERIAL) Serial.printf("GOAL #%d — resuming in %d ms\n", score, GOAL_DISPLAY_MS);
    return;   // celebrate; the early return at the top of loop() resumes play
  }

  // ── State machine ─────────────────────────────────────────
  float predicted = 0.0f;
  float error     = 0.0f;

  switch (state) {

    // ── SEARCHING: slow left-right sweep until ball is found ──
    case SEARCHING: {
      // Reverse sweep direction when a limit switch is hit.
      bool limitInSweep = (sweepDir == 1  && digitalRead(LIMIT_LEFT)  == LOW) ||
                          (sweepDir == -1 && digitalRead(LIMIT_RIGHT) == LOW);
      if (limitInSweep) sweepDir = -sweepDir;
      setMotor(sweepDir, SWEEP_DUTY);

      // Ball detected → seed the filter and transition to TRACKING.
      if (ballInRange) {
        float xOffset  = (dL * dL - dR * dR) / (2.0f * SENSOR_SPACING_CM);
        filteredError  = xOffset;
        prevError      = xOffset;
        filteredRate   = 0.0f;
        aligned        = false;
        ballWasLost    = false;
        commitDir      = 0;
        state          = TRACKING;
        setMotor(0, 0);           // stop sweep; tracking takes over next frame
        updateDisplay();
      }
      break;
    }

    // ── TRACKING: differential tracking + drift estimate ──────
    case TRACKING: {
      if (ballInRange) {
        // EXACT lateral offset via difference of squares.
        // dL^2 - dR^2 = 2*x*S  ⇒  x = (dL²−dR²)/(2S), in real cm.
        float xOffset = (dL * dL - dR * dR) / (2.0f * SENSOR_SPACING_CM);

        filteredError = emaFilter(xOffset, filteredError);

        if (ballWasLost) {
          prevError    = filteredError;   // zero velocity on re-acquisition
          filteredRate = 0.0f;
          ballWasLost  = false;
        }

        // Look-ahead on the lateral offset. The raw derivative of a noisy signal
        // is itself very noisy, so smooth it (EMA) before projecting — this is the
        // main jitter source if left unfiltered.
        float rawRate = (filteredError - prevError) / dt;            // cm/ms
        filteredRate  = RATE_ALPHA * rawRate + (1.0f - RATE_ALPHA) * filteredRate;
        predicted     = filteredError + filteredRate * PREDICT_MS;
        error         = predicted;
        prevError     = filteredError;

        // Hysteretic dead zone: once aligned, require the error to grow past
        // DEAD_ZONE_CM + DEAD_ZONE_HYST before re-engaging. This absorbs sensor
        // noise and overshoot so the carriage stops hunting around centre.
        float reengage = aligned ? (DEAD_ZONE_CM + DEAD_ZONE_HYST) : DEAD_ZONE_CM;
        if (fabsf(error) <= reengage) {
          setMotor(0, 0);          // close enough -> brake and hold
          aligned = true;
        } else {
          aligned = false;
          int duty = constrain((int)(fabsf(error) * KP_DUTY), MIN_PWM_DUTY, MAX_PWM_DUTY);
          setMotor(error > 0 ? -1 : 1, duty);   // +error: ball right -> move RIGHT (-1)
        }

        // Update commit direction: where was the ball heading?
        // Used if the ball exits the cone on the next frame.
        if (predicted > DEAD_ZONE_CM)       commitDir = -1;   // ball heading right
        else if (predicted < -DEAD_ZONE_CM) commitDir =  1;   // ball heading left
        // else: centered — keep the previous commitDir
      } else {
        // Ball left the cone → commit (or fall back to searching).
        setMotor(0, 0);
        ballWasLost = true;

        if (commitDir != 0) {
          state         = COMMITTED;
          commitStartMs = now;        // start the commit timeout
        } else {
          state = SEARCHING;          // no drift info; go back to sweeping
        }
        updateDisplay();
      }
      break;
    }

    // ── COMMITTED: drive hard in the last-known drift direction ──
    case COMMITTED: {
      if (ballInRange) {
        // Ball re-entered the cone → back to TRACKING immediately.
        float xOffset  = (dL * dL - dR * dR) / (2.0f * SENSOR_SPACING_CM);
        filteredError  = xOffset;
        prevError      = xOffset;
        filteredRate   = 0.0f;
        aligned        = false;
        ballWasLost    = false;
        state          = TRACKING;
        updateDisplay();
        // Motor command will be set on the next TRACKING iteration.
      } else {
        // Drive hard in commitDir, but NEVER pin/stall at an endstop: the instant
        // the limit in that direction is hit — or COMMIT_TIMEOUT_MS elapses without
        // re-finding the ball — stop and fall back to the gentle SEARCHING sweep.
        // (A sustained high-duty stall draws huge current, vibrates the rig, and
        // makes the goal sensor read false goals.)
        // Drive hard in commitDir. On a limit hit, checkLimitRecovery() (which
        // runs before the state machine) will already have transitioned to
        // RECOVERING, so we only need to handle the timeout here.
        bool timedOut = (now - commitStartMs) > COMMIT_TIMEOUT_MS;
        if (timedOut) {
          // Timeout without re-finding the ball: drive back to centre.
          setMotor(0, 0);
          recoverDir     = -commitDir;   // opposite of the direction we were chasing
          recoverStartMs = now;
          commitDir      = 0;
          ballWasLost    = true;
          state          = RECOVERING;
          updateDisplay();
          if (DEBUG_SERIAL) Serial.println("COMMIT timed out -> RECOVERING");
        } else {
          setMotor(commitDir, COMMIT_DUTY);     // hard drive
        }
      }
      break;
    }

    // ── RECOVERING: return to centre after a limit switch hit ────
    // Phase 1 (first RECOVER_PAUSE_MS): hold the brake so the carriage
    // fully stops before we try to drive it in the opposite direction.
    // Phase 2: drive toward centre at RECOVER_DUTY until the encoder
    // reaches the midpoint of the rail, or RECOVER_TIMEOUT_MS elapses.
    // Then transition to SEARCHING.
    case RECOVERING: {
      unsigned long elapsed = now - recoverStartMs;

      if (elapsed < RECOVER_PAUSE_MS) {
        // Phase 1: brake and wait.
        setMotor(0, 0);
      } else {
        // Phase 2: drive toward centre.
        // Centre target is the saved centre datum (markedCount), measured at
        // boot relative to the left-endstop zero. If the encoder is healthy,
        // stop once we reach it; otherwise just drive for a fixed time.
        bool arrived = false;
        if (encoderHealthy) {
          long centre = markedCount;
          long pos    = readPos();
          // "arrived" means we've crossed or reached the midpoint.
          arrived = (recoverDir == -1 && pos >= centre) ||
                    (recoverDir ==  1 && pos <= centre);
        }
        bool timedOut = (elapsed > RECOVER_TIMEOUT_MS);

        if (arrived || timedOut) {
          setMotor(0, 0);
          sweepDir    = -recoverDir;   // sweep away from the wall we just came from
          recoverDir  = 0;
          state       = SEARCHING;
          updateDisplay();
          if (DEBUG_SERIAL)
            Serial.println(arrived ? "RECOVER reached centre -> SEARCHING"
                                   : "RECOVER timed out -> SEARCHING");
        } else {
          setMotor(recoverDir, RECOVER_DUTY);
        }
      }
      break;
    }

    case GOAL_SCORED:
      // Already handled by the early return at the top of loop().
      setMotor(0, 0);
      break;
  }

  // ── Serial distance test (throttled) ──────────────────────────
  if (DEBUG_SERIAL && (now - lastDiagMs) >= DIAG_INTERVAL_MS) {
    lastDiagMs = now;
    Serial.printf("[%s] ", stateName());
    Serial.print("Track L=");
    printCm(dL);
    Serial.print("  R=");
    printCm(dR);
    if (ballInRange) {
      Serial.print("  x=");
      if (filteredError >= 0) Serial.print("+");
      Serial.print(filteredError, 1);
      Serial.print(" cm (pred ");
      if (predicted >= 0) Serial.print("+");
      Serial.print(predicted, 1);
      Serial.print(")");
    } else {
      Serial.print("  (OOR)");
    }
    Serial.print("   |   Goal = ");
    printCm(goalDist);
    Serial.printf("   |   pos = %ld (mark %ld)", readPos(), markedCount);
    // lim 1=open/normal, 0=pressed (a 0 with nothing pressed blocks that direction);
    // mot shows what the firmware is commanding right now (dir 0 + duty 0 = braked).
    Serial.printf("   |   lim L=%d R=%d   |   mot dir=%+d duty=%d",
                  digitalRead(LIMIT_LEFT), digitalRead(LIMIT_RIGHT), lastMotorDir, lastMotorDuty);
    Serial.println();
  }

  // ── Maintain loop timing ──
  long elapsed = (long)(millis() - loopStart);
  if (elapsed < LOOP_MS) {
    delay(LOOP_MS - elapsed);
  }
}
```
