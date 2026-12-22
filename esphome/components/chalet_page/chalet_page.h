#pragma once

// Site web du moniteur (variante sans écran). Toutes les données viennent du noyau.

#include "esphome/core/component.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/components/chalet_core/chalet_core.h"

#include <cstddef>
#include <cstdint>

namespace esphome::chalet_page {

extern const uint8_t PAGE_GZ[];
extern const size_t PAGE_GZ_SIZE;
extern const uint8_t MAJ_GZ[];
extern const size_t MAJ_GZ_SIZE;
extern const uint8_t PORTAIL_GZ[];
extern const size_t PORTAIL_GZ_SIZE;

class ChaletPage : public Component, public AsyncWebHandler {
 public:
  ChaletPage(web_server_base::WebServerBase *base, chalet_core::ChaletCore *core) : base_(base), core_(core) {}

  void setup() override;
  // Avant web_server (WIFI - 1) et avant le Wi-Fi, qui démarre captive_portal : le premier
  // inscrit répond, et nos pages doivent passer avant les leurs.
  float get_setup_priority() const override { return setup_priority::WIFI + 0.5f; }

  bool canHandle(AsyncWebServerRequest *request) const override;
  void handleRequest(AsyncWebServerRequest *request) override;

 protected:
  void send_data_(AsyncWebServerRequest *request);
  void send_history_(AsyncWebServerRequest *request);
  void set_time_(AsyncWebServerRequest *request);
  void send_events_(AsyncWebServerRequest *request);
  void send_settings_(AsyncWebServerRequest *request);
  void save_settings_(AsyncWebServerRequest *request);
  bool check_password_(AsyncWebServerRequest *request);

  web_server_base::WebServerBase *base_;
  chalet_core::ChaletCore *core_;
};

}  // namespace esphome::chalet_page
