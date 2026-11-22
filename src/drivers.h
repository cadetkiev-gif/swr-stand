#pragma once
// Драйвери заліза: MAX31856 (CS через MCP23017), INA226, PZEM-004T v3, HX711, DS18B20, ADS1115, рівень.
// УВАГА: цей файл залежить від Arduino/ESP32 і перевірений лише на синтаксис (див. README).
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <HX711.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <ModbusMaster.h>
#include <Adafruit_ADS1X15.h>
#include <cmath>
#include "config.h"

// ---------- MCP23017: лише виходи, використовуємо як лінії CS ----------
class Mcp23017Out {
 public:
  bool begin(uint8_t a) {
    addr_ = a;
    olat_ = 0xFFFF;                       // всі CS = HIGH (неактивні)
    if (!write(0x00, 0x00) || !write(0x01, 0x00)) return false;   // IODIRA/B = виходи
    return flush();
  }
  void set(int pin, bool level) {
    if (level) olat_ |= (1u << pin); else olat_ &= ~(1u << pin);
    flush();
  }
 private:
  bool write(uint8_t reg, uint8_t v) {
    Wire.beginTransmission(addr_); Wire.write(reg); Wire.write(v);
    return Wire.endTransmission() == 0;
  }
  bool flush() {
    Wire.beginTransmission(addr_); Wire.write(0x14);                // OLATA, далі автоінкремент у OLATB
    Wire.write(olat_ & 0xFF); Wire.write(olat_ >> 8);
    return Wire.endTransmission() == 0;
  }
  uint8_t addr_ = 0x20; uint16_t olat_ = 0xFFFF;
};

// ---------- MAX31856 ×N, термопара K, авто-конверсія ----------
class Max31856Bank {
 public:
  bool begin(Mcp23017Out* cs, int n) {
    cs_ = cs; n_ = n;
    bool ok = true;
    for (int i = 0; i < n_; ++i) {
      writeReg(i, 0x00, 0x81);            // CR0: автоконверсія + фільтр 50 Гц
      writeReg(i, 0x01, 0x23);            // CR1: усереднення x4 (AVGSEL=010), термопара K (0011)
      ok = ok && (readReg(i, 0x01) == 0x23);
    }
    return ok;
  }
  // °C або NAN при помилці/обриві (бит fault у SR).
  float read(int i) {
    uint8_t b[3]; uint8_t sr;
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE1));
    cs_->set(i, false);
    SPI.transfer(0x0C);
    for (int k = 0; k < 3; ++k) b[k] = SPI.transfer(0x00);
    cs_->set(i, true);
    SPI.endTransaction();
    sr = readReg(i, 0x0F);
    if (sr != 0) return NAN;              // обрив, КЗ, вихід за діапазон
    int32_t raw = ((int32_t)b[0] << 16) | ((int32_t)b[1] << 8) | b[2];
    raw >>= 5;                            // 19 біт
    if (raw & 0x40000) raw |= 0xFFF80000; // знакове розширення
    float t = raw * 0.0078125f;
    return (t < -50.0f || t > 400.0f) ? NAN : t;
  }
 private:
  void writeReg(int i, uint8_t reg, uint8_t v) {
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE1));
    cs_->set(i, false); SPI.transfer(reg | 0x80); SPI.transfer(v); cs_->set(i, true);
    SPI.endTransaction();
  }
  uint8_t readReg(int i, uint8_t reg) {
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE1));
    cs_->set(i, false); SPI.transfer(reg); uint8_t v = SPI.transfer(0x00); cs_->set(i, true);
    SPI.endTransaction();
    return v;
  }
  Mcp23017Out* cs_ = nullptr; int n_ = 0;
};

// ---------- INA226 на 12 В шині, шунт на високій стороні ----------
class Ina226 {
 public:
  bool begin(uint8_t a, float shuntOhm) {
    a_ = a; rs_ = shuntOhm;
    Wire.beginTransmission(a_); Wire.write(0x00); Wire.write(0x45); Wire.write(0x27);  // AVG16, 1.1 мс, безперервно
    return Wire.endTransmission() == 0;
  }
  bool read(float& volts, float& amps) {
    int16_t sh, bus;
    if (!reg(0x01, sh) || !reg(0x02, bus)) return false;
    volts = bus * 0.00125f;
    amps = (sh * 2.5e-6f) / rs_;
    if (amps < 0) amps = 0;
    return true;
  }
 private:
  bool reg(uint8_t r, int16_t& v) {
    Wire.beginTransmission(a_); Wire.write(r);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((int)a_, 2) != 2) return false;
    v = (int16_t)((Wire.read() << 8) | Wire.read());
    return true;
  }
  uint8_t a_ = 0x40; float rs_ = 0.01f;
};

// ---------- PZEM-004T v3 (Modbus RTU, 9600 8N1) ----------
class Pzem {
 public:
  void begin() {
    Serial2.begin(9600, SERIAL_8N1, pins::PZEM_RX, pins::PZEM_TX);
    node_.begin(0xF8, Serial2);
  }
  bool read() {
    uint8_t r = node_.readInputRegisters(0x0000, 10);
    if (r != node_.ku8MBSuccess) return false;
    volts = node_.getResponseBuffer(0) / 10.0f;
    amps = (node_.getResponseBuffer(1) | ((uint32_t)node_.getResponseBuffer(2) << 16)) / 1000.0f;
    watts = (node_.getResponseBuffer(3) | ((uint32_t)node_.getResponseBuffer(4) << 16)) / 10.0f;
    energyWh = (node_.getResponseBuffer(5) | ((uint32_t)node_.getResponseBuffer(6) << 16));
    return true;
  }
  float volts = NAN, amps = NAN, watts = NAN; uint32_t energyWh = 0;
 private:
  ModbusMaster node_;
};

// ---------- Ваги HX711 (неблокувальне читання, EMA) ----------
class Scale {
 public:
  void begin(int dout, int sck, float countsPerKg) {
    hx_.begin(dout, sck); k_ = countsPerKg;
  }
  void poll() {                           // викликати часто; читає, лише коли даний готовий
    if (!hx_.is_ready()) return;
    long r = hx_.read();
    raw_ = r;
    float kg = (r - offset_) / k_;
    kg_ = std::isnan(kg_) ? kg : kg_ + 0.3f * (kg - kg_);
  }
  float kg() const { return kg_; }
  long raw() const { return raw_; }
  void tare() { offset_ = (float)raw_; }
  // Калібрування: після tare() покласти відому масу knownKg і викликати calibrate(knownKg)
  void calibrate(float knownKg) { if (knownKg > 0) k_ = ((float)raw_ - offset_) / knownKg; }
  float countsPerKg() const { return k_; }
  float offset() const { return offset_; }
  void setCal(float offset, float k) { offset_ = offset; k_ = k; }
 private:
  HX711 hx_; float k_ = 1e6f, offset_ = 0, kg_ = NAN; long raw_ = 0;
};

// ---------- DS18B20: індекс 0 = подача, 1 = повітря/корпус ----------
class Ds18 {
 public:
  void begin() {
    dt_ = new DallasTemperature(&ow_);   // пін задано в конструкторі OneWire
    dt_->begin(); dt_->setResolution(11); dt_->setWaitForConversion(false);
    dt_->requestTemperatures(); lastReq_ = millis();
  }
  void poll() {                           // кожні ≥ 1 с
    if (millis() - lastReq_ < 1000) return;
    for (int i = 0; i < 2; ++i) {
      float t = dt_->getTempCByIndex(i);
      t_[i] = (t == DEVICE_DISCONNECTED_C || t < -50 || t > 125) ? NAN : t;
    }
    dt_->requestTemperatures(); lastReq_ = millis();
  }
  float feed() const { return t_[0]; }
  float air() const { return t_[1]; }
 private:
  OneWire ow_{pins::ONEWIRE}; DallasTemperature* dt_ = nullptr; float t_[2] = {NAN, NAN}; uint32_t lastReq_ = 0;
};

// ---------- Провідність через ADS1115 (канал A0) ----------
class Conductivity {
 public:
  bool begin() { ok_ = ads_.begin(addr::ADS1115); if (ok_) ads_.setGain(GAIN_ONE); return ok_; }
  float volts() { return ok_ ? ads_.computeVolts(ads_.readADC_SingleEnded(0)) : NAN; }
  float usCm() {
    float v = volts();
    if (std::isnan(v)) return NAN;
    float us = (v - COND_V_AT_ZERO) * COND_US_PER_VOLT;
    return us < 0 ? 0 : us;
  }
 private:
  Adafruit_ADS1115 ads_; bool ok_ = false;
};
