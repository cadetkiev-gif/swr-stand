// Логер: приймає записи з черги (15 с), пише CSV на SD і ставить рядок line protocol в outbox для хмари.
#include <SD.h>
#include "app.h"
#include "swr_core/lineproto.h"

using namespace swr;

static void csvHeader(File& f) {
  f.print("time,uptime_s,exp,state,fault,elapsed_s");
  for (int i = 0; i < NCH; ++i) f.printf(",%s_avg,%s_min,%s_max", CH_NAME[i], CH_NAME[i], CH_NAME[i]);
  f.println(",feed_used_kg,dist_kg,conc_kg,evap_frac,cf,mass_bal_kg,e_heater_kwh,e_dc_kwh,e_total_kwh,spec_kwh_per_kg,refill_events");
}
static void putF(File& f, float v, int dec = 3) { f.print(','); if (!std::isnan(v)) f.print(v, dec); }

static void writeCsv(const LogRecord& r) {
  if (!gSdOk) return;
  xSemaphoreTake(gSdMux, portMAX_DELAY);
  SD.mkdir("/logs");
  String path = String("/logs/") + r.expId + ".csv";
  bool isNew = !SD.exists(path);
  File f = SD.open(path, FILE_APPEND);
  if (!f) { Serial.println("[sd] open failed"); xSemaphoreGive(gSdMux); return; }
  if (isNew) csvHeader(f);
  if (r.epoch) {
    time_t t = (time_t)r.epoch; struct tm tmv; gmtime_r(&t, &tmv);
    char buf[24]; strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tmv); f.print(buf);
  }
  f.printf(",%lu,%s,%s,%s,%lu", (unsigned long)r.uptimeS, r.expId, stateName(r.state), faultName(r.fault), (unsigned long)r.expElapsedS);
  for (int i = 0; i < NCH; ++i) { putF(f, r.avg[i]); putF(f, r.mn[i]); putF(f, r.mx[i]); }
  putF(f, r.m.feedUsed); putF(f, r.m.dist); putF(f, r.m.conc); putF(f, r.m.evapFraction, 4); putF(f, r.m.cf, 3);
  putF(f, r.m.massBalance); putF(f, r.eHeater, 4); putF(f, r.eDc, 5); putF(f, r.eTot, 4); putF(f, r.m.specificEnergy, 4);
  f.print(','); f.print(r.refill);
  f.println();
  f.close();
  xSemaphoreGive(gSdMux);
}

// У хмару — лише середні (економія активних серій: безкоштовний тариф має ліміт 10k).
static std::string buildLine(const LogRecord& r) {
  if (!r.epoch) return "";                         // без часу в хмару не відправляємо
  LineProto lp("swr");
  lp.tag("experiment", r.expId).tag("cassette", r.cassette).tag("water", r.water);
  for (int i = 0; i < NCH; ++i) lp.field(CH_NAME[i], r.avg[i]);
  lp.field("feed_used_kg", r.m.feedUsed).field("dist_kg", r.m.dist).field("conc_kg", r.m.conc)
    .field("evap_frac", r.m.evapFraction).field("cf", r.m.cf).field("mass_bal_kg", r.m.massBalance)
    .field("e_heater_kwh", r.eHeater).field("e_dc_kwh", r.eDc).field("e_total_kwh", r.eTot)
    .field("spec_kwh_per_kg", r.m.specificEnergy).field("refill_events", (float)r.refill)
    .field("elapsed_s", (float)r.expElapsedS).field("state", (float)static_cast<int>(r.state)).field("fault", (float)static_cast<int>(r.fault));
  return lp.str(r.epoch);
}

static void taskLogger(void*) {
  LogRecord r;
  for (;;) {
    if (xQueueReceive(gLogQueue, &r, portMAX_DELAY)) {
      writeCsv(r);
      std::string line = buildLine(r);
      if (!line.empty()) cloudEnqueue(line);
      Serial.printf("[log] %s +%lus %s hot=%.1f cold=%.1f feed_used=%.3f dist=%.3f conc=%.3f CF=%.2f E=%.3f kWh\n",
                    r.expId, (unsigned long)r.expElapsedS, stateName(r.state), r.avg[T_HOT1], r.avg[T_COLD1], r.m.feedUsed, r.m.dist, r.m.conc, r.m.cf, r.eTot);
    }
  }
}

void loggerBegin() { xTaskCreatePinnedToCore(taskLogger, "logger", 8192, nullptr, 1, nullptr, 0); }
