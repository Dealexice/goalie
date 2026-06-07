// ═══════════════════════════════════════════════════════════════
//  MOTORIZED GOALKEEPER v2 — ESP32 Firmware (streamlined)
//
//  Board    : ESP32-S3 (Arduino framework)
//  Driver   : DRV8833 (dual-PWM in/in control; nSLEEP tied HIGH in hardware)
//  Display  : GM009605 0.96" OLED (SSD1306, 128x64, I2C @ 0x3C)
//  Libraries: U8g2lib.h, Wire.h
//
//  This is a leaner cut of the v1 firmware: it keeps the core goalkeeping
//  logic and the safety/anti-false-goal fixes, and drops the optional
//  position-memory subsystem (quadrature encoder + NVS mark/reset, jog,
//  motor self-test, serial console). The carriage simply homes to the left
//  endstop at boot and centres by time — no encoder, no NVS.
//
//  Control model (1-D differential):
//    Two HC-SR04 sensors are mounted side-by-side on the carriage, spaced
//    SENSOR_SPACING_CM apart, both facing forward (Z-axis). The lateral
//    offset is recovered exactly from the difference of squared distances:
//        x = (dL² − dR²) / (2·S)   [real cm, range-independent]
//    Positive = ball to the right, negative = left, zero = centred.
//
//  NOTE on the LEDC API: this targets the Arduino-ESP32 *v3.x* pin-based
//  API (ledcAttach(pin, freq, res) + ledcWrite(pin, duty)). On core v2.x
//  use ledcSetup(ch,...) + ledcAttachPin(pin, ch) + ledcWrite(ch, duty).
//
//  SERIAL DISTANCE TEST: with DEBUG_SERIAL on, both tracking sensors and
//  the goal sensor are printed to the Serial Monitor (115200 baud) every
//  DIAG_INTERVAL_MS so you can verify/calibrate all three sensors live.
//
// ── State Machine (3 active states + GOAL) ───────────────────
//
//  SEARCHING   Ball not detected. Slow left-right sweep to find it.
//              Transitions to TRACKING the moment a valid distance is read.
//
//  TRACKING    Ball in the cone. Differential tracking + a drift estimate.
//              If the ball exits the cone (OOR), transitions to COMMITTED.
//
//  COMMITTED   Ball left the cone. Drive hard in the last-seen drift
//              direction. Re-enter the cone -> back to TRACKING. On a limit
//              hit (handled by checkLimitRecovery) OR COMMIT_TIMEOUT_MS
//              without re-finding the ball, transition to RECOVERING.
//
//  RECOVERING  A limit switch was pressed. Brake for RECOVER_PAUSE_MS, then
//              drive back toward the centre of the rail (by time — no encoder
//              in this streamlined build) until RECOVER_CENTER_MS of travel
//              or RECOVER_TIMEOUT_MS elapses, then transition to SEARCHING.
//              Keeps the goalie from sitting idle in a corner.
//
//  GOAL        Ball detected behind the line. Motor stops, OLED shows
//              "GOAAAL!" for GOAL_DISPLAY_MS, then resumes SEARCHING.
//              The score is preserved and increments on every goal.
// ═══════════════════════════════════════════════════════════════

#include <U8g2lib.h>
#include <Wire.h>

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
#define LIMIT_LEFT    38       // INPUT_PULLUP, LOW = pressed
#define LIMIT_RIGHT   39       // INPUT_PULLUP, LOW = pressed
#define I2C_SDA       8
#define I2C_SCL       9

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
// RECOVERING: it brakes briefly, then drives back toward the centre of the
// rail so it is in a useful position for the next shot rather than sitting
// idle in a corner. With no encoder in this build, the centre return is
// purely time-based.
#define RECOVER_PAUSE_MS   150              // ms to hold the brake before driving back
#define RECOVER_DUTY       MIN_PWM_DUTY     // gentle speed for the return-to-centre drive
#define RECOVER_CENTER_MS  HOMING_CENTER_MS // ms of travel from an endstop to ~centre
#define RECOVER_TIMEOUT_MS 3000             // watchdog: go to SEARCHING after this long regardless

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
bool          prevLimitLeft  = false; // previous state of the left switch (rising-edge detect)
bool          prevLimitRight = false; // previous state of the right switch (rising-edge detect)
bool          ballWasLost    = true;
int           lastMotorDir   = 0;     // last direction sent to driveRaw (+1 L, -1 R, 0 brake)
int           lastMotorDuty  = 0;     // last PWM duty actually applied (0 = braked/idle)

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
// tick while the carriage sits against the switch. Called once per loop,
// before the state machine, in all active states. Does nothing if already
// in RECOVERING or GOAL_SCORED (those manage their own exit conditions).
//
// recoverDir is set AWAY from the wall that was hit:
//   left  switch hit → drive RIGHT (-1)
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
    setMotor(0, 0);                       // brake immediately
    recoverDir     = leftEdge ? -1 : +1;  // drive away from the wall that was hit
    recoverStartMs = millis();
    state          = RECOVERING;
    commitDir      = 0;
    ballWasLost    = true;
    aligned        = false;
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

// Endstop-guarded drive. Guard on the LOGICAL direction BEFORE inversion, so
// enabling INVERT_DIRECTION can't make the endstop check read the wrong switch.
void setMotor(int direction, int duty) {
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

// ─── Homing ──────────────────────────────────────────────────
// Drive to the LEFT endstop (watchdog-bounded), then drive RIGHT for a fixed
// time to an approximate centre. This re-centres the carriage on every boot.
void homeCarriage() {
  unsigned long t0 = millis();
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    driveRaw(1, MIN_PWM_DUTY);                       // toward LEFT
    if (millis() - t0 > HOMING_TIMEOUT_MS) break;    // watchdog, no infinite loop
    delay(5);
  }
  driveRaw(0, 0);                                    // brake
  delay(200);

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

  ledcAttach(AIN1, PWM_FREQ, PWM_BITS);
  ledcAttach(AIN2, PWM_FREQ, PWM_BITS);
  ledcWrite(AIN1, 0);
  ledcWrite(AIN2, 0);

  Wire.begin(I2C_SDA, I2C_SCL);
  display.setI2CAddress(OLED_ADDR << 1);   // U8g2 uses the 8-bit address form
  display.begin();

  // Home to the left endstop and centre the carriage.
  homeCarriage();

  state = SEARCHING;
  updateDisplay();

  lastLoopUs = micros();
  if (DEBUG_SERIAL) Serial.println("Goalkeeper v2 ready.");
}

// ─── Main Loop (state-machine driven) ────────────────────────
void loop() {
  // ── GOAL state: celebrate the goal, then resume play (score persists). ──
  if (state == GOAL_SCORED) {
    if (millis() - goalScoredMs >= GOAL_DISPLAY_MS) {
      // Return to play. Score is kept; the next goal increments it again.
      state          = SEARCHING;
      sweepDir       = -1;
      commitDir      = 0;
      recoverDir     = 0;
      ballWasLost    = true;
      aligned        = false;
      filteredError  = 0.0f;
      prevError      = 0.0f;
      filteredRate   = 0.0f;
      prevLimitLeft  = false;
      prevLimitRight = false;
      lastGoalMs     = millis();   // fresh debounce window so a lingering ball isn't re-counted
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

  delayMicroseconds(TRACK_STAGGER_US);               // stagger before goal ping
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
        // Drive hard in commitDir. On a limit hit, checkLimitRecovery() (which
        // runs before the state machine) will already have transitioned to
        // RECOVERING, so here we only handle the timeout: if COMMIT_TIMEOUT_MS
        // elapses without re-finding the ball, recover back toward centre
        // rather than stalling at speed.
        bool timedOut = (now - commitStartMs) > COMMIT_TIMEOUT_MS;
        if (timedOut) {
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
    // Phase 1 (first RECOVER_PAUSE_MS): hold the brake so the carriage fully
    // stops before reversing. Phase 2: drive toward centre at RECOVER_DUTY for
    // RECOVER_CENTER_MS of travel (time-based — no encoder), or until the
    // RECOVER_TIMEOUT_MS watchdog fires, then transition to SEARCHING.
    case RECOVERING: {
      unsigned long rElapsed = now - recoverStartMs;

      if (rElapsed < RECOVER_PAUSE_MS) {
        setMotor(0, 0);                              // Phase 1: brake and settle
      } else {
        bool arrived  = (rElapsed - RECOVER_PAUSE_MS) >= RECOVER_CENTER_MS;
        bool timedOut = (rElapsed > RECOVER_TIMEOUT_MS);
        if (arrived || timedOut) {
          setMotor(0, 0);
          sweepDir   = -recoverDir;   // sweep away from the wall we just came from
          recoverDir = 0;
          state      = SEARCHING;
          updateDisplay();
          if (DEBUG_SERIAL)
            Serial.println(arrived ? "RECOVER reached centre -> SEARCHING"
                                   : "RECOVER timed out -> SEARCHING");
        } else {
          setMotor(recoverDir, RECOVER_DUTY);        // Phase 2: drive toward centre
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
