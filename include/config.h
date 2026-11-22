#pragma once
// Конфігурація стенда: піни, константи, калібрування за замовчуванням.
#include <Arduino.h>

// ---------- Піни ESP32 (класичний DevKit) ----------
// Рекомендація: на входах SSR і затворах MOSFET поставити підтягування до землі (10 кОм),
// щоб при завантаженні ESP32 навантаження не вмикалися.
namespace pins {
constexpr int SPI_SCK = 18, SPI_MISO = 19, SPI_MOSI = 23;
constexpr int SD_CS = 5;
constexpr int I2C_SDA = 21, I2C_SCL = 22;
constexpr int HX_FEED_DOUT = 32, HX_FEED_SCK = 33;
constexpr int HX_DIST_DOUT = 25, HX_DIST_SCK = 26;
constexpr int HX_CONC_DOUT = 27, HX_CONC_SCK = 14;
constexpr int SSR = 13;
constexpr int PWM_FEED = 4, PWM_COOL = 16, PWM_FAN = 17;
constexpr int ONEWIRE = 15;
constexpr int LEVEL = 34;        // input only
constexpr int FAN_TACH = 35;     // input only (опційно)
constexpr int PZEM_RX = 36;      // input only: сюди TX від PZEM
constexpr int PZEM_TX = 2;       // від ESP32 до RX PZEM
constexpr int FUSE_OK = 39;      // input only: статус термопредохранителя
}  // namespace pins

// ---------- I2C адреси ----------
namespace addr {
constexpr uint8_t MCP23017 = 0x20;
constexpr uint8_t INA_FEED = 0x40, INA_COOL = 0x41, INA_FAN = 0x42, INA_BOARD = 0x43;
constexpr uint8_t ADS1115 = 0x48;
}  // namespace addr

// ---------- Канали ----------
constexpr int N_TC_HOT = 5;
constexpr int N_TC_COLD = 5;
constexpr int N_TC = N_TC_HOT + N_TC_COLD;   // MAX31856: CS на MCP23017 порти 0..9

// ---------- Параметри ----------
constexpr uint32_t CONTROL_PERIOD_MS = 1000;
constexpr uint32_t SSR_TICK_MS = 20;
constexpr uint32_t SSR_WINDOW_MS = 2000;
constexpr uint32_t LOG_PERIOD_S = 15;
constexpr int PWM_FREQ_HZ = 20000;           // насоси/вентилятор (MOSFET)
constexpr int PWM_BITS = 10;

// Шунти INA226 (Ом) та межі
constexpr float INA_SHUNT_OHM = 0.01f;

// Рівень: true = 'HIGH означає, що рівень є'
constexpr bool LEVEL_ACTIVE_HIGH = true;
// Термопредохранитель: true = 'HIGH означає, що ланцюг цілий'
constexpr bool FUSE_OK_ACTIVE_HIGH = true;

// Тензодатчики: коефіцієнт (відліків HX711 на кг) за замовчуванням. ОБОВ'ЯЗКОВО відкалібрувати.
constexpr float HX_DEFAULT_COUNTS_PER_KG = 1000000.0f;

// Провідність: лінійне калібрування напруга (В) -> мкСм/см. Відкалібрувати за еталонними розчинами.
constexpr float COND_V_AT_ZERO = 0.0f;
constexpr float COND_US_PER_VOLT = 1000.0f;

// Мережа
constexpr const char* NTP_SERVER = "pool.ntp.org";

// Хмара: перевірка TLS-сертифіката. true = НЕ перевіряти (зручно на старті, але вразливо до MITM).
// Перед реальною експлуатацією встановіть false і додайте кореневий CA (див. README).
constexpr bool CLOUD_TLS_INSECURE = true;
constexpr uint32_t CLOUD_SEND_PERIOD_S = 15;
constexpr int CLOUD_BATCH_LINES = 30;
