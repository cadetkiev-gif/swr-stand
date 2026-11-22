// Wi-Fi, NTP, mDNS (swr-stand.local).
#include <WiFi.h>
#include <ESPmDNS.h>
#include <time.h>
#include "app.h"
#include "secrets.h"

bool wifiUp() { return WiFi.status() == WL_CONNECTED; }
bool timeOk() { return time(nullptr) > 1600000000; }
int64_t epochNow() { time_t t = time(nullptr); return t > 1600000000 ? (int64_t)t : 0; }

// Стежить за з'єднанням: якщо Wi-Fi немає > 30 с — повторна спроба. Стенд працює й без мережі.
static void taskNet(void*) {
  uint32_t downSince = 0; bool mdnsOk = false, announced = false;
  for (;;) {
    if (wifiUp()) {
      downSince = 0;
      if (!announced) {                       // один раз після підключення — показати адреси для веб-інтерфейсу
        Serial.printf("[net] Wi-Fi OK. IP: %s  (http://swr-stand.local/)\n", WiFi.localIP().toString().c_str());
        announced = true;
      }
      if (!mdnsOk) { mdnsOk = MDNS.begin("swr-stand"); }
    } else {
      mdnsOk = false; announced = false;
      if (!downSince) downSince = millis();
      if (millis() - downSince > 30000) { WiFi.disconnect(); WiFi.begin(WIFI_SSID, WIFI_PASS); downSince = millis(); }
    }
    vTaskDelay(pdMS_TO_TICKS(5000));
  }
}

void netBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  configTime(0, 0, NTP_SERVER);                  // UTC
  xTaskCreatePinnedToCore(taskNet, "net", 4096, nullptr, 1, nullptr, 0);
}
