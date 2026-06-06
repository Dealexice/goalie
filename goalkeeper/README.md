# Motorized Goalkeeper — ESP32 Project

Arduino-framework firmware for a 1-D motorized goalkeeper. Source: `goalkeeper.ino`.
Built from `../motorized_goalie.md` with three logic fixes applied (see **Changes** below).

## Parts (BOM)

| Qty | Part | Notes |
|----:|------|-------|
| 1 | ESP32 dev board | e.g. ESP32-WROOM-32 (38-pin) |
| 2 | HC-SR04 ultrasonic sensor | tracking + goal-line |
| 1 | L298N H-bridge module | motor driver, ENA used for PWM |
| 1 | DC motor (HP Deskjet carriage) | the goalie paddle drive |
| 1 | 1602A LCD + I2C backpack | PCF8574, addr 0x27 or 0x3F |
| 2 | Microswitch (lever, NO) | rail endstops (left/right) |
| 1 | 9–12V battery (8×AA or 3S LiPo) | motor rail + buck input |
| 1 | 5V buck (e.g. LM2596) | single logic rail: ESP32 + both sensors + LCD + L298N +5V. Remove the L298N 5V jumper so its 7805 doesn't back-feed. |
| 4 | Resistor 10k + 20k (×2) | 5V→3.3V dividers on the two ECHO lines |
| 1 | 100µF electrolytic cap | across L298N Vs/GND (motor back-EMF) |

> Power split: battery (+) goes **directly** to L298N Vs for the motor; a separate wire feeds the 5V buck for all logic. Common ground is mandatory.

## Wiring (ESP32 GPIO → net)

| GPIO | Net | Notes |
|------|-----|-------|
| 25 | Tracking TRIG | |
| 34 | Tracking ECHO | input-only — **5V→3.3V divider required** |
| 26 | Goal TRIG | |
| 35 | Goal ECHO | input-only — divider required |
| 27 | L298N IN1 | direction |
| 14 | L298N IN2 | direction |
| 32 | L298N ENA | 20 kHz PWM speed |
| 18 | LIMIT_LEFT | to GND when pressed (INPUT_PULLUP) |
| 19 | LIMIT_RIGHT | to GND when pressed (INPUT_PULLUP) |
| 21 | LCD SDA | |
| 22 | LCD SCL | |

Power: battery (+) → L298N Vs (motor, high current, direct wire); battery → 5V buck →
logic rail (ESP32 VIN, both HC-SR04 VCC, LCD VCC, L298N +5V). Common ground everywhere.

## Required libraries

Arduino IDE → Library Manager:
- `LiquidCrystal_I2C` (Frank de Brabander)
- `Wire` (built-in)

## Build & flash

1. Install the ESP32 board package (Boards Manager → "esp32" by Espressif).
2. Open `goalkeeper.ino`, select your ESP32 board + port.
3. Upload. Open Serial Monitor @ 115200 (debug is on via `DEBUG_SERIAL`).

## First-run calibration (in order)

1. **LCD address** — if blank, change `0x27` → `0x3F`.
2. **`MIN_PWM_DUTY`** — raise from 90 until the paddle just moves from rest.
3. **`HOMING_CENTER_MS`** — time the travel from left endstop to center at `MIN_PWM_DUTY`.
4. **`INVERT_DIRECTION`** — flip to `true` if the goalie runs the wrong way.
5. **`TARGET_CM`** — set to the tracking reading when the paddle is aligned with the ball.
6. **Gains** — tune `KP_DUTY`, then `PREDICT_MS` (raise if it arrives late, lower if it overshoots).
7. **Goal counter** — set `GOAL_THRESHOLD_CM` just under the sensor-to-net distance.

## Changes vs. `motorized_goalie.md`

- **Prediction horizon fixed.** The doc's `velocity*dt` cancelled the `dt` normalization
  (a no-op). Now uses a real `rate (cm/ms) × PREDICT_MS` look-ahead.
- **Control setpoint fixed.** The doc drove `error = predicted − DEAD_ZONE_CM` (toward the
  1.5 cm dead-zone radius). Now `error = predicted − TARGET_CM`, with `DEAD_ZONE_CM` used
  only as the brake threshold.
- **`pulseIn` timeout bounded** from 25 ms to ~6 ms, so an idle (no-echo) loop no longer
  stalls for 25 ms per sensor.
- **Endstop safety fixed for `INVERT_DIRECTION`.** The doc applies inversion *before* the
  limit-switch check, so enabling it checks the wrong switch and the carriage drives through
  the endstop (homing also drives the wrong way). Now the guard runs in logical/field
  coordinates and a single `driveRaw()` helper applies the wiring inversion only to the
  H-bridge outputs — used by both `setMotor()` and `homeCarriage()`.
- Added homing watchdog (`HOMING_TIMEOUT_MS`), goal re-arm guard against no-echo timeouts,
  and serial debug.

## Known limitations

- Single forward axis only — no goalie-position sensor; carriage position is inferred from
  homing + endstops, so it can drift. Add an encoder if you need absolute position.
- HC-SR04 reliable update rate is ~20–50 Hz; a hard-kicked ball can alias the goal sensor.
  An IR break-beam at the goal line is a more reliable counter.
