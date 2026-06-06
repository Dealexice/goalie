import re

def update_md():
    with open('motorized_goalie.md', 'r') as f:
        content = f.read()

    # Title & requirements
    content = content.replace('ESP32 (Arduino framework)', 'ESP32-S3 (Arduino framework)')
    content = content.replace('L298N Motor Driver Module', 'DRV8833 Motor Driver Module')
    content = content.replace('ESP32 DevKit V1 (30-pin)', 'ESP32-S3 DevKitC')
    content = content.replace('9–12V battery', '9V battery')
    content = content.replace('8×AA (12V) or 3S LiPo (11.1V)', '6×AA (9V) or 2S LiPo (7.4V)')

    # Table of BOM
    content = content.replace('| 3 | L298N Motor Driver Module | 1 | Dual H-bridge; only one channel used |', '| 3 | DRV8833 Motor Driver Module | 1 | Dual H-bridge; only one channel used |')
    
    # Power Architecture
    pa_old = """  9–12V Battery ───►│  L298N Vs   │───► Motor (high-current)
                    │             │
                    │  L298N 5V*  │  ← NOT used (see note below)
                    └─────────────┘"""
    pa_new = """  9V Battery    ───►│ DRV8833 VM  │───► Motor (high-current)
                    └─────────────┘"""
    content = content.replace(pa_old, pa_new)

    pa_note_old = "> **⚠️ Important:** The L298N module has an onboard 7805 regulator that outputs 5V when the jumper on the board is installed and Vs > 7V. However, that regulator can only supply ~500 mA, and two HC-SR04s + LCD + ESP32 can peak above that. **Use a dedicated 5V buck converter instead.** Remove the L298N's 5V jumper so it doesn't back-feed."
    pa_note_new = "> **⚠️ Important:** The DRV8833 has a maximum voltage rating of 10.8V. Do not use a 12V supply. A 9V supply (like 6xAA) is ideal. Use a dedicated 5V buck converter for the logic rail to ensure stable power for the ESP32-S3 and sensors."
    content = content.replace(pa_note_old, pa_note_new)

    content = content.replace('battery is also available at full voltage (9–12V) for the motor driver', 'battery is also available at full voltage (9V) for the motor driver')
    content = content.replace('ESP32 DevKit straddling', 'ESP32-S3 DevKitC straddling')

    # Pin Map
    pin_map_old = """> | ESP32 GPIO | Function | Connected To |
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
> | GPIO 22 | SCL | LCD I2C clock |"""
    pin_map_new = """> | ESP32-S3 GPIO | Function | Connected To |
> |:--------------|:---------|:-------------|
> | GPIO 4 | TRIG_TRACK | Tracking HC-SR04 TRIG |
> | GPIO 5 | ECHO_TRACK | Tracking HC-SR04 ECHO (via voltage divider) |
> | GPIO 6 | TRIG_GOAL | Goal HC-SR04 TRIG |
> | GPIO 7 | ECHO_GOAL | Goal HC-SR04 ECHO (via voltage divider) |
> | GPIO 15 | AIN1 | DRV8833 AIN1 (PWM Channel 0) |
> | GPIO 16 | AIN2 | DRV8833 AIN2 (PWM Channel 1) |
> | GPIO 17 | LIMIT_LEFT | Left microswitch |
> | GPIO 18 | LIMIT_RIGHT | Right microswitch |
> | GPIO 8 | SDA | LCD I2C data |
> | GPIO 9 | SCL | LCD I2C clock |"""
    content = content.replace(pin_map_old, pin_map_new)

    # Step 3
    step3_old = """### Step 3 — Wire the L298N Motor Driver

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

> **Note:** If the motor spins the wrong direction during testing, swap the OUT1/OUT2 wires at the motor, or set `INVERT_DIRECTION` to `true` in firmware. Don't swap IN1/IN2 — that would break the limit switch safety logic."""
    step3_new = """### Step 3 — Wire the DRV8833 Motor Driver

**What you're doing:** Connecting the high-current motor supply and the ESP32-S3 control signals to the DRV8833 module.

1. Connect the **DRV8833 VM terminal** → battery **positive (+)** directly (not through the breadboard rail — use a separate wire to handle current). Max 10.8V.
2. Connect the **DRV8833 GND terminal** → battery **negative (−)** AND also to breadboard **GND rail** (common ground is critical).
3. Connect the **DRV8833 nSLEEP pin** → breadboard **+5V rail** (or 3.3V). This wakes up the driver (if your breakout board doesn't have a pull-up).
4. Place a **100 µF electrolytic capacitor** between the DRV8833's VM and GND terminals (observe polarity). This absorbs motor back-EMF spikes.

**Control signal wiring:**

5. **DRV8833 AIN1** → **GPIO 15**
6. **DRV8833 AIN2** → **GPIO 16**
7. **DRV8833 AOUT1** → Motor wire A
8. **DRV8833 AOUT2** → Motor wire B

> **Note:** If the motor spins the wrong direction during testing, swap the AOUT1/AOUT2 wires at the motor, or set `INVERT_DIRECTION` to `true` in firmware. Don't swap AIN1/AIN2 — that would break the limit switch safety logic."""
    content = content.replace(step3_old, step3_new)

    # GPIO replacements in Step 4/5/6
    content = content.replace('GPIO 25', 'GPIO 4')
    content = content.replace('GPIO 34', 'GPIO 5')
    content = content.replace('GPIO 26', 'GPIO 6')
    content = content.replace('GPIO 35', 'GPIO 7')
    content = content.replace('Why GPIO 34 and 35?', 'Why GPIO 5 and 7?')
    
    content = content.replace('GPIO 18', 'GPIO 17')
    content = content.replace('GPIO 19', 'GPIO 18')
    content = content.replace('GPIO 21', 'GPIO 8')
    content = content.replace('GPIO 22', 'GPIO 9')
    content = content.replace('GPIO 21/22', 'GPIO 8/9')

    # Step 7 Checklist
    content = content.replace('L298N GND', 'DRV8833 GND')
    content = content.replace('- [ ] **L298N 5V jumper removed:** Confirmed the onboard 7805 is bypassed\n', '')
    content = content.replace('L298N', 'DRV8833')

    # Wiring Summary Diagram
    content = re.sub(r'9-12V BATTERY\n(.*)L298N Vs(.*)\n(.*)\[5V Buck\] VOUT', r'9V BATTERY\n\1DRV8833 VM\2\n\3[5V Buck] VOUT', content)
    content = content.replace('L298N GND terminal', 'DRV8833 GND terminal')
    content = content.replace('──► L298N +5V logic', '──► DRV8833 nSLEEP (if needed)')
    
    wiring_old = """  ESP32 GPIO 25 ────────► HC-SR04 #1 TRIG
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
  ESP32 GPIO 22 ────────► LCD SCL"""
    wiring_new = """  ESP32-S3 GPIO 4  ───────► HC-SR04 #1 TRIG
  ESP32-S3 GPIO 5  ◄── [voltage divider 10k/20k] ◄── HC-SR04 #1 ECHO
  ESP32-S3 GPIO 6  ───────► HC-SR04 #2 TRIG
  ESP32-S3 GPIO 7  ◄── [voltage divider 10k/20k] ◄── HC-SR04 #2 ECHO

  ESP32-S3 GPIO 15 ───────► DRV8833 AIN1
  ESP32-S3 GPIO 16 ───────► DRV8833 AIN2
  DRV8833 AOUT1/AOUT2 ────► DC Motor

  ESP32-S3 GPIO 17 ───────► Left  Microswitch ────► GND
  ESP32-S3 GPIO 18 ───────► Right Microswitch ────► GND

  ESP32-S3 GPIO 8  ───────► LCD SDA
  ESP32-S3 GPIO 9  ───────► LCD SCL"""
    content = content.replace(wiring_old, wiring_new)

    # Section 4
    sec4_old = """## 4. Coding the Motor & Driver (L298N)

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

The ESP32 uses the `ledc` API to generate a high-frequency (20 kHz) PWM signal. This high frequency prevents audible motor whine. The duty cycle scales from 0 to 255."""
    sec4_new = """## 4. Coding the Motor & Driver (DRV8833)

Motor control with the DRV8833 handles direction and speed on the same pins (AIN1/AIN2). We use dual PWM channels on the ESP32-S3 to achieve this.

### Direction & Speed Logic

The ESP32-S3 dictates polarity and speed to the DRV8833 by generating PWM directly on the AIN1 and AIN2 pins. Driving both pins to HIGH (100% duty) creates an active brake.

> **DRV8833 truth table:**
> | AIN1 | AIN2 | Mode |
> |:-----|:-----|:-----|
> | PWM  | LOW  | Forward (speed = duty) |
> | LOW  | PWM  | Reverse (speed = duty) |
> | HIGH | HIGH | **Brake** (active stop) |
> | LOW  | LOW  | Coast (motor freewheels) |

### PWM Control

The ESP32-S3 uses the `ledc` API to generate a high-frequency (20 kHz) PWM signal. We assign two channels (0 and 1) for AIN1 and AIN2. The duty cycle scales from 0 to 255."""
    content = content.replace(sec4_old, sec4_new)

    # Motor Control Function
    motor_func_old = """```cpp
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
```"""
    motor_func_new = """```cpp
void driveRaw(int direction, int duty) {
  switch (direction) {
    case  1:   // Forward
      ledcWrite(PWM_CH_AIN1, duty);
      ledcWrite(PWM_CH_AIN2, 0);
      break;
    case -1:   // Reverse
      ledcWrite(PWM_CH_AIN1, 0);
      ledcWrite(PWM_CH_AIN2, duty);
      break;
    default:   // Brake
      ledcWrite(PWM_CH_AIN1, 255);
      ledcWrite(PWM_CH_AIN2, 255);
      break;
  }
}

void setMotor(int direction, int duty) {
  // Safety override: force brake if endstop is triggered
  bool leftHit  = (digitalRead(LIMIT_LEFT)  == LOW);
  bool rightHit = (digitalRead(LIMIT_RIGHT) == LOW);

  if ((direction == 1 && leftHit) || (direction == -1 && rightHit)) {
    direction = 0;
  }

  if (INVERT_DIRECTION) direction = -direction;
  driveRaw(direction, duty);
}
```"""
    content = content.replace(motor_func_old, motor_func_new)

    # Homing
    homing_old = """void homeCarriage() {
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
}"""
    homing_new = """void homeCarriage() {
  // Phase 1: Drive left slowly until the left endstop is hit
  unsigned long t0 = millis();
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    driveRaw(1, MIN_PWM_DUTY); // Drive towards left
    if (millis() - t0 > 8000) break; // Watchdog
    delay(5);
  }
  driveRaw(0, 0); // Brake
  delay(200);

  // Phase 3: Drive right for a fixed duration to reach approximate center
  unsigned long startMs = millis();
  while ((millis() - startMs) < HOMING_CENTER_MS) {
    if (digitalRead(LIMIT_RIGHT) == LOW) break;  // Safety
    driveRaw(-1, MIN_PWM_DUTY); // Drive towards right
    delay(5);
  }

  // Phase 4: Brake at center
  driveRaw(0, 0);
}"""
    content = content.replace(homing_old, homing_new)

    # In Full Firmware
    firmware_old = """// ─── Pin Definitions ─────────────────────────────────────────
#define TRIG_TRACK    25
#define ECHO_TRACK    34
#define TRIG_GOAL     26
#define ECHO_GOAL     35
#define IN1           27
#define IN2           14
#define ENA           32
#define LIMIT_LEFT    18
#define LIMIT_RIGHT   19

// ─── Tunable Constants ───────────────────────────────────────"""
    firmware_new = """// ─── Pin Definitions ─────────────────────────────────────────
#define TRIG_TRACK    4
#define ECHO_TRACK    5
#define TRIG_GOAL     6
#define ECHO_GOAL     7
#define AIN1          15
#define AIN2          16
#define LIMIT_LEFT    17
#define LIMIT_RIGHT   18
#define I2C_SDA       8
#define I2C_SCL       9

// ─── Tunable Constants ───────────────────────────────────────"""
    content = content.replace(firmware_old, firmware_new)

    pwm_old = """// ─── PWM Configuration ──────────────────────────────────────
#define PWM_CHANNEL   0
#define PWM_FREQ      20000
#define PWM_BITS      8"""
    pwm_new = """// ─── PWM Configuration ──────────────────────────────────────
#define PWM_CH_AIN1   0
#define PWM_CH_AIN2   1
#define PWM_FREQ      20000
#define PWM_BITS      8"""
    content = content.replace(pwm_old, pwm_new)

    setMotor_full_old = """// ─── Motor Control ───────────────────────────────────────────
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
}"""
    setMotor_full_new = """// ─── Motor Control ───────────────────────────────────────────
void driveRaw(int direction, int duty) {
  switch (direction) {
    case  1:
      ledcWrite(PWM_CH_AIN1, duty);
      ledcWrite(PWM_CH_AIN2, 0);
      break;
    case -1:
      ledcWrite(PWM_CH_AIN1, 0);
      ledcWrite(PWM_CH_AIN2, duty);
      break;
    default:   // Active Brake
      ledcWrite(PWM_CH_AIN1, 255);
      ledcWrite(PWM_CH_AIN2, 255);
      break;
  }
}

void setMotor(int direction, int duty) {
  bool leftHit  = (digitalRead(LIMIT_LEFT)  == LOW);
  bool rightHit = (digitalRead(LIMIT_RIGHT) == LOW);

  if ((direction == 1 && leftHit) || (direction == -1 && rightHit)) {
    direction = 0;
  }
  
  if (INVERT_DIRECTION) direction = -direction;
  driveRaw(direction, duty);
}"""
    content = content.replace(setMotor_full_old, setMotor_full_new)

    homing_full_old = """// ─── Homing ──────────────────────────────────────────────────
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
}"""
    homing_full_new = """// ─── Homing ──────────────────────────────────────────────────
void homeCarriage() {
  // Drive left until endstop
  unsigned long t0 = millis();
  while (digitalRead(LIMIT_LEFT) == HIGH) {
    driveRaw(1, MIN_PWM_DUTY);
    if (millis() - t0 > 8000) break;
    delay(5);
  }
  // Brake
  driveRaw(0, 0);
  delay(200);

  // Drive right to center
  unsigned long startMs = millis();
  while ((millis() - startMs) < HOMING_CENTER_MS) {
    if (digitalRead(LIMIT_RIGHT) == LOW) break;
    driveRaw(-1, MIN_PWM_DUTY);
    delay(5);
  }
  // Brake at center
  driveRaw(0, 0);
}"""
    content = content.replace(homing_full_old, homing_full_new)

    setup_full_old = """// ─── Setup ───────────────────────────────────────────────────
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
  updateLCD();"""
    setup_full_new = """// ─── Setup ───────────────────────────────────────────────────
void setup() {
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
  updateLCD();"""
    content = content.replace(setup_full_old, setup_full_new)
    
    # Update component table at the end
    content = content.replace('| **DC Motor Driver** | `setMotor()` | Switching IN1/IN2 for direction; IN1=HIGH, IN2=HIGH for regenerative brake |', '| **DC Motor Driver** | `setMotor()` | Dual PWM on AIN1/AIN2 for direction and speed; both HIGH for active brake |')
    content = content.replace('| **ESP32 PWM** | `ledcWrite()` | Generating a 20 kHz signal to control the ENA pin smoothly |', '| **ESP32-S3 PWM** | `ledcWrite()` | Generating a 20 kHz signal on AIN1 and AIN2 |')

    with open('motorized_goalie.md', 'w') as f:
        f.write(content)

def update_ino():
    with open('goalkeeper/goalkeeper.ino', 'r') as f:
        content = f.read()

    # Update Pin Definitions
    pins_old = """#define TRIG_TRACK    25
#define ECHO_TRACK    34      // input-only; 5V->3.3V divider on ECHO
#define TRIG_GOAL     26
#define ECHO_GOAL     35      // input-only; 5V->3.3V divider on ECHO
#define IN1           27
#define IN2           14
#define ENA           32      // PWM speed (20 kHz)
#define LIMIT_LEFT    18      // INPUT_PULLUP, LOW = pressed
#define LIMIT_RIGHT   19      // INPUT_PULLUP, LOW = pressed"""
    pins_new = """#define TRIG_TRACK    4
#define ECHO_TRACK    5       // 5V->3.3V divider on ECHO
#define TRIG_GOAL     6
#define ECHO_GOAL     7       // 5V->3.3V divider on ECHO
#define AIN1          15
#define AIN2          16
#define LIMIT_LEFT    17      // INPUT_PULLUP, LOW = pressed
#define LIMIT_RIGHT   18      // INPUT_PULLUP, LOW = pressed
#define I2C_SDA       8
#define I2C_SCL       9"""
    content = content.replace(pins_old, pins_new)

    pwm_old = """#define PWM_CHANNEL   0
#define PWM_FREQ      20000
#define PWM_BITS      8"""
    pwm_new = """#define PWM_CH_AIN1   0
#define PWM_CH_AIN2   1
#define PWM_FREQ      20000
#define PWM_BITS      8"""
    content = content.replace(pwm_old, pwm_new)

    # Motor control
    driveRaw_old = """void driveRaw(int logicalDir, int duty) {
  int phys = INVERT_DIRECTION ? -logicalDir : logicalDir;
  switch (phys) {
    case  1: digitalWrite(IN1, HIGH); digitalWrite(IN2, LOW);  break;
    case -1: digitalWrite(IN1, LOW);  digitalWrite(IN2, HIGH); break;
    default: digitalWrite(IN1, HIGH); digitalWrite(IN2, HIGH); duty = 0; break; // brake
  }
  ledcWrite(PWM_CHANNEL, constrain(duty, 0, MAX_PWM_DUTY));
}"""
    driveRaw_new = """void driveRaw(int logicalDir, int duty) {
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
    default: // brake
      ledcWrite(PWM_CH_AIN1, 255); 
      ledcWrite(PWM_CH_AIN2, 255); 
      break;
  }
}"""
    content = content.replace(driveRaw_old, driveRaw_new)

    # Setup
    setup_old = """  pinMode(TRIG_TRACK, OUTPUT);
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

  Wire.begin(21, 22);"""
    setup_new = """  pinMode(TRIG_TRACK, OUTPUT);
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

  Wire.begin(I2C_SDA, I2C_SCL);"""
    content = content.replace(setup_old, setup_new)
    
    with open('goalkeeper/goalkeeper.ino', 'w') as f:
        f.write(content)

update_md()
update_ino()
print("Done")
