// Стенд випарної касети SWR — прошивка ESP32.
// Залежить від lib/swr_core (чиста логіка, тестується на ПК) і src/drivers.h (залізо).
// Правило: control-задача НІКОЛИ не торкається SD/мережі — лише ставить записи в чергу для логера.
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <SD.h>
#include <time.h>
#include <WiFi.h>
#include "app.h"
#include "swr_core/slow_pwm.h"
#include "swr_core/mass_tracker.h"
#include "swr_core/aggregator.h"

using namespace swr;

const char* const CH_NAME[NCH] = {
  "t_hot1", "t_hot2", "t_hot3", "t_hot4", "t_hot5",
  "t_cold1", "t_cold2", "t_cold3", "t_cold4", "t_cold5",
  "t_feed", "t_air", "m_feed_kg", "m_dist_kg", "m_conc_kg",
  "p_heater_w", "p_feedpump_w", "p_coolpump_w", "p_fan_w", "p_board_w",
  "cond_us_cm", "heater_duty", "feed_pct"
};

// ---------- Об'єкти ----------
static Mcp23017Out mcp;
static Max31856Bank tcBank;
static Ina226 inaFeed, inaCool, inaFan, inaBoard;
static Pzem pzem;
Scale scFeed, scDist, scConc;
static Ds18 ds18;
static Conductivity cond;

Controller ctrl;
static SlowPwm ssrPwm(SSR_WINDOW_MS);
static MassTracker mtFeed(MassMode::Decreasing), mtDist(MassMode::Increasing), mtConc(MassMode::Increasing);
static Aggregator<NCH> agg;

SemaphoreHandle_t gMux, gSdMux;
QueueHandle_t gLogQueue;
bool gSdOk = false;

// ---------- Стан (під gMux) ----------
static Snapshot gSnap;
static ExpMeta gMeta;
static bool expActive = false;
static uint32_t expStartMs = 0, expElapsedS = 0;   // секундомір експерименту
static double eDcKwh = 0;
static uint32_t pzemBaseWh = 0, pzemLastWh = 0; static bool pzemBaseSet = false;
static uint32_t lastFlushS = 0;

// Незалежний від control-задачі канал до SSR-задачі
static volatile float gHeaterDuty = 0;
static volatile uint32_t gControlBeatMs = 0;
static volatile bool gHeaterAllowed = false;

static bool levelOk() { return digitalRead(pins::LEVEL) == (LEVEL_ACTIVE_HIGH ? HIGH : LOW); }
static bool fuseOk() { return digitalRead(pins::FUSE_OK) == (FUSE_OK_ACTIVE_HIGH ? HIGH : LOW); }

static void pwmPct(int chan, float pct) {
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  ledcWrite(chan, (uint32_t)(pct / 100.0f * ((1 << PWM_BITS) - 1)));
}

// ---------- Швидка задача: SSR + опитування ваг/DS18B20 (20 мс) ----------
// Незалежний захист: якщо control-задача не оновлювала heartbeat > 3 с — нагрів вимкнено.
static void taskFast(void*) {
  for (;;) {
    scFeed.poll(); scDist.poll(); scConc.poll(); ds18.poll();
    bool alive = (millis() - gControlBeatMs) < 3000;
    bool on = false;
    if (alive && gHeaterAllowed) { ssrPwm.setDuty(gHeaterDuty); on = ssrPwm.tick(millis()); }
    else { ssrPwm.forceOff(); }
    digitalWrite(pins::SSR, on ? HIGH : LOW);
    vTaskDelay(pdMS_TO_TICKS(SSR_TICK_MS));
  }
}

// ---------- Публічний API ----------
void snapshotGet(Snapshot& out) {
  xSemaphoreTake(gMux, portMAX_DELAY);
  out = gSnap;
  xSemaphoreGive(gMux);
}

static bool validId(const char* id) {
  if (!id[0]) return false;
  for (const char* p = id; *p; ++p)
    if (!(isalnum((unsigned char)*p) || *p == '_' || *p == '-')) return false;
  return true;
}

String appStartExperiment(const ExpMeta& metaIn) {
  ExpMeta meta = metaIn;
  if (!meta.id[0]) {
    int64_t t = epochNow();
    snprintf(meta.id, sizeof meta.id, "exp_%lld", (long long)(t ? t : (int64_t)(millis() / 1000)));
  }
  if (!validId(meta.id)) return "ID: лише літери латиницею, цифри, '_' і '-'";

  String csvPath = String("/logs/") + meta.id + ".csv";
  if (gSdOk) {
    xSemaphoreTake(gSdMux, portMAX_DELAY);
    bool exists = SD.exists(csvPath);
    xSemaphoreGive(gSdMux);
    if (exists) return "Експеримент з таким ID вже існує";
  }

  xSemaphoreTake(gMux, portMAX_DELAY);
  if (ctrl.state() != State::Idle || expActive) { xSemaphoreGive(gMux); return "Стенд не в стані IDLE"; }
  gMeta = meta;
  mtFeed.reset(); mtDist.reset(); mtConc.reset();
  agg.reset(); eDcKwh = 0; pzemBaseSet = false; lastFlushS = millis() / 1000;
  expActive = true;
  expStartMs = millis(); expElapsedS = 0;
  ctrl.start();
  xSemaphoreGive(gMux);

  if (gSdOk) {   // meta-файл поряд із CSV
    xSemaphoreTake(gSdMux, portMAX_DELAY);
    SD.mkdir("/logs");
    File f = SD.open(String("/logs/") + meta.id + ".meta.txt", "w");
    if (f) {
      f.printf("id=%s\ncassette=%s\nwater=%s\nnotes=%s\nstart_epoch=%lld\n",
               meta.id, meta.cassette, meta.water, meta.notes, (long long)epochNow());
      f.close();
    }
    xSemaphoreGive(gSdMux);
  }
  Serial.printf("[exp] start id=%s\n", meta.id);
  return "";
}

void appStop() { xSemaphoreTake(gMux, portMAX_DELAY); ctrl.stop(millis()); xSemaphoreGive(gMux); }
void appResetFault() { xSemaphoreTake(gMux, portMAX_DELAY); ctrl.resetFault(millis()); xSemaphoreGive(gMux); }

void appSetSetpoints(float hot, float cold, float feedGpm, float feedPct) {
  xSemaphoreTake(gMux, portMAX_DELAY);
  Setpoints& sp = ctrl.setpoints();
  sp.hotC = hot; sp.coldC = cold; sp.feedGPerMin = feedGpm; sp.feedDutyManualPct = feedPct;
  xSemaphoreGive(gMux);
  settingsSaveSetpoints();
}

// ---------- Control-задача (1 с): датчики -> регулятор -> виконавці -> агрегація ----------
static void fillRecord(LogRecord& r, State st, Fault fl, const Metrics& m, float eHeater, float eTot) {
  r.uptimeS = millis() / 1000; r.expElapsedS = expElapsedS; r.epoch = epochNow(); r.state = st; r.fault = fl;
  for (int i = 0; i < NCH; ++i) { r.avg[i] = agg.avg(i); r.mn[i] = agg.min(i); r.mx[i] = agg.max(i); }
  r.m = m; r.eHeater = eHeater; r.eDc = (float)eDcKwh; r.eTot = eTot;
  r.refill = mtFeed.events() + mtDist.events() + mtConc.events();
  strlcpy(r.expId, gMeta.id, sizeof r.expId);
  strlcpy(r.cassette, gMeta.cassette, sizeof r.cassette);
  strlcpy(r.water, gMeta.water, sizeof r.water);
}

static void taskControl(void*) {
  TickType_t last = xTaskGetTickCount();
  uint32_t prevMs = millis();
  for (;;) {
    uint32_t now = millis();
    float dt = (now - prevMs) / 1000.0f; prevMs = now; if (dt <= 0) dt = 1;

    // --- читання датчиків (без мьютекса) ---
    float hot[N_TC_HOT], cold[N_TC_COLD];
    for (int i = 0; i < N_TC_HOT; ++i) hot[i] = tcBank.read(i);
    for (int i = 0; i < N_TC_COLD; ++i) cold[i] = tcBank.read(N_TC_HOT + i);

    float v, a;
    float pFeed = NAN, pCool = NAN, pFan = NAN, pBoard = NAN, pHeater = NAN;
    if (inaFeed.read(v, a)) pFeed = v * a;
    if (inaCool.read(v, a)) pCool = v * a;
    if (inaFan.read(v, a)) pFan = v * a;
    if (inaBoard.read(v, a)) pBoard = v * a;
    bool pzOk = pzem.read();
    if (pzOk) pHeater = pzem.watts;

    float kgFeed = scFeed.kg(), kgDist = scDist.kg(), kgConc = scConc.kg();
    float tAir = ds18.air(), tFeed = ds18.feed();
    float cu = cond.usCm();
    float cu25 = std::isnan(tAir) ? cu : conductivityAt25(cu, tAir);

    CtrlInput in; in.hot = hot; in.nHot = N_TC_HOT; in.cold = cold; in.nCold = N_TC_COLD;
    in.levelOk = levelOk(); in.fuseOk = fuseOk();

    // --- регулювання та облік (під мьютексом; без SD і мережі) ---
    LogRecord rec; bool sendRec = false;
    xSemaphoreTake(gMux, portMAX_DELAY);
    if (pzOk) {
      pzemLastWh = pzem.energyWh;
      if (expActive && !pzemBaseSet) { pzemBaseWh = pzem.energyWh; pzemBaseSet = true; }
    }
    ctrl.kickWatchdog(now);
    CtrlOutput o = ctrl.step(now, dt, in);
    gHeaterAllowed = (o.state == State::Run);
    gHeaterDuty = o.heaterDuty;
    pwmPct(0, o.feedPumpPct); pwmPct(1, o.coolPumpPct); pwmPct(2, o.fanPct);

    float eHeater = pzemBaseSet ? (pzemLastWh - pzemBaseWh) / 1000.0f : NAN;
    float eTot = (std::isnan(eHeater) ? 0 : eHeater) + (float)eDcKwh;
    Metrics m = computeMetrics(mtFeed.total(), mtDist.total(), mtConc.total(), eTot);

    if (expActive) {
      expElapsedS = (now - expStartMs) / 1000;
      mtFeed.update(kgFeed); mtDist.update(kgDist); mtConc.update(kgConc);
      double pdc = 0; for (float p : {pFeed, pCool, pFan, pBoard}) if (!std::isnan(p)) pdc += p;
      eDcKwh += pdc * dt / 3.6e6;
      for (int i = 0; i < N_TC_HOT; ++i) agg.add(T_HOT1 + i, hot[i]);
      for (int i = 0; i < N_TC_COLD; ++i) agg.add(T_COLD1 + i, cold[i]);
      agg.add(T_FEED, tFeed); agg.add(T_AIR, tAir);
      agg.add(M_FEED, kgFeed); agg.add(M_DIST, kgDist); agg.add(M_CONC, kgConc);
      agg.add(P_HEATER, pHeater); agg.add(P_FEED, pFeed); agg.add(P_COOL, pCool);
      agg.add(P_FAN, pFan); agg.add(P_BOARD, pBoard);
      agg.add(COND, cu25); agg.add(HEATER_DUTY, o.heaterDuty); agg.add(FEED_PCT, o.feedPumpPct);

      uint32_t nowS = now / 1000;
      bool finished = (o.state == State::Idle);          // cooldown завершено або скинуто аварію
      if (finished || nowS - lastFlushS >= LOG_PERIOD_S) {
        lastFlushS = nowS;
        fillRecord(rec, o.state, o.fault, m, eHeater, eTot);
        agg.reset(); sendRec = true;
      }
      if (finished) { expActive = false; Serial.println("[exp] finished"); }
    }

    // знімок для веб-інтерфейсу
    Snapshot& s = gSnap;
    s.uptimeS = now / 1000; s.state = o.state; s.fault = o.fault;
    for (int i = 0; i < N_TC_HOT; ++i) s.hot[i] = hot[i];
    for (int i = 0; i < N_TC_COLD; ++i) s.cold[i] = cold[i];
    s.tFeed = tFeed; s.tAir = tAir; s.kgFeed = kgFeed; s.kgDist = kgDist; s.kgConc = kgConc;
    s.pHeater = pHeater; s.pFeed = pFeed; s.pCool = pCool; s.pFan = pFan; s.pBoard = pBoard; s.cond = cu25;
    s.heaterDuty = o.heaterDuty; s.feedPct = o.feedPumpPct; s.coolPct = o.coolPumpPct; s.fanPct = o.fanPct;
    s.hotMean = o.hotMean; s.coldMean = o.coldMean; s.m = m; s.eHeater = eHeater; s.eDc = (float)eDcKwh; s.eTot = eTot;
    s.refillEvents = mtFeed.events() + mtDist.events() + mtConc.events();
    s.expActive = expActive; s.expElapsedS = expElapsedS; strlcpy(s.expId, gMeta.id, sizeof s.expId);
    s.levelOk = in.levelOk; s.fuseOk = in.fuseOk;
    s.spHot = ctrl.setpoints().hotC; s.spCold = ctrl.setpoints().coldC;
    s.spFeedGpm = ctrl.setpoints().feedGPerMin; s.spFeedPct = ctrl.setpoints().feedDutyManualPct;
    xSemaphoreGive(gMux);

    if (sendRec) xQueueSend(gLogQueue, &rec, 0);     // не блокуємо control, якщо черга повна
    gControlBeatMs = millis();
    vTaskDelayUntil(&last, pdMS_TO_TICKS(CONTROL_PERIOD_MS));
  }
}

// ---------- Serial-команди (налагодження; основний інтерфейс — веб) ----------
static Scale* scaleByName(const String& n) { return n == "feed" ? &scFeed : n == "dist" ? &scDist : n == "conc" ? &scConc : nullptr; }

static void handleCommand(String line) {
  line.trim(); if (!line.length()) return;
  int sp = line.indexOf(' ');
  String cmd = sp < 0 ? line : line.substring(0, sp), arg = sp < 0 ? String("") : line.substring(sp + 1);
  arg.trim();
  Snapshot s; snapshotGet(s);
  if (cmd == "start") { ExpMeta m; strlcpy(m.id, arg.c_str(), sizeof m.id); String e = appStartExperiment(m); if (e.length()) Serial.println(e); }
  else if (cmd == "stop") appStop();
  else if (cmd == "reset") appResetFault();
  else if (cmd == "hot") appSetSetpoints(arg.toFloat(), s.spCold, s.spFeedGpm, s.spFeedPct);
  else if (cmd == "cold") appSetSetpoints(s.spHot, arg.toFloat(), s.spFeedGpm, s.spFeedPct);
  else if (cmd == "feed") appSetSetpoints(s.spHot, s.spCold, arg.toFloat(), -1);
  else if (cmd == "feedpct") appSetSetpoints(s.spHot, s.spCold, s.spFeedGpm, arg.toFloat());
  else if (cmd == "tare") { Scale* sc = scaleByName(arg); if (sc) { sc->tare(); settingsSaveScales(); Serial.println("tared"); } }
  else if (cmd == "status") {
    Serial.printf("state=%s fault=%s hot=%.1f/%.1f cold=%.1f/%.1f exp=%s wifi=%d time=%d sd=%d\n",
                  stateName(s.state), faultName(s.fault), s.hotMean, s.spHot, s.coldMean, s.spCold,
                  s.expActive ? s.expId : "-", wifiUp(), timeOk(), gSdOk);
    Serial.printf("masses: feed=%.3f dist=%.3f conc=%.3f kg\n", s.kgFeed, s.kgDist, s.kgConc);
    if (wifiUp()) Serial.printf("web: http://%s/  (http://swr-stand.local/)\n", WiFi.localIP().toString().c_str());
  }
  else Serial.println("команди: start [id] | stop | reset | hot T | cold T | feed г/хв | feedpct % | tare feed|dist|conc | status (решта — у веб-інтерфейсі)");
}

void setup() {
  // перше — безпечні стани виходів
  pinMode(pins::SSR, OUTPUT); digitalWrite(pins::SSR, LOW);
  pinMode(pins::LEVEL, INPUT); pinMode(pins::FUSE_OK, INPUT);
  Serial.begin(115200);
  gMux = xSemaphoreCreateMutex(); gSdMux = xSemaphoreCreateMutex();
  gLogQueue = xQueueCreate(20, sizeof(LogRecord));   // ~5 хв буфера, якщо SD зайнята

  ledcSetup(0, PWM_FREQ_HZ, PWM_BITS); ledcAttachPin(pins::PWM_FEED, 0);
  ledcSetup(1, PWM_FREQ_HZ, PWM_BITS); ledcAttachPin(pins::PWM_COOL, 1);
  ledcSetup(2, PWM_FREQ_HZ, PWM_BITS); ledcAttachPin(pins::PWM_FAN, 2);
  pwmPct(0, 0); pwmPct(1, 0); pwmPct(2, 0);

  Wire.begin(pins::I2C_SDA, pins::I2C_SCL, 400000);
  SPI.begin(pins::SPI_SCK, pins::SPI_MISO, pins::SPI_MOSI);
  bool okMcp = mcp.begin(addr::MCP23017);
  bool okTc = okMcp && tcBank.begin(&mcp, N_TC);
  bool okIna = inaFeed.begin(addr::INA_FEED, INA_SHUNT_OHM) & inaCool.begin(addr::INA_COOL, INA_SHUNT_OHM) &
               inaFan.begin(addr::INA_FAN, INA_SHUNT_OHM) & inaBoard.begin(addr::INA_BOARD, INA_SHUNT_OHM);
  pzem.begin();
  scFeed.begin(pins::HX_FEED_DOUT, pins::HX_FEED_SCK, HX_DEFAULT_COUNTS_PER_KG);
  scDist.begin(pins::HX_DIST_DOUT, pins::HX_DIST_SCK, HX_DEFAULT_COUNTS_PER_KG);
  scConc.begin(pins::HX_CONC_DOUT, pins::HX_CONC_SCK, HX_DEFAULT_COUNTS_PER_KG);
  ds18.begin();
  bool okCond = cond.begin();
  gSdOk = SD.begin(pins::SD_CS);
  Serial.printf("[init] mcp=%d tc=%d ina=%d cond=%d sd=%d\n", okMcp, okTc, okIna, okCond, gSdOk);

  // Налаштування регулятора за замовчуванням (ПІД підібрати на реальній касеті; далі — з NVS)
  ControllerConfig cfg;
  cfg.hotPid.kp = 0.1f; cfg.hotPid.ki = 0.004f; cfg.hotPid.kd = 20.0f;
  cfg.coldPid.kp = 0.3f; cfg.coldPid.ki = 0.01f;
  ctrl = Controller(cfg);
  ctrl.pumpCal().add(20, 10); ctrl.pumpCal().add(100, 100);   // ЗАГЛУШКА до калібрування насоса
  settingsLoad();

  netBegin(); webBegin(); loggerBegin(); cloudBegin();

  xTaskCreatePinnedToCore(taskFast, "fast", 4096, nullptr, 3, nullptr, 1);
  xTaskCreatePinnedToCore(taskControl, "control", 8192, nullptr, 2, nullptr, 1);
  handleCommand("help");
}

void loop() {
  static String buf;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') { handleCommand(buf); buf = ""; } else buf += c;
  }
  webLoop();
  delay(5);
}
