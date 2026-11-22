#pragma once
// Розрахунки експерименту (чиста математика).
#include <cmath>

namespace swr {

struct Metrics {
  float feedUsed = NAN;      // кг
  float dist = NAN;          // кг
  float conc = NAN;          // кг
  float evapFraction = NAN;  // дистилят / подача, 0..1
  float cf = NAN;            // коефіцієнт концентрування = подача / концентрат
  float massBalance = NAN;   // подача - (дистилят + концентрат): залишок у касеті, кг
  float specificEnergy = NAN;// кВт·год на кг дистиляту
};

inline float safeDiv(float a, float b) { return (b > 1e-6f) ? a / b : NAN; }

inline Metrics computeMetrics(float feedUsedKg, float distKg, float concKg, float energyKwh) {
  Metrics m;
  m.feedUsed = feedUsedKg; m.dist = distKg; m.conc = concKg;
  m.evapFraction = safeDiv(distKg, feedUsedKg);
  m.cf = safeDiv(feedUsedKg, concKg);
  m.massBalance = feedUsedKg - (distKg + concKg);
  m.specificEnergy = safeDiv(energyKwh, distKg);
  return m;
}

// Температурна компенсація провідності до 25 °C (лінійно, α≈2 %/°C; для дистиляту — наближення).
inline float conductivityAt25(float rawUsCm, float tempC, float alpha = 0.02f) {
  return rawUsCm / (1.0f + alpha * (tempC - 25.0f));
}

}  // namespace swr
