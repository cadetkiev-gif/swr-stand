// Веб-інтерфейс на ESP32 (WebServer). Усі запити — з HTTP Basic авторизацією (керуємо нагрівачем!).
#include <WebServer.h>
#include <WiFi.h>
#include <SD.h>
#include "app.h"
#include "secrets.h"
#include "web_page.h"

using namespace swr;

static WebServer server(80);

static bool auth() {
  if (server.authenticate(WEB_USER, WEB_PASS)) return true;
  server.requestAuthentication();
  return false;
}
#define AUTH() do { if (!auth()) return; } while (0)

// ---- JSON-хелпери ----
static void jf(String& s, const char* k, float v, int d = 3) {
  s += '"'; s += k; s += "\":";
  if (std::isnan(v) || std::isinf(v)) s += "null"; else s += String(v, d);
  s += ',';
}
static void jfArr(String& s, const char* k, const float* v, int n, int d = 2) {
  s += '"'; s += k; s += "\":[";
  for (int i = 0; i < n; ++i) { if (std::isnan(v[i])) s += "null"; else s += String(v[i], d); if (i + 1 < n) s += ','; }
  s += "],";
}

static void handleStatus() {
  AUTH();
  Snapshot z; snapshotGet(z);
  xSemaphoreTake(gMux, portMAX_DELAY);               // копія ПІД і калібрування насоса
  PidParams hp = ctrl.config().hotPid, cp = ctrl.config().coldPid;
  PumpCal pump = ctrl.pumpCal();
  xSemaphoreGive(gMux);
  CloudStatus cs = cloudStatus();
  String s; s.reserve(2200);
  s += '{';
  s += "\"state\":\""; s += stateName(z.state); s += "\",\"fault\":\""; s += faultName(z.fault); s += "\",";
  jfArr(s, "hot", z.hot, N_TC_HOT); jfArr(s, "cold", z.cold, N_TC_COLD);
  jf(s, "hotMean", z.hotMean, 2); jf(s, "coldMean", z.coldMean, 2); jf(s, "tFeed", z.tFeed, 2); jf(s, "tAir", z.tAir, 2);
  jf(s, "heater", z.heaterDuty); jf(s, "feedPct", z.feedPct, 1); jf(s, "coolPct", z.coolPct, 1); jf(s, "fanPct", z.fanPct, 1);
  jf(s, "cond", z.cond, 2);
  s += "\"kg\":{"; jf(s, "feed", z.kgFeed); jf(s, "dist", z.kgDist); jf(s, "conc", z.kgConc); s += "\"_\":0},";
  s += "\"p\":{"; jf(s, "heater", z.pHeater, 1); jf(s, "feed", z.pFeed, 2); jf(s, "cool", z.pCool, 2); jf(s, "fan", z.pFan, 2); jf(s, "board", z.pBoard, 2); s += "\"_\":0},";
  s += "\"e\":{"; jf(s, "heater", z.eHeater, 4); jf(s, "dc", z.eDc, 5); jf(s, "tot", z.eTot, 4); s += "\"_\":0},";
  s += "\"m\":{"; jf(s, "feedUsed", z.m.feedUsed); jf(s, "dist", z.m.dist); jf(s, "conc", z.m.conc); jf(s, "evap", z.m.evapFraction, 4);
  jf(s, "cf", z.m.cf); jf(s, "bal", z.m.massBalance); jf(s, "spec", z.m.specificEnergy, 4); s += "\"_\":0},";
  s += "\"refills\":" + String(z.refillEvents) + ",";
  s += "\"exp\":{\"active\":" + String(z.expActive ? "true" : "false") + ",\"elapsed\":" + String((unsigned long)z.expElapsedS) + ",\"id\":\"" + z.expId + "\"},";
  s += "\"level\":" + String(z.levelOk ? "true" : "false") + ",\"fuse\":" + String(z.fuseOk ? "true" : "false") + ",";
  s += "\"sd\":" + String(gSdOk ? "true" : "false") + ",";
  s += "\"sp\":{"; jf(s, "hot", z.spHot, 1); jf(s, "cold", z.spCold, 1); jf(s, "feed", z.spFeedGpm, 1); jf(s, "feedPct", z.spFeedPct, 1); s += "\"_\":0},";
  s += "\"pid\":{"; jf(s, "h_kp", hp.kp, 5); jf(s, "h_ki", hp.ki, 6); jf(s, "h_kd", hp.kd, 3);
  jf(s, "c_kp", cp.kp, 5); jf(s, "c_ki", cp.ki, 6); jf(s, "c_kd", cp.kd, 3); s += "\"_\":0},";
  s += "\"pump\":[";
  for (int i = 0; i < pump.size(); ++i) {
    s += '['; s += String(pump.pointDuty(i), 1); s += ','; s += String(pump.pointFlow(i), 1); s += ']';
    if (i + 1 < pump.size()) s += ',';
  }
  s += "],";
  s += "\"net\":{\"wifi\":" + String(wifiUp() ? "true" : "false") + ",\"ip\":\"" + WiFi.localIP().toString() + "\",\"rssi\":" + String(WiFi.RSSI()) +
       ",\"time\":" + String(timeOk() ? "true" : "false") + "},";
  s += "\"cloud\":{\"enabled\":" + String(cs.enabled ? "true" : "false") + ",\"code\":" + String(cs.lastCode) +
       ",\"sent\":" + String((unsigned long)cs.sentLines) + ",\"pending\":" + String((unsigned long)cs.pendingBytes) + "}";
  s += '}';
  server.send(200, "application/json", s);
}

static void ok(const char* t = "ОК") { server.send(200, "text/plain; charset=utf-8", t); }
static void bad(const String& t) { server.send(400, "text/plain; charset=utf-8", t); }

static void handleStart() {
  AUTH();
  ExpMeta m;
  strlcpy(m.id, server.arg("id").c_str(), sizeof m.id);
  strlcpy(m.cassette, server.arg("cassette").c_str(), sizeof m.cassette);
  strlcpy(m.water, server.arg("water").c_str(), sizeof m.water);
  strlcpy(m.notes, server.arg("notes").c_str(), sizeof m.notes);
  String e = appStartExperiment(m);
  if (e.length()) bad(e); else ok("Експеримент запущено");
}

static void handleSetpoints() {
  AUTH();
  float hot = server.arg("hot").toFloat(), cold = server.arg("cold").toFloat();
  float feed = server.arg("feed").toFloat(), fp = server.arg("feedpct").toFloat();
  if (hot < 20 || hot > 100) return bad("Гаряча уставка: 20…100 °C");
  if (cold < 20 || cold > 40) return bad("Холодна уставка: 20…40 °C");
  if (feed < 0 || feed > 2000) return bad("Подача: 0…2000 г/хв");
  if (fp > 100) return bad("Подача %: 0…100");
  appSetSetpoints(hot, cold, feed, fp < 0 ? -1 : fp);
  ok("Уставки збережено");
}

static Scale* scaleArg() {
  String c = server.arg("ch");
  return c == "feed" ? &scFeed : c == "dist" ? &scDist : c == "conc" ? &scConc : nullptr;
}
static void handleTare() { AUTH(); Scale* s = scaleArg(); if (!s) return bad("Невідомий канал"); s->tare(); settingsSaveScales(); ok("Тару встановлено"); }
static void handleCal() {
  AUTH(); Scale* s = scaleArg(); float kg = server.arg("kg").toFloat();
  if (!s || kg <= 0) return bad("Потрібні канал і маса > 0");
  s->calibrate(kg); settingsSaveScales();
  ok((String("Калібрування: ") + String(s->countsPerKg(), 0) + " відліків/кг").c_str());
}

static void handlePump() {
  AUTH();
  String a = server.arg("action");
  xSemaphoreTake(gMux, portMAX_DELAY);
  bool good = true;
  if (a == "clear") ctrl.pumpCal().clear();
  else if (a == "add") good = ctrl.pumpCal().add(server.arg("duty").toFloat(), server.arg("gpm").toFloat());
  else good = false;
  xSemaphoreGive(gMux);
  if (!good) return bad("Не додано: точки у зростаючому порядку duty і витрати");
  settingsSavePump(); ok("Збережено");
}

static void handlePid() {
  AUTH();
  PidParams h = ctrl.config().hotPid, c = ctrl.config().coldPid;
  h.kp = server.arg("h_kp").toFloat(); h.ki = server.arg("h_ki").toFloat(); h.kd = server.arg("h_kd").toFloat();
  c.kp = server.arg("c_kp").toFloat(); c.ki = server.arg("c_ki").toFloat(); c.kd = server.arg("c_kd").toFloat();
  if (h.kp < 0 || h.kp > 5 || h.ki < 0 || h.ki > 1 || h.kd < 0 || h.kd > 1000 ||
      c.kp < 0 || c.kp > 5 || c.ki < 0 || c.ki > 1 || c.kd < 0 || c.kd > 1000) return bad("Значення поза допустимими межами");
  xSemaphoreTake(gMux, portMAX_DELAY); ctrl.setHotPid(h); ctrl.setColdPid(c); xSemaphoreGive(gMux);
  settingsSavePid(); ok("ПІД збережено");
}

static void handleFiles() {
  AUTH();
  String s = "[";
  if (gSdOk) {
    xSemaphoreTake(gSdMux, portMAX_DELAY);
    File dir = SD.open("/logs");
    if (dir) {
      bool first = true;
      for (File e = dir.openNextFile(); e; e = dir.openNextFile()) {
        if (e.isDirectory()) { e.close(); continue; }
        String n = e.name(); int sl = n.lastIndexOf('/'); if (sl >= 0) n = n.substring(sl + 1);
        if (!first) s += ',';
        first = false;
        s += "[\"" + n + "\"," + String((unsigned long)e.size()) + "]";
        e.close();
      }
      dir.close();
    }
    xSemaphoreGive(gSdMux);
  }
  s += ']';
  server.send(200, "application/json", s);
}

static void handleDownload() {
  AUTH();
  String n = server.arg("f");
  for (size_t i = 0; i < n.length(); ++i) {                 // лише безпечні імена: без шляху і '..'
    char c = n[i];
    if (!(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.')) return bad("Невірне ім'я");
  }
  if (n.indexOf("..") >= 0 || !n.length() || !gSdOk) return bad("Невірне ім'я");
  xSemaphoreTake(gSdMux, portMAX_DELAY);
  File f = SD.open(String("/logs/") + n, FILE_READ);
  if (!f) { xSemaphoreGive(gSdMux); return server.send(404, "text/plain", "Not found"); }
  server.sendHeader("Content-Disposition", String("attachment; filename=\"") + n + "\"");
  server.streamFile(f, "text/csv");
  f.close();
  xSemaphoreGive(gSdMux);
}

void webBegin() {
  server.on("/", HTTP_GET, []() { AUTH(); server.send_P(200, "text/html; charset=utf-8", PAGE); });
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/start", HTTP_POST, handleStart);
  server.on("/api/stop", HTTP_POST, []() { AUTH(); appStop(); ok("Охолодження"); });
  server.on("/api/reset", HTTP_POST, []() { AUTH(); appResetFault(); ok("Аварію скинуто"); });
  server.on("/api/setpoints", HTTP_POST, handleSetpoints);
  server.on("/api/tare", HTTP_POST, handleTare);
  server.on("/api/cal", HTTP_POST, handleCal);
  server.on("/api/pump", HTTP_POST, handlePump);
  server.on("/api/pid", HTTP_POST, handlePid);
  server.on("/api/files", HTTP_GET, handleFiles);
  server.on("/dl", HTTP_GET, handleDownload);
  server.begin();
}

void webLoop() { server.handleClient(); }
