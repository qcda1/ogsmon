#pragma once

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "sd_log.h"

#include <cstdint>
#include <string>
#include <vector>

namespace esphome::chalet_page {

extern const uint8_t PAGE_GZ[];
extern const size_t PAGE_GZ_SIZE;

// Historique circulaire d'une valeur : un point par intervalle, moyenne des lectures.
// Stocké en entiers 16 bits (valeur × scale) pour ménager la mémoire :
// 720 points × 2 octets = 1,4 ko par courbe.
static constexpr int16_t HISTORY_NONE = INT16_MIN;
struct History {
  std::vector<int16_t> points;  // taille fixe, circulaire
  float scale{1};
  size_t head{0};             // prochaine case à écrire
  size_t count{0};
  double sum{0};
  uint32_t samples{0};
  // Accumulateur séparé pour la carte SD (autre intervalle).
  double sd_sum{0};
  uint32_t sd_samples{0};
};

struct SensorEntry {
  const char *key;
  sensor::Sensor *sensor;
  History *history;  // nullptr sans historique
};

class ChaletPage : public Component, public AsyncWebHandler {
 public:
  explicit ChaletPage(web_server_base::WebServerBase *base) : base_(base) {}
  void set_history(uint32_t interval_ms, size_t size) {
    this->interval_ms_ = interval_ms;
    this->size_ = size;
  }
  void add_sensor(const char *key, sensor::Sensor *s, bool history);
  void add_text_sensor(const char *key, text_sensor::TextSensor *s) { this->texts_.push_back({key, s}); }
  void add_binary_sensor(const char *key, binary_sensor::BinarySensor *s) { this->binaries_.push_back({key, s}); }
#ifdef USE_CHALET_SD
  void set_sd(int cs, int clk, int mosi, int miso, int freq_khz, uint32_t interval_ms, uint32_t retention_days) {
    this->sd_ = new SdLog();  // NOLINT(cppcoreguidelines-owning-memory)
    this->sd_->set_pins(cs, clk, mosi, miso);
    this->sd_->set_frequency_khz(freq_khz);
    this->sd_interval_ms_ = interval_ms;
    this->retention_days_ = retention_days;
  }
#endif

  void setup() override;
  void dump_config() override;
  // Avant web_server (WIFI - 1) : notre "/" doit passer avant le sien.
  float get_setup_priority() const override { return setup_priority::WIFI; }

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  void push_history_();
  void send_data_(AsyncWebServerRequest *request);
  void send_history_(AsyncWebServerRequest *request);
  void set_time_(AsyncWebServerRequest *request);
  static uint32_t now_epoch();
#ifdef USE_CHALET_SD
  void sd_tick_();
  SdLog *sd_{nullptr};
  uint32_t sd_interval_ms_{30000};
  uint32_t retention_days_{365};
  uint32_t last_cleanup_day_{0};
  uint32_t oldest_day_{0};
  uint8_t mount_wait_{0};
  std::string sd_keys_;
#endif

  web_server_base::WebServerBase *base_;
  uint32_t interval_ms_{300000};
  size_t size_{144};
  uint32_t last_push_ms_{0};
  std::vector<SensorEntry> sensors_;
  std::vector<std::pair<const char *, text_sensor::TextSensor *>> texts_;
  std::vector<std::pair<const char *, binary_sensor::BinarySensor *>> binaries_;
};

}  // namespace esphome::chalet_page
