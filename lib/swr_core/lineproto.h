#pragma once
// Побудова рядків InfluxDB line protocol (для Grafana Cloud). Чиста логіка.
//   measurement,tag1=v1,tag2=v2 field1=1.5,field2=2 1700000000000000000
// Поля зі значенням NaN/inf пропускаються. Теги з порожнім значенням пропускаються.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace swr {

// Очищення значення тегу: керуючі символи -> пробіл, обрізка по краях, обмеження довжини в байтах
// з урахуванням меж UTF-8 символів.
inline std::string sanitizeTag(const std::string& in, size_t maxBytes = 40) {
  std::string s;
  for (unsigned char c : in) s += (c < 0x20 || c == 0x7f) ? ' ' : static_cast<char>(c);
  size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
  if (a == std::string::npos) return "";
  s = s.substr(a, b - a + 1);
  if (s.size() > maxBytes) {
    size_t cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0) == 0x80) --cut;  // не рвати символ
    s = s.substr(0, cut);
    size_t e = s.find_last_not_of(' ');
    s = (e == std::string::npos) ? "" : s.substr(0, e + 1);
  }
  return s;
}

inline std::string lpEscape(const std::string& s) {   // ключі й значення тегів: , = пробіл
  std::string o;
  for (char c : s) { if (c == ',' || c == '=' || c == ' ') o += '\\'; o += c; }
  return o;
}

class LineProto {
 public:
  explicit LineProto(const std::string& measurement) : head_(lpEscape(measurement)) {}

  LineProto& tag(const std::string& k, const std::string& v) {
    std::string sv = sanitizeTag(v);
    if (sv.empty()) return *this;
    head_ += "," + lpEscape(k) + "=" + lpEscape(sv);
    return *this;
  }
  LineProto& field(const std::string& k, float v) {
    if (std::isnan(v) || std::isinf(v)) return *this;
    char buf[32]; std::snprintf(buf, sizeof buf, "%.6g", static_cast<double>(v));
    if (!fields_.empty()) fields_ += ',';
    fields_ += lpEscape(k) + "=" + buf;
    return *this;
  }
  bool empty() const { return fields_.empty(); }
  // timestamp у секундах Unix -> наносекунди. Порожній рядок, якщо немає полів.
  std::string str(int64_t epochSeconds) const {
    if (fields_.empty()) return "";
    return head_ + " " + fields_ + " " + std::to_string(epochSeconds) + "000000000";
  }
 private:
  std::string head_, fields_;
};

}  // namespace swr
