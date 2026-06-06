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
