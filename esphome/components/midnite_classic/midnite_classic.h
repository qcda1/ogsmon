#pragma once

#include "esphome/core/component.h"
#include "esphome/core/preferences.h"
#include "esphome/components/socket/tcp_client_link.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/components/binary_sensor/binary_sensor.h"

#include <cstdint>
#include <string>

namespace esphome::midnite_classic {

// Bloc de registres lu à chaque cycle. "address" est l'adresse Modbus envoyée
// dans la trame, soit le numéro de registre du manuel Midnite moins 1.
struct RegisterBlock {
  uint16_t address;
  uint16_t count;
};

static constexpr RegisterBlock BLOCKS[] = {
    {4100, 44},  // registres 4101-4144 : état, tensions, courants, puissance, températures
    {4360, 22},  // registres 4361-4382 : WhizBang Jr (SOC, courant shunt, Ah)
    {4209, 4},   // registres 4210-4213 : nom de l'appareil
    {4274, 1},   // registre 4275 : raison du repos
    {4164, 8},   // registres 4165-4172 : configuration des sorties AUX1 et AUX2
};
static constexpr size_t NUM_BLOCKS = sizeof(BLOCKS) / sizeof(BLOCKS[0]);
static constexpr size_t MAX_REGS = 44;

// TcpClientLink n'expose connecting() qu'à partir d'ESPHome 2026.11 : on l'ajoute ici
// pour rester compatible avec 2026.10.
class ClassicLink : public socket::TcpClientLink {
 public:
  bool is_connecting() const { return this->sock_ != nullptr && !this->connected_; }
};

class MidniteClassic : public PollingComponent {
 public:
  void set_host(const char *host) { this->set_host_string(host); }
  /// Adresse du Classic ; vide = pas de Classic (rien n'est lu ni publié).
  /// Peut être appelée avant setup() (réglages gardés en flash).
  void set_host_string(const std::string &host) {
    this->host_ = host;
    this->link_.set_host(this->host_.c_str());
  }
  bool enabled() const { return !this->host_.empty(); }
  void set_port(uint16_t port) { this->link_.set_port(port); }
  void set_unit_id(uint8_t id) { this->unit_id_ = id; }
  void set_timeout(uint32_t ms) { this->timeout_ms_ = ms; }

  void set_battery_voltage_sensor(sensor::Sensor *s) { this->battery_voltage_ = s; }
  void set_battery_current_sensor(sensor::Sensor *s) { this->battery_current_ = s; }
  void set_pv_voltage_sensor(sensor::Sensor *s) { this->pv_voltage_ = s; }
  void set_pv_current_sensor(sensor::Sensor *s) { this->pv_current_ = s; }
  void set_power_sensor(sensor::Sensor *s) { this->power_ = s; }
  void set_energy_today_sensor(sensor::Sensor *s) { this->energy_today_ = s; }
  void set_total_energy_sensor(sensor::Sensor *s) { this->total_energy_ = s; }
  void set_battery_temperature_sensor(sensor::Sensor *s) { this->battery_temperature_ = s; }
  void set_fet_temperature_sensor(sensor::Sensor *s) { this->fet_temperature_ = s; }
  void set_pcb_temperature_sensor(sensor::Sensor *s) { this->pcb_temperature_ = s; }
  void set_soc_sensor(sensor::Sensor *s) { this->soc_ = s; }
  void set_whizbang_current_sensor(sensor::Sensor *s) { this->whizbang_current_ = s; }
  void set_remaining_amp_hours_sensor(sensor::Sensor *s) { this->remaining_amp_hours_ = s; }
  void set_total_amp_hours_sensor(sensor::Sensor *s) { this->total_amp_hours_ = s; }
  void set_shunt_temperature_sensor(sensor::Sensor *s) { this->shunt_temperature_ = s; }
  void set_charge_stage_text_sensor(text_sensor::TextSensor *s) { this->charge_stage_ = s; }
  void set_rest_reason_text_sensor(text_sensor::TextSensor *s) { this->rest_reason_ = s; }
  void set_name_text_sensor(text_sensor::TextSensor *s) { this->name_ = s; }
  void set_online_binary_sensor(binary_sensor::BinarySensor *s) { this->online_ = s; }
  void set_aux1_binary_sensor(binary_sensor::BinarySensor *s) { this->aux1_ = s; }
  void set_whizbang_jr_binary_sensor(binary_sensor::BinarySensor *s) { this->whizbang_jr_ = s; }
  void set_aux1_mode_sensor(sensor::Sensor *s) { this->aux1_mode_ = s; }
  void set_aux1_function_sensor(sensor::Sensor *s) { this->aux1_function_ = s; }
  void set_aux1_low_sensor(sensor::Sensor *s) { this->aux1_low_ = s; }
  void set_aux1_high_sensor(sensor::Sensor *s) { this->aux1_high_ = s; }
  void set_config_change_text_sensor(text_sensor::TextSensor *s) { this->config_change_ = s; }

  void setup() override;
  void loop() override;
  void update() override;
  void dump_config() override;
  void on_shutdown() override { this->link_.close(); }
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }

 protected:
  enum class State : uint8_t { IDLE, CONNECTING, SEND, WAIT_REPLY };

  void send_request_();
  void read_reply_();
  bool decode_block_(size_t block);
  void finish_cycle_(bool ok);
  void publish_all_();
  uint16_t reg_(size_t block, size_t index) const { return this->regs_[block][index]; }
  void check_config_();
  void publish_config_change_(const uint16_t *old_regs, const uint16_t *new_regs);

  // Configuration AUX (registres 4165-4172) gardée en flash pour voir aussi
  // les changements faits pendant que l'ESP32 était éteint.
  static constexpr size_t CFG_REGS = 8;
  struct SavedConfig {
    uint16_t regs[CFG_REGS];
  };
  ESPPreferenceObject cfg_pref_;
  SavedConfig cfg_{};
  bool cfg_known_{false};

  ClassicLink link_;
  State state_{State::IDLE};
  uint8_t unit_id_{1};
  uint32_t timeout_ms_{3000};
  uint32_t state_start_ms_{0};
  uint16_t transaction_id_{0};
  size_t block_{0};
  uint8_t rx_[9 + 2 * MAX_REGS]{};
  size_t rx_len_{0};
  uint16_t regs_[NUM_BLOCKS][MAX_REGS]{};
  uint8_t failures_{0};
  bool connect_started_{false};

  sensor::Sensor *battery_voltage_{nullptr};
  sensor::Sensor *battery_current_{nullptr};
  sensor::Sensor *pv_voltage_{nullptr};
  sensor::Sensor *pv_current_{nullptr};
  sensor::Sensor *power_{nullptr};
  sensor::Sensor *energy_today_{nullptr};
  sensor::Sensor *total_energy_{nullptr};
  sensor::Sensor *battery_temperature_{nullptr};
  sensor::Sensor *fet_temperature_{nullptr};
  sensor::Sensor *pcb_temperature_{nullptr};
  sensor::Sensor *soc_{nullptr};
  sensor::Sensor *whizbang_current_{nullptr};
  sensor::Sensor *remaining_amp_hours_{nullptr};
  sensor::Sensor *total_amp_hours_{nullptr};
  sensor::Sensor *shunt_temperature_{nullptr};
  text_sensor::TextSensor *charge_stage_{nullptr};
  text_sensor::TextSensor *rest_reason_{nullptr};
  text_sensor::TextSensor *name_{nullptr};
  binary_sensor::BinarySensor *online_{nullptr};
  binary_sensor::BinarySensor *aux1_{nullptr};
  binary_sensor::BinarySensor *whizbang_jr_{nullptr};
  std::string host_;
  sensor::Sensor *aux1_mode_{nullptr};
  sensor::Sensor *aux1_function_{nullptr};
  sensor::Sensor *aux1_low_{nullptr};
  sensor::Sensor *aux1_high_{nullptr};
  text_sensor::TextSensor *config_change_{nullptr};
};

}  // namespace esphome::midnite_classic
