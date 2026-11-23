#pragma once
// Спільні типи й оголошення застосунку (прошивка ESP32).
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <string>
#include "config.h"
#include "drivers.h"
#include "swr_core/controller.h"
#include "swr_core/metrics.h"

// ---------- Канали логування ----------
enum Ch {
  T_HOT1, T_HOT2, T_HOT3, T_HOT4, T_HOT5,
  T_COLD1, T_COLD2, T_COLD3, T_COLD4, T_COLD5,
  T_FEED, T_AIR, M_FEED, M_DIST, M_CONC,
  P_HEATER, P_FEED, P_COOL, P_FAN, P_BOARD,
  COND, HEATER_DUTY, FEED_PCT, NCH
};
extern const char* const CH_NAME[NCH];

// ---------- Метадані експерименту ----------
struct ExpMeta {
  char id[32] = "";
  char cassette[48] = "";   // конфігурація касети (кількість камер, матеріал гнота...)
  char water[64] = "";      // склад води
  char notes[160] = "";     // примітки (лише у meta-файлі, не в хмарі)
};

// ---------- Миттєвий знімок для веб-інтерфейсу ----------
struct Snapshot {
  uint32_t uptimeS = 0;
  swr::State state = swr::State::Idle;
  swr::Fault fault = swr::Fault::None;
  float hot[N_TC_HOT], cold[N_TC_COLD];
  float tFeed = NAN, tAir = NAN;
  float kgFeed = NAN, kgDist = NAN, kgConc = NAN;
  float pHeater = NAN, pFeed = NAN, pCool = NAN, pFan = NAN, pBoard = NAN;
  float cond = NAN;
  float heaterDuty = 0, feedPct = 0, coolPct = 0, fanPct = 0, hotMean = NAN, coldMean = NAN;
  swr::Metrics m;
  float eHeater = NAN, eDc = 0, eTot = 0;
  int refillEvents = 0;
  bool expActive = false;
  uint32_t expElapsedS = 0;     // секундомір експерименту, с (зупиняється після завершення)
  char expId[32] = "";
  bool levelOk = false, fuseOk = false;
  float spHot = 0, spCold = 0, spFeedGpm = 0, spFeedPct = -1;
};

// ---------- Запис для логера (15 с) ----------
struct LogRecord {
  uint32_t uptimeS = 0;
  uint32_t expElapsedS = 0;               // час від старту експерименту, с
  int64_t epoch = 0;                      // 0 = час невідомий
  swr::State state = swr::State::Idle;
  swr::Fault fault = swr::Fault::None;
  float avg[NCH], mn[NCH], mx[NCH];
  swr::Metrics m;
  float eHeater = NAN, eDc = 0, eTot = 0;
  int refill = 0;
  char expId[32] = "", cassette[48] = "", water[64] = "";
};

// ---------- Спільні об'єкти (визначені в main.cpp) ----------
extern SemaphoreHandle_t gMux;      // захищає ctrl, gSnap, gMeta
extern SemaphoreHandle_t gSdMux;    // захищає SD
extern QueueHandle_t gLogQueue;     // LogRecord -> logger
extern swr::Controller ctrl;
extern Scale scFeed, scDist, scConc;
extern bool gSdOk;

// ---------- API застосунку (main.cpp) ----------
void snapshotGet(Snapshot& out);
String appStartExperiment(const ExpMeta& meta);   // "" = успіх, інакше текст помилки
void appStop();
void appResetFault();
void appSetSetpoints(float hot, float cold, float feedGpm, float feedPct);

// ---------- Налаштування в NVS (settings.cpp) ----------
void settingsLoad();
void settingsSaveScales();
void settingsSavePump();
void settingsSaveSetpoints();
void settingsSavePid();

// ---------- Мережа (net.cpp, web.cpp, cloud.cpp, logger.cpp) ----------
void netBegin();
bool wifiUp();
bool timeOk();
int64_t epochNow();
void webBegin();
void webLoop();
void loggerBegin();
void cloudBegin();
void cloudEnqueue(const std::string& line);   // додає рядок line protocol в outbox на SD
struct CloudStatus { bool enabled = false; uint32_t lastOkS = 0; int lastCode = 0; uint32_t sentLines = 0; uint32_t pendingBytes = 0; };
CloudStatus cloudStatus();
