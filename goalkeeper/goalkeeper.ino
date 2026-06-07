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
// ── State Machine (3 active states + GOAL) ───────────────────
//
//  SEARCHING   Ball not detected. Goalkeeper performs a slow
//              left-right sweep to find the ball. Transitions to
//              TRACKING the moment a valid distance is read.
//
//  TRACKING    Ball is in the cone. Goalkeeper tracks the ball
//              using differential sensing and records consecutive
//              valid readings to build a velocity/drift estimate.
//              If the ball exits the cone (distance jumps to OOR),
//              transitions to COMMITTED. commitDir resets on every
//              boot (hardware reset = new shot).
//
//  COMMITTED   Ball left the cone. Goalkeeper drives hard in the
//              direction it last saw the ball drifting and KEEPS
//              DRIVING until the ball re-enters the cone, at which
//              point it immediately transitions back to TRACKING.
//              No timer — the ball finding is the only exit.
//              If a limit switch is hit the goalkeeper reverses
//              slowly until the ball is found again.
//
//  GOAL        Ball detected behind the line by the goal sensor.
//              Motor stops. OLED shows "GOAAAL!" in large text.
//              No further movement until hardware reset.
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
#define DEAD_ZONE_CM      1.5f    // |error| below this -> brake (threshold only)
#define BALL_MAX_CM       55.0f   // ignore readings beyond this
#define PREDICT_MS        40.0f   // fixed look-ahead horizon (ms)
#define KP_DUTY           14.0f   // PWM duty per cm of error
#define GOAL_THRESHOLD_CM 8.0f
#define GOAL_DEBOUNCE_MS  1500
#define LOOP_MS           10
#define MIN_PWM_DUTY      90
#define MAX_PWM_DUTY      255
#define EMA_ALPHA         0.25f   // lower than a single-sensor build: the normalized differential is noisier
#define HOMING_CENTER_MS  800     // ms from left endstop to center @ MIN_PWM_DUTY
#define HOMING_TIMEOUT_MS 8000    // abort homing if endstop never trips
#define ECHO_TIMEOUT_US   6000    // ~1m round-trip; bounds idle-loop blocking
#define TRACK_STAGGER_US  2000    // µs gap between L and R pings (avoids crosstalk)

// ─── State Machine Constants ─────────────────────────────────
#define SWEEP_DUTY    MIN_PWM_DUTY    // slow sweep speed in SEARCHING state
#define COMMIT_DUTY   220             // aggressive drive in COMMITTED state (~86% duty)
#define REVERSE_DUTY  MIN_PWM_DUTY    // slow reverse when limit hit in COMMITTED

// ─── Position memory (encoder reposition + NVS) ──────────────
#define ENCODER_INVERT    false   // flip if the encoder counts DOWN when moving RIGHT
#define ENC_TOLERANCE     8       // counts within target that count as "arrived"
#define GOTO_KP           1.5f    // reposition duty per count of error
#define GOTO_TIMEOUT_MS   6000    // ms watchdog on a reposition move
#define JOG_MS            120     // nudge duration for serial 'a'/'d' jogging
#define BTN_DEBOUNCE_MS   40      // RESET button debounce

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
enum State { SEARCHING, TRACKING, COMMITTED, GOAL_SCORED };
State state      = SEARCHING;
int   sweepDir   = -1;        // SEARCHING sweep direction: +1 = left, -1 = right
int   commitDir  = 0;         // COMMITTED drive direction (logical motor dir)

// ─── Global State ────────────────────────────────────────────
float         filteredError  = 0.0f;
float         prevError      = 0.0f;
int           score          = 0;
unsigned long lastGoalMs     = 0;
unsigned long lastLoopUs     = 0;
unsigned long lastDiagMs     = 0;
bool          ballWasLost    = true;

ESP32Encoder  encoder;                  // quadrature encoder on the motor shaft
Preferences   prefs;                    // NVS storage for the marked position
long          markedCount    = 0;       // saved home position (counts from left datum)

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
    case GOAL_SCORED: return "GOAL";
    default:          return "?";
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

// Full game reset: zero the score, return to SEARCHING, drive back to mark.
void resetGame() {
  if (DEBUG_SERIAL) Serial.println("RESET: score=0, recentering...");
  score = 0;
  commitDir = 0;
  ballWasLost = true;
  filteredError = 0.0f;
  prevError = 0.0f;
  state = SEARCHING;
  sweepDir = -1;
  displayMessage("RESET...");
  gotoCount(markedCount);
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

// Serial console: m=mark, r=reset, a=jog left, d=jog right.
void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    switch (c) {
      case 'm': case 'M': markPosition(); break;
      case 'r': case 'R': resetGame();    break;
      case 'a': case 'A': jog(+1);        break;   // toward LEFT
      case 'd': case 'D': jog(-1);        break;   // toward RIGHT
      default: break;
    }
  }
}

// Debounced falling-edge detect on the RESET button (active LOW).
bool resetButtonPressed() {
  static bool          prev = HIGH;
  static unsigned long lastChange = 0;
  bool cur = digitalRead(RESET_BTN);
  if (cur != prev && (millis() - lastChange) > BTN_DEBOUNCE_MS) {
    lastChange = millis();
    prev = cur;
    if (cur == LOW) return true;       // just pressed
  }
  return false;
}

// ─── Homing ──────────────────────────────────────────────────
// Drive to the LEFT endstop and zero the encoder there: this is the absolute
// position datum, re-established on every boot so the NVS-saved mark is valid.
void homeCarriage() {
  unsigned long t0 = millis();
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    driveRaw(1, MIN_PWM_DUTY);                       // toward LEFT
    if (millis() - t0 > HOMING_TIMEOUT_MS) break;    // watchdog, no infinite loop
    delay(5);
  }
  driveRaw(0, 0);                                    // brake
  delay(200);
  encoder.clearCount();                              // left endstop = position 0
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
    gotoCount(markedCount);
  } else {
    // No mark yet: drive right for a fixed time to an approximate centre and
    // adopt that as the default home until the user marks a new one.
    unsigned long s = millis();
    while ((millis() - s) < HOMING_CENTER_MS) {
      if (digitalRead(LIMIT_RIGHT) == LOW) break;
      driveRaw(-1, MIN_PWM_DUTY);                       // toward RIGHT
      delay(5);
    }
    driveRaw(0, 0);
    markedCount = readPos();
    if (DEBUG_SERIAL) Serial.println("No saved mark; using centre default. Send 'm' to set one.");
  }

  state = SEARCHING;
  updateDisplay();

  lastLoopUs = micros();
  if (DEBUG_SERIAL) {
    Serial.println("Goalkeeper ready.  Serial: m=mark  r=reset  a=jog left  d=jog right.");
  }
}

// ─── Main Loop (state-machine driven) ────────────────────────
void loop() {
  // ── GOAL state: terminal. No further movement until hardware reset. ──
  if (state == GOAL_SCORED) {
    delay(LOOP_MS);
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
  if (goalDist < GOAL_THRESHOLD_CM && (now - lastGoalMs) > GOAL_DEBOUNCE_MS) {
    score++;
    lastGoalMs = now;
    state = GOAL_SCORED;
    setMotor(0, 0);
    updateDisplay();
    if (DEBUG_SERIAL) Serial.printf("GOAL #%d — game over!\n", score);
    return;   // stop immediately; next loop() hits the early return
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
          prevError   = filteredError;   // zero velocity on re-acquisition
          ballWasLost = false;
        }

        // Fixed-horizon prediction on the lateral-offset signal.
        float rate = (filteredError - prevError) / dt;   // cm/ms
        predicted  = filteredError + rate * PREDICT_MS;
        error      = predicted;

        // Drive motor to minimize error.
        if (error > DEAD_ZONE_CM) {
          int duty = constrain((int)(error * KP_DUTY), MIN_PWM_DUTY, MAX_PWM_DUTY);
          setMotor(-1, duty);   // ball is to the right -> move RIGHT
        } else if (error < -DEAD_ZONE_CM) {
          int duty = constrain((int)(-error * KP_DUTY), MIN_PWM_DUTY, MAX_PWM_DUTY);
          setMotor(1, duty);    // ball is to the left -> move LEFT
        } else {
          setMotor(0, 0);       // within dead zone -> brake
        }

        // Update commit direction: where was the ball heading?
        // Used if the ball exits the cone on the next frame.
        if (predicted > DEAD_ZONE_CM)       commitDir = -1;   // ball heading right
        else if (predicted < -DEAD_ZONE_CM) commitDir =  1;   // ball heading left
        // else: centered — keep the previous commitDir

        prevError = filteredError;
      } else {
        // Ball left the cone → commit (or fall back to searching).
        setMotor(0, 0);
        ballWasLost = true;

        if (commitDir != 0) {
          state = COMMITTED;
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
        ballWasLost    = false;
        state          = TRACKING;
        updateDisplay();
        // Motor command will be set on the next TRACKING iteration.
      } else {
        // Keep driving in commitDir. If the limit switch in that direction
        // is hit, reverse slowly until the ball is found again.
        bool limitInCommit = (commitDir == 1  && digitalRead(LIMIT_LEFT)  == LOW) ||
                             (commitDir == -1 && digitalRead(LIMIT_RIGHT) == LOW);
        if (limitInCommit) {
          setMotor(-commitDir, REVERSE_DUTY);   // reverse slowly
        } else {
          setMotor(commitDir, COMMIT_DUTY);     // hard drive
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
    Serial.println();
  }

  // ── Maintain loop timing ──
  long elapsed = (long)(millis() - loopStart);
  if (elapsed < LOOP_MS) {
    delay(LOOP_MS - elapsed);
  }
}
