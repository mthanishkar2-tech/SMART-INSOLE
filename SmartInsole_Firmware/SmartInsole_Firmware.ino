/**
 * =============================================================================
 * SMART INSOLE — 8-FSR + MPU-6050 STANDALONE FIRMWARE (NO EXTERNAL LIBRARIES!)
 * Target Board: ESP32 Dev Module / NodeMCU-32S
 * Target Foot:  Right Foot, UK Size 9
 * =============================================================================
 * 
 * * ZERO EXTERNAL LIBRARIES REQUIRED *
 * Uses built-in <Wire.h> for direct I2C communication with MPU6050.
 * Compiles cleanly in any fresh Arduino IDE installation!
 * 
 * Hardware Pin Connections:
 *   - FSR2: GPIO 25 (Medial Ball / 1st Metatarsal)
 *   - FSR3: GPIO 27 (Central Forefoot / 2nd-3rd Metatarsal)
 *   - FSR4: GPIO 36 [VP] (Lateral Forefoot / 4th-5th Metatarsal)
 *   - FSR5: GPIO 26 (Lateral Midfoot / Arch)
 *   - FSR6: GPIO 14 (Medial Calcaneus / Upper Heel)
 *   - FSR7: GPIO 35 (Lateral Calcaneus / Upper Heel)
 *   - FSR8: GPIO 34 (Medial Posterior / Rear Heel)
 *   - FSR9: GPIO 39 [VN] (Lateral Posterior / Rear Heel)
 * 
 *   - MPU6050 SDA: GPIO 21
 *   - MPU6050 SCL: GPIO 22
 *   - VCC: 3.3V (or 5V for GY-521 board)
 *   - GND: GND
 * =============================================================================
 */

#include <Wire.h>

// -----------------------------------------------------------------------------
// Pin Configuration (8 FSR Analog Channels)
// -----------------------------------------------------------------------------
#define NUM_SENSORS 8

const int FSR_PINS[NUM_SENSORS] = {
  25, // Index 0: FSR2 - Medial Ball
  27, // Index 1: FSR3 - Central Forefoot
  36, // Index 2: FSR4 - Lateral Forefoot (VP)
  26, // Index 3: FSR5 - Midfoot Arch
  14, // Index 4: FSR6 - Upper Medial Heel
  35, // Index 5: FSR7 - Upper Lateral Heel
  34, // Index 6: FSR8 - Rear Medial Heel
  39  // Index 7: FSR9 - Rear Lateral Heel (VN)
};

// -----------------------------------------------------------------------------
// Direct MPU6050 I2C Configuration (Built-in Wire)
// -----------------------------------------------------------------------------
const uint8_t MPU6050_ADDR = 0x68; // Default I2C address (or 0x69 if AD0 is HIGH)
bool mpu_detected = false;

// -----------------------------------------------------------------------------
// Sampling Rate Configuration
// -----------------------------------------------------------------------------
const unsigned long SAMPLE_INTERVAL_MS = 25; // 40 Hz telemetry stream
unsigned long lastSampleTime = 0;

void initMPU6050() {
  Wire.begin(21, 22); // SDA = GPIO 21, SCL = GPIO 22
  Wire.setClock(400000); // 400kHz fast I2C

  // Check communication
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x75); // WHO_AM_I register
  if (Wire.endTransmission() == 0) {
    Wire.requestFrom(MPU6050_ADDR, (uint8_t)1);
    if (Wire.available()) {
      uint8_t chipId = Wire.read();
      // Wake up MPU6050 (Write 0 to PWR_MGMT_1 register 0x6B)
      Wire.beginTransmission(MPU6050_ADDR);
      Wire.write(0x6B);
      Wire.write(0x00);
      Wire.endTransmission();

      // Configure Accelerometer to +/- 4g (AFS_SEL=1, register 0x1C)
      Wire.beginTransmission(MPU6050_ADDR);
      Wire.write(0x1C);
      Wire.write(0x08);
      Wire.endTransmission();

      mpu_detected = true;
      Serial.print("[IMU] MPU-6050 detected (Chip ID: 0x");
      Serial.print(chipId, HEX);
      Serial.println("). Initialized at +/-4g.");
      return;
    }
  }

  // If address 0x68 failed, try 0x69
  Wire.beginTransmission(0x69);
  if (Wire.endTransmission() == 0) {
    Wire.beginTransmission(0x69);
    Wire.write(0x6B);
    Wire.write(0x00);
    Wire.endTransmission();
    mpu_detected = true;
    Serial.println("[IMU] MPU-6050 detected on secondary address 0x69.");
    return;
  }

  mpu_detected = false;
  Serial.println("[IMU] WARNING: MPU-6050 not responding on I2C. Defaulting to 9.81 m/s².");
}

void readMPU6050(float &ax, float &ay, float &az) {
  if (!mpu_detected) {
    ax = 0.0f;
    ay = 0.0f;
    az = 9.81f;
    return;
  }

  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x3B); // Starting register for Accel X, Y, Z
  if (Wire.endTransmission(false) != 0) {
    ax = 0.0f; ay = 0.0f; az = 9.81f;
    return;
  }

  Wire.requestFrom(MPU6050_ADDR, (uint8_t)6);
  if (Wire.available() >= 6) {
    int16_t rawX = (Wire.read() << 8) | Wire.read();
    int16_t rawY = (Wire.read() << 8) | Wire.read();
    int16_t rawZ = (Wire.read() << 8) | Wire.read();

    // Scale +/-4g (8192 LSB/g) to m/s² (1g = 9.80665 m/s²)
    ax = (rawX / 8192.0f) * 9.80665f;
    ay = (rawY / 8192.0f) * 9.80665f;
    az = (rawZ / 8192.0f) * 9.80665f;
  }
}

void setup() {
  // 1. Initialize High-Speed USB Serial
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n=================================================================");
  Serial.println("  SMART INSOLE — 8-FSR + MPU6050 DUAL-MODE TELEMETRY");
  Serial.println("  Foot: Right Foot, UK Size 9 | Baud: 115200");
  Serial.println("=================================================================\n");

  // 2. Initialize ADC Input Pins
  analogReadResolution(12); // 12-bit ADC (0 - 4095)
  analogSetAttenuation(ADC_11db); // Full 0 - 3.3V range

  for (int i = 0; i < NUM_SENSORS; i++) {
    pinMode(FSR_PINS[i], INPUT);
  }
  Serial.println("[ADC] 8 FSR analog channels initialized.");

  // 3. Initialize MPU6050 via native Wire
  initMPU6050();

  Serial.println("\n[STREAM] Telemetry streaming active at 40 Hz...\n");
}

void loop() {
  unsigned long now = millis();

  // Run at fixed 40 Hz (every 25 ms)
  if (now - lastSampleTime >= SAMPLE_INTERVAL_MS) {
    lastSampleTime = now;

    // ---- 1. Read 8 FSR ADC Values (0 - 4095) ----
    int fsrRaw[NUM_SENSORS];
    for (int i = 0; i < NUM_SENSORS; i++) {
      int r1 = analogRead(FSR_PINS[i]);
      int r2 = analogRead(FSR_PINS[i]);
      fsrRaw[i] = (r1 + r2) / 2;
    }

    // ---- 2. Read MPU6050 Motion ----
    float ax = 0.0f, ay = 0.0f, az = 9.81f;
    readMPU6050(ax, ay, az);

    // ---- 3. Broadcast 12-Value CSV Telemetry ----
    // Format: <millis>,<fsr2>,<fsr3>,<fsr4>,<fsr5>,<fsr6>,<fsr7>,<fsr8>,<fsr9>,<ax>,<ay>,<az>
    Serial.print(now);
    for (int i = 0; i < NUM_SENSORS; i++) {
      Serial.print(",");
      Serial.print(fsrRaw[i]);
    }
    Serial.print(",");
    Serial.print(ax, 2);
    Serial.print(",");
    Serial.print(ay, 2);
    Serial.print(",");
    Serial.println(az, 2);
  }
}
