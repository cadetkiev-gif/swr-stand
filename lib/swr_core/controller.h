#pragma once
// Скінченний автомат стенда + регулювання. Чиста логіка: входи -> виходи, без заліза.
//   IDLE -> RUN -> COOLDOWN -> IDLE;  будь-який стан -> FAULT (latched, до reset()).
// Подача вмикається лише коли гаряча плита прогрілася (feedEnableHotC).
#include <cmath>
#include <cstdint>
#include "pid.h"
#include "safety.h"
#include "pump_cal.h"

namespace swr {

enum class State : uint8_t { Idle = 0, Run, Cooldown, Fault };

inline const char* stateName(State s) {
  switch (s) {
    case State::Idle: return "idle";
    case State::Run: return "run";
    case State::Cooldown: return "cooldown";
    case State::Fault: return "fault";
  }
  return "?";
}

struct Setpoints {
  float hotC = 98.0f;
  float coldC = 30.0f;
  float feedGPerMin = 0.0f;     // задана подача, г/хв (через калібрування -> duty)
  float feedDutyManualPct = -1; // >=0: ручний duty насоса подачі, % (ігнорує калібрування)
};

struct ControllerConfig {
  PidParams hotPid;
  PidParams coldPid;            // вихід 0..1 = потужність охолодження
  float hotMaxSetC = 100.0f;    // обмеження уставки
  float coldMinSetC = 20.0f, coldMaxSetC = 40.0f;
  float feedEnableHotC = 90.0f; // подача стартує, коли середня гаряча >= цього
  float coolPumpMinPct = 30.0f; // насос охолодження: мінімум під час RUN
  float cooldownDoneHotC = 50.0f;
  uint32_t cooldownMaxMs = 3600000;
  SafetyLimits safety;
};

struct CtrlInput {
  const float* hot; int nHot;
  const float* cold; int nCold;
  bool levelOk = true;
  bool fuseOk = true;
};

struct CtrlOutput {
  State state = State::Idle;
  Fault fault = Fault::None;
  float heaterDuty = 0;       // 0..1
  float feedPumpPct = 0;      // 0..100
  float coolPumpPct = 0;
  float fanPct = 0;
  float hotMean = NAN, coldMean = NAN;
};

class Controller {
 public:
  explicit Controller(const ControllerConfig& c = ControllerConfig())
      : cfg_(c), hotPid_(c.hotPid), coldPid_(c.coldPid), safety_(c.safety) {}

  PumpCal& pumpCal() { return cal_; }
  void setHotPid(const PidParams& p) { cfg_.hotPid = p; hotPid_.setParams(p); }
  void setColdPid(const PidParams& p) { cfg_.coldPid = p; coldPid_.setParams(p); }
  const ControllerConfig& config() const { return cfg_; }
  Setpoints& setpoints() { return sp_; }
  State state() const { return state_; }
  Fault fault() const { return safety_.fault(); }

  void start() { if (state_ == State::Idle) { hotPid_.reset(); coldPid_.reset(); state_ = State::Run; } }
  void stop(uint32_t nowMs) { if (state_ == State::Run) { state_ = State::Cooldown; cooldownStart_ = nowMs; } }
  void resetFault(uint32_t nowMs) { if (state_ == State::Fault) { safety_.reset(nowMs); state_ = State::Idle; } }
  void kickWatchdog(uint32_t nowMs) { safety_.kick(nowMs); }

  // Викликати з control-задачі раз на dt (≈1 с). Повертає команди виконавцям.
  CtrlOutput step(uint32_t nowMs, float dt, const CtrlInput& in) {
    CtrlOutput o;
    o.hotMean = mean(in.hot, in.nHot);
    o.coldMean = mean(in.cold, in.nCold);

    SafetyInput si;
    si.hot = in.hot; si.nHot = in.nHot; si.cold = in.cold; si.nCold = in.nCold;
    si.levelOk = in.levelOk; si.fuseOk = in.fuseOk;
    si.heaterRequested = lastHeater_ > 0; si.heaterDuty = lastHeater_;
    Fault f = safety_.evaluate(nowMs, si);
    if (f != Fault::None) state_ = State::Fault;

    switch (state_) {
      case State::Idle:
        break;
      case State::Run: {
        float hotSet = clamp(sp_.hotC, 20.0f, cfg_.hotMaxSetC);
        float coldSet = clamp(sp_.coldC, cfg_.coldMinSetC, cfg_.coldMaxSetC);
        o.heaterDuty = hotPid_.update(hotSet, o.hotMean, dt);
        // охолодження: помилка інвертована (гаряче -> більше охолодження)
        float cool = coldPid_.update(o.coldMean, coldSet, dt);
        o.fanPct = cool * 100.0f;
        o.coolPumpPct = cfg_.coolPumpMinPct + (100.0f - cfg_.coolPumpMinPct) * cool;
        if (!std::isnan(o.hotMean) && o.hotMean >= cfg_.feedEnableHotC) o.feedPumpPct = feedDuty();
        break;
      }
      case State::Cooldown:
        o.fanPct = 100; o.coolPumpPct = 100;
        if ((!std::isnan(o.hotMean) && o.hotMean <= cfg_.cooldownDoneHotC) ||
            nowMs - cooldownStart_ >= cfg_.cooldownMaxMs) state_ = State::Idle;
        break;
      case State::Fault:   // нагрів і подача вимкнено, охолодження на максимум
        o.fanPct = 100; o.coolPumpPct = 100;
        break;
    }
    o.state = state_;
    o.fault = safety_.fault();
    lastHeater_ = o.heaterDuty;
    return o;
  }

 private:
  static float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
  static float mean(const float* v, int n) {
    float s = 0; int c = 0;
    for (int i = 0; i < n; ++i) if (!std::isnan(v[i])) { s += v[i]; ++c; }
    return c ? s / c : NAN;
  }
  float feedDuty() const {
    if (sp_.feedDutyManualPct >= 0) return clamp(sp_.feedDutyManualPct, 0, 100);
    if (sp_.feedGPerMin <= 0) return 0;
    float d = cal_.duty(sp_.feedGPerMin);
    return std::isnan(d) ? 0 : clamp(d, 0, 100);
  }

  ControllerConfig cfg_;
  Pid hotPid_, coldPid_;
  Safety safety_;
  PumpCal cal_;
  Setpoints sp_;
  State state_ = State::Idle;
  uint32_t cooldownStart_ = 0;
  float lastHeater_ = 0;
};

}  // namespace swr
