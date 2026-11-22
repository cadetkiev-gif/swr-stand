#pragma once
// Калібрування насоса подачі: таблиця (duty %, г/хв) з лінійною інтерполяцією.
// Таблицю заповнює оператор з ваг (виміряти при кількох duty).
#include <cmath>

namespace swr {

class PumpCal {
 public:
  static const int kMax = 12;

  void clear() { n_ = 0; }
  // Точки додавати в порядку зростання duty.
  bool add(float dutyPct, float gramsPerMin) {
    if (n_ >= kMax) return false;
    if (n_ > 0 && (dutyPct <= d_[n_ - 1] || gramsPerMin < g_[n_ - 1])) return false;
    d_[n_] = dutyPct; g_[n_] = gramsPerMin; ++n_;
    return true;
  }
  int size() const { return n_; }
  float pointDuty(int i) const { return d_[i]; }
  float pointFlow(int i) const { return g_[i]; }

  // duty% -> г/хв
  float flow(float dutyPct) const {
    if (n_ < 2) return NAN;
    if (dutyPct <= d_[0]) return g_[0] * (d_[0] > 0 ? dutyPct / d_[0] : 0);
    for (int i = 1; i < n_; ++i)
      if (dutyPct <= d_[i]) return lerp(d_[i - 1], g_[i - 1], d_[i], g_[i], dutyPct);
    return g_[n_ - 1];
  }
  // г/хв -> duty% (обернена, обмежена діапазоном калібрування)
  float duty(float gramsPerMin) const {
    if (n_ < 2) return NAN;
    if (gramsPerMin <= g_[0]) return g_[0] > 0 ? d_[0] * gramsPerMin / g_[0] : 0;
    for (int i = 1; i < n_; ++i)
      if (gramsPerMin <= g_[i]) return lerp(g_[i - 1], d_[i - 1], g_[i], d_[i], gramsPerMin);
    return d_[n_ - 1];
  }

 private:
  static float lerp(float x0, float y0, float x1, float y1, float x) {
    if (x1 == x0) return y0;
    return y0 + (y1 - y0) * (x - x0) / (x1 - x0);
  }
  float d_[kMax], g_[kMax]; int n_ = 0;
};

}  // namespace swr
