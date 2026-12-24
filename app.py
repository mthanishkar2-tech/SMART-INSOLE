"""
SMART INSOLE — 8-FSR DUAL MODE BACKEND (USB Wired + Web Dashboard Host)
Supports both direct USB Serial telemetry and Web Bluetooth BLE direct in browser.
Target Foot: Right Foot, UK Size 9 | Sensors: FSR2–FSR9 (FSR1 removed)
"""

import sys
import time
import os
import threading
import serial
import serial.tools.list_ports
from flask import Flask, jsonify, render_template, request

DEFAULT_COM_PORT = os.environ.get("ESP32_PORT", None)
BAUD_RATE = 115200
HOST = "127.0.0.1"
PORT = 5000

# ============================================================
# FLASK APPLICATION SETUP
# ============================================================
app = Flask(
    __name__,
    template_folder="templates",
    static_folder="static"
)

# Global Telemetry State (Thread-Safe)
state_lock = threading.Lock()

telemetry_state = {
    "connected": False,
    "transport": "USB_SERIAL",
    "port": DEFAULT_COM_PORT,
    "last_update": 0,
    "packet_count": 0,
    "packet_rate_hz": 0.0,
    "latency_ms": 2.0,
    "fsr": [0] * 8,
    "accel": [0.0, 0.0, 9.81],
    "baselines": [0] * 8,
    "status": "DISCONNECTED",
    "error_message": "",
    "selected_port": DEFAULT_COM_PORT
}

rate_tracker = {
    "timestamps": []
}

active_serial = None
serial_reconnect_flag = threading.Event()


def update_telemetry(fsr_vals, accel_vals, device_time_ms):
    """Unified state updater for wired telemetry."""
    global telemetry_state
    now = time.time()
    
    with state_lock:
        telemetry_state["fsr"] = fsr_vals
        telemetry_state["accel"] = accel_vals
        telemetry_state["last_update"] = now
        telemetry_state["connected"] = True
        telemetry_state["status"] = "CONNECTED"
        telemetry_state["transport"] = "USB_SERIAL"
        telemetry_state["error_message"] = ""
        telemetry_state["packet_count"] += 1
        
        # Calculate Packet Rate (Hz)
        rate_tracker["timestamps"].append(now)
        rate_tracker["timestamps"] = [t for t in rate_tracker["timestamps"] if (now - t) <= 1.0]
        telemetry_state["packet_rate_hz"] = len(rate_tracker["timestamps"])
        
        if device_time_ms > 0:
            telemetry_state["latency_ms"] = max(1.0, round((now * 1000) % 10000 - (device_time_ms % 10000), 1))


# ============================================================
# USB SERIAL BACKGROUND WORKER (Auto-Detect & Auto-Reconnect)
# ============================================================
def get_available_ports():
    """Returns list of detected serial COM ports."""
    ports = []
    for p in serial.tools.list_ports.comports():
        ports.append({
            "device": p.device,
            "description": p.description or p.device,
            "hwid": p.hwid or ""
        })
    return ports


def auto_detect_serial_port(preferred=None):
    ports = list(serial.tools.list_ports.comports())
    if not ports:
        return None
    
    if preferred:
        for p in ports:
            if p.device.upper() == preferred.upper():
                return p.device
                
    for p in ports:
        desc = (p.description or "").lower()
        if "ch340" in desc or "cp210" in desc or "usb-serial" in desc or "uart" in desc or "esp32" in desc:
            return p.device
            
    return ports[0].device


def serial_reader_thread():
    """Continuously reads telemetry from ESP32 over USB Serial."""
    global telemetry_state, active_serial

    while True:
        ser = None
        target_port = None

        with state_lock:
            available_ports = [p.device.upper() for p in serial.tools.list_ports.comports()]
            cur_sel = telemetry_state.get("selected_port")
            
            # If current selection exists in available ports, use it; otherwise auto-detect
            if cur_sel and cur_sel.upper() in available_ports:
                target_port = cur_sel
            else:
                target_port = auto_detect_serial_port()
                if target_port:
                    telemetry_state["selected_port"] = target_port

        if not target_port:
            with state_lock:
                telemetry_state["connected"] = False
                telemetry_state["status"] = "DISCONNECTED"
                telemetry_state["error_message"] = "No ESP32 serial port detected. Please plug in USB."
            time.sleep(1.5)
            continue

        try:
            ser = serial.Serial(target_port, BAUD_RATE, timeout=0.5)
            active_serial = ser
            time.sleep(0.6)
            
            with state_lock:
                telemetry_state["connected"] = True
                telemetry_state["port"] = target_port
                telemetry_state["status"] = "CONNECTED"
                telemetry_state["error_message"] = ""
            print(f"[SERIAL] Connected to ESP32 on {target_port} @ {BAUD_RATE} baud.")

            current_fsr = [0] * 8
            current_accel = [0.0, 0.0, 9.81]

            while True:
                if serial_reconnect_flag.is_set():
                    serial_reconnect_flag.clear()
                    print("[SERIAL] Port switch requested.")
                    break

                raw_line = ser.readline()
                if not raw_line:
                    continue

                line = raw_line.decode("utf-8", errors="ignore").strip()
                if not line or line.startswith("---") or line.startswith("==="):
                    continue

                # Format A: Comma-separated or whitespace-separated numbers
                if (line[0].isdigit() or line[0] == "-") and ("," in line or "\t" in line or " " in line):
                    delim = "," if "," in line else ("\t" if "\t" in line else " ")
                    parts = [p.strip() for p in line.split(delim) if p.strip()]
                    try:
                        nums = [float(p) for p in parts]
                        if len(nums) >= 12:
                            dev_time = int(nums[0])
                            fsr_vals = [int(nums[i]) for i in range(1, 9)]
                            accel_vals = [float(nums[9]), float(nums[10]), float(nums[11])]
                            update_telemetry(fsr_vals, accel_vals, dev_time)
                            continue
                        elif len(nums) == 8:
                            fsr_vals = [int(v) for v in nums]
                            update_telemetry(fsr_vals, current_accel, int(time.time() * 1000))
                            continue
                        elif len(nums) == 9:
                            fsr_vals = [int(v) for v in nums[1:]]
                            update_telemetry(fsr_vals, current_accel, int(time.time() * 1000))
                            continue
                    except ValueError:
                        pass

                # Format B: Key-Value text lines (e.g. "Acceleration X: 0.00 g", "FSR1: 2048", etc.)
                line_lower = line.lower()
                parsed_any = False

                if "acceleration x:" in line_lower:
                    try:
                        val = float(line.split(":")[1].replace("g", "").replace("m/s2", "").strip())
                        current_accel[0] = round(val * 9.80665 if "g" in line_lower else val, 2)
                        parsed_any = True
                    except Exception: pass
                elif "acceleration y:" in line_lower:
                    try:
                        val = float(line.split(":")[1].replace("g", "").replace("m/s2", "").strip())
                        current_accel[1] = round(val * 9.80665 if "g" in line_lower else val, 2)
                        parsed_any = True
                    except Exception: pass
                elif "acceleration z:" in line_lower:
                    try:
                        val = float(line.split(":")[1].replace("g", "").replace("m/s2", "").strip())
                        current_accel[2] = round(val * 9.80665 if "g" in line_lower else val, 2)
                        parsed_any = True
                    except Exception: pass
                elif "fsr" in line_lower or "sensor" in line_lower or "analog" in line_lower:
                    import re
                    # Look for pattern like FSR2: 1200 or FSR[2]=1200
                    matches = re.findall(r"(?:fsr|sensor|pin|a)?\s*\[?(\d+)\]?\s*[:=]\s*(\d+)", line_lower)
                    for m in matches:
                        idx = int(m[0])
                        val = int(m[1])
                        # Map index 1-8 or 2-9 to 0-7
                        slot = idx - 1 if idx in range(1, 9) else (idx - 2 if idx in range(2, 10) else -1)
                        if 0 <= slot < 8:
                            current_fsr[slot] = val
                            parsed_any = True

                if parsed_any:
                    update_telemetry(current_fsr, current_accel, int(time.time() * 1000))
                    continue

        except (serial.SerialException, PermissionError, OSError) as e:
            err_str = str(e)
            is_locked = "Access is denied" in err_str or "PermissionError" in err_str
            with state_lock:
                telemetry_state["connected"] = False
                telemetry_state["status"] = "PORT_LOCKED" if is_locked else "DISCONNECTED"
                if is_locked:
                    telemetry_state["error_message"] = f"{target_port} is busy. Close Arduino Serial Monitor!"
                else:
                    telemetry_state["error_message"] = f"Serial error on {target_port}: {err_str}"
            time.sleep(2.0)

        except Exception as unhandled:
            time.sleep(1.0)

        finally:
            if ser:
                try:
                    ser.close()
                except Exception:
                    pass
            active_serial = None


# ============================================================
# FLASK ROUTING & REST ENDPOINTS
# ============================================================
@app.route("/")
def index():
    """Serves the main single-page dashboard."""
    return render_template("index.html")


@app.route("/data")
def get_sensor_data():
    """Returns live telemetry readings from USB serial."""
    with state_lock:
        is_fresh = (time.time() - telemetry_state["last_update"]) < 2.5
        effective_connected = telemetry_state["connected"] and is_fresh
        
        response_payload = {
            "connected": effective_connected,
            "status": "CONNECTED" if effective_connected else telemetry_state["status"],
            "transport": "USB_SERIAL" if effective_connected else "DISCONNECTED",
            "port": telemetry_state["port"],
            "selected_port": telemetry_state["selected_port"],
            "packet_rate_hz": telemetry_state["packet_rate_hz"] if effective_connected else 0,
            "latency_ms": telemetry_state["latency_ms"] if effective_connected else 0,
            "error_message": telemetry_state["error_message"],
            "fsr": telemetry_state["fsr"] if effective_connected else [0] * 8,
            "accel": telemetry_state["accel"] if effective_connected else [0.0, 0.0, 9.81],
            "baselines": telemetry_state["baselines"],
            "timestamp": telemetry_state["last_update"]
        }
    return jsonify(response_payload)


@app.route("/ports")
def list_ports():
    """Returns list of detected COM ports."""
    return jsonify({"ports": get_available_ports()})


@app.route("/set_port", methods=["POST"])
def set_port():
    """Switches active serial COM port."""
    global active_serial
    try:
        data = request.get_json(force=True)
        new_port = data.get("port")
        if new_port:
            with state_lock:
                telemetry_state["selected_port"] = new_port
                telemetry_state["port"] = new_port
            serial_reconnect_flag.set()
            return jsonify({"status": "success", "port": new_port})
        return jsonify({"status": "error", "message": "No port provided"}), 400
    except Exception as e:
        return jsonify({"status": "error", "message": str(e)}), 500


@app.route("/calibrate/zero", methods=["POST"])
def calibrate_zero():
    """Stores zero-offset baselines for all 8 FSR sensors."""
    try:
        data = request.get_json(force=True)
        baselines = data.get("baselines", [])
        if isinstance(baselines, list) and len(baselines) == 8:
            with state_lock:
                telemetry_state["baselines"] = [int(v) for v in baselines]
            print(f"[CALIBRATION] Baseline zero stored: {telemetry_state['baselines']}")
            return jsonify({"status": "success", "baselines": telemetry_state["baselines"]})
        return jsonify({"status": "error", "message": "Invalid baseline array length"}), 400
    except Exception as e:
        return jsonify({"status": "error", "message": str(e)}), 500


@app.route("/calibrate/reset", methods=["POST"])
def reset_calibration():
    """Resets zero-offset baselines to 0."""
    with state_lock:
        telemetry_state["baselines"] = [0] * 8
    print("[CALIBRATION] Baselines reset to 0.")
    return jsonify({"status": "success", "baselines": telemetry_state["baselines"]})


# ============================================================
# MAIN ENTRYPOINT
# ============================================================
if __name__ == "__main__":
    print("\n" + "=" * 65)
    print("  SMART INSOLE — 8-FSR DUAL-MODE PLANTAR PRESSURE SYSTEM")
    print("  Supported: USB Wired (Auto-Detect) + Bluetooth BLE (Direct Web)")
    print("=" * 65)
    print(f"  Web Dashboard: http://{HOST}:{PORT}")
    print("=" * 65 + "\n")

    # Start Serial Telemetry Worker in background
    serial_thread = threading.Thread(target=serial_reader_thread, daemon=True)
    serial_thread.start()

    app.run(
        host=HOST,
        port=PORT,
        debug=False,
        threaded=True
    )