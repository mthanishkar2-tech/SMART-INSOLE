/**
 * SMART INSOLE - SENSOR & FOOT CONFIGURATION
 * Target: Right Foot, UK Size 9 (~275mm length)
 * Reference: PMC8762884 (Mun & Choi)
 *
 * 8 FSR Sensors: FSR2–FSR9 (FSR1 removed)
 * Safe Pin Layout: FSR4 on VP (GPIO 36), FSR6 on D14 (GPIO 14)
 *
 * SENSOR COORDINATE SYSTEM:
 * X: 0.0 = Medial (Left side of right foot) -> 1.0 = Lateral (Right side of right foot)
 * Y: 0.0 = Posterior Heel (Bottom)          -> 1.0 = Anterior Toe (Top)
 */

const SMART_INSOLE_CONFIG = {
  // General insole specification
  specification: {
    foot: "Right",
    size: "UK 9 (EU 43 / US 9.5-10)",
    length_mm: 275,
    width_mm: 98,
    sensorCount: 8,
    adcMax: 4095 // 12-bit ADC on ESP32
  },

  // 8 Physical FSR Sensor Coordinates & Anatomical Regions
  // Array index matches firmware output order: fsr[0]=FSR2, fsr[1]=FSR3, ..., fsr[7]=FSR9
  sensors: [
    {
      id: 1,
      name: "FSR2",
      gpio: 25,
      region: "1st Metatarsal Head",
      subregion: "Forefoot (Medial)",
      x: 0.28,
      y: 0.70,
      influenceRadius: 0.19,
      description: "Medial ball load support"
    },
    {
      id: 2,
      name: "FSR3",
      gpio: 27,
      region: "2nd/3rd Metatarsal Head",
      subregion: "Forefoot (Central)",
      x: 0.52,
      y: 0.72,
      influenceRadius: 0.19,
      description: "Central forefoot stance load"
    },
    {
      id: 3,
      name: "FSR4",
      gpio: 36, // VP
      region: "4th/5th Metatarsal Head",
      subregion: "Forefoot (Lateral)",
      x: 0.75,
      y: 0.67,
      influenceRadius: 0.19,
      description: "Lateral forefoot transition"
    },
    {
      id: 4,
      name: "FSR5",
      gpio: 26,
      region: "Lateral Midfoot / Arch",
      subregion: "Midfoot",
      x: 0.74,
      y: 0.46,
      influenceRadius: 0.22,
      description: "Lateral longitudinal arch support"
    },
    {
      id: 5,
      name: "FSR6",
      gpio: 14, // D14
      region: "Medial Calcaneus (Upper)",
      subregion: "Hindfoot (Medial)",
      x: 0.38,
      y: 0.25,
      influenceRadius: 0.20,
      description: "Upper medial heel strike"
    },
    {
      id: 6,
      name: "FSR7",
      gpio: 35,
      region: "Lateral Calcaneus (Upper)",
      subregion: "Hindfoot (Lateral)",
      x: 0.64,
      y: 0.25,
      influenceRadius: 0.20,
      description: "Upper lateral heel strike"
    },
    {
      id: 7,
      name: "FSR8",
      gpio: 34,
      region: "Medial Posterior Heel",
      subregion: "Hindfoot (Rear Medial)",
      x: 0.40,
      y: 0.10,
      influenceRadius: 0.18,
      description: "Initial heel contact (Medial)"
    },
    {
      id: 8,
      name: "FSR9",
      gpio: 39, // VN
      region: "Lateral Posterior Heel",
      subregion: "Hindfoot (Rear Lateral)",
      x: 0.60,
      y: 0.10,
      influenceRadius: 0.18,
      description: "Initial heel contact (Lateral)"
    }
  ],

  // Normalized Right Foot Insole Polygon [0.0 - 1.0]
  footOutline: [
    { x: 0.50, y: 0.02 }, // Posterior heel center
    { x: 0.42, y: 0.03 },
    { x: 0.34, y: 0.06 },
    { x: 0.28, y: 0.11 },
    { x: 0.26, y: 0.18 }, // Medial heel curve
    { x: 0.27, y: 0.25 },
    { x: 0.31, y: 0.34 }, // Medial arch start
    { x: 0.35, y: 0.44 }, // Medial arch apex (waist)
    { x: 0.34, y: 0.54 }, // Medial arch transition
    { x: 0.26, y: 0.63 }, // 1st MTPJ bulge
    { x: 0.20, y: 0.71 },
    { x: 0.20, y: 0.78 },
    { x: 0.24, y: 0.85 }, // Ball to hallux curve
    { x: 0.31, y: 0.93 },
    { x: 0.38, y: 0.98 }, // Tip of Hallux (Big Toe)
    { x: 0.46, y: 0.98 },
    { x: 0.54, y: 0.94 }, // Slope across toes
    { x: 0.63, y: 0.89 },
    { x: 0.72, y: 0.83 }, // 4th/5th toe
    { x: 0.80, y: 0.76 },
    { x: 0.84, y: 0.69 }, // Lateral forefoot
    { x: 0.84, y: 0.60 },
    { x: 0.81, y: 0.49 }, // Lateral midfoot
    { x: 0.78, y: 0.38 },
    { x: 0.76, y: 0.27 }, // Lateral heel transition
    { x: 0.74, y: 0.18 },
    { x: 0.69, y: 0.10 },
    { x: 0.60, y: 0.04 }
  ],

  // Heat map rendering settings
  heatmap: {
    idwPower: 2.5,
    gridResolution: 5,
    smoothingAlpha: 0.25,
    restingThreshold: 0.03
  }
};

// Export configuration globally for browser scripts
if (typeof window !== "undefined") {
  window.SMART_INSOLE_CONFIG = SMART_INSOLE_CONFIG;
}
