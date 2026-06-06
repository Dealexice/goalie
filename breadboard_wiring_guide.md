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

## Step 5: Wiring the Ultrasonic Sensors (HC-SR04)
Because the ESP32-S3 cannot safely handle the 5V logic returned by the sensors, we must use voltage dividers.

1. Mount both HC-SR04 sensors on the breadboard (or use jumper wires if they are mounted on the chassis).
2. Connect **VCC** on both sensors to the **5V rail**.
3. Connect **GND** on both sensors to the **GND rail**.
4. Connect the tracking sensor **TRIG** to **ESP32 GPIO 4**.
5. Connect the goal sensor **TRIG** to **ESP32 GPIO 6**.

**Building the Voltage Dividers (Do this for both ECHO pins):**
1. Connect a **10 kΩ resistor** from the sensor's ECHO pin to a blank row on the breadboard.
2. Connect a **20 kΩ resistor** from that same blank row to the **GND rail**.
3. Run a wire from that junction (between the two resistors) to the ESP32:
   - Tracking sensor junction → **ESP32 GPIO 5**
   - Goal sensor junction → **ESP32 GPIO 7**

---

## Step 6: Wiring the Safety Switches
The limit switches prevent the motor from tearing the assembly apart when it reaches the ends of the rail.

1. Connect one terminal of the **Left Microswitch** to **ESP32 GPIO 18**.
2. Connect the other terminal of the Left Microswitch to the **GND rail**.
3. Connect one terminal of the **Right Microswitch** to **ESP32 GPIO 19**.
4. Connect the other terminal of the Right Microswitch to the **GND rail**.

---

## Step 7: Wiring the OLED Display (GM009605)
The OLED provides visual feedback of the score.

1. Connect the OLED **VCC** to the **3.3V rail** (do NOT use 5V).
2. Connect the OLED **GND** to the **GND rail**.
3. Connect the OLED **SDA** to **ESP32 GPIO 8**.
4. Connect the OLED **SCL** to **ESP32 GPIO 9**.

---

## Step 8: Final Pre-Flight Check

Before pressing the power button on the Elegoo module, verify:
- [ ] **Common Ground:** The 5V GND rail, 3.3V GND rail, ESP32 GND, DSN6000AUD GND, and DRV8833 GND are all connected together.
- [ ] **OLED Power:** The OLED is getting 3.3V, not 5V.
- [ ] **ECHO Protection:** Both sensor ECHO pins pass through the 10k/20k resistor dividers before reaching the ESP32.
- [ ] **Motor Voltage:** The DRV8833 `VM` pin is connected to the DSN6000AUD 9V output, NOT directly to the 5V rail or the 9V AC/DC adapter.

Once verified, turn on the Elegoo module. The ESP32-S3 will boot, the OLED will light up, and the goalie will begin its homing sequence!
