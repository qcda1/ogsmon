#include "midnite_classic.h"

#include "esphome/core/application.h"
#include "esphome/core/log.h"

#include <cmath>
#include <initializer_list>

namespace esphome::midnite_classic {

static const char *const TAG = "midnite_classic";

// Après ce nombre de cycles ratés de suite, les valeurs passent à "inconnu".
static constexpr uint8_t MAX_FAILURES = 3;

void MidniteClassic::setup() {
  this->link_.set_reconnect_interval(1000);
  this->link_.begin(TAG);
  if (this->online_ != nullptr)
    this->online_->publish_state(false);
}

void MidniteClassic::dump_config() {
  ESP_LOGCONFIG(TAG, "MidNite Classic (Modbus TCP):\n  Hôte: %s:%u\n  Unité: %u\n  Délai: %ums",
                this->link_.host(), this->link_.port(), this->unit_id_, (unsigned) this->timeout_ms_);
  LOG_UPDATE_INTERVAL(this);
  LOG_SENSOR("  ", "SOC", this->soc_);
  LOG_SENSOR("  ", "Puissance", this->power_);
}

void MidniteClassic::update() {
  if (this->state_ != State::IDLE) {
    ESP_LOGW(TAG, "%s : cycle précédent pas terminé", this->link_.host());
    return;
  }
  // Une connexion par cycle, fermée à la fin : le Classic accepte peu de clients à la fois.
  this->block_ = 0;
  this->connect_started_ = false;
  this->state_ = State::CONNECTING;
  this->state_start_ms_ = App.get_loop_component_start_time();
}

void MidniteClassic::loop() {
  if (this->state_ == State::IDLE)
    return;
  uint32_t now = App.get_loop_component_start_time();

  switch (this->state_) {
    case State::CONNECTING:
      this->link_.poll();
      if (this->link_.connected()) {
        this->state_ = State::SEND;
        break;
      }
      if (this->link_.is_connecting())
        this->connect_started_ = true;
      // Échec signalé par le lien (refus, hôte injoignable) ou délai dépassé.
      if ((this->connect_started_ && !this->link_.is_connecting()) || now - this->state_start_ms_ > this->timeout_ms_) {
        ESP_LOGW(TAG, "%s : connexion impossible", this->link_.host());
        this->finish_cycle_(false);
      }
      break;
    case State::SEND:
      this->send_request_();
      break;
    case State::WAIT_REPLY:
      this->read_reply_();
      if (this->state_ == State::WAIT_REPLY && now - this->state_start_ms_ > this->timeout_ms_) {
        ESP_LOGW(TAG, "%s : pas de réponse pour le registre %u", this->link_.host(),
                 BLOCKS[this->block_].address + 1);
        this->finish_cycle_(false);
      }
      break;
    default:
      break;
  }
}

void MidniteClassic::send_request_() {
  const RegisterBlock &b = BLOCKS[this->block_];
  this->transaction_id_++;
  uint8_t req[12] = {
      static_cast<uint8_t>(this->transaction_id_ >> 8), static_cast<uint8_t>(this->transaction_id_),
      0, 0,     // protocole Modbus
      0, 6,     // longueur de la suite
      this->unit_id_,
      0x03,     // lecture de registres de maintien
      static_cast<uint8_t>(b.address >> 8), static_cast<uint8_t>(b.address),
      static_cast<uint8_t>(b.count >> 8), static_cast<uint8_t>(b.count),
  };
  if (this->link_.queue(req, sizeof(req)) != sizeof(req)) {
    this->finish_cycle_(false);
    return;
  }
  this->link_.flush_tx();
  this->rx_len_ = 0;
  this->state_ = State::WAIT_REPLY;
  this->state_start_ms_ = App.get_loop_component_start_time();
}

void MidniteClassic::read_reply_() {
  this->link_.flush_tx();
  if (!this->link_.connected()) {
    this->finish_cycle_(false);
    return;
  }
  // Vider le socket (contrat de ready()), en gardant seulement ce qu'il faut.
  while (true) {
    ssize_t n = this->link_.read(this->rx_ + this->rx_len_, sizeof(this->rx_) - this->rx_len_);
    if (n < 0) {
      this->finish_cycle_(false);
      return;
    }
    if (n == 0)
      break;
    this->rx_len_ += n;
    if (this->rx_len_ >= sizeof(this->rx_))
      break;
  }
  if (this->rx_len_ < 9)
    return;

  uint16_t tid = (this->rx_[0] << 8) | this->rx_[1];
  uint8_t fc = this->rx_[7];
  if (tid != this->transaction_id_ || this->rx_[2] != 0 || this->rx_[3] != 0) {
    ESP_LOGW(TAG, "%s : trame invalide", this->link_.host());
    this->finish_cycle_(false);
    return;
  }
  if (fc & 0x80) {
    ESP_LOGW(TAG, "%s : exception Modbus %u au registre %u", this->link_.host(), this->rx_[8],
             BLOCKS[this->block_].address + 1);
    this->finish_cycle_(false);
    return;
  }
  const RegisterBlock &b = BLOCKS[this->block_];
  size_t expected = 9 + 2 * b.count;
  if (fc != 0x03 || this->rx_[8] != 2 * b.count) {
    ESP_LOGW(TAG, "%s : réponse inattendue", this->link_.host());
    this->finish_cycle_(false);
    return;
  }
  if (this->rx_len_ < expected)
    return;  // attendre la suite

  for (size_t i = 0; i < b.count; i++)
    this->regs_[this->block_][i] = (this->rx_[9 + 2 * i] << 8) | this->rx_[10 + 2 * i];

  this->block_++;
  if (this->block_ >= NUM_BLOCKS) {
    this->finish_cycle_(true);
  } else {
    this->state_ = State::SEND;
  }
}

void MidniteClassic::finish_cycle_(bool ok) {
  this->link_.close();
  this->state_ = State::IDLE;
  if (ok) {
    this->failures_ = 0;
    this->publish_all_();
    if (this->online_ != nullptr)
      this->online_->publish_state(true);
    this->status_clear_warning();
    return;
  }
  this->status_set_warning();
  if (++this->failures_ < MAX_FAILURES)
    return;
  this->failures_ = MAX_FAILURES;
  if (this->online_ != nullptr)
    this->online_->publish_state(false);
  for (auto *s : {this->battery_voltage_, this->battery_current_, this->pv_voltage_, this->pv_current_, this->power_,
                  this->energy_today_, this->battery_temperature_, this->fet_temperature_,
                  this->pcb_temperature_, this->soc_, this->whizbang_current_, this->remaining_amp_hours_,
                  this->shunt_temperature_}) {
    if (s != nullptr && !std::isnan(s->state))
      s->publish_state(NAN);
  }
}

static const char *charge_stage_text(uint8_t stage) {
  switch (stage) {
    case 0: return "Repos";
    case 3: return "Absorption";
    case 4: return "Charge (Bulk MPPT)";
    case 5: return "Entretien (Float)";
    case 6: return "Entretien (Float MPPT)";
    case 7: return "Égalisation";
    case 10: return "HyperVOC";
    case 18: return "Égalisation MPPT";
    default: return "Inconnu";
  }
}

static const char *rest_reason_text(uint16_t code) {
  switch (code) {
    case 1: return "Pas assez de puissance disponible";
    case 2: return "Mesure du courant batterie aberrante";
    case 3: return "Courant négatif (charge sur l'entrée PV?)";
    case 4: return "Tension PV plus basse que la batterie";
    case 5: return "Trop peu de puissance et batterie sous la consigne depuis plus de 90 s";
    case 6: return "Transistors trop chauds";
    case 7: return "Défaut de mise à la terre";
    case 8: return "Défaut d'arc";
    case 9: return "Courant négatif trop élevé (retour vers l'entrée PV)";
    case 10: return "Batterie sous 8 V";
    case 11: case 14: case 104: return "Tension PV monte trop lentement (peu de lumière ou mauvaise connexion)";
    case 12: case 15: return "Voc a baissé (peu de lumière), nouvelle vérification";
    case 13: return "Voc a monté de façon suspecte, nouvelle vérification";
    case 16: return "Mode MPPT arrêté (par l'usager)";
    case 17: case 18: case 19: return "Tension PV trop haute pour ce Classic";
    case 22: return "Tension batterie moyenne trop au-dessus de la consigne";
    case 25: return "Dépassement de tension batterie";
    case 26: return "Changement de mode ou de consigne en marche";
    case 28: return "Pas en repos mais relais non engagé";
    case 30: return "Courant de crête trop élevé";
    case 32: return "Arrêt commandé par l'entrée AUX2";
    case 33: return "Surintensité";
    case 35: return "Batterie sous le seuil de déconnexion (LBD)";
    case 111: return "Démarrage normal";
    default: return "Code inconnu";
  }
}

static void pub(sensor::Sensor *s, float v) {
  if (s != nullptr)
    s->publish_state(v);
}

void MidniteClassic::publish_all_() {
  // Bloc 0 : index = registre - 4101
  auto r0 = [this](size_t reg) { return this->reg_(0, reg - 4101); };
  // Bloc 1 : index = registre - 4361
  auto r1 = [this](size_t reg) { return this->reg_(1, reg - 4361); };

  pub(this->battery_voltage_, static_cast<int16_t>(r0(4115)) / 10.0f);
  pub(this->pv_voltage_, r0(4116) / 10.0f);
  pub(this->battery_current_, r0(4117) / 10.0f);
  pub(this->energy_today_, r0(4118) / 10.0f);
  pub(this->power_, r0(4119));
  uint8_t stage = r0(4120) >> 8;
  pub(this->pv_current_, r0(4121) / 10.0f);
  // Valeurs 32 bits : mot de poids faible en premier.
  uint32_t total = (static_cast<uint32_t>(r0(4127)) << 16) | r0(4126);
  pub(this->total_energy_, total / 10.0f);
  pub(this->battery_temperature_, static_cast<int16_t>(r0(4132)) / 10.0f);
  pub(this->fet_temperature_, static_cast<int16_t>(r0(4133)) / 10.0f);
  pub(this->pcb_temperature_, static_cast<int16_t>(r0(4134)) / 10.0f);

  // Le SOC n'a de sens que sur le Classic qui a le WhizBang Jr (capteur soc configuré).
  if (this->soc_ != nullptr) {
    ESP_LOGD(TAG, "%s : %.1f V, %u W, PV %.1f V, %s, SOC %u %%", this->link_.host(),
             static_cast<int16_t>(r0(4115)) / 10.0f, r0(4119), r0(4116) / 10.0f, charge_stage_text(stage), r1(4373));
  } else {
    ESP_LOGD(TAG, "%s : %.1f V, %u W, PV %.1f V, %s", this->link_.host(), static_cast<int16_t>(r0(4115)) / 10.0f,
             r0(4119), r0(4116) / 10.0f, charge_stage_text(stage));
  }

  pub(this->whizbang_current_, static_cast<int16_t>(r1(4371)) / 10.0f);
  pub(this->shunt_temperature_, static_cast<int8_t>(r1(4372) & 0xFF) - 50.0f);
  pub(this->soc_, r1(4373));
  pub(this->remaining_amp_hours_, r1(4377));
  pub(this->total_amp_hours_, r1(4381));

  if (this->charge_stage_ != nullptr)
    this->charge_stage_->publish_state(charge_stage_text(stage));
  if (this->rest_reason_ != nullptr)
    this->rest_reason_->publish_state(stage == 0 ? rest_reason_text(this->reg_(3, 0)) : "");
  if (this->name_ != nullptr) {
    // Nom sur 8 caractères, octet de poids faible en premier dans chaque registre.
    std::string name;
    for (size_t i = 0; i < 4; i++) {
      char lo = this->reg_(2, i) & 0xFF, hi = this->reg_(2, i) >> 8;
      if (lo > 0x20) name += lo;
      if (hi > 0x20) name += hi;
    }
    this->name_->publish_state(name);
  }
}

}  // namespace esphome::midnite_classic
