#include "midnite_classic.h"

#include "esphome/core/application.h"
#include "esphome/core/log.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace esphome::midnite_classic {

static const char *const TAG = "midnite_classic";

// Après ce nombre de cycles ratés de suite, les valeurs passent à "inconnu".
static constexpr uint8_t MAX_FAILURES = 3;

void MidniteClassic::setup() {
  if (!this->enabled()) {
    ESP_LOGI(TAG, "Pas d'adresse : Classic absent, rien n'est lu");
    return;
  }
  this->link_.set_reconnect_interval(1000);
  this->link_.begin(TAG);
  if (this->online_ != nullptr)
    this->online_->publish_state(false);
  if (this->config_change_ != nullptr) {
    uint32_t key = fnv1_hash(std::string("midnite_cfg_") + this->link_.host());
    this->cfg_pref_ = global_preferences->make_preference<SavedConfig>(key, true);
  }
}

void MidniteClassic::dump_config() {
  ESP_LOGCONFIG(TAG, "MidNite Classic (Modbus TCP):\n  Hôte: %s:%u\n  Unité: %u\n  Délai: %ums",
                this->link_.host(), this->link_.port(), this->unit_id_, (unsigned) this->timeout_ms_);
  LOG_UPDATE_INTERVAL(this);
  LOG_SENSOR("  ", "SOC", this->soc_);
  LOG_SENSOR("  ", "Puissance", this->power_);
}

void MidniteClassic::update() {
  if (!this->enabled())
    return;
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
  if ((fc & 0x80) && this->block_ == 1) {
    // Registres du WhizBang Jr refusés (pas de WBJr ?) : continuer sans eux.
    memset(this->regs_[1], 0, sizeof(this->regs_[1]));
    this->block_++;
    this->state_ = State::SEND;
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
                  this->shunt_temperature_, this->aux1_mode_, this->aux1_function_, this->aux1_low_, this->aux1_high_}) {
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

static const char *aux_mode_text(uint8_t m) {
  switch (m) {
    case 0: return "Off (forcée arrêtée)";
    case 1: return "Auto";
    case 2: return "On (forcée en marche)";
    default: return "Non défini";
  }
}

static const char *aux1_function_text(uint8_t f) {
  switch (f) {
    case 1: return "Diversion Slow High";
    case 2: return "Low Batt Disconnect";
    case 3: return "Waste Not High";
    case 4: return "Waste Not Low";
    case 7: return "PV V On High";
    case 8: return "PV V On Low";
    case 13: return "Toggle Test";
    case 14: return "Night Light";
    case 15: return "Day Light";
    case 16: return "Wind Clipper";
    case 17: return "Float High";
    case 18: return "Float Low";
    case 19: return "Vent Fan High";
    case 20: return "Vent Fan Low";
    case 21: return "GFP Trip High";
    case 22: return "SOC% High";
    case 23: return "SOC% Low";
    default: return "Inconnue";
  }
}

static const char *aux2_function_text(uint8_t f) {
  switch (f) {
    case 0: return "Diversion High PWM";
    case 1: return "Diversion Low PWM";
    case 2: return "Waste Not High";
    case 3: return "Waste Not Low";
    case 6: return "Toggle Test";
    case 7: return "PV V On High";
    case 8: return "PV V On Low";
    case 10: return "Wind Clipper";
    case 11: return "Night Light";
    case 12: return "Day Light";
    case 13: return "Float High";
    case 14: return "Float Low";
    case 15: return "Entrée haute : arrêt";
    case 16: return "Entrée basse : arrêt";
    case 17: return "Entrée haute : Float";
    case 18: return "WhizBang Jr";
    default: return "Inconnue";
  }
}

// Compare deux configurations AUX et décrit les différences en une ligne.
// modes = true : modes et fonctions (changent l'automatisme) ; false : seuils et délais
// (chaque élément contient « (reg. N) », ce qui permet à la page de les distinguer).
static std::string describe_config_change(const uint16_t *old_regs, const uint16_t *new_regs, bool modes) {
  std::string out;
  char buf[120];
  auto add = [&out](const char *s) {
    if (!out.empty())
      out += " ; ";
    out += s;
  };
  uint16_t o = old_regs[0], n = new_regs[0];
  if (modes) {
    if (((o >> 6) & 3) != ((n >> 6) & 3)) {
      snprintf(buf, sizeof(buf), "Aux1 mode %s → %s", aux_mode_text((o >> 6) & 3), aux_mode_text((n >> 6) & 3));
      add(buf);
    }
    if ((o & 0x3F) != (n & 0x3F)) {
      snprintf(buf, sizeof(buf), "Aux1 fonction %s (%u) → %s (%u)", aux1_function_text(o & 0x3F), o & 0x3F,
               aux1_function_text(n & 0x3F), n & 0x3F);
      add(buf);
    }
    if (((o >> 14) & 3) != ((n >> 14) & 3)) {
      snprintf(buf, sizeof(buf), "Aux2 mode %s → %s", aux_mode_text((o >> 14) & 3), aux_mode_text((n >> 14) & 3));
      add(buf);
    }
    if (((o >> 8) & 0x3F) != ((n >> 8) & 0x3F)) {
      snprintf(buf, sizeof(buf), "Aux2 fonction %s (%u) → %s (%u)", aux2_function_text((o >> 8) & 0x3F),
               (o >> 8) & 0x3F, aux2_function_text((n >> 8) & 0x3F), (n >> 8) & 0x3F);
      add(buf);
    }
    return out;
  }
  // Autres réglages AUX : valeur brute du registre (l'unité dépend de la fonction choisie).
  static const struct {
    uint16_t reg;
    const char *name;
  } OTHERS[] = {{4166, "Aux1 seuil bas"}, {4167, "Aux1 délai"}, {4168, "Aux1 maintien"},
                {4169, "Aux2 plage PWM"}, {4172, "Aux1 seuil haut"}};  // 4170-4171 : réservés
  for (const auto &r : OTHERS) {
    size_t i = r.reg - 4165;
    if (old_regs[i] != new_regs[i]) {
      // Seuils en % avec les fonctions SOC% High/Low.
      bool pct = ((n & 0x3F) == 22 || (n & 0x3F) == 23) && (r.reg == 4166 || r.reg == 4172);
      const char *u = pct ? "%" : "";
      snprintf(buf, sizeof(buf), "%s (reg. %u) %u%s → %u%s", r.name, r.reg, old_regs[i], u, new_regs[i], u);
      add(buf);
    }
  }
  return out;
}

// Publie les changements en deux textes séparés : modes/fonctions, puis seuils/délais.
void MidniteClassic::publish_config_change_(const uint16_t *old_regs, const uint16_t *new_regs) {
  for (bool modes : {true, false}) {
    std::string d = describe_config_change(old_regs, new_regs, modes);
    if (d.empty())
      continue;
    ESP_LOGW(TAG, "%s : configuration modifiée : %s", this->link_.host(), d.c_str());
    this->config_change_->publish_state(d);
  }
}

void MidniteClassic::check_config_() {
  if (this->config_change_ == nullptr)
    return;
  SavedConfig now{};
  for (size_t i = 0; i < CFG_REGS; i++)
    now.regs[i] = this->reg_(4, i);
  now.regs[4170 - 4165] = now.regs[4171 - 4165] = 0;  // réservés : ignorés
  if (!this->cfg_known_) {
    // Première lecture depuis le démarrage : comparer avec la dernière configuration connue.
    this->cfg_known_ = true;
    SavedConfig old{};
    bool had = this->cfg_pref_.load(&old);
    this->cfg_ = now;
    if (!had) {
      this->cfg_pref_.save(&this->cfg_);
      return;
    }
    if (memcmp(old.regs, now.regs, sizeof(now.regs)) == 0)
      return;
    ESP_LOGW(TAG, "%s : configuration modifiée pendant l'arrêt", this->link_.host());
    this->publish_config_change_(old.regs, now.regs);
    this->cfg_pref_.save(&this->cfg_);
    return;
  }
  if (memcmp(this->cfg_.regs, now.regs, sizeof(now.regs)) == 0)
    return;
  this->publish_config_change_(this->cfg_.regs, now.regs);
  this->cfg_ = now;
  this->cfg_pref_.save(&this->cfg_);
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

  // WhizBang Jr présent si AUX2 est réglé sur la fonction 18 (registre 4165, bits 8-13).
  bool wbjr = ((this->reg_(4, 0) >> 8) & 0x3F) == 18;
  if (this->whizbang_jr_ != nullptr)
    this->whizbang_jr_->publish_state(wbjr);
  pub(this->whizbang_current_, wbjr ? static_cast<int16_t>(r1(4371)) / 10.0f : NAN);
  pub(this->shunt_temperature_, wbjr ? static_cast<int8_t>(r1(4372) & 0xFF) - 50.0f : NAN);
  pub(this->soc_, wbjr ? r1(4373) : NAN);
  pub(this->remaining_amp_hours_, wbjr ? r1(4377) : NAN);
  pub(this->total_amp_hours_, wbjr ? r1(4381) : NAN);

  // Sorties AUX : réglage (registre 4165) et état réel (InfoFlags, registre 4130, bit 14).
  uint16_t aux = this->reg_(4, 0);
  pub(this->aux1_mode_, (aux & 0xC0) >> 6);
  pub(this->aux1_function_, aux & 0x3F);
  // Seuils bas et haut de AUX1 (registres 4166 et 4172), valeur brute : en % pour les
  // fonctions SOC% Low/High.
  pub(this->aux1_low_, this->reg_(4, 4166 - 4165));
  pub(this->aux1_high_, this->reg_(4, 4172 - 4165));
  if (this->aux1_ != nullptr)
    this->aux1_->publish_state((r0(4130) & 0x4000) != 0);
  this->check_config_();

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
