#pragma once
// ПІД-регулятор: вихід 0..1. Похідна — по вимірюванню (без "kick" при зміні уставки),
// фільтр похідної, anti-windup умовним інтегруванням.
#include <cmath>

namespace swr {

struct PidParams {
  float kp = 0.05f;      // 1/°C (пропорційний коефіцієнт)
  float ki = 0.005f;     // 1/Ti, 1/с (Ti = час інтегрування)
  float kd = 0.0f;       // Td, с (час диференціювання)
  float outMin = 0.0f;
  float outMax = 1.0f;
  float dFilterTau = 5.0f;  // с, стала часу фільтра похідної
};

class Pid {
 public:
  explicit Pid(const PidParams& p = PidParams()) : p_(p) {}
  void setParams(const PidParams& p) { p_ = p; }
  const PidParams& params() const { return p_; }

  void reset() { integral_ = 0; dFilt_ = 0; havePrev_ = false; }

  // setpoint, measurement — °C, dt — с. Повертає 0..1.
  float update(float setpoint, float meas, float dt) {
    if (!(dt > 0) || std::isnan(meas) || std::isnan(setpoint)) return p_.outMin;
    float err = setpoint - meas;

    // похідна по вимірюванню з фільтром першого порядку
    if (havePrev_) {
      float raw = -(meas - prevMeas_) / dt;
      float a = dt / (p_.dFilterTau + dt);
      dFilt_ += a * (raw - dFilt_);
    }
    prevMeas_ = meas;
    havePrev_ = true;

    float pTerm = p_.kp * err;
    float dTerm = p_.kd * p_.kp * dFilt_;
    float outUnsat = pTerm + integral_ + dTerm;

    // anti-windup: інтегруємо, лише якщо вихід не насичений у напрямку помилки
    bool satHigh = outUnsat >= p_.outMax && err > 0;
    bool satLow = outUnsat <= p_.outMin && err < 0;
    if (!satHigh && !satLow) integral_ += p_.kp * p_.ki * err * dt;
    // додатково обмежуємо інтеграл діапазоном виходу
    if (integral_ > p_.outMax) integral_ = p_.outMax;
    if (integral_ < p_.outMin) integral_ = p_.outMin;

    float out = pTerm + integral_ + dTerm;
    if (out > p_.outMax) out = p_.outMax;
    if (out < p_.outMin) out = p_.outMin;
    last_ = out;
    return out;
  }

  float lastOutput() const { return last_; }
  float integral() const { return integral_; }

 private:
  PidParams p_;
  float integral_ = 0, dFilt_ = 0, prevMeas_ = 0, last_ = 0;
  bool havePrev_ = false;
};

}  // namespace swr
