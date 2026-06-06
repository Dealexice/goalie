// ═══════════════════════════════════════════════════════════════
//  MOTORIZED GOALKEEPER — ESP32 Firmware
//  Derived from motorized_goalie.md, with logic fixes marked "FIX:".
//
//  Platform : ESP32 (Arduino framework)
//  Libraries: Wire.h, LiquidCrystal_I2C.h
//
//  Control model (1-D):
//    The tracking HC-SR04 reads the ball's position on the goalie's
//    axis. The loop drives the carriage so that reading converges to
//    TARGET_CM (the reading when the paddle is aligned with the ball).
//    Limit switches + a power-on homing routine establish the rail ends.
// ═══════════════════════════════════════════════════════════════

#include <Wire.h>
#include <LiquidCrystal_I2C.h>

// ─── Pin Definitions ─────────────────────────────────────────
#define TRIG_TRACK    25
#define ECHO_TRACK    34      // input-only; 5V->3.3V divider on ECHO
#define TRIG_GOAL     26
#define ECHO_GOAL     35      // input-only; 5V->3.3V divider on ECHO
#define IN1           27
#define IN2           14
#define ENA           32      // PWM speed (20 kHz)
#define LIMIT_LEFT    18      // INPUT_PULLUP, LOW = pressed
#define LIMIT_RIGHT   19      // INPUT_PULLUP, LOW = pressed

// ─── Tunable Constants ───────────────────────────────────────
#define TARGET_CM         15.0f   // FIX: reading when ball is aligned w/ paddle (CALIBRATE)
#define DEAD_ZONE_CM      1.5f    // |error| below this -> brake (threshold only)
#define BALL_MAX_CM       55.0f   // ignore readings beyond this
#define PREDICT_MS        40.0f   // FIX: fixed look-ahead horizon (ms)
#define KP_DUTY           14.0f   // PWM duty per cm of error
#define GOAL_THRESHOLD_CM 8.0f
#define GOAL_DEBOUNCE_MS  1500
#define LOOP_MS           10
#define MIN_PWM_DUTY      90
#define MAX_PWM_DUTY      255
#define EMA_ALPHA         0.4f
#define HOMING_CENTER_MS  800     // ms from left endstop to center @ MIN_PWM_DUTY
#define HOMING_TIMEOUT_MS 8000    // FIX: abort homing if endstop never trips
#define ECHO_TIMEOUT_US   6000    // FIX: ~1m round-trip; was 25000 (blocked every idle loop)

// ─── PWM Configuration ──────────────────────────────────────
#define PWM_CHANNEL   0
#define PWM_FREQ      20000
#define PWM_BITS      8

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

  long us = pulseIn(echoPin, HIGH, ECHO_TIMEOUT_US);  // FIX: bounded timeout
  if (us == 0) return BALL_MAX_CM + 1.0f;             // no echo / out of range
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
  switch (phys) {
    case  1: digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);  break;
    case -1: digitalWrite(IN1, LOW);  digitalWrite(IN2, HIGH); break;
    default: digitalWrite(IN1, HIGH); digitalWrite(IN2, HIGH); duty = 0; break; // brake
  }
  ledcWrite(PWM_CHANNEL, constrain(duty, 0, MAX_PWM_DUTY));
}

void setMotor(int direction, int duty) {
  // FIX: guard on the LOGICAL direction BEFORE inversion. The doc (and the
  // previous code) inverted first, so enabling INVERT_DIRECTION silently
  // checked the wrong switch and let the carriage crash into an endstop.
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
    if (millis() - t0 > HOMING_TIMEOUT_MS) break;   // FIX: watchdog, no infinite loop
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
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(LIMIT_LEFT,  INPUT_PULLUP);
  pinMode(LIMIT_RIGHT, INPUT_PULLUP);

  ledcSetup(PWM_CHANNEL, PWM_FREQ, PWM_BITS);
  ledcAttachPin(ENA, PWM_CHANNEL);
  ledcWrite(PWM_CHANNEL, 0);

  Wire.begin(21, 22);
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

    // FIX: real fixed-horizon prediction (dt no longer cancels out).
    float rate      = (filteredDist - prevDist) / dt;   // cm/ms
    float predicted = filteredDist + rate * PREDICT_MS;

    // FIX: drive toward the aligned setpoint, not the dead-zone radius.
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
