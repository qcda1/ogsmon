#pragma once

#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/preferences.h"
#include "esphome/components/web_server_base/web_server_base.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "sd_log.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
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

// Événement du journal affiché au bas de la page (gardé sur la carte SD).
enum EventType : uint8_t {
  EV_INFO = 0,       // démarrage du moniteur, etc.
  EV_GEN_START = 1,  // démarrage de la génératrice
  EV_GEN_STOP = 2,   // arrêt de la génératrice (avec l'énergie estimée)
  EV_CONFIG = 3,     // changement de mode ou de fonction AUX : brise l'automatisme (en rouge)
  EV_SETTING = 4,    // changement de seuil ou de délai AUX (couleur normale)
};
struct Event {
  uint32_t t;   // heure UTC, 0 tant qu'elle est inconnue
  uint32_t ms;  // millis() au moment de l'événement, pour dater après coup
  uint8_t type;
  std::string text;
};
static constexpr size_t MAX_EVENTS = 40;

// Réglages modifiables par la page /reglages, gardés en flash (sans ESPHome ni recompilation).
struct Settings {
  uint32_t version;
  char classic1[40];     // adresse du CLASSIC1
  char classic2[40];     // adresse du CLASSIC2, vide = absent
  uint8_t mac[6];        // SmartShunt, tout à 0 = absent
  uint8_t key[16];       // clé de chiffrement du SmartShunt
  uint8_t aux_fn;        // fonction AUX1 attendue : 23 = génératrice, 0 = pas de génératrice
  uint8_t pad;
  uint16_t capacity_ah;  // capacité de la batterie (Ah), 0 = inconnue
};
static constexpr uint32_t SETTINGS_VERSION = 1;
using HostCallback = std::function<void(const std::string &)>;
using ShuntCallback = std::function<void(uint64_t, const std::array<uint8_t, 16> &)>;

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
  /// Génératrice : marche/arrêt (sortie AUX1) et puissance estimée fournie à la batterie (W).
  void set_generator(binary_sensor::BinarySensor *running, sensor::Sensor *power) {
    this->gen_running_ = running;
    this->gen_power_ = power;
  }
  /// Chaque texte publié par ce capteur devient un événement « configuration modifiée » (rouge).
  void add_config_source(const char *label, text_sensor::TextSensor *s);
  void add_event(uint8_t type, const std::string &text);
  // Valeurs par défaut des réglages (YAML) et façon de les appliquer aux appareils.
  void set_default_classic(int n, const char *host) {
    snprintf(n == 1 ? this->settings_.classic1 : this->settings_.classic2, sizeof(this->settings_.classic1), "%s", host);
  }
  void set_default_smartshunt(uint64_t mac, const std::array<uint8_t, 16> &key) {
    for (int i = 0; i < 6; i++)
      this->settings_.mac[i] = mac >> (8 * (5 - i));
    memcpy(this->settings_.key, key.data(), 16);
  }
  void set_default_generator(bool on) { this->settings_.aux_fn = on ? 23 : 0; }
  void set_default_capacity(uint16_t ah) { this->settings_.capacity_ah = ah; }
  void set_classic_callback(int n, HostCallback cb) { (n == 1 ? this->apply_c1_ : this->apply_c2_) = std::move(cb); }
  void set_smartshunt_callback(ShuntCallback cb) { this->apply_shunt_ = std::move(cb); }
  /// Efface le mot de passe de la page Réglages (bouton BOOT tenu 10 s).
  void reset_password();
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
  void send_events_(AsyncWebServerRequest *request);
  void events_tick_();
  void gen_tick_();
  void gen_save_();
  std::string gen_stop_text_(bool while_off);
  void load_events_();
  void load_settings_();
  void send_settings_(AsyncWebServerRequest *request);
  void save_settings_(AsyncWebServerRequest *request);
  bool shunt_enabled_() const;
  bool check_password_(AsyncWebServerRequest *request);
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

  Settings settings_{SETTINGS_VERSION, "", "", {}, {}, 23, 0, 0};
  ESPPreferenceObject settings_pref_;
  // Mot de passe de la page Réglages, vide = pas de protection (préférence à part).
  struct Password {
    char text[33];
  };
  Password password_{};
  ESPPreferenceObject password_pref_;
  HostCallback apply_c1_, apply_c2_;
  ShuntCallback apply_shunt_;

  // Journal d'événements (les derniers en mémoire, tous sur la carte SD).
  std::deque<Event> events_;
  size_t ev_unwritten_{0};  // les N derniers ne sont pas encore sur la carte
  bool ev_loaded_{false};   // journal de la carte déjà relu
  uint32_t ev_seq_{0};      // change à chaque modification (la page recharge la liste)
  std::mutex ev_lock_;

  // Génératrice
  struct GenSaved {
    uint32_t running;
    uint32_t start;
    float wh;
  };
  binary_sensor::BinarySensor *gen_running_{nullptr};
  sensor::Sensor *gen_power_{nullptr};
  ESPPreferenceObject gen_pref_;
  bool gen_known_{false};
  bool gen_on_{false};
  uint32_t gen_start_{0};     // heure UTC du démarrage (0 = inconnue)
  uint32_t gen_start_ms_{0};  // millis() du démarrage (0 = avant le redémarrage du moniteur)
  uint32_t gen_last_ms_{0};
  uint32_t gen_last_save_ms_{0};
  double gen_wh_{0};
};

}  // namespace esphome::chalet_page
