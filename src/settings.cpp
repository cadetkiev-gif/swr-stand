// Збереження налаштувань у NVS (Preferences): калібрування ваг, насоса, уставки, ПІД.
#include <Preferences.h>
#include "app.h"

static Preferences pref;

static void loadScale(const char* name, Scale& s) {
  char ko[20], kk[20]; snprintf(ko, sizeof ko, "%s_off", name); snprintf(kk, sizeof kk, "%s_k", name);
  float off = pref.getFloat(ko, 0), k = pref.getFloat(kk, HX_DEFAULT_COUNTS_PER_KG);
  s.setCal(off, k);
}
static void saveScale(const char* name, Scale& s) {
  char ko[20], kk[20]; snprintf(ko, sizeof ko, "%s_off", name); snprintf(kk, sizeof kk, "%s_k", name);
  pref.putFloat(ko, s.offset()); pref.putFloat(kk, s.countsPerKg());
}

void settingsLoad() {
  pref.begin("swr", false);
  loadScale("feed", scFeed); loadScale("dist", scDist); loadScale("conc", scConc);

  int n = pref.getInt("pump_n", 0);
  if (n >= 2 && n <= swr::PumpCal::kMax) {
    ctrl.pumpCal().clear();
    for (int i = 0; i < n; ++i) {
      char kd[12], kg[12]; snprintf(kd, sizeof kd, "pd%d", i); snprintf(kg, sizeof kg, "pg%d", i);
      ctrl.pumpCal().add(pref.getFloat(kd, 0), pref.getFloat(kg, 0));
    }
  }
  swr::Setpoints& sp = ctrl.setpoints();
  sp.hotC = pref.getFloat("sp_hot", sp.hotC);
  sp.coldC = pref.getFloat("sp_cold", sp.coldC);
  sp.feedGPerMin = pref.getFloat("sp_feed", 0);
  sp.feedDutyManualPct = pref.getFloat("sp_feedp", -1);

  swr::PidParams h = ctrl.config().hotPid, c = ctrl.config().coldPid;
  h.kp = pref.getFloat("h_kp", h.kp); h.ki = pref.getFloat("h_ki", h.ki); h.kd = pref.getFloat("h_kd", h.kd);
  c.kp = pref.getFloat("c_kp", c.kp); c.ki = pref.getFloat("c_ki", c.ki); c.kd = pref.getFloat("c_kd", c.kd);
  ctrl.setHotPid(h); ctrl.setColdPid(c);
}

void settingsSaveScales() { saveScale("feed", scFeed); saveScale("dist", scDist); saveScale("conc", scConc); }

void settingsSavePump() {
  int n = ctrl.pumpCal().size();
  pref.putInt("pump_n", n);
  for (int i = 0; i < n; ++i) {
    char kd[12], kg[12]; snprintf(kd, sizeof kd, "pd%d", i); snprintf(kg, sizeof kg, "pg%d", i);
    pref.putFloat(kd, ctrl.pumpCal().pointDuty(i)); pref.putFloat(kg, ctrl.pumpCal().pointFlow(i));
  }
}

void settingsSaveSetpoints() {
  swr::Setpoints& sp = ctrl.setpoints();
  pref.putFloat("sp_hot", sp.hotC); pref.putFloat("sp_cold", sp.coldC);
  pref.putFloat("sp_feed", sp.feedGPerMin); pref.putFloat("sp_feedp", sp.feedDutyManualPct);
}

void settingsSavePid() {
  const swr::PidParams& h = ctrl.config().hotPid; const swr::PidParams& c = ctrl.config().coldPid;
  pref.putFloat("h_kp", h.kp); pref.putFloat("h_ki", h.ki); pref.putFloat("h_kd", h.kd);
  pref.putFloat("c_kp", c.kp); pref.putFloat("c_ki", c.ki); pref.putFloat("c_kd", c.kd);
}
