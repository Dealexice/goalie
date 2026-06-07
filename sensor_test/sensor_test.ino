// ─── HC-SR04 Sensor Bring-Up Test (ESP32-S3) ────────────────────
// Pings all three ultrasonic sensors and prints the distance to the
// nearest object, in centimetres, to the Serial Monitor at 115200 baud.
//
// NO motor, NO OLED — this is purely to confirm the sensors are wired
// correctly and picking up echoes before you run the full goalkeeper.
//
// Open: Tools → Serial Monitor, set baud to 115200.
// Wave your hand / hold the ball in front of each sensor and watch the
// reading change. "no echo" means nothing was detected within ~4 m
// (loose wire, no 5 V power, or genuinely nothing in range).
//
// Pin map matches goalkeeperv2.ino:
//   Left  tracking : TRIG=4,  ECHO=5
//   Right tracking : TRIG=10, ECHO=11
//   Goal line      : TRIG=6,  ECHO=7
// Each ECHO reaches the ESP32 through a 10k/20k divider (5 V → 3.3 V).

#define TRIG_TRACK_L  4
#define ECHO_TRACK_L  5
#define TRIG_TRACK_R  10
#define ECHO_TRACK_R  11
#define TRIG_GOAL     6
#define ECHO_GOAL     7

#define ECHO_TIMEOUT_US 23000   // ~4 m round-trip; how long to wait for an echo

// Trigger one HC-SR04 and return the distance in cm, or -1.0 if no echo
// returned within ECHO_TIMEOUT_US.
float pingCm(uint8_t trigPin, uint8_t echoPin) {
  digitalWrite(trigPin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigPin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigPin, LOW);

  long us = pulseIn(echoPin, HIGH, ECHO_TIMEOUT_US);
  if (us == 0) return -1.0f;          // no echo within the timeout window
  return (float)us / 58.0f;           // ~58 µs per cm round-trip
}

// Print one labelled reading: "Left = 23.4 cm" or "Left = no echo".
void printReading(const char *label, float cm) {
  Serial.print(label);
  Serial.print(" = ");
  if (cm < 0.0f) {
    Serial.print("no echo");
  } else {
    Serial.print(cm, 1);
    Serial.print(" cm");
  }
}

void setup() {
  Serial.begin(115200);

  pinMode(TRIG_TRACK_L, OUTPUT);
  pinMode(ECHO_TRACK_L, INPUT);
  pinMode(TRIG_TRACK_R, OUTPUT);
  pinMode(ECHO_TRACK_R, INPUT);
  pinMode(TRIG_GOAL,    OUTPUT);
  pinMode(ECHO_GOAL,    INPUT);

  Serial.println("HC-SR04 sensor test ready. Distances in cm:");
}

void loop() {
  float dL = pingCm(TRIG_TRACK_L, ECHO_TRACK_L);
  delayMicroseconds(2000);                 // stagger pings to avoid crosstalk
  float dR = pingCm(TRIG_TRACK_R, ECHO_TRACK_R);
  delayMicroseconds(2000);
  float dG = pingCm(TRIG_GOAL, ECHO_GOAL);

  printReading("Left",  dL);  Serial.print("   ");
  printReading("Right", dR);  Serial.print("   ");
  printReading("Goal",  dG);  Serial.println();

  delay(250);                              // ~4 readings per second
}
