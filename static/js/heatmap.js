/**
 * SMART INSOLE - IDW HEATMAP & FOOT MASK RENDERING ENGINE
 * Canvas-based real-time 2D spatial interpolation & anatomical visualization
 */

class RightFootHeatmap {
  constructor(canvasId, config) {
    this.canvas = document.getElementById(canvasId);
    this.ctx = this.canvas.getContext("2d", { willReadFrequently: true });
    this.config = config || window.SMART_INSOLE_CONFIG;
    
    // Internal state
    this.intensities = new Array(8).fill(0.0);
    this.rawAdc = new Array(8).fill(0);
    this.correctedAdc = new Array(8).fill(0);
    this.smoothedIntensities = new Array(8).fill(0.0);
    
    // Interaction state
    this.hoveredSensor = null;
    this.onSensorHover = null;
    
    // Geometry bounds
    this.padding = { top: 40, bottom: 45, left: 35, right: 35 };
    this.footRect = { x: 0, y: 0, width: 0, height: 0 };
    
    // Pre-calculate 256-color gradient LUT for high-performance rendering
    this.colorLUT = this.createColorLUT();
    
    // Offscreen buffer for fast pixel rendering
    this.offscreenCanvas = document.createElement("canvas");
    this.offscreenCtx = this.offscreenCanvas.getContext("2d");
    
    this.initEventListeners();
    this.resize();
  }

  /**
   * Generates a 256-step continuous RGB Color Look-Up Table
   * Gradient: Blue (0.0) -> Cyan (0.25) -> Green (0.50) -> Yellow (0.75) -> Red (1.0)
   */
  createColorLUT() {
    const lut = new Uint8ClampedArray(256 * 4);
    
    // Control color stops [position, r, g, b]
    const stops = [
      { pos: 0.00, r: 25,  g: 65,  b: 190 }, // Resting Deep Blue
      { pos: 0.20, r: 0,   g: 175, b: 235 }, // Cyan
      { pos: 0.45, r: 34,  g: 197, b: 94  }, // Green
      { pos: 0.70, r: 245, g: 190, b: 15  }, // Warm Yellow
      { pos: 1.00, r: 239, g: 50,  b: 50  }  // Peak Red
    ];

    for (let i = 0; i < 256; i++) {
      const t = i / 255.0;
      let c1 = stops[0], c2 = stops[stops.length - 1];
      
      for (let s = 0; s < stops.length - 1; s++) {
        if (t >= stops[s].pos && t <= stops[s + 1].pos) {
          c1 = stops[s];
          c2 = stops[s + 1];
          break;
        }
      }
      
      const localT = (t - c1.pos) / (c2.pos - c1.pos || 1);
      const r = Math.round(c1.r + (c2.r - c1.r) * localT);
      const g = Math.round(c1.g + (c2.g - c1.g) * localT);
      const b = Math.round(c1.b + (c2.b - c1.b) * localT);
      
      const idx = i * 4;
      lut[idx]     = r;
      lut[idx + 1] = g;
      lut[idx + 2] = b;
      lut[idx + 3] = 255; // Alpha
    }
    return lut;
  }

  resize() {
    const dpr = window.devicePixelRatio || 1;
    const rect = this.canvas.getBoundingClientRect();
    
    // Set actual canvas resolution matching CSS size
    this.width = rect.width;
    this.height = rect.height;
    
    this.canvas.width = this.width * dpr;
    this.canvas.height = this.height * dpr;
    this.ctx.scale(dpr, dpr);
    
    // Compute foot layout inside canvas
    this.footRect.x = this.padding.left;
    this.footRect.y = this.padding.top;
    this.footRect.width = this.width - this.padding.left - this.padding.right;
    this.footRect.height = this.height - this.padding.top - this.padding.bottom;
    
    // Resize offscreen canvas for IDW grid
    const gridRes = this.config.heatmap.gridResolution || 5;
    this.gridW = Math.ceil(this.footRect.width / gridRes);
    this.gridH = Math.ceil(this.footRect.height / gridRes);
    this.offscreenCanvas.width = this.gridW;
    this.offscreenCanvas.height = this.gridH;
    
    this.render();
  }

  initEventListeners() {
    window.addEventListener("resize", () => this.resize());
    
    this.canvas.addEventListener("mousemove", (e) => {
      const rect = this.canvas.getBoundingClientRect();
      const mouseX = e.clientX - rect.left;
      const mouseY = e.clientY - rect.top;
      
      let found = null;
      for (const sensor of this.config.sensors) {
        const pt = this.normalizedToCanvas(sensor.x, sensor.y);
        const dist = Math.hypot(mouseX - pt.x, mouseY - pt.y);
        if (dist <= 22) { // 22px hit radius
          found = sensor;
          break;
        }
      }
      
      if (this.hoveredSensor !== found) {
        this.hoveredSensor = found;
        this.canvas.style.cursor = found ? "pointer" : "default";
        if (this.onSensorHover) {
          this.onSensorHover(found);
        }
        this.render();
      }
    });

    this.canvas.addEventListener("mouseleave", () => {
      if (this.hoveredSensor) {
        this.hoveredSensor = null;
        this.canvas.style.cursor = "default";
        if (this.onSensorHover) this.onSensorHover(null);
        this.render();
      }
    });
  }

  /**
   * Convert normalized foot coordinates [0..1, 0..1] to canvas pixel (x, y)
   * Normalized: X=0 Medial, X=1 Lateral; Y=0 Heel (Bottom), Y=1 Toe (Top)
   */
  normalizedToCanvas(normX, normY) {
    const x = this.footRect.x + normX * this.footRect.width;
    const y = this.footRect.y + (1.0 - normY) * this.footRect.height;
    return { x, y };
  }

  /**
   * Convert canvas pixel coordinates to normalized foot coordinates
   */
  canvasToNormalized(canvasX, canvasY) {
    const normX = (canvasX - this.footRect.x) / this.footRect.width;
    const normY = 1.0 - (canvasY - this.footRect.y) / this.footRect.height;
    return { normX, normY };
  }

  /**
   * Update sensor values from telemetry pipeline
   * @param {Array<number>} raw - Raw 12-bit ADC readings (0-4095)
   * @param {Array<number>} corrected - Baseline-corrected readings
   * @param {Array<number>} intensities - Normalized intensities [0.0 - 1.0]
   */
  updateData(raw, corrected, intensities) {
    this.rawAdc = raw;
    this.correctedAdc = corrected;
    this.intensities = intensities;

    // Apply exponential smoothing for buttery fluid heatmap transitions
    const alpha = this.config.heatmap.smoothingAlpha || 0.25;
    for (let i = 0; i < 8; i++) {
      const target = intensities[i] || 0.0;
      this.smoothedIntensities[i] += (target - this.smoothedIntensities[i]) * alpha;
    }

    this.render();
  }

  /**
   * Create right-foot clipping path on the active canvas context
   */
  drawFootPath(ctx) {
    const outline = this.config.footOutline;
    if (!outline || outline.length < 3) return;

    ctx.beginPath();
    const firstPt = this.normalizedToCanvas(outline[0].x, outline[0].y);
    ctx.moveTo(firstPt.x, firstPt.y);

    // Smooth spline connecting outline points
    for (let i = 0; i < outline.length; i++) {
      const p0 = this.normalizedToCanvas(outline[(i - 1 + outline.length) % outline.length].x, outline[(i - 1 + outline.length) % outline.length].y);
      const p1 = this.normalizedToCanvas(outline[i].x, outline[i].y);
      const p2 = this.normalizedToCanvas(outline[(i + 1) % outline.length].x, outline[(i + 1) % outline.length].y);
      const p3 = this.normalizedToCanvas(outline[(i + 2) % outline.length].x, outline[(i + 2) % outline.length].y);

      const cp1x = p1.x + (p2.x - p0.x) / 6;
      const cp1y = p1.y + (p2.y - p0.y) / 6;
      const cp2x = p2.x - (p3.x - p1.x) / 6;
      const cp2y = p2.y - (p3.y - p1.y) / 6;

      ctx.bezierCurveTo(cp1x, cp1y, cp2x, cp2y, p2.x, p2.y);
    }
    ctx.closePath();
  }

  /**
   * Computes IDW (Inverse Distance Weighting) on the offscreen grid buffer
   */
  computeIDW() {
    if (!this.gridW || !this.gridH) return;

    const imgData = this.offscreenCtx.createImageData(this.gridW, this.gridH);
    const data = imgData.data;
    const power = this.config.heatmap.idwPower || 2.5;
    const sensors = this.config.sensors;
    const epsilon = 0.0001;

    let ptr = 0;
    for (let gy = 0; gy < this.gridH; gy++) {
      // Normalized Y in [0, 1] (0 at bottom, 1 at top)
      const normY = 1.0 - (gy / (this.gridH - 1));
      
      for (let gx = 0; gx < this.gridW; gx++) {
        // Normalized X in [0, 1]
        const normX = gx / (this.gridW - 1);

        let weightedSum = 0;
        let totalWeight = 0;
        let maxDirectContribution = 0;

        for (let i = 0; i < sensors.length; i++) {
          const s = sensors[i];
          const val = this.smoothedIntensities[i] || 0.0;
          
          // Euclidean distance in normalized foot coordinates (scaled by aspect ratio ~ 1 : 2.5)
          const dx = normX - s.x;
          const dy = (normY - s.y) * 1.5; // Account for elongated insole shape
          const dist = Math.sqrt(dx * dx + dy * dy);
          
          const radius = s.influenceRadius || 0.20;
          
          // Gaussian attenuation + IDW weighting
          const spatialFalloff = Math.exp(- (dist * dist) / (2 * radius * radius));
          const w = (1.0 / Math.pow(dist + epsilon, power)) * spatialFalloff;
          
          weightedSum += w * val;
          totalWeight += w;

          // Localized direct contribution for sharp peaks
          const directInfluence = Math.max(0, 1 - (dist / (radius * 1.3))) * val;
          if (directInfluence > maxDirectContribution) {
            maxDirectContribution = directInfluence;
          }
        }

        let interpValue = totalWeight > 0 ? (weightedSum / totalWeight) : 0;
        // Blend IDW with direct peak influence for anatomical clarity
        interpValue = Math.max(interpValue, maxDirectContribution);
        
        // Clamp to [0, 1]
        interpValue = Math.max(0.0, Math.min(1.0, interpValue));

        // Map to 256 LUT index
        const lutIdx = Math.floor(interpValue * 255) * 4;
        data[ptr]     = this.colorLUT[lutIdx];
        data[ptr + 1] = this.colorLUT[lutIdx + 1];
        data[ptr + 2] = this.colorLUT[lutIdx + 2];
        data[ptr + 3] = 255;
        ptr += 4;
      }
    }

    this.offscreenCtx.putImageData(imgData, 0, 0);
  }

  /**
   * Main Render Routine
   */
  render() {
    const ctx = this.ctx;
    const w = this.width;
    const h = this.height;
    
    ctx.clearRect(0, 0, w, h);

    // 1. Draw subtle background coordinate grid
    this.drawBackgroundGrid(ctx, w, h);

    // 2. Compute IDW on offscreen canvas
    this.computeIDW();

    // 3. Render Heatmap CLIPPED strictly inside Right Foot Outline
    ctx.save();
    this.drawFootPath(ctx);
    ctx.clip(); // Mask applied!

    // Draw interpolated buffer scaled to fit foot rectangle with bilinear smoothing
    ctx.imageSmoothingEnabled = true;
    ctx.imageSmoothingQuality = "high";
    ctx.drawImage(
      this.offscreenCanvas,
      this.footRect.x,
      this.footRect.y,
      this.footRect.width,
      this.footRect.height
    );

    // Inner contour shade for 3D insole depth
    ctx.strokeStyle = "rgba(0, 0, 0, 0.35)";
    ctx.lineWidth = 4;
    ctx.stroke();

    ctx.restore();

    // 4. Draw Insole Perimeter Outline with glowing boundary
    ctx.save();
    this.drawFootPath(ctx);
    ctx.strokeStyle = "rgba(100, 149, 237, 0.4)";
    ctx.lineWidth = 8;
    ctx.stroke(); // Soft outer ambient glow
    ctx.strokeStyle = "#94a3b8";
    ctx.lineWidth = 2.5;
    ctx.stroke(); // Crisp border
    ctx.restore();

    // 5. Draw Anatomical Region Partition Guidelines (dashed subtle lines)
    this.drawAnatomicalGuides(ctx);

    // 6. Draw 8 Physical FSR Sensor Markers & Telemetry Overlays
    this.drawSensorMarkers(ctx);

    // 7. Draw Orientation Markers & Landmark Badges (Toe, Heel, Medial, Lateral)
    this.drawLandmarks(ctx, w, h);
  }

  /**
   * Ambient background grid
   */
  drawBackgroundGrid(ctx, w, h) {
    ctx.save();
    ctx.strokeStyle = "rgba(255, 255, 255, 0.04)";
    ctx.lineWidth = 1;
    const step = 30;
    for (let x = 0; x < w; x += step) {
      ctx.beginPath();
      ctx.moveTo(x, 0);
      ctx.lineTo(x, h);
      ctx.stroke();
    }
    for (let y = 0; y < h; y += step) {
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(w, y);
      ctx.stroke();
    }
    ctx.restore();
  }

  /**
   * Anatomical guidelines across forefoot, midfoot, and hindfoot
   */
  drawAnatomicalGuides(ctx) {
    ctx.save();
    ctx.setLineDash([4, 4]);
    ctx.strokeStyle = "rgba(255, 255, 255, 0.15)";
    ctx.lineWidth = 1;

    // Boundary between Forefoot and Midfoot (~Y = 0.58)
    const yFore = this.footRect.y + (1.0 - 0.58) * this.footRect.height;
    ctx.beginPath();
    ctx.moveTo(this.footRect.x + this.footRect.width * 0.25, yFore);
    ctx.lineTo(this.footRect.x + this.footRect.width * 0.85, yFore);
    ctx.stroke();

    // Boundary between Midfoot and Hindfoot (~Y = 0.32)
    const yHind = this.footRect.y + (1.0 - 0.32) * this.footRect.height;
    ctx.beginPath();
    ctx.moveTo(this.footRect.x + this.footRect.width * 0.27, yHind);
    ctx.lineTo(this.footRect.x + this.footRect.width * 0.77, yHind);
    ctx.stroke();

    ctx.restore();
  }

  /**
   * Draw the 9 physical FSR markers, names, values, and interaction rings
   */
  drawSensorMarkers(ctx) {
    const sensors = this.config.sensors;

    sensors.forEach((s, idx) => {
      const pt = this.normalizedToCanvas(s.x, s.y);
      const intensity = this.intensities[idx] || 0.0;
      const raw = this.rawAdc[idx] || 0;
      const isHovered = (this.hoveredSensor && this.hoveredSensor.id === s.id);
      
      // Determine node color from intensity
      const lutIdx = Math.floor(Math.min(1.0, Math.max(0.0, intensity)) * 255) * 4;
      const nodeColor = `rgb(${this.colorLUT[lutIdx]}, ${this.colorLUT[lutIdx + 1]}, ${this.colorLUT[lutIdx + 2]})`;

      ctx.save();

      // Outer active pulse ring when sensor is loaded
      if (intensity > 0.05) {
        ctx.beginPath();
        ctx.arc(pt.x, pt.y, 16 + intensity * 8, 0, Math.PI * 2);
        ctx.strokeStyle = nodeColor.replace("rgb", "rgba").replace(")", `, ${0.4 + intensity * 0.4})`);
        ctx.lineWidth = 2;
        ctx.stroke();
      }

      // Sensor node base circle
      ctx.beginPath();
      ctx.arc(pt.x, pt.y, isHovered ? 14 : 12, 0, Math.PI * 2);
      ctx.fillStyle = isHovered ? "#ffffff" : "#0f172a";
      ctx.fill();
      ctx.strokeStyle = isHovered ? "#38bdf8" : (intensity > 0.1 ? nodeColor : "#64748b");
      ctx.lineWidth = isHovered ? 3 : 2.5;
      ctx.stroke();

      // Inner status core
      ctx.beginPath();
      ctx.arc(pt.x, pt.y, isHovered ? 7 : 6, 0, Math.PI * 2);
      ctx.fillStyle = nodeColor;
      ctx.fill();

      // Sensor Badge Label (FSR1 - FSR9)
      ctx.font = "bold 10px 'Outfit', -apple-system, sans-serif";
      ctx.textAlign = "center";
      ctx.textBaseline = "middle";

      // Label background pill
      const labelText = s.name;
      const pillY = pt.y - 20;
      ctx.fillStyle = "rgba(15, 23, 42, 0.85)";
      ctx.strokeStyle = "rgba(255, 255, 255, 0.2)";
      ctx.lineWidth = 1;
      
      const metrics = ctx.measureText(labelText);
      const pw = metrics.width + 10;
      const ph = 14;
      
      this.drawRoundedRect(ctx, pt.x - pw / 2, pillY - ph / 2, pw, ph, 4);
      ctx.fill();
      ctx.stroke();

      ctx.fillStyle = isHovered ? "#38bdf8" : "#f8fafc";
      ctx.fillText(labelText, pt.x, pillY);

      // Value label below node
      const valText = `${raw}`;
      ctx.font = "600 9px monospace";
      ctx.fillStyle = intensity > 0.3 ? "#fef08a" : "rgba(255, 255, 255, 0.75)";
      ctx.fillText(valText, pt.x, pt.y + 20);

      ctx.restore();
    });
  }

  /**
   * Draw orientation markers: TOE, HEEL, MEDIAL (INNER), LATERAL (OUTER)
   */
  drawLandmarks(ctx, w, h) {
    ctx.save();
    ctx.font = "bold 11px 'Outfit', sans-serif";
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";

    // TOE (Top)
    ctx.fillStyle = "#38bdf8";
    ctx.fillText("▲ TOE (ANTERIOR)", w / 2, 16);

    // HEEL (Bottom)
    ctx.fillStyle = "#94a3b8";
    ctx.fillText("▼ HEEL (POSTERIOR)", w / 2, h - 14);

    // MEDIAL / INNER (Left for right foot)
    ctx.save();
    ctx.translate(14, h / 2);
    ctx.rotate(-Math.PI / 2);
    ctx.fillStyle = "#64748b";
    ctx.font = "600 10px 'Outfit', sans-serif";
    ctx.fillText("◄ MEDIAL (INNER)", 0, 0);
    ctx.restore();

    // LATERAL / OUTER (Right for right foot)
    ctx.save();
    ctx.translate(w - 14, h / 2);
    ctx.rotate(Math.PI / 2);
    ctx.fillStyle = "#64748b";
    ctx.font = "600 10px 'Outfit', sans-serif";
    ctx.fillText("LATERAL (OUTER) ►", 0, 0);
    ctx.restore();

    ctx.restore();
  }

  drawRoundedRect(ctx, x, y, width, height, radius) {
    ctx.beginPath();
    ctx.moveTo(x + radius, y);
    ctx.lineTo(x + width - radius, y);
    ctx.quadraticCurveTo(x + width, y, x + width, y + radius);
    ctx.lineTo(x + width, y + height - radius);
    ctx.quadraticCurveTo(x + width, y + height, x + width - radius, y + height);
    ctx.lineTo(x + radius, y + height);
    ctx.quadraticCurveTo(x, y + height, x, y + height - radius);
    ctx.lineTo(x, y + radius);
    ctx.quadraticCurveTo(x, y, x + radius, y);
    ctx.closePath();
  }
}

// Export class globally
if (typeof window !== "undefined") {
  window.RightFootHeatmap = RightFootHeatmap;
}
