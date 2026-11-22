#pragma once
// Накопичення маси з урахуванням доливу/зливу ємностей.
// Режим Decreasing (подача): рахуємо спад як "використано"; різкий стрибок вгору = долив.
// Режим Increasing (дистилят/концентрат): рахуємо приріст; різкий стрибок вниз = злив.
// Дедбенд відсікає шум ваг: зміни менше deadbandKg ігноруються (опорне значення не рухається).
#include <cmath>

namespace swr {

enum class MassMode { Decreasing, Increasing };

class MassTracker {
 public:
  MassTracker(MassMode mode, float deadbandKg = 0.002f, float jumpKg = 0.5f)
      : mode_(mode), deadband_(deadbandKg), jump_(jumpKg) {}

  void reset() { total_ = 0; haveRef_ = false; events_ = 0; }

  // raw — поточні покази ваги, кг. Повертає накопичену масу (кг).
  float update(float raw) {
    if (std::isnan(raw)) return total_;
    if (!haveRef_) { ref_ = raw; haveRef_ = true; return total_; }
    float d = raw - ref_;
    if (std::fabs(d) < deadband_) return total_;

    bool eventJump = (mode_ == MassMode::Decreasing) ? (d > jump_) : (d < -jump_);
    if (eventJump) {
      ++events_;                       // долив / злив — не враховуємо у сумі
    } else if (mode_ == MassMode::Decreasing) {
      if (d < 0) total_ += -d;         // спад = використано
      // невеликий приріст (<jump) ігноруємо як шум/конденсат
    } else {
      if (d > 0) total_ += d;          // приріст = вироблено
    }
    ref_ = raw;
    return total_;
  }

  float total() const { return total_; }
  int events() const { return events_; }   // кількість доливів/зливів

 private:
  MassMode mode_;
  float deadband_, jump_;
  float ref_ = 0, total_ = 0;
  bool haveRef_ = false;
  int events_ = 0;
};

}  // namespace swr
