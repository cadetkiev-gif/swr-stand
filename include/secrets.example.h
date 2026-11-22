#pragma once
// Скопіюйте у secrets.h (він у .gitignore) і заповніть. НЕ комітьте secrets.h.
#define WIFI_SSID "your-ssid"
#define WIFI_PASS "your-pass"

// Доступ до веб-інтерфейсу (HTTP Basic). Обов'язково змініть пароль.
#define WEB_USER "admin"
#define WEB_PASS "change-me"

// Grafana Cloud -> ваш стек -> Metrics -> Send metrics -> InfluxDB:
//   GC_URL   : https://prometheus-prod-XX-....grafana.net/api/v1/push/influx/write
//   GC_USER  : Metrics instance ID (число)
//   GC_TOKEN : Cloud Access Policy token зі scope metrics:write
// Порожній GC_TOKEN вимикає відправку в хмару (лог на SD працює).
#define GC_URL ""
#define GC_USER ""
#define GC_TOKEN ""
