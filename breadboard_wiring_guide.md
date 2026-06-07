# Motorized Goalkeeper — Breadboard Wiring Guide

This guide covers the physical assembly of the Motorized Goalkeeper circuit on a breadboard. 

---

## Step 1: Powering the Breadboard
The Elegoo Power MBV2 module provides the foundation for our power architecture by supplying safe logic voltages to the breadboard rails.

1. **Configure the Elegoo MBV2:** Use the yellow jumpers on the power module to set one side of the breadboard to **5V** and the other side to **3.3V**.
2. **Mount the Module:** Plug the Elegoo module into one end of your full-size breadboard.
3. **Power Up:** Plug your **9V AC/DC adapter** into the Elegoo module's barrel jack and press its power button. 
4. **Verify:** Use a multimeter to verify that the red/blue rails on one side read exactly 5V, and the rails on the opposite side read exactly 3.3V. 
5. **Turn off the Elegoo module** before continuing to wire the rest of the circuit.

---

## Step 2: The Motor Power Supply (DSN6000AUD Step-Up)
The motor needs 9V to run efficiently. We will use a step-up (boost) converter to draw from the 5V rail and bump it up to 9V exclusively for the motor driver.

1. Connect the DSN6000AUD's **VIN+** to the breadboard's **5V rail** (the side powered by the Elegoo).
2. Connect the DSN6000AUD's **VIN-** to the **GND rail** on the 5V side.
3. **Calibrate:** Turn on the Elegoo module. Connect a multimeter to the DSN6000AUD's **VOUT+** and **VOUT-**. Turn the brass screw on the blue potentiometer until the multimeter reads exactly **9.0V**.
4. **Turn off the Elegoo module.** Leave the 9V output wires unconnected for now (we'll connect them to the motor driver in Step 4).

---

## Step 3: Placing the Brain (ESP32-S3)
1. Seat the **ESP32-S3 DevKitC** straddling the center channel of the breadboard, with the USB port facing the edge.
2. Connect the **ESP32 5V/VIN** pin to the **5V rail**.
3. Connect the **ESP32 GND** pin to the **GND rail**.

---

## Step 4: Wiring the Motor Driver (DRV8833)
The DRV8833 acts as the muscle. It takes the 9V from the step-up converter and the 3.3V control signals from the ESP32-S3.

1. Connect the **DSN6000AUD 9V VOUT+** directly to the DRV8833 **VM** terminal.
2. Connect the **DSN6000AUD 9V VOUT-** to the DRV8833 **GND** terminal. 
3. **Crucial:** Add a jumper wire connecting the DRV8833 **GND** terminal to the breadboard's **GND rail** so the motor and the ESP32 share a common ground.
4. Place the **100 µF capacitor** across the DRV8833 **VM** and **GND** terminals (make sure the striped/negative side of the capacitor goes to GND).
5. Connect DRV8833 **nSLEEP (SLP)** to the **3.3V rail**.
6. Connect DRV8833 **AIN1** to **ESP32 GPIO 15**.
7. Connect DRV8833 **AIN2** to **ESP32 GPIO 16**.
8. Connect your DC motor to **AOUT1** and **AOUT2**.

---

## Step 5: Wiring the Left Tracking + Goal Sensors (HC-SR04)
Because the ESP32-S3 cannot safely handle the 5V logic returned by the sensors, we must use voltage dividers. This step wires the **left tracking sensor** and the **goal-line sensor** — the original two sensors from the single-sensor design.

1. Mount the left tracking HC-SR04 and the goal-line HC-SR04 on the breadboard (or use jumper wires if they are mounted on the chassis).
2. Connect **VCC** on both sensors to the **5V rail**.
3. Connect **GND** on both sensors to the **GND rail**.
4. Connect the left tracking sensor **TRIG** to **ESP32 GPIO 4**.
5. Connect the goal sensor **TRIG** to **ESP32 GPIO 6**.

**Building the Voltage Dividers (Do this for both ECHO pins):**
1. Connect a **10 kΩ resistor** from the sensor's ECHO pin to a blank row on the breadboard.
2. Connect a **20 kΩ resistor** from that same blank row to the **GND rail**.
3. Run a wire from that junction (between the two resistors) to the ESP32:
   - Left tracking sensor junction → **ESP32 GPIO 5**
   - Goal sensor junction → **ESP32 GPIO 7**

---

## Step 5a: Wiring the Right Tracking Sensor (HC-SR04)
The second tracking sensor is mounted **~7 cm to the right** of the left tracking sensor on the carriage, also facing forward. Together they form a differential pair that gives instant left/right directional information.

1. Connect the right tracking sensor **VCC** to the **5V rail**.
2. Connect the right tracking sensor **GND** to the **GND rail**.
3. Connect the right tracking sensor **TRIG** to **ESP32 GPIO 10**.

**Building the Voltage Divider for the right ECHO pin:**
1. Connect a **10 kΩ resistor** from the sensor's ECHO pin to a blank row on the breadboard.
2. Connect a **20 kΩ resistor** from that same blank row to the **GND rail**.
3. Run a wire from that junction (between the two resistors) to **ESP32 GPIO 11**.

> **Note:** GPIO 10 and 11 are safe general-purpose pins on the ESP32-**S3**. On a classic ESP32 WROOM-32 they conflict with flash — this only works on the S3 variant.

---

## Step 6: Wiring the Safety / Limit Switches
The two lever microswitches are the boundary guards for the rail. When the carriage slides too far in either direction its actuator arm depresses a switch; the firmware reads it LOW, brakes instantly, and drives the goalie back toward centre (RECOVERING state) instead of pinning against the wall.

### How the circuit works
Both switch pins are configured `INPUT_PULLUP` in firmware. The internal pull-up holds the GPIO at 3.3 V (logic HIGH) while the switch is open. When the carriage closes the switch, the pin is pulled to GND (logic LOW), which the firmware reads as "limit hit".

```
ESP32 GPIO 18 ──────────────────┐
(internal pull-up to 3.3 V)     │
                            [SW COM ── NO]
                                 │
GND rail ────────────────────────┘
```
The same circuit applies to GPIO 19 for the right switch.

> **⚠️ Use COM and NO, not COM and NC.** Lever microswitches have three terminals: Common (COM), Normally Open (NO), and Normally Closed (NC). Wire between **COM and NO only**. Wiring COM-NC makes the pin read LOW at all times, and the goalie will refuse to move in that direction even with nothing touching the switch.

### Step-by-step wiring (both switches identical)
**Left limit switch → GPIO 18**
1. Identify the **COM** and **NO** terminals on the microswitch.
2. Run a jumper from **COM** to the breadboard **GND rail**.
3. Run a jumper from **NO** to **ESP32 GPIO 18**.
4. No resistor needed — the firmware's internal pull-up handles it.

**Right limit switch → GPIO 19**
Repeat steps 1–4, connecting **NO** to **GPIO 19** instead.

```
Left  switch  COM ──► GND rail      NO ──► GPIO 18
Right switch  COM ──► GND rail      NO ──► GPIO 19
```

### Mounting position
Mount each switch so the carriage actuator arm presses the lever **2–3 mm before the hard mechanical stop**. This gives the motor's inertia room to coast to a halt without crashing into the rail end. Too far inward shrinks usable travel; too close and the carriage hits the hard stop before the switch trips. Orient the lever so the actuator presses it cleanly in a straight line, not at an angle that could flex it sideways and miss.

### Verifying the switches before connecting the motor
With the ESP32-S3 on USB and `DEBUG_SERIAL true`, the live diagnostic line (every 250 ms) includes a `lim` field:

```
lim L=1 R=1   (both open — normal)
lim L=0 R=1   (left switch pressed)
lim L=1 R=0   (right switch pressed)
```

Press each switch by hand and confirm the matching field drops to `0`. If a switch reads `0` while untouched it is wired COM-NC (swap to NO); if it never changes, the wire is in the wrong breadboard row.

| Symptom | Likely cause | Fix |
|:--------|:------------|:----|
| Goalie won't move one direction at all | Switch wired COM-NC; pin stuck LOW | Rewire using the NO terminal |
| Goalie ignores the switch, hits the hard stop | Switch wired to 3.3 V instead of GND | Wire COM/NO to GND, not 3.3 V |
| Goalie stutters near one wall | Lever at wrong angle; intermittent contact | Re-aim lever so the actuator hits squarely |
| `lim` field missing in serial output | `DEBUG_SERIAL false` | Set `DEBUG_SERIAL true` and re-upload |

---

## Step 7: Wiring the OLED Display (GM009605)
The OLED provides visual feedback of the score.

1. Connect the OLED **VCC** to the **3.3V rail** (do NOT use 5V).
2. Connect the OLED **GND** to the **GND rail**.
3. Connect the OLED **SDA** to **ESP32 GPIO 8**.
4. Connect the OLED **SCL** to **ESP32 GPIO 9**.

---

## Step 7a: Wiring the Rotary Encoder (Motor Shaft)
A quadrature encoder on the motor shaft tracks the carriage position in counts. The firmware uses this for closed-loop repositioning (mark/reset). The ESP32Encoder library reads it via the hardware PCNT peripheral.

1. Connect the encoder **VCC** (or +) to the **3.3V rail**. *(If your encoder is a 5 V module, add a 10 kΩ / 20 kΩ voltage divider on each output — same pattern as the HC-SR04 ECHO pins — so the signal reaching the ESP32 is ≤ 3.3 V.)*
2. Connect the encoder **GND** to the **GND rail**.
3. Connect the encoder **Channel A** output to **ESP32 GPIO 1**.
4. Connect the encoder **Channel B** output to **ESP32 GPIO 2**.

> **Note:** The firmware enables internal weak pull-ups on GPIO 1 and 2 (`ESP32Encoder::useInternalWeakPullResistors = puType::up`), so external pull-up resistors are not required for most 3.3 V open-collector encoders.

---

## Step 7b: Wiring the RESET Button
The RESET button zeroes the score and drives the carriage back to the saved home position (mark). It uses `INPUT_PULLUP`, so no external resistor is needed.

1. Connect one terminal of the **push-button** to **ESP32 GPIO 21**.
2. Connect the other terminal to the **GND rail**.

> Pressing the button pulls GPIO 21 LOW, which the firmware debounces before triggering `resetGame()`.

---

## Step 8: Final Pre-Flight Check

Before pressing the power button on the Elegoo module, verify:
- [ ] **Common Ground:** The 5V GND rail, 3.3V GND rail, ESP32 GND, DSN6000AUD GND, and DRV8833 GND are all connected together.
- [ ] **OLED Power:** The OLED is getting 3.3V, not 5V.
- [ ] **ECHO Protection:** All **three** sensor ECHO pins pass through their own 10k/20k resistor dividers before reaching the ESP32 (GPIO 5, 7, and 11).
- [ ] **Sensor Power:** All three HC-SR04 sensors have VCC on the 5V rail and GND on the GND rail.
- [ ] **Motor Voltage:** The DRV8833 `VM` pin is connected to the DSN6000AUD 9V output, NOT directly to the 5V rail or the 9V AC/DC adapter.
- [ ] **Tracking Pair Alignment:** The left and right tracking sensors are mounted side-by-side (~7 cm apart), both facing forward, with clear line-of-sight to the playing field.
- [ ] **Limit Switches:** Each switch wired **COM → GND, NO → GPIO** (18 left, 19 right) — never COM-NC. With `DEBUG_SERIAL true`, `lim L`/`R` read `1` when open and drop to `0` only when pressed.
- [ ] **Encoder Wiring:** Channel A → GPIO 1, Channel B → GPIO 2. If the encoder is a 5 V module, both channels pass through voltage dividers.
- [ ] **RESET Button:** One terminal → GPIO 21, other terminal → GND rail.

Once verified, turn on the Elegoo module. The ESP32-S3 will boot, the OLED will light up, and the goalie will home to the left endstop then drive to the saved mark position!
