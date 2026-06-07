// Motor Test for ESP32-S3
// Tests forward, coast, reverse, and coast using the DRV8833 motor driver.

const int AIN1 = 15;   // DRV8833 AIN1 (ESP32-S3 GPIO 15)
const int AIN2 = 16;   // DRV8833 AIN2 (ESP32-S3 GPIO 16)

#define PWM_FREQ 20000
#define PWM_BITS 8

void setup() {
  Serial.begin(115200);
  Serial.println("Starting Motor Reverse Test...");
  
  // Attach pins to the ESP32 LEDC PWM peripheral (Arduino-ESP32 v3.x API)
  ledcAttach(AIN1, PWM_FREQ, PWM_BITS);
  ledcAttach(AIN2, PWM_FREQ, PWM_BITS);

  // Start with motor coasting
  ledcWrite(AIN1, 0);
  ledcWrite(AIN2, 0);
  delay(1000);
}

void loop() {
  Serial.println("Spin one way...");
  ledcWrite(AIN1, 200); 
  ledcWrite(AIN2, 0); 
  delay(1500);   
  
  Serial.println("Coast...");
  ledcWrite(AIN1, 0);   
  ledcWrite(AIN2, 0); 
  delay(500);    
  
  Serial.println("Spin the other way (REVERSE)...");
  ledcWrite(AIN1, 0); 
  ledcWrite(AIN2, 200); 
  delay(1500);   
  
  Serial.println("Coast...");
  ledcWrite(AIN1, 0);   
  ledcWrite(AIN2, 0); 
  delay(1000);
}
