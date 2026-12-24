/**
 * SMART INSOLE — DUAL-MODE CONTROLLER & TELEMETRY CLIENT
 * Seamlessly supports both Web Bluetooth (BLE) and USB Serial (COM port)
 * Pure Live Hardware Telemetry Engine (40 Hz)
 */

document.addEventListener("DOMContentLoaded", () => {
  // 1. Initialize State & Configurations
  const config = window.SMART_INSOLE_CONFIG;
  const heatmap = new RightFootHeatmap("heatmapCanvas", config);

  const state = {
    connected: false,
    transport: "DISCONNECTED", // "BLUETOOTH_BLE", "USB_SERIAL", "DISCONNECTED"
    
    // Telemetry buffers
    rawAdc: new Array(8).fill(0),
    baselines: new Array(8).fill(0),
    correctedAdc: new Array(8).fill(0),
    intensities: new Array(8).fill(0.0),
    accel: [0.0, 0.0, 9.81],
    
    // Metrics
    fpsTimestamps: [],
    currentHz: 0,
    latencyMs: 2.0,
    
    isCalibrating: false,
    autoBaselineInitialized: false,
    calibrationSamples: [],
    
    peakSensor: null,
    peakIntensity: 0.0,
    selectedPort: "",
    
    // BLE State
    bleDevice: null,
    bleCharacteristic: null
  };

  // Load cached baselines
  try {
    const savedBaselines = localStorage.getItem("smart_insole_baselines");
    if (savedBaselines) {
      const parsed = JSON.parse(savedBaselines);
      if (Array.isArray(parsed) && parsed.length === 8 && parsed.some(v => v > 0)) {
        state.baselines = parsed;
        state.autoBaselineInitialized = true;
      }
    }
  } catch (e) {}

  // 2. DOM Elements
  const elStatusBadge = document.getElementById("statusBadge");
  const elStatusText = document.getElementById("statusText");
  const elPortSelect = document.getElementById("portSelect");
  const elBtnRefreshPorts = document.getElementById("btnRefreshPorts");
  const elBtnConnectBle = document.getElementById("btnConnectBle");
  const elDiagBanner = document.getElementById("diagnosticBanner");
  const elDiagMsg = document.getElementById("diagnosticMsg");
  const elBtnDismissDiag = document.getElementById("btnDismissDiag");

  const elBtnCalibrate = document.getElementById("btnCalibrate");
  const elBtnResetCal = document.getElementById("btnResetCal");
  const elCalStatusText = document.getElementById("calStatusText");
  
  const elPeakVal = document.getElementById("peakVal");
  const elPeakSensor = document.getElementById("peakSensor");
  const elPeakRegion = document.getElementById("peakRegion");
  const elActiveCount = document.getElementById("activeCount");
  const elStreamHz = document.getElementById("streamHz");
  const elLatencySub = document.getElementById("latencySub");
  const elTransportVal = document.getElementById("transportVal");
  
  const elAccelX = document.getElementById("accelX");
  const elAccelY = document.getElementById("accelY");
  const elAccelZ = document.getElementById("accelZ");
  const elAccelXG = document.getElementById("accelXG");
  const elAccelYG = document.getElementById("accelYG");
  const elAccelZG = document.getElementById("accelZG");
  const elDirX = document.getElementById("dirX");
  const elDirY = document.getElementById("dirY");
  const elDirZ = document.getElementById("dirZ");
  const elValPitch = document.getElementById("valPitch");
  const elLabelPitch = document.getElementById("labelPitch");
  const elValRoll = document.getElementById("valRoll");
  const elLabelRoll = document.getElementById("labelRoll");
  const elValTotalG = document.getElementById("valTotalG");
  const elLabelTotalG = document.getElementById("labelTotalG");
  const elMotionStateTag = document.getElementById("motionStateTag");
  const elBarX = document.getElementById("barAccelX");
  const elBarY = document.getElementById("barAccelY");
  const elBarZ = document.getElementById("barAccelZ");
  
  const elTooltip = document.getElementById("sensorTooltip");
  const elTtName = document.getElementById("ttName");
  const elTtPin = document.getElementById("ttPin");
  const elTtRegion = document.getElementById("ttRegion");
  const elTtRaw = document.getElementById("ttRaw");
  const elTtCorrected = document.getElementById("ttCorrected");
  const elTtIntensity = document.getElementById("ttIntensity");

  // 3. Build 8 FSR Sensor Telemetry Cards
  const elSensorGrid = document.getElementById("sensorGrid");
  elSensorGrid.innerHTML = "";

  const sensorCards = config.sensors.map((s) => {
    const card = document.createElement("div");
    card.className = "sensor-card";
    card.id = `sensor-card-${s.id}`;
    card.innerHTML = `
      <div class="sensor-header">
        <span class="sensor-name">
          <span style="display:inline-block; width:8px; height:8px; border-radius:50%; background:var(--color-blue);" id="dot-${s.id}"></span>
          ${s.name}
        </span>
        <span class="sensor-pin">GPIO ${s.gpio}</span>
      </div>
      <div class="sensor-region" title="${s.region}">${s.region}</div>
      <div class="sensor-val-row">
        <span class="sensor-val" id="val-${s.id}">0</span>
        <span class="sensor-pct" id="pct-${s.id}">0%</span>
      </div>
      <div class="sensor-progress">
        <div class="sensor-progress-fill" id="fill-${s.id}"></div>
      </div>
    `;
    elSensorGrid.appendChild(card);
    return {
      card,
      dot: card.querySelector(`#dot-${s.id}`),
      val: card.querySelector(`#val-${s.id}`),
      pct: card.querySelector(`#pct-${s.id}`),
      fill: card.querySelector(`#fill-${s.id}`)
    };
  });

  // 4. Sensor Marker Hover Interaction on Canvas
  heatmap.onSensorHover = (sensor) => {
    if (!sensor) {
      elTooltip.classList.remove("visible");
      return;
    }

    const idx = sensor.id - 1;
    const raw = state.rawAdc[idx] || 0;
    const corrected = state.correctedAdc[idx] || 0;
    const intensity = state.intensities[idx] || 0.0;

    elTtName.innerText = sensor.name;
    elTtPin.innerText = `GPIO ${sensor.gpio}`;
    elTtRegion.innerText = `${sensor.region} (${sensor.description})`;
    elTtRaw.innerText = `${raw} ADC`;
    elTtCorrected.innerText = `${corrected} ADC`;
    elTtIntensity.innerText = `${(intensity * 100).toFixed(1)}%`;

    elTooltip.classList.add("visible");
  };

  // ============================================================
  // 5. DIRECT WEB BLUETOOTH (BLE) PAIRING
  // ============================================================
  const BLE_SERVICE_UUID = "4fafc201-1fb5-459e-8fcc-c5c9c331914b";
  const BLE_CHAR_UUID = "beb5483e-36e1-4688-b7f5-ea07361b26a8";

  elBtnConnectBle.addEventListener("click", async () => {
    if (state.bleDevice && state.bleDevice.gatt && state.bleDevice.gatt.connected) {
      state.bleDevice.gatt.disconnect();
      return;
    }

    if (!navigator.bluetooth) {
      alert("Web Bluetooth is supported in Google Chrome or Microsoft Edge.\nAlternatively, plug in the USB cable for wired connection!");
      return;
    }

    try {
      let device;
      try {
        device = await navigator.bluetooth.requestDevice({
          filters: [
            { namePrefix: "SmartInsole" },
            { name: "SmartInsole_Right" }
          ],
          optionalServices: [BLE_SERVICE_UUID]
        });
      } catch (filterErr) {
        if (filterErr.name !== "AbortError" && filterErr.name !== "SecurityError") {
          // If name filter didn't show or was cancelled due to filtering, show all nearby BLE devices
          device = await navigator.bluetooth.requestDevice({
            acceptAllDevices: true,
            optionalServices: [BLE_SERVICE_UUID]
          });
        } else {
          throw filterErr;
        }
      }

      state.bleDevice = device;
      device.addEventListener("gattserverdisconnected", onBleDisconnected);

      elBtnConnectBle.innerHTML = `<span>⏳ Connecting...</span>`;
      const server = await device.gatt.connect();
      const service = await server.getPrimaryService(BLE_SERVICE_UUID);
      const characteristic = await service.getCharacteristic(BLE_CHAR_UUID);

      state.bleCharacteristic = characteristic;
      await characteristic.startNotifications();
      characteristic.addEventListener("characteristicvaluechanged", handleBleNotification);

      elBtnConnectBle.innerHTML = `<span>🟢 Disconnect BLE</span>`;
      elBtnConnectBle.style.background = "linear-gradient(135deg, #10b981, #059669)";
      updateConnectionStatus("connected", "CONNECTED (BLUETOOTH BLE)");
      state.transport = "BLUETOOTH_BLE";
      state.connected = true;
      elDiagBanner.style.display = "none";
    } catch (err) {
      console.warn("BLE Pairing error/cancelled:", err);
      elBtnConnectBle.innerHTML = `<span>🔵 Connect BLE</span>`;
      elBtnConnectBle.style.background = "linear-gradient(135deg, #2563eb, #7c3aed)";
    }
  });

  function onBleDisconnected() {
    elBtnConnectBle.innerHTML = `<span>🔵 Connect BLE</span>`;
    elBtnConnectBle.style.background = "linear-gradient(135deg, #2563eb, #7c3aed)";
    state.bleCharacteristic = null;
    state.bleDevice = null;
    state.connected = false;
    state.transport = "DISCONNECTED";
    updateConnectionStatus("disconnected", "BLE DISCONNECTED");
  }

  function handleBleNotification(event) {
    const value = event.target.value;
    const decoder = new TextDecoder("utf-8");
    const payload = decoder.decode(value).trim();
    if (!payload) return;

    const parts = payload.split(",");
    if (parts.length >= 12) {
      try {
        const fsr = parts.slice(1, 9).map((v) => parseInt(v, 10));
        const accel = parts.slice(9, 12).map((v) => parseFloat(v));
        state.transport = "BLUETOOTH_BLE";
        processSensorData(fsr, accel, "BLUETOOTH BLE");
      } catch (e) {}
    }
  }

  // ============================================================
  // 6. USB SERIAL PORT MANAGEMENT
  // ============================================================
  async function refreshPortList() {
    try {
      const res = await fetch("/ports");
      const data = await res.json();
      const currentVal = elPortSelect.value;
      elPortSelect.innerHTML = "";

      if (!data.ports || data.ports.length === 0) {
        elPortSelect.innerHTML = `<option value="">No COM Ports</option>`;
        return;
      }

      let hasSelected = false;
      data.ports.forEach((p, idx) => {
        const opt = document.createElement("option");
        opt.value = p.device;
        opt.innerText = `${p.device} (${p.description})`;
        if (p.device === currentVal || p.device === state.selectedPort || (!hasSelected && idx === 0)) {
          opt.selected = true;
          hasSelected = true;
          state.selectedPort = p.device;
        }
        elPortSelect.appendChild(opt);
      });
    } catch (e) {}
  }

  elPortSelect.addEventListener("change", async () => {
    const selected = elPortSelect.value;
    if (!selected) return;
    state.selectedPort = selected;
    try {
      await fetch("/set_port", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ port: selected })
      });
      updateConnectionStatus("connecting", `CONNECTING TO ${selected}...`);
    } catch (e) {}
  });

  elBtnRefreshPorts.addEventListener("click", refreshPortList);
  if (elBtnDismissDiag) {
    elBtnDismissDiag.addEventListener("click", () => {
      elDiagBanner.style.display = "none";
    });
  }
  refreshPortList();

  // ============================================================
  // 7. ZERO CALIBRATION WORKFLOW
  // ============================================================
  elBtnCalibrate.addEventListener("click", () => {
    if (state.isCalibrating) return;

    state.isCalibrating = true;
    state.calibrationSamples = [];
    elBtnCalibrate.disabled = true;
    elBtnCalibrate.innerHTML = `⏳ Calibrating...`;
    elCalStatusText.innerText = "Keep foot off insole. Sampling baseline...";
    elCalStatusText.style.color = "#facc15";

    let sampleCount = 0;
    const maxSamples = 25;

    const calInterval = setInterval(() => {
      state.calibrationSamples.push([...state.rawAdc]);
      sampleCount++;
      elCalStatusText.innerText = `Sampling resting baseline... (${Math.round((sampleCount / maxSamples) * 100)}%)`;

      if (sampleCount >= maxSamples) {
        clearInterval(calInterval);
        finishCalibration();
      }
    }, 60);
  });

  function finishCalibration() {
    const numSensors = 8;
    const averages = new Array(numSensors).fill(0);

    state.calibrationSamples.forEach((sample) => {
      for (let i = 0; i < numSensors; i++) {
        averages[i] += sample[i] || 0;
      }
    });

    for (let i = 0; i < numSensors; i++) {
      state.baselines[i] = Math.round(averages[i] / state.calibrationSamples.length);
    }

    try {
      localStorage.setItem("smart_insole_baselines", JSON.stringify(state.baselines));
    } catch (e) {}

    fetch("/calibrate/zero", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ baselines: state.baselines })
    }).catch(() => {});

    state.isCalibrating = false;
    state.autoBaselineInitialized = true;
    elBtnCalibrate.disabled = false;
    elBtnCalibrate.innerHTML = `⚡ Calibrate Zero`;
    elCalStatusText.innerText = `✓ Zero Calibrated! Baselines: [${state.baselines.join(", ")}]`;
    elCalStatusText.style.color = "#4ade80";
  }

  elBtnResetCal.addEventListener("click", () => {
    state.baselines = new Array(8).fill(0);
    state.autoBaselineInitialized = false;
    try {
      localStorage.removeItem("smart_insole_baselines");
    } catch (e) {}
    fetch("/calibrate/reset", { method: "POST" }).catch(() => {});
    elCalStatusText.innerText = "Calibration reset to 0 ADC.";
    elCalStatusText.style.color = "var(--text-muted)";
  });

  function updateConnectionStatus(mode, text) {
    elStatusBadge.className = `status-badge ${mode}`;
    elStatusText.innerText = text;
  }

  // ============================================================
  // 8. TELEMETRY INGESTION PIPELINE (LIVE HARDWARE)
  // ============================================================
  async function fetchLiveTelemetry() {
    if (state.transport === "BLUETOOTH_BLE" && state.bleDevice && state.bleDevice.gatt && state.bleDevice.gatt.connected) {
      return;
    }

    try {
      const res = await fetch("/data");
      if (!res.ok) throw new Error("HTTP error " + res.status);
      const data = await res.json();

      if (data.connected) {
        updateConnectionStatus("connected", `CONNECTED (SERIAL: ${data.port || "COM3"})`);
        elDiagBanner.style.display = "none";
        state.transport = "USB_SERIAL";
        state.latencyMs = data.latency_ms || 2.0;
      } else if (data.status === "PORT_LOCKED") {
        updateConnectionStatus("disconnected", `PORT ${data.port || "COM3"} LOCKED`);
        elDiagMsg.innerText = data.error_message || "Port is busy. Close other serial programs!";
        elDiagBanner.style.display = "flex";
      } else {
        elDiagBanner.style.display = "none";
        updateConnectionStatus("disconnected", "SEARCHING (BLE OR USB)...");
      }

      processSensorData(
        data.fsr || new Array(8).fill(0),
        data.accel || [0, 0, 9.81],
        data.connected ? `USB Serial (${data.port || "COM5"})` : "BLE / USB"
      );
    } catch (err) {
      updateConnectionStatus("disconnected", "LOCAL SERVER READY");
    }
  }

  function processSensorData(rawValues, accelValues, transportLabel) {
    const now = performance.now();
    state.rawAdc = rawValues;
    state.accel = accelValues;

    // Automatic initial resting baseline capture if uncalibrated
    if (!state.autoBaselineInitialized && rawValues.some((v) => v > 0)) {
      state.baselines = [...rawValues];
      state.autoBaselineInitialized = true;
      try {
        localStorage.setItem("smart_insole_baselines", JSON.stringify(state.baselines));
      } catch (e) {}
      elCalStatusText.innerText = `Auto-zeroed baseline offsets. Click Calibrate to re-zero.`;
      elCalStatusText.style.color = "#38bdf8";
    }

    // Track frame rate (Hz)
    state.fpsTimestamps.push(now);
    state.fpsTimestamps = state.fpsTimestamps.filter((t) => (now - t) <= 1000);
    state.currentHz = state.fpsTimestamps.length;

    let peakIdx = 0;
    let maxVal = -1;
    let activeSensors = 0;

    for (let i = 0; i < 8; i++) {
      const raw = rawValues[i] || 0;
      const baseline = state.baselines[i] || 0;
      
      let corrected = Math.max(0, raw - baseline);

      // Deadband noise gate: suppress tiny resting noise under 40 ADC
      if (corrected < 40) {
        corrected = 0;
      }
      state.correctedAdc[i] = corrected;

      const dynamicRange = Math.max(100, config.specification.adcMax - baseline);
      let intensity = Math.min(1.0, Math.max(0.0, corrected / dynamicRange));

      // Suppress intensities under 3%
      if (intensity < 0.03) {
        intensity = 0.0;
      }
      state.intensities[i] = intensity;

      if (intensity > 0.05) activeSensors++;

      if (corrected > maxVal) {
        maxVal = corrected;
        peakIdx = i;
      }

      const cardRef = sensorCards[i];
      if (cardRef) {
        const pct = Math.round(intensity * 100);
        cardRef.val.innerText = `${raw}`;
        cardRef.pct.innerText = `${pct}%`;
        cardRef.fill.style.width = `${pct}%`;

        const lutIdx = Math.floor(intensity * 255) * 4;
        const color = `rgb(${heatmap.colorLUT[lutIdx]}, ${heatmap.colorLUT[lutIdx + 1]}, ${heatmap.colorLUT[lutIdx + 2]})`;
        cardRef.fill.style.backgroundColor = color;
        cardRef.dot.style.backgroundColor = color;

        if (intensity > 0.6) {
          cardRef.card.classList.add("peak");
        } else {
          cardRef.card.classList.remove("peak");
        }
      }
    }

    const peakSensorObj = config.sensors[peakIdx];
    state.peakSensor = peakSensorObj;
    state.peakIntensity = state.intensities[peakIdx] || 0.0;

    if (maxVal > 50 && state.peakIntensity > 0.03) {
      elPeakVal.innerText = `${maxVal} ADC`;
      elPeakSensor.innerText = `${peakSensorObj.name} (${Math.round(state.peakIntensity * 100)}%)`;
      elPeakRegion.innerText = peakSensorObj.region;
    } else {
      elPeakVal.innerText = "0 ADC";
      elPeakSensor.innerText = "Resting / Zero";
      elPeakRegion.innerText = "Plantar Unloaded";
    }

    elActiveCount.innerText = `${activeSensors} / 8 Active`;
    elStreamHz.innerText = `${state.currentHz} Hz`;
    elLatencySub.innerText = `Latency: < ${state.latencyMs.toFixed(0)} ms`;
    elTransportVal.innerText = transportLabel || state.transport;

    if (accelValues && accelValues.length >= 3) {
      const ax = accelValues[0];
      const ay = accelValues[1];
      const az = accelValues[2];

      elAccelX.innerText = ax.toFixed(2);
      elAccelY.innerText = ay.toFixed(2);
      elAccelZ.innerText = az.toFixed(2);

      const gx = ax / 9.80665;
      const gy = ay / 9.80665;
      const gz = az / 9.80665;

      if (elAccelXG) elAccelXG.innerText = `${gx >= 0 ? "+" : ""}${gx.toFixed(2)} g`;
      if (elAccelYG) elAccelYG.innerText = `${gy >= 0 ? "+" : ""}${gy.toFixed(2)} g`;
      if (elAccelZG) elAccelZG.innerText = `${gz >= 0 ? "+" : ""}${gz.toFixed(2)} g`;

      // Direction Indicators
      if (elDirX) elDirX.innerText = ax > 1.8 ? "Lateral Tilt (Right ➔)" : (ax < -1.8 ? "Medial Tilt (Left ⬅)" : "Neutral");
      if (elDirY) elDirY.innerText = ay > 1.8 ? "Dorsiflexion (Toe Up ⬆)" : (ay < -1.8 ? "Plantarflexion (Toe Down ⬇)" : "Neutral");
      if (elDirZ) elDirZ.innerText = az > 13.0 ? "Impact / Hard Step" : (az < 6.0 ? "Lift / Swing Phase" : "1.0g Gravity");

      // Calculate Pitch & Roll Angles (degrees)
      const pitchDeg = Math.atan2(-ay, Math.sqrt(ax * ax + az * az)) * (180 / Math.PI);
      const rollDeg = Math.atan2(ax, az) * (180 / Math.PI);
      const totalG = Math.sqrt(ax * ax + ay * ay + az * az) / 9.80665;

      if (elValPitch) elValPitch.innerText = `${pitchDeg >= 0 ? "+" : ""}${pitchDeg.toFixed(1)}°`;
      if (elLabelPitch) elLabelPitch.innerText = pitchDeg > 8 ? "Toe Tilted Up" : (pitchDeg < -8 ? "Toe Tilted Down" : "Level Foot");

      if (elValRoll) elValRoll.innerText = `${rollDeg >= 0 ? "+" : ""}${rollDeg.toFixed(1)}°`;
      if (elLabelRoll) elLabelRoll.innerText = rollDeg > 8 ? "Eversion (Outward)" : (rollDeg < -8 ? "Inversion (Inward)" : "Neutral");

      if (elValTotalG) elValTotalG.innerText = `${totalG.toFixed(2)} g`;
      if (elLabelTotalG) elLabelTotalG.innerText = totalG > 1.4 ? "High Dynamic Load" : (totalG < 0.7 ? "Low Gravity / Flight" : "Normal Stance");

      // Intelligent Motion / Gait State Tag
      if (elMotionStateTag) {
        if (totalG > 1.5) {
          elMotionStateTag.innerText = "Dynamic Impact";
          elMotionStateTag.style.color = "#ef4444";
        } else if (pitchDeg < -12) {
          elMotionStateTag.innerText = "Toe-Off Phase";
          elMotionStateTag.style.color = "#facc15";
        } else if (pitchDeg > 12) {
          elMotionStateTag.innerText = "Heel Strike Phase";
          elMotionStateTag.style.color = "#38bdf8";
        } else if (activeSensors > 0) {
          elMotionStateTag.innerText = "Midstance Loading";
          elMotionStateTag.style.color = "#4ade80";
        } else {
          elMotionStateTag.innerText = "Stance / Resting";
          elMotionStateTag.style.color = "var(--text-muted)";
        }
      }

      const clampPct = (val) => Math.min(50, Math.max(-50, (val / 20) * 50));
      const px = clampPct(ax);
      const py = clampPct(ay);
      const pz = clampPct(az - 9.81);

      elBarX.style.width = `${Math.abs(px)}%`;
      elBarX.style.transform = px < 0 ? "scaleX(-1)" : "scaleX(1)";
      
      elBarY.style.width = `${Math.abs(py)}%`;
      elBarY.style.transform = py < 0 ? "scaleX(-1)" : "scaleX(1)";
      
      elBarZ.style.width = `${Math.abs(pz)}%`;
      elBarZ.style.transform = pz < 0 ? "scaleX(-1)" : "scaleX(1)";
    }

    heatmap.updateData(state.rawAdc, state.correctedAdc, state.intensities);
  }

  setInterval(fetchLiveTelemetry, 30);
  fetchLiveTelemetry();
});
