// Journal d'événements (génératrice, changements de configuration) et suivi de la génératrice.
#include "chalet_page.h"

#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace esphome::chalet_page {

static const char *const TAG = "chalet_page.ev";

void ChaletPage::add_config_source(const char *label, text_sensor::TextSensor *s) {
  s->add_on_state_callback([this, label](const std::string &text) {
    if (text.empty())
      return;
    // Les seuils et délais portent « (reg. N) » ; les modes et fonctions, non.
    if (text.find("(reg. ") != std::string::npos) {
      this->add_event(EV_SETTING, std::string(label) + " : réglage modifié – " + text);
    } else {
      this->add_event(EV_CONFIG, std::string(label) + " : configuration modifiée – " + text);
    }
  });
}

void ChaletPage::add_event(uint8_t type, const std::string &text) {
  Event e{now_epoch(), millis(), type, text};
  for (char &c : e.text) {
    if (c == '\t' || c == '\n' || c == '\r')
      c = ' ';
  }
  if (type == EV_CONFIG) {
    ESP_LOGW(TAG, "%s", e.text.c_str());
  } else {
    ESP_LOGI(TAG, "%s", e.text.c_str());
  }
  std::lock_guard<std::mutex> guard(this->ev_lock_);
  this->events_.push_back(std::move(e));
  this->ev_unwritten_++;
  while (this->events_.size() > MAX_EVENTS)
    this->events_.pop_front();
  if (this->ev_unwritten_ > this->events_.size())
    this->ev_unwritten_ = this->events_.size();
  this->ev_seq_++;
}

// Chaque seconde : génératrice, dates en attente, écriture sur la carte.
void ChaletPage::events_tick_() {
  this->gen_tick_();

  uint32_t now = now_epoch();
  std::string text;
  size_t count = 0;
  {
    std::lock_guard<std::mutex> guard(this->ev_lock_);
    if (now != 0) {
      uint32_t ms = millis();
      for (auto &e : this->events_) {
        if (e.t == 0)
          e.t = now - (ms - e.ms) / 1000;
      }
    }
#ifdef USE_CHALET_SD
    if (this->sd_ != nullptr && this->sd_->mounted() && this->ev_loaded_ && this->ev_unwritten_ > 0 && now != 0) {
      for (size_t i = this->events_.size() - this->ev_unwritten_; i < this->events_.size(); i++) {
        const Event &e = this->events_[i];
        char head[24];
        snprintf(head, sizeof(head), "%u\t%u\t", (unsigned) e.t, (unsigned) e.type);
        text += head;
        text += e.text;
        text += '\n';
      }
      count = this->ev_unwritten_;
    }
#endif
  }
#ifdef USE_CHALET_SD
  if (count > 0 && this->sd_->append_events(text)) {
    std::lock_guard<std::mutex> guard(this->ev_lock_);
    this->ev_unwritten_ = this->ev_unwritten_ > count ? this->ev_unwritten_ - count : 0;
  }
#endif
}

// Relit la fin du journal sur la carte, une fois, et y ajoute les événements pas encore écrits.
void ChaletPage::load_events_() {
#ifdef USE_CHALET_SD
  if (this->ev_loaded_ || this->sd_ == nullptr || !this->sd_->mounted())
    return;
  std::string raw;
  if (!this->sd_->read_events_tail(MAX_EVENTS * 160, raw))
    return;
  std::vector<Event> loaded;
  size_t pos = 0;
  while (pos < raw.size()) {
    size_t end = raw.find('\n', pos);
    if (end == std::string::npos)
      end = raw.size();
    std::string line = raw.substr(pos, end - pos);
    pos = end + 1;
    size_t a = line.find('\t');
    size_t b = a == std::string::npos ? a : line.find('\t', a + 1);
    if (b == std::string::npos)
      continue;
    Event e{static_cast<uint32_t>(strtoul(line.c_str(), nullptr, 10)), 0,
            static_cast<uint8_t>(strtoul(line.c_str() + a + 1, nullptr, 10)), line.substr(b + 1)};
    loaded.push_back(std::move(e));
  }
  std::lock_guard<std::mutex> guard(this->ev_lock_);
  std::deque<Event> merged;
  size_t keep = MAX_EVENTS - std::min(this->ev_unwritten_, MAX_EVENTS);
  size_t from = loaded.size() > keep ? loaded.size() - keep : 0;
  for (size_t i = from; i < loaded.size(); i++)
    merged.push_back(std::move(loaded[i]));
  for (size_t i = this->events_.size() - this->ev_unwritten_; i < this->events_.size(); i++)
    merged.push_back(std::move(this->events_[i]));
  this->events_.swap(merged);
  this->ev_loaded_ = true;
  this->ev_seq_++;
  ESP_LOGI(TAG, "Journal d'événements : %u relus sur la carte", (unsigned) (loaded.size() - from));
#endif
}

static std::string energy_text(double wh) {
  char b[24];
  if (std::fabs(wh) < 100) {
    snprintf(b, sizeof(b), "%.0f Wh", wh);
  } else {
    snprintf(b, sizeof(b), "%.1f kWh", wh / 1000.0);
  }
  for (char *p = b; *p; p++) {
    if (*p == '.')
      *p = ',';
  }
  return b;
}

std::string ChaletPage::gen_stop_text_(bool while_off) {
  // Sans mesure de la batterie (pas de WhizBang Jr), pas d'énergie affichée.
  std::string out = "Arrêt de la génératrice";
  if (!std::isnan(this->gen_wh_))
    out += " – " + energy_text(this->gen_wh_);
  if (while_off) {
    out += std::isnan(this->gen_wh_) ? " (pendant que le moniteur était éteint)"
                                     : " (arrêtée pendant que le moniteur était éteint : énergie partielle)";
    return out;
  }
  uint32_t now = now_epoch(), dur = 0;
  if (this->gen_start_ != 0 && now > this->gen_start_) {
    dur = now - this->gen_start_;
  } else if (this->gen_start_ms_ != 0) {
    dur = (millis() - this->gen_start_ms_) / 1000;
  }
  if (dur >= 60) {
    char b[32];
    unsigned h = dur / 3600, m = (dur % 3600) / 60;
    if (h > 0) {
      snprintf(b, sizeof(b), " en %u h %02u", h, m);
    } else {
      snprintf(b, sizeof(b), " en %u min", m);
    }
    out += b;
  }
  return out;
}

void ChaletPage::gen_save_() {
  GenSaved s{this->gen_on_ ? 1u : 0u, this->gen_start_, static_cast<float>(this->gen_wh_)};
  this->gen_pref_.save(&s);
  this->gen_last_save_ms_ = millis();
}

void ChaletPage::gen_tick_() {
  if (this->gen_running_ == nullptr)
    return;
  uint32_t now_ms = millis();
  uint32_t dt = now_ms - this->gen_last_ms_;
  this->gen_last_ms_ = now_ms;
  // État inconnu tant que le Classic n'a pas répondu.
  if (!this->gen_running_->has_state())
    return;
  bool on = this->gen_running_->state;

  if (!this->gen_known_) {
    // Première lecture : reprendre l'état gardé en flash (redémarrage pendant une marche).
    this->gen_known_ = true;
    GenSaved s{};
    bool had = this->gen_pref_.load(&s) && s.running;
    if (on) {
      if (had) {
        this->gen_start_ = s.start;
        this->gen_start_ms_ = 0;
        this->gen_wh_ = s.wh;
        ESP_LOGI(TAG, "Génératrice toujours en marche (%.0f Wh depuis le démarrage)", s.wh);
      } else {
        this->gen_start_ = now_epoch();
        this->gen_start_ms_ = now_ms;
        this->gen_wh_ = NAN;
        this->add_event(EV_GEN_START, "Démarrage de la génératrice (déjà en marche au démarrage du moniteur)");
      }
    } else if (had) {
      this->gen_start_ = s.start;
      this->gen_start_ms_ = 0;
      this->gen_wh_ = s.wh;
      this->gen_on_ = false;
      this->add_event(EV_GEN_STOP, this->gen_stop_text_(true));
    }
    this->gen_on_ = on;
    this->gen_save_();
    return;
  }

  if (on != this->gen_on_) {
    this->gen_on_ = on;
    if (on) {
      this->gen_start_ = now_epoch();
      this->gen_start_ms_ = now_ms;
      this->gen_wh_ = NAN;
      this->add_event(EV_GEN_START, "Démarrage de la génératrice");
    } else {
      this->add_event(EV_GEN_STOP, this->gen_stop_text_(false));
    }
    this->gen_save_();
    return;
  }
  if (!on)
    return;

  // En marche : intégrer la puissance estimée fournie à la batterie.
  if (this->gen_start_ == 0 && this->gen_start_ms_ != 0) {
    uint32_t now = now_epoch();
    if (now != 0)
      this->gen_start_ = now - (now_ms - this->gen_start_ms_) / 1000;
  }
  if (this->gen_power_ != nullptr && this->gen_power_->has_state() && !std::isnan(this->gen_power_->state)) {
    if (std::isnan(this->gen_wh_))
      this->gen_wh_ = 0;
    this->gen_wh_ += this->gen_power_->state * std::min<uint32_t>(dt, 30000) / 3600000.0;
  }
  if (now_ms - this->gen_last_save_ms_ > 5 * 60 * 1000)
    this->gen_save_();
}

void ChaletPage::send_events_(AsyncWebServerRequest *request) {
  std::string out = "{\"e\":[";
  {
    std::lock_guard<std::mutex> guard(this->ev_lock_);
    out.reserve(32 + this->events_.size() * 90);
    bool first = true;
    for (const auto &e : this->events_) {
      if (!first)
        out += ',';
      first = false;
      char head[32];
      snprintf(head, sizeof(head), "[%u,%u,\"", (unsigned) e.t, (unsigned) e.type);
      out += head;
      for (char c : e.text) {
        if (c == '"' || c == '\\')
          out += '\\';
        out += c;
      }
      out += "\"]";
    }
  }
  out += "]}";
  request->send(200, "application/json", out.c_str());
}

}  // namespace esphome::chalet_page
