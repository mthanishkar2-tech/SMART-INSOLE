# Smart Insole — Dual-Mode Plantar Pressure System

An end-to-end biomechanical monitoring system featuring an **8-FSR Smart Insole** (Right Foot, UK Size 9) with integrated **MPU6050 6-axis IMU**, complete with ESP32 firmware and a real-time web dashboard.

---

## 📁 Repository Structure

`
SMARTINSOLE/
├── app.py                     # Python Flask backend & USB serial telemetry handler
├── requirements.txt           # Python dependencies (Flask, PySerial)
├── .gitignore                 # Ignore rules (build cache, pycache, OS files)
├── README.md                  # System overview and quick start guide
├── templates/
│   └── index.html             # Biomechanical pressure heatmap & telemetry dashboard
├── static/
    ├── css/
    │   └── style.css          # Dark-mode dashboard styling
    └── js/
        ├── config.js          # Anatomical sensor coordinates & configuration
        ├── heatmap.js         # Canvas 2D IDW (Inverse Distance Weighting) heatmap
        └── script.js          # Live streaming logic & Web Bluetooth BLE controller
└── smart_insole_espidf/       # ESP32 ESP-IDF firmware source code (clean, no build cache)
    ├── CMakeLists.txt
    ├── partitions.csv
    ├── sdkconfig
    ├── sdkconfig.defaults
    └── main/
        ├── CMakeLists.txt
        ├── main.c             # System initialization and periodic sampling loop
        ├── fsr_adc.c / .h     # 8-channel ADC calibration and voltage/pressure reads
        ├── ble_server.c / .h  # BLE GATT service advertising & notifications (40 Hz)
        └── mpu6050.c / .h     # I2C driver for MPU6050 accelerometer/gyroscope
`

---

## 🚀 Quick Start (Web Dashboard & Live Monitor)

### 1. Install Dependencies
`ash
pip install -r requirements.txt
`

### 2. Run the Backend
`ash
python app.py
`

### 3. Open in Browser
Visit [http://127.0.0.1:5000](http://127.0.0.1:5000) using **Google Chrome** or **Microsoft Edge**.

---

## 🔌 Connection Modes

### Option 1: Wired USB Serial (115200 baud)
1. Plug the ESP32 insole board into your computer with a USB cable.
2. Select your COM port from the dropdown in the dashboard header.
3. Live sensor telemetry streams directly into the dashboard.

### Option 2: Wireless Bluetooth Low Energy (BLE)
1. Power the insole board with a LiPo battery or portable power bank.
2. Click **🔵 Connect BLE** in the dashboard header.
3. Select **SmartInsole_Right** in the browser pairing dialog.
4. Telemetry streams directly into the browser at 40 Hz via Web Bluetooth.

---

## ⚡ Firmware Flashing (Optional - ESP-IDF)

If reprogramming or flashing the ESP32:
`ash
cd smart_insole_espidf
idf.py build flash monitor
`
