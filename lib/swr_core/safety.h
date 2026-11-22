#pragma once
// Програмний рівень безпеки (другий після апаратного термопредохранителя).
// Фіксує (latch) першу причину аварії; скидання лише явним reset().
#include <cmath>
#include <cstdint>

namespace swr {

enum class Fault : uint8_t {
  None = 0,
  HotOverTemp,        // будь-яка точка гарячої плити > hotTripC
  ColdOverTemp,       // холодна плита > coldTripC
  HotSensorLost,      // термопара гарячої плити недійсна довше sensorLossMs
  ColdSensorLost,
  LevelLow,           // немає рівня у верхній ванні при ввімкненому нагріві
  ThermalFuseOpen,    // апаратний термопредохранитель розімкнений
  ControlStall,       // watchdog: control-задача не відмічалась
  HotRunaway,         // нагрів на максимумі, а температура не росте
};

struct SafetyLimits {
  float hotTripC = 105.0f;
  float coldTripC = 60.0f;
  uint32_t sensorLossMs = 5000;
  uint32_t levelLowMs = 10000;       // дебаунс рівня
  uint32_t stallMs = 3000;
  // runaway: duty >= runawayDuty протягом runawayMs, а tHot виросла менше ніж runawayMinRiseC
  float runawayDuty = 0.9f;
  uint32_t runawayMs = 600000;       // 10 хв
  float runawayMinRiseC = 1.0f;
};

struct SafetyInput {
  const float* hot;  int nHot;       // NAN = недійсне значення
  const float* cold; int nCold;
  bool levelOk;
  bool fuseOk;
  bool heaterRequested;              // duty > 0
  float heaterDuty;
};

class Safety {
 public:
  explicit Safety(const SafetyLimits& l = SafetyLimits()) : lim_(l) {}

  void kick(uint32_t nowMs) { lastKick_ = nowMs; kicked_ = true; }
  void reset(uint32_t nowMs) {
    fault_ = Fault::None; hotBadSince_ = coldBadSince_ = levelBadSince_ = 0;
    hotBad_ = coldBad_ = levelBad_ = false; runStart_ = 0; running_ = false;
    lastKick_ = nowMs;
  }

  // Повертає поточну аварію (None = все гаразд). Після першої аварії лишається latched.
  Fault evaluate(uint32_t nowMs, const SafetyInput& in);

  Fault fault() const { return fault_; }
  bool heaterAllowed() const { return fault_ == Fault::None; }

 private:
  static bool anyInvalid(const float* v, int n) {
    if (n <= 0) return true;
    for (int i = 0; i < n; ++i) if (std::isnan(v[i])) return true;
    return false;
  }
  static float maxValid(const float* v, int n) {
    float m = -1e9f; bool any = false;
    for (int i = 0; i < n; ++i) if (!std::isnan(v[i])) { any = true; if (v[i] > m) m = v[i]; }
    return any ? m : NAN;
  }
  void latch(Fault f) { if (fault_ == Fault::None) fault_ = f; }

  SafetyLimits lim_;
  Fault fault_ = Fault::None;
  uint32_t lastKick_ = 0; bool kicked_ = false;
  uint32_t hotBadSince_ = 0, coldBadSince_ = 0, levelBadSince_ = 0;
  bool hotBad_ = false, coldBad_ = false, levelBad_ = false;
  uint32_t runStart_ = 0; bool running_ = false; float runStartT_ = 0;
};

inline const char* faultName(Fault f) {
  switch (f) {
    case Fault::None: return "none";
    case Fault::HotOverTemp: return "hot_over_temp";
    case Fault::ColdOverTemp: return "cold_over_temp";
    case Fault::HotSensorLost: return "hot_sensor_lost";
    case Fault::ColdSensorLost: return "cold_sensor_lost";
    case Fault::LevelLow: return "level_low";
    case Fault::ThermalFuseOpen: return "thermal_fuse_open";
    case Fault::ControlStall: return "control_stall";
    case Fault::HotRunaway: return "hot_runaway";
  }
  return "?";
}

inline Fault Safety::evaluate(uint32_t now, const SafetyInput& in) {
  if (fault_ != Fault::None) return fault_;

  float hotMax = maxValid(in.hot, in.nHot);
  float coldMax = maxValid(in.cold, in.nCold);

  if (!std::isnan(hotMax) && hotMax > lim_.hotTripC) latch(Fault::HotOverTemp);
  if (!std::isnan(coldMax) && coldMax > lim_.coldTripC) latch(Fault::ColdOverTemp);
  if (!in.fuseOk) latch(Fault::ThermalFuseOpen);

  // втрата датчиків (будь-яка точка недійсна довше порогу)
  bool hb = anyInvalid(in.hot, in.nHot);
  if (hb && !hotBad_) { hotBad_ = true; hotBadSince_ = now; }
  if (!hb) hotBad_ = false;
  if (hotBad_ && now - hotBadSince_ >= lim_.sensorLossMs) latch(Fault::HotSensorLost);

  bool cb = anyInvalid(in.cold, in.nCold);
  if (cb && !coldBad_) { coldBad_ = true; coldBadSince_ = now; }
  if (!cb) coldBad_ = false;
  if (coldBad_ && now - coldBadSince_ >= lim_.sensorLossMs) latch(Fault::ColdSensorLost);

  // рівень важливий лише коли гріємо
  if (in.heaterRequested && !in.levelOk) {
    if (!levelBad_) { levelBad_ = true; levelBadSince_ = now; }
    if (now - levelBadSince_ >= lim_.levelLowMs) latch(Fault::LevelLow);
  } else {
    levelBad_ = false;
  }

  // watchdog control-задачі
  if (kicked_ && now - lastKick_ > lim_.stallMs) latch(Fault::ControlStall);

  // runaway: нагрів на максимумі, температура не росте
  if (in.heaterDuty >= lim_.runawayDuty && !std::isnan(hotMax)) {
    if (!running_) { running_ = true; runStart_ = now; runStartT_ = hotMax; }
    if (hotMax - runStartT_ >= lim_.runawayMinRiseC) { runStart_ = now; runStartT_ = hotMax; }
    else if (now - runStart_ >= lim_.runawayMs) latch(Fault::HotRunaway);
  } else {
    running_ = false;
  }
  return fault_;
}

}  // namespace swr
