#pragma once
// Повільний ШІМ для SSR: вікно windowMs, у межах вікна ввімкнено duty*windowMs.
// Вікно фіксується на початку, щоб зміна duty всередині не рвала цикл.
#include <cstdint>

namespace swr {

class SlowPwm {
 public:
  explicit SlowPwm(uint32_t windowMs = 2000, uint32_t minOnMs = 20)
      : window_(windowMs), minOn_(minOnMs) {}

  void setDuty(float d) { duty_ = d < 0 ? 0 : (d > 1 ? 1 : d); }
  float duty() const { return duty_; }
  void forceOff() { duty_ = 0; latchedOnMs_ = 0; }

  // Викликати часто (≥ 20 Гц). Повертає стан виходу SSR.
  bool tick(uint32_t nowMs) {
    if (!started_ || nowMs - windowStart_ >= window_) {
      started_ = true;
      windowStart_ = nowMs;
      uint32_t on = static_cast<uint32_t>(duty_ * window_ + 0.5f);
      if (on < minOn_) on = 0;            // дуже короткі імпульси не вмикаємо
      if (window_ - on < minOn_) on = window_;
      latchedOnMs_ = on;
    }
    return (nowMs - windowStart_) < latchedOnMs_;
  }

 private:
  uint32_t window_, minOn_;
  uint32_t windowStart_ = 0;
  bool started_ = false;
  uint32_t latchedOnMs_ = 0;
  float duty_ = 0;
};

}  // namespace swr
