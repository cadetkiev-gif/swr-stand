// Відправка в Grafana Cloud (InfluxDB line protocol, HTTP Basic). Надійність:
//   рядки спочатку кладуться в /outbox.lp на SD; зсув уже відправленого — у /outbox.off.
//   Мережа пропала / перезавантаження -> після відновлення відправка продовжується з того ж місця.
#include <SD.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "app.h"
#include "secrets.h"

static const char* OUTBOX = "/outbox.lp";
static const char* OFFSET = "/outbox.off";

static volatile uint32_t sLastOkS = 0, sSent = 0, sPending = 0;
static volatile int sCode = 0;
static bool sEnabled = false;

CloudStatus cloudStatus() {
  CloudStatus s; s.enabled = sEnabled; s.lastOkS = sLastOkS; s.lastCode = sCode; s.sentLines = sSent; s.pendingBytes = sPending;
  return s;
}

void cloudEnqueue(const std::string& line) {
  if (!sEnabled || !gSdOk) return;
  xSemaphoreTake(gSdMux, portMAX_DELAY);
  File f = SD.open(OUTBOX, FILE_APPEND);
  if (f) { f.println(line.c_str()); f.close(); }
  xSemaphoreGive(gSdMux);
}

static uint32_t readOffset() {   // під gSdMux
  File f = SD.open(OFFSET, FILE_READ);
  if (!f) return 0;
  uint32_t v = (uint32_t)f.readStringUntil('\n').toInt();
  f.close(); return v;
}
static void writeOffset(uint32_t v) {   // під gSdMux
  SD.remove(OFFSET);
  File f = SD.open(OFFSET, "w");
  if (f) { f.println((unsigned long)v); f.close(); }
}

static int post(const String& body) {
  WiFiClientSecure client;
  if (CLOUD_TLS_INSECURE) client.setInsecure();
  HTTPClient http;
  http.setTimeout(10000);
  if (!http.begin(client, GC_URL)) return -1;
  http.setAuthorization(GC_USER, GC_TOKEN);
  http.addHeader("Content-Type", "text/plain");
  int code = http.POST(body);
  http.end();
  return code;
}

static void sendOnce() {
  String body; uint32_t consumed = 0; int lines = 0; uint32_t off = 0, size = 0;
  xSemaphoreTake(gSdMux, portMAX_DELAY);
  File f = SD.open(OUTBOX, FILE_READ);
  if (f) {
    size = f.size(); off = readOffset();
    if (off > size) off = 0;
    f.seek(off);
    while (f.available() && lines < CLOUD_BATCH_LINES && body.length() < 7000) {
      String l = f.readStringUntil('\n');
      consumed += l.length() + 1;                     // + '\n'
      l.trim();
      if (l.length()) { body += l; body += '\n'; ++lines; }
    }
    f.close();
  }
  xSemaphoreGive(gSdMux);
  sPending = size > off ? size - off : 0;
  if (!lines) return;

  int code = post(body);
  sCode = code;
  // 2xx — прийнято. 400 — "поганий" пакет: пропускаємо, щоб не блокувати чергу назавжди (CSV на SD лишається).
  // Усе інше (мережа, 401/403, 429, 5xx) — повторимо пізніше.
  bool advance = (code >= 200 && code < 300) || code == 400;
  if (code >= 200 && code < 300) { sLastOkS = millis() / 1000; sSent += lines; }
  if (code == 400) Serial.println("[cloud] 400: пакет відхилено, пропущено (дані лишаються в CSV)");
  if (!advance) { Serial.printf("[cloud] помилка %d, повтор пізніше\n", code); return; }

  xSemaphoreTake(gSdMux, portMAX_DELAY);
  uint32_t newOff = off + consumed;
  if (newOff >= size) { SD.remove(OUTBOX); SD.remove(OFFSET); sPending = 0; }
  else { writeOffset(newOff); sPending = size - newOff; }
  xSemaphoreGive(gSdMux);
}

static void taskCloud(void*) {
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(CLOUD_SEND_PERIOD_S * 1000));
    if (!sEnabled || !gSdOk || !wifiUp() || !timeOk()) continue;
    sendOnce();
  }
}

void cloudBegin() {
  sEnabled = strlen(GC_TOKEN) > 0 && strlen(GC_URL) > 0;
  Serial.printf("[cloud] %s\n", sEnabled ? "увімкнено" : "вимкнено (порожній GC_TOKEN/GC_URL)");
  if (sEnabled) xTaskCreatePinnedToCore(taskCloud, "cloud", 10240, nullptr, 1, nullptr, 0);
}
