/*
 * SMART INSOLE — 8-FSR Dual Mode Arduino Firmware
 * Target: ESP32 Dev Module / NodeMCU-32S
 * Sensors: 8 FSRs (FSR2–FSR9) + GY-521 MPU6050
 *
 * Pin Mapping:
 *   FSR2 -> GPIO 25
 *   FSR3 -> GPIO 27
 *   FSR4 -> GPIO 36 (VP / SENSOR_VP)
 *   FSR5 -> GPIO 26
 *   FSR6 -> GPIO 14
 *   FSR7 -> GPIO 35
 *   FSR8 -> GPIO 34
 *   FSR9 -> GPIO 39 (VN / SENSOR_VN)
 *   MPU6050 -> SDA (GPIO 21), SCL (GPIO 22)
 *
 * Output Format (115200 Baud):
 *   <millis>,<fsr2>,<fsr3>,<fsr4>,<fsr5>,<fsr6>,<fsr7>,<fsr8>,<fsr9>,<ax>,<ay>,<az>
 */

#include <Wire.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>

#define BLE_SERVICE_UUID        "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define BLE_CHARACTERISTIC_UUID "beb5483e-36e1-4688-b7f5-ea07361b26a8"

// 8 FSR Analog Pins
const int FSR_PINS[8] = { 25, 27, 36, 26, 14, 35, 34, 39 };

// MPU-6050 I2C Address
const int MPU_ADDR = 0x68;
bool mpu_available = false;

// BLE Server & Characteristic
BLEServer* pServer = NULL;
BLECharacteristic* pCharacteristic = NULL;
bool deviceConnected = false;

class MyServerCallbacks: public BLEServerCallbacks {
    void onConnect(BLEServer* pServer) {
      deviceConnected = true;
    };
    void onDisconnect(BLEServer* pServer) {
      deviceConnected = false;
      pServer->startAdvertising(); // restart advertising
    }
};

void initMPU6050() {
  Wire.begin(21, 22); // SDA, SCL
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x6B); // PWR_MGMT_1 register
  Wire.write(0);    // Wake up MPU6050
  if (Wire.endTransmission() == 0) {
    mpu_available = true;
  }
}

void setup() {
  Serial.begin(115200);
  delay(500);

  // Set ADC resolution to 12-bit (0-4095)
  analogReadResolution(12);

  for (int i = 0; i < 8; i++) {
    pinMode(FSR_PINS[i], INPUT);
  }

  // Initialize MPU6050
  initMPU6050();

  // Initialize BLE
  BLEDevice::init("SmartInsole_Right");
  pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());

  BLEService *pService = pServer->createService(BLE_SERVICE_UUID);
  pCharacteristic = pService->createCharacteristic(
                      BLE_CHARACTERISTIC_UUID,
                      BLECharacteristic::PROPERTY_READ   |
                      BLECharacteristic::PROPERTY_NOTIFY
                    );
  pCharacteristic->addDescriptor(new BLE2902());
  pService->start();

  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(BLE_SERVICE_UUID);
  pAdvertising->setScanResponse(true);
  pAdvertising->setMinPreferred(0x06);
  pAdvertising->setMinPreferred(0x12);
  BLEDevice::startAdvertising();
}

void loop() {
  unsigned long now = millis();

  // 1. Read 8 FSR Sensors
  int fsr[8];
  for (int i = 0; i < 8; i++) {
    fsr[i] = analogRead(FSR_PINS[i]);
  }

  // 2. Read MPU6050 Accelerometer
  float ax = 0.0, ay = 0.0, az = 9.81;
  if (mpu_available) {
    Wire.beginTransmission(MPU_ADDR);
    Wire.write(0x3B); // ACCEL_XOUT_H
    if (Wire.endTransmission(false) == 0 && Wire.requestFrom(MPU_ADDR, 6, true) == 6) {
      int16_t raw_ax = (Wire.read() << 8) | Wire.read();
      int16_t raw_ay = (Wire.read() << 8) | Wire.read();
      int16_t raw_az = (Wire.read() << 8) | Wire.read();
      
      // Convert raw to m/s^2 (+/- 2g range: 16384 LSB/g, 1g = 9.81 m/s^2)
      ax = (raw_ax / 16384.0) * 9.81;
      ay = (raw_ay / 16384.0) * 9.81;
      az = (raw_az / 16384.0) * 9.81;
    }
  }

  // 3. Format CSV: <millis>,<fsr2>,<fsr3>,<fsr4>,<fsr5>,<fsr6>,<fsr7>,<fsr8>,<fsr9>,<ax>,<ay>,<az>
  char payload[160];
  snprintf(payload, sizeof(payload),
           "%lu,%d,%d,%d,%d,%d,%d,%d,%d,%.2f,%.2f,%.2f",
           now,
           fsr[0], fsr[1], fsr[2], fsr[3],
           fsr[4], fsr[5], fsr[6], fsr[7],
           ax, ay, az);

  // 4. Output to USB Serial (115200 baud)
  Serial.println(payload);

  // 5. Output to BLE Notify if connected
  if (deviceConnected && pCharacteristic != NULL) {
    pCharacteristic->setValue(payload);
    pCharacteristic->notify();
  }

  delay(25); // ~40 Hz update rate
}
