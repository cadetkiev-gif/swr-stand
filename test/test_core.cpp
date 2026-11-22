// Нативні тести ядра. Збірка: make test  (g++ -std=c++11)
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include "../lib/swr_core/pid.h"
#include "../lib/swr_core/slow_pwm.h"
#include "../lib/swr_core/safety.h"
#include "../lib/swr_core/mass_tracker.h"
#include "../lib/swr_core/metrics.h"
#include "../lib/swr_core/aggregator.h"
#include "../lib/swr_core/pump_cal.h"
#include "../lib/swr_core/controller.h"
#include "../lib/swr_core/lineproto.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { ++fails; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define NEAR(a, b, tol) CHECK(std::fabs((a) - (b)) <= (tol))

using namespace swr;

// Модель гарячої плити: C dT/dt = Pmax*u_lagged - h*(T-Tamb); u проходить лаг 30 с (випромінювання).
struct Plant {
  float T = 25, Tamb = 25, C = 6000, h = 12, Pmax = 1000, uLag = 0, tauLag = 30;
  void step(float u, float dt) {
    uLag += dt / tauLag * (u - uLag);
    T += dt * (Pmax * uLag - h * (T - Tamb)) / C;
  }
};

static void test_pid_plant() {
  Pid pid; PidParams pp; pp.kp = 0.1f; pp.ki = 0.004f; pp.kd = 20.0f; pid.setParams(pp);
  Plant pl; float peak = 0; float t98 = -1;
  for (int t = 0; t < 4 * 3600; ++t) {
    float u = pid.update(98.0f, pl.T, 1.0f);
    pl.step(u, 1.0f);
    if (pl.T > peak) peak = pl.T;
    if (t98 < 0 && pl.T >= 97.0f) t98 = t;
  }
  printf("  PID: peak=%.2f final=%.2f t(97C)=%.0f s\n", peak, pl.T, t98);
  NEAR(pl.T, 98.0f, 0.5f);
  CHECK(peak < 101.0f);            // перерегулювання менше 3 °C
  CHECK(t98 > 0 && t98 < 3600);    // досягнуто за годину
}

static void test_pid_disturbance() {
  // раптове збільшення втрат (подали холодну воду): регулятор повертає температуру
  Pid pid; PidParams pp; pp.kp = 0.1f; pp.ki = 0.004f; pp.kd = 20.0f; pid.setParams(pp);
  Plant pl; pl.T = 98;
  for (int t = 0; t < 3600; ++t) pl.step(pid.update(98, pl.T, 1), 1);
  pl.h = 13;                       // +8 % втрат (потрібно ~950 Вт, у межах 1 кВт)
  float mn = 1e9;
  for (int t = 0; t < 3600; ++t) { pl.step(pid.update(98, pl.T, 1), 1); if (pl.T < mn) mn = pl.T; }
  printf("  PID disturbance: min=%.2f final=%.2f\n", mn, pl.T);
  NEAR(pl.T, 98.0f, 0.5f);
  CHECK(mn > 94.0f);
}

static void test_pid_antiwindup() {
  Pid pid; PidParams pp; pp.kp = 0.1f; pp.ki = 0.01f; pid.setParams(pp);
  // довго не можемо досягти уставки (насичення)
  for (int i = 0; i < 1000; ++i) pid.update(98, 25, 1);
  CHECK(pid.lastOutput() == 1.0f);
  CHECK(pid.integral() <= 1.0f);
  // після досягнення уставки вихід має швидко спадати
  float out = pid.update(98, 99, 1);
  CHECK(out < 1.0f);
}

static void test_pid_nan() {
  Pid pid;
  CHECK(pid.update(98, NAN, 1) == 0.0f);
  CHECK(pid.update(98, 50, 0) == 0.0f);
}

static void test_slow_pwm() {
  SlowPwm pwm(2000, 20); pwm.setDuty(0.25f);
  uint32_t on = 0, total = 0;
  for (uint32_t t = 0; t < 20000; t += 10) { if (pwm.tick(t)) on += 10; total += 10; }
  NEAR((float)on / total, 0.25f, 0.02f);
  pwm.setDuty(0.005f);  // менше minOn → вимкнено
  on = 0;
  for (uint32_t t = 20000; t < 30000; t += 10) if (pwm.tick(t)) on += 10;
  CHECK(on == 0);
  pwm.setDuty(1.0f); on = 0;
  for (uint32_t t = 30000; t < 40000; t += 10) if (pwm.tick(t)) on += 10;
  CHECK(on >= 9800);
}

static void safetyIn(SafetyInput& in, const float* hot, const float* cold, bool level, bool fuse, float duty) {
  in.hot = hot; in.nHot = 5; in.cold = cold; in.nCold = 5;
  in.levelOk = level; in.fuseOk = fuse; in.heaterRequested = duty > 0; in.heaterDuty = duty;
}

static void test_safety() {
  float hot[5] = {90, 91, 92, 93, 94}, cold[5] = {30, 30, 30, 30, 30};
  SafetyInput in; SafetyLimits lim;
  { Safety s(lim); safetyIn(in, hot, cold, true, true, 0.5f);
    CHECK(s.evaluate(1000, in) == Fault::None); }
  { Safety s(lim); float h2[5] = {90, 91, 106, 93, 94}; safetyIn(in, h2, cold, true, true, 0.5f);
    CHECK(s.evaluate(1000, in) == Fault::HotOverTemp);
    // latched: навіть після повернення в норму аварія лишається
    safetyIn(in, hot, cold, true, true, 0.5f);
    CHECK(s.evaluate(2000, in) == Fault::HotOverTemp);
    CHECK(!s.heaterAllowed());
    s.reset(3000); CHECK(s.heaterAllowed()); }
  { Safety s(lim); float h2[5] = {90, NAN, 92, 93, 94}; safetyIn(in, h2, cold, true, true, 0.5f);
    CHECK(s.evaluate(1000, in) == Fault::None);        // ще в межах 5 с
    CHECK(s.evaluate(5999, in) == Fault::None);
    CHECK(s.evaluate(6100, in) == Fault::HotSensorLost); }
  { Safety s(lim); float h2[5] = {90, NAN, 92, 93, 94}; safetyIn(in, h2, cold, true, true, 0.5f);
    s.evaluate(1000, in);
    safetyIn(in, hot, cold, true, true, 0.5f);          // датчик повернувся
    s.evaluate(3000, in);
    safetyIn(in, h2, cold, true, true, 0.5f);           // знову пропав — таймер заново
    CHECK(s.evaluate(7000, in) == Fault::None); }
  { Safety s(lim); safetyIn(in, hot, cold, false, true, 0.5f);
    CHECK(s.evaluate(1000, in) == Fault::None);
    CHECK(s.evaluate(11100, in) == Fault::LevelLow); }
  { Safety s(lim); safetyIn(in, hot, cold, false, true, 0.0f);   // не гріємо — рівень не важливий
    CHECK(s.evaluate(100000, in) == Fault::None); }
  { Safety s(lim); safetyIn(in, hot, cold, true, false, 0.0f);
    CHECK(s.evaluate(10, in) == Fault::ThermalFuseOpen); }
  { Safety s(lim); safetyIn(in, hot, cold, true, true, 0.5f);
    s.kick(0); CHECK(s.evaluate(2000, in) == Fault::None);
    CHECK(s.evaluate(3500, in) == Fault::ControlStall); }
  { Safety s(lim); safetyIn(in, hot, cold, true, true, 1.0f);   // runaway: 100 % і температура не росте
    Fault f = Fault::None;
    for (uint32_t t = 0; t <= 700000 && f == Fault::None; t += 1000) f = s.evaluate(t, in);
    CHECK(f == Fault::HotRunaway); }
  { Safety s(lim); Fault f = Fault::None;                         // нормальний розігрів не дає runaway
    float h2[5];
    for (uint32_t t = 0; t <= 1800000 && f == Fault::None; t += 1000) {
      for (int i = 0; i < 5; ++i) h2[i] = 25 + t / 1000.0f * 0.04f;
      safetyIn(in, h2, cold, true, true, 1.0f); f = s.evaluate(t, in); }
    CHECK(f == Fault::None); }
}

static void test_mass_tracker() {
  MassTracker feed(MassMode::Decreasing), dist(MassMode::Increasing);
  float w = 20.000f, d = 1.000f;
  feed.update(w); dist.update(d);
  // шум ±1 г не накопичується
  for (int i = 0; i < 100; ++i) { feed.update(w + ((i & 1) ? 0.001f : -0.001f)); dist.update(d + ((i & 1) ? 0.001f : -0.001f)); }
  NEAR(feed.total(), 0.0f, 0.001f); NEAR(dist.total(), 0.0f, 0.001f);
  // витрата 5 кг подачі, дистилят +4 кг
  for (int i = 1; i <= 500; ++i) { feed.update(w - i * 0.01f); dist.update(d + i * 0.008f); }
  NEAR(feed.total(), 5.0f, 0.02f); NEAR(dist.total(), 4.0f, 0.02f);
  // долив +10 кг і злив дистиляту: стрибки не враховуються
  float fw = w - 5.0f; feed.update(fw + 10.0f);
  NEAR(feed.total(), 5.0f, 0.02f); CHECK(feed.events() == 1);
  float dw = d + 4.0f; dist.update(0.5f);  // злив
  NEAR(dist.total(), 4.0f, 0.02f); CHECK(dist.events() == 1);
  // після цього витрата продовжується з нового рівня
  for (int i = 1; i <= 100; ++i) feed.update(fw + 10.0f - i * 0.01f);
  NEAR(feed.total(), 6.0f, 0.03f);
  (void)dw;
  // NaN ігнорується
  float t0 = feed.total(); feed.update(NAN); NEAR(feed.total(), t0, 1e-6f);
}

static void test_metrics() {
  Metrics m = computeMetrics(10.0f, 8.5f, 1.4f, 5.1f);
  NEAR(m.evapFraction, 0.85f, 1e-4f);
  NEAR(m.cf, 10.0f / 1.4f, 1e-3f);
  NEAR(m.massBalance, 0.1f, 1e-4f);
  NEAR(m.specificEnergy, 0.6f, 1e-4f);
  Metrics z = computeMetrics(0, 0, 0, 0);
  CHECK(std::isnan(z.cf) && std::isnan(z.evapFraction) && std::isnan(z.specificEnergy));
  NEAR(conductivityAt25(100.0f, 25.0f), 100.0f, 1e-3f);
  NEAR(conductivityAt25(120.0f, 35.0f), 100.0f, 1e-3f);
}

static void test_aggregator() {
  Aggregator<3> a;
  a.add(0, 10); a.add(0, 20); a.add(0, NAN); a.add(0, 30);
  NEAR(a.avg(0), 20.0f, 1e-5f); NEAR(a.min(0), 10.0f, 1e-5f); NEAR(a.max(0), 30.0f, 1e-5f);
  CHECK(a.count(0) == 3);
  CHECK(std::isnan(a.avg(1)));
  a.reset(); CHECK(std::isnan(a.avg(0)));
}

static void test_pump_cal() {
  PumpCal c;
  CHECK(std::isnan(c.flow(50)));
  CHECK(c.add(20, 10) && c.add(50, 40) && c.add(100, 100));
  CHECK(!c.add(80, 70));                 // порушено порядок duty
  NEAR(c.flow(35), 25.0f, 1e-3f);
  NEAR(c.duty(25), 35.0f, 1e-3f);
  NEAR(c.duty(70), 75.0f, 1e-3f);
  NEAR(c.duty(1000), 100.0f, 1e-3f);     // обмеження
}


// Замкнений контур: контролер + моделі гарячої і холодної плит.
struct ColdPlant {
  float T = 25, Tamb = 25, C = 5000;
  float step(float fanPct, float pumpPct, float qIn, float dt) {   // qIn — тепло від гарячої сторони, Вт
    float k = 6.0f + 0.5f * fanPct + 0.2f * pumpPct;                // Вт/К: чим більше охолодження, тим краще
    T += dt * (qIn - k * (T - Tamb)) / C;
    return T;
  }
};

static void test_controller_loop() {
  ControllerConfig cfg;
  cfg.hotPid.kp = 0.1f; cfg.hotPid.ki = 0.004f; cfg.hotPid.kd = 20.0f;
  cfg.coldPid.kp = 0.3f; cfg.coldPid.ki = 0.01f; cfg.coldPid.kd = 0.0f;
  Controller c(cfg);
  c.pumpCal().add(20, 10); c.pumpCal().add(100, 100);
  c.setpoints().hotC = 98; c.setpoints().coldC = 30; c.setpoints().feedGPerMin = 55;
  Plant hp; ColdPlant cp;
  float hot[5], cold[5]; CtrlInput in; in.hot = hot; in.nHot = 5; in.cold = cold; in.nCold = 5;
  CtrlOutput o; float feedAtStart = -1; uint32_t t = 0;
  c.start();
  CHECK(c.state() == State::Run);
  for (; t < 3 * 3600; ++t) {
    for (int i = 0; i < 5; ++i) { hot[i] = hp.T + (i - 2) * 0.3f; cold[i] = cp.T; }
    c.kickWatchdog(t * 1000);
    o = c.step(t * 1000, 1.0f, in);
    hp.step(o.heaterDuty, 1.0f);
    // тепло на холодну плиту ~ 300 Вт, коли гаряча прогріта
    cp.step(o.fanPct, o.coolPumpPct, hp.T > 60 ? 300.0f : 0.0f, 1.0f);
    if (feedAtStart < 0 && o.feedPumpPct > 0) feedAtStart = hp.T;
  }
  printf("  loop: hot=%.2f cold=%.2f heater=%.2f fan=%.0f%% pump=%.0f%% feed=%.1f%% (feed started at %.1f C)\n",
         o.hotMean, o.coldMean, o.heaterDuty, o.fanPct, o.coolPumpPct, o.feedPumpPct, feedAtStart);
  CHECK(o.state == State::Run && o.fault == Fault::None);
  NEAR(o.hotMean, 98.0f, 0.7f);
  NEAR(o.coldMean, 30.0f, 1.0f);
  CHECK(feedAtStart >= 89.5f);                   // подача не стартувала на холодній плиті
  NEAR(o.feedPumpPct, 60.0f, 0.5f);               // 55 г/хв за калібруванням (20%->10, 100%->100 г/хв) = 60 %
}

static void test_controller_states() {
  ControllerConfig cfg; Controller c(cfg);
  float hot[5] = {98, 98, 98, 98, 98}, cold[5] = {30, 30, 30, 30, 30};
  CtrlInput in; in.hot = hot; in.nHot = 5; in.cold = cold; in.nCold = 5;
  CtrlOutput o = c.step(0, 1, in);
  CHECK(o.state == State::Idle && o.heaterDuty == 0 && o.feedPumpPct == 0);
  c.start();
  o = c.step(1000, 1, in); CHECK(o.state == State::Run);
  c.stop(2000);
  o = c.step(3000, 1, in);
  CHECK(o.state == State::Cooldown && o.heaterDuty == 0 && o.fanPct == 100);
  float hotLow[5] = {40, 40, 40, 40, 40}; in.hot = hotLow;
  o = c.step(4000, 1, in); CHECK(o.state == State::Idle);
  // аварія: перегрів -> FAULT, нагрів 0, охолодження на максимум, скидання повертає в IDLE
  in.hot = hot; c.start(); c.step(5000, 1, in);
  float hotHot[5] = {98, 98, 120, 98, 98}; in.hot = hotHot;
  o = c.step(6000, 1, in);
  CHECK(o.state == State::Fault && o.fault == Fault::HotOverTemp && o.heaterDuty == 0 && o.coolPumpPct == 100);
  c.start(); CHECK(c.state() == State::Fault);          // start у FAULT ігнорується
  in.hot = hot; c.resetFault(7000); CHECK(c.state() == State::Idle);
}

static void test_controller_limits() {
  ControllerConfig cfg; Controller c(cfg);
  c.setpoints().hotC = 150;  // оператор помилився -> обмежено hotMaxSetC
  float hot[5] = {99.9f, 99.9f, 99.9f, 99.9f, 99.9f}, cold[5] = {30, 30, 30, 30, 30};
  CtrlInput in; in.hot = hot; in.nHot = 5; in.cold = cold; in.nCold = 5;
  c.start();
  CtrlOutput o; for (int t = 0; t < 50; ++t) o = c.step(t * 1000, 1, in);
  CHECK(o.heaterDuty < 0.5f);   // температура вже поряд із 100 °C-лімітом
  // ручний duty насоса
  c.setpoints().feedDutyManualPct = 42; hot[0]=hot[1]=hot[2]=hot[3]=hot[4]=95;
  o = c.step(60000, 1, in); NEAR(o.feedPumpPct, 42.0f, 1e-3f);
}

static void test_lineproto() {
  LineProto lp("swr");
  lp.tag("experiment", "exp 1,a=b").tag("empty", "  ").tag("cassette", "5 камер");
  lp.field("t_hot1", 97.5f).field("nan", NAN).field("m", 12.345678f).field("inf", INFINITY);
  std::string s = lp.str(1700000000);
  CHECK(s == "swr,experiment=exp\\ 1\\,a\\=b,cassette=5\\ камер t_hot1=97.5,m=12.3457 1700000000000000000");
  LineProto e("swr"); e.field("x", NAN); CHECK(e.str(1) == "" && e.empty());
  CHECK(sanitizeTag("a\nb\tc") == "a b c");
  CHECK(sanitizeTag("   ") == "");
  std::string longUa(60, 'x'); CHECK(sanitizeTag(longUa, 40).size() == 40);
  std::string ua = "ааааааааааааааааааааааааа";   // 25 символів по 2 байти
  std::string cut = sanitizeTag(ua, 41);          // 41 попадає в середину символу -> 40 байт
  CHECK(cut.size() == 40);
}

static void test_ctrl_setters() {
  Controller c; PidParams p; p.kp = 0.5f; p.ki = 0.01f; p.kd = 3;
  c.setHotPid(p); NEAR(c.config().hotPid.kp, 0.5f, 1e-6f);
  c.pumpCal().add(10, 5); c.pumpCal().add(90, 80);
  CHECK(c.pumpCal().size() == 2); NEAR(c.pumpCal().pointFlow(1), 80.0f, 1e-6f);
}

int main() {
  test_pid_plant(); test_pid_disturbance(); test_pid_antiwindup(); test_pid_nan();
  test_slow_pwm(); test_safety(); test_mass_tracker(); test_metrics(); test_aggregator(); test_pump_cal();
  test_controller_loop(); test_controller_states(); test_controller_limits();
  test_lineproto(); test_ctrl_setters();
  printf("%d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
