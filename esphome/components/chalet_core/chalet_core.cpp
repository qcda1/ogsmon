#include "chalet_core.h"

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/time.h>

#ifdef USE_ESP32
#include <esp_system.h>
#endif

namespace esphome::chalet_core {

static const char *const TAG = "chalet_core";

void ChaletCore::add_sensor(const char *key, sensor::Sensor *s, bool history) {
  History *h = nullptr;
  if (history) {
    h = new History();  // NOLINT(cppcoreguidelines-owning-memory)
    h->points.assign(this->size_, HISTORY_NONE);
    int dec = s->get_accuracy_decimals();
    h->scale = dec >= 1 ? 10.0f : 1.0f;  // une décimale au plus, pour rester dans ±32767
    s->add_on_state_callback([h](float v) {
      if (!std::isnan(v)) {
        h->sum += v;
        h->samples++;
        h->sd_sum += v;
        h->sd_samples++;
      }
    });
  }
  this->sensors_.push_back({key, s, h});
}

// Cause du démarrage, pour distinguer dans le journal une coupure de courant d'un plantage.
static std::string start_text() {
  const char *why = nullptr;
#ifdef USE_ESP32
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
      why = "mise sous tension";
      break;
    case ESP_RST_SW:
      why = "redémarrage demandé (mise à jour, réglages ou Wi-Fi perdu)";
      break;
    case ESP_RST_PANIC:
      why = "erreur du programme";
      break;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      why = "programme bloqué (chien de garde)";
      break;
    case ESP_RST_BROWNOUT:
      why = "tension d'alimentation trop basse";
      break;
    case ESP_RST_EXT:
    case ESP_RST_USB:
      why = "bouton ou câble USB";
      break;
    default:
      break;
  }
#endif
  std::string out = "Démarrage du moniteur";
  if (why != nullptr) {
    out += " – ";
    out += why;
  }
  return out;
}

void ChaletCore::setup() {
  this->load_settings_();
  if (this->settings_.aux_fn == 0)
    this->gen_running_ = nullptr;  // pas de génératrice : pas de suivi
  this->last_push_ms_ = millis();
  this->set_interval("history", this->interval_ms_, [this]() { this->push_history_(); });
  if (this->gen_running_ != nullptr)
    this->gen_pref_ = global_preferences->make_preference<GenSaved>(fnv1_hash("chalet_gen"), true);
  this->gen_last_ms_ = millis();
  this->add_event(EV_INFO, start_text());
  this->set_interval("events", 1000, [this]() { this->events_tick_(); });
#ifdef USE_CHALET_SD
  if (this->sd_ != nullptr) {
    for (auto &e : this->sensors_) {
      if (e.history == nullptr)
        continue;
      if (!this->sd_keys_.empty())
        this->sd_keys_ += ',';
      this->sd_keys_ += e.key;
    }
    if (this->sd_->mount()) {
      this->oldest_day_ = this->sd_->oldest_day();
      this->load_events_();
    }
    this->set_interval("sd", this->sd_interval_ms_, [this]() { this->sd_tick_(); });
  }
#endif
}

uint32_t ChaletCore::now_epoch() {
  time_t t = ::time(nullptr);
  return t > 1767225600 ? static_cast<uint32_t>(t) : 0;  // après le 2026-01-01
}

bool ChaletCore::set_time_if_unknown(uint32_t t) {
  if (now_epoch() == 0 && t > 1767225600) {
    struct timeval tv = {static_cast<time_t>(t), 0};
    settimeofday(&tv, nullptr);
    ESP_LOGI(TAG, "Heure reçue de l'interface : %u", (unsigned) t);
  }
  return now_epoch() != 0;
}

#ifdef USE_CHALET_SD
void ChaletCore::sd_tick_() {
  int16_t values[32];
  size_t n = 0;
  for (auto &e : this->sensors_) {
    History *h = e.history;
    if (h == nullptr || n >= 32)
      continue;
    int16_t p = HISTORY_NONE;
    if (h->sd_samples) {
      double v = std::round(h->sd_sum / h->sd_samples * h->scale);
      // Hors limites (lecture aberrante) : trou dans la courbe plutôt qu'une valeur écrêtée.
      if (v > -32767.0 && v < 32767.0)
        p = static_cast<int16_t>(v);
    }
    values[n++] = p;
    h->sd_sum = 0;
    h->sd_samples = 0;
  }
  if (!this->sd_->mounted()) {
    // Carte absente : réessayer toutes les 4 périodes (2 min aux 30 s).
    if (++this->mount_wait_ < 4)
      return;
    this->mount_wait_ = 0;
    if (!this->sd_->mount())
      return;
    this->oldest_day_ = this->sd_->oldest_day();
    this->load_events_();
  }
  uint32_t now = now_epoch();
  if (now == 0)
    return;  // sans l'heure, impossible de dater les points
  if (this->sd_->append(now, values, n, this->sd_keys_, this->sd_interval_ms_ / 1000) && this->oldest_day_ == 0)
    this->oldest_day_ = this->sd_->oldest_day();
  uint32_t day = now / 86400;
  if (day != this->last_cleanup_day_) {
    this->last_cleanup_day_ = day;
    this->sd_->cleanup(now, this->retention_days_);
    this->oldest_day_ = this->sd_->oldest_day();
  }
}
#endif

void ChaletCore::dump_config() {
  ESP_LOGCONFIG(TAG, "Noyau du chalet:\n  Valeurs: %u\n  Historique: %u points aux %us", (unsigned) this->sensors_.size(),
                (unsigned) this->size_, (unsigned) (this->interval_ms_ / 1000));
}

void ChaletCore::push_history_() {
  for (auto &e : this->sensors_) {
    History *h = e.history;
    if (h == nullptr)
      continue;
    // Moyenne des lectures de l'intervalle; aucune lecture -> trou dans la courbe.
    int16_t p = HISTORY_NONE;
    if (h->samples) {
      double v = std::round(h->sum / h->samples * h->scale);
      // Hors limites (lecture aberrante) : trou dans la courbe plutôt qu'une valeur écrêtée.
      if (v > -32767.0 && v < 32767.0)
        p = static_cast<int16_t>(v);
    }
    h->points[h->head] = p;
    h->head = (h->head + 1) % h->points.size();
    if (h->count < h->points.size())
      h->count++;
    h->sum = 0;
    h->samples = 0;
  }
  this->last_push_ms_ = millis();
}

const SensorEntry *ChaletCore::history_entry(const std::string &key) const {
  for (auto &e : this->sensors_) {
    if (e.history != nullptr && (key.empty() || key == e.key))
      return &e;
  }
  return nullptr;
}

uint32_t ChaletCore::history_age_ms() const { return millis() - this->last_push_ms_; }

const char *ChaletCore::sd_status() const {
#ifdef USE_CHALET_SD
  if (this->sd_ != nullptr)
    return this->sd_->status();
#endif
  return "desactivee";
}

uint32_t ChaletCore::sd_oldest_day() const {
#ifdef USE_CHALET_SD
  if (this->sd_ != nullptr)
    return this->oldest_day_;
#endif
  return 0;
}

bool ChaletCore::sd_query(const SensorEntry &entry, uint32_t from, uint32_t to, uint32_t npts, HistoryQuery &q) {
#ifdef USE_CHALET_SD
  if (this->sd_ == nullptr || !this->sd_->mounted() || from == 0 || to <= from)
    return false;
  if (npts < 10 || npts > 1500)
    npts = 720;
  uint32_t base = this->sd_interval_ms_ / 1000;
  uint32_t step = std::max(base, (to - from + npts - 1) / npts);
  step = (step + base - 1) / base * base;  // multiple de l'intervalle d'enregistrement
  // Groupes alignés sur l'horloge : une même période donne toujours la même moyenne,
  // quel que soit le moment où on regarde.
  q.key = entry.key;
  q.start = from - from % step;
  q.end = to;
  q.step = step;
  return this->sd_->begin(q);
#else
  return false;
#endif
}

bool ChaletCore::sd_query_next(HistoryQuery &q, std::string &out, size_t max_len) {
#ifdef USE_CHALET_SD
  return this->sd_->read_next(q, out, max_len);
#else
  return false;
#endif
}

}  // namespace esphome::chalet_core
