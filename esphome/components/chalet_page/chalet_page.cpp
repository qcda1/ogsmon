#include "chalet_page.h"

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#ifdef USE_CAPTIVE_PORTAL
#include "esphome/components/captive_portal/captive_portal.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/time.h>

namespace esphome::chalet_page {

static const char *const TAG = "chalet_page";

static const char *const DIAG_HTML =
    "<!DOCTYPE html><html lang=fr><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>Diagnostic et journal</title><style>"
    "html,body{margin:0;height:100%;background:#14171c;color:#e8eaed;font:16px -apple-system,BlinkMacSystemFont,sans-serif}"
    "body{display:flex;flex-direction:column}"
    "nav{display:flex;align-items:center;gap:14px;padding:10px 12px;border-bottom:1px solid #2b313b}"
    "a{display:inline-block;padding:8px 16px;border-radius:10px;background:#1d2128;border:1px solid #2b313b;"
    "color:#58a6ff;font-weight:600;text-decoration:none}"
    "iframe{flex:1;border:0;width:100%}"
    "</style></head><body><nav><a href='/'>&lsaquo; Accueil</a><span>Diagnostic et journal</span></nav>"
    "<iframe src='/?diag=1'></iframe></body></html>";

void ChaletPage::add_sensor(const char *key, sensor::Sensor *s, bool history) {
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

void ChaletPage::setup() {
  this->load_settings_();
  if (this->settings_.aux_fn == 0)
    this->gen_running_ = nullptr;  // pas de génératrice : pas de suivi
  this->base_->init();
  this->base_->add_handler(this);
  this->last_push_ms_ = millis();
  this->set_interval("history", this->interval_ms_, [this]() { this->push_history_(); });
  if (this->gen_running_ != nullptr)
    this->gen_pref_ = global_preferences->make_preference<GenSaved>(fnv1_hash("chalet_gen"), true);
  this->gen_last_ms_ = millis();
  this->add_event(EV_INFO, "Démarrage du moniteur");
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

// Heure UTC si elle est connue (SNTP ou téléphone), sinon 0.
uint32_t ChaletPage::now_epoch() {
  time_t t = ::time(nullptr);
  return t > 1767225600 ? static_cast<uint32_t>(t) : 0;  // après le 2026-01-01
}

#ifdef USE_CHALET_SD
void ChaletPage::sd_tick_() {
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

void ChaletPage::dump_config() {
  ESP_LOGCONFIG(TAG, "Page du chalet:\n  Valeurs: %u\n  Historique: %u points aux %us", (unsigned) this->sensors_.size(),
                (unsigned) this->size_, (unsigned) (this->interval_ms_ / 1000));
}

void ChaletPage::push_history_() {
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

static bool url_is(const char *url, size_t len, const char *what) {
  size_t n = strlen(what);
  return len == n && memcmp(url, what, n) == 0;
}

bool ChaletPage::canHandle(AsyncWebServerRequest *request) const {
#ifdef USE_CAPTIVE_PORTAL
  // En mode point d'accès, laisser la page de configuration du Wi-Fi répondre.
  if (captive_portal::global_captive_portal != nullptr && captive_portal::global_captive_portal->is_active())
    return false;
#endif
  char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(buf);
  if (url_is(url.c_str(), url.size(), "/")) {
    // "/?diag=1" (dans le cadre de /diag) : laisser web_server servir sa propre page. La valeur est requise :
    // httpd ne reconnaît pas un paramètre sans "=". La page doit être à la racine,
    // car elle construit ses adresses (/events, /sensor/...) à partir du chemin de la page.
    return !const_cast<AsyncWebServerRequest *>(request)->hasParam("diag");
  }
  return url_is(url.c_str(), url.size(), "/data.json") ||
         url_is(url.c_str(), url.size(), "/history.json") || url_is(url.c_str(), url.size(), "/diag") ||
         url_is(url.c_str(), url.size(), "/settime") || url_is(url.c_str(), url.size(), "/events.json") ||
         url_is(url.c_str(), url.size(), "/reglages");
}

void ChaletPage::handleRequest(AsyncWebServerRequest *request) {
  char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(buf);
  if (url_is(url.c_str(), url.size(), "/data.json")) {
    this->send_data_(request);
  } else if (url_is(url.c_str(), url.size(), "/history.json")) {
    this->send_history_(request);
  } else if (url_is(url.c_str(), url.size(), "/reglages")) {
    if (request->method() == HTTP_POST) {
      this->save_settings_(request);
    } else {
      this->send_settings_(request);
    }
  } else if (url_is(url.c_str(), url.size(), "/events.json")) {
    this->send_events_(request);
  } else if (url_is(url.c_str(), url.size(), "/settime")) {
    this->set_time_(request);
  } else if (url_is(url.c_str(), url.size(), "/diag")) {
    // Barre « Accueil » au-dessus de la page ESPHome, chargée dans un cadre à /?diag=1.
    // (La page v3 d'ESPHome ne charge pas js_include : impossible d'y ajouter un bouton.)
    AsyncWebServerResponse *response = request->beginResponse(200, "text/html", DIAG_HTML);
    response->addHeader("Cache-Control", "no-cache");
    request->send(response);
  } else {
    AsyncWebServerResponse *response = request->beginResponse(200, "text/html", PAGE_GZ, PAGE_GZ_SIZE);
    response->addHeader("Content-Encoding", "gzip");
    response->addHeader("Cache-Control", "no-cache");
    request->send(response);
  }
}

static void append_number(std::string &out, float v, int decimals) {
  if (std::isnan(v)) {
    out += "null";
    return;
  }
  char b[24];
  snprintf(b, sizeof(b), "%.*f", decimals, v);
  out += b;
}

static void append_string(std::string &out, const std::string &s) {
  out += '"';
  for (char c : s) {
    if (c == '"' || c == '\\') {
      out += '\\';
      out += c;
    } else if (static_cast<uint8_t>(c) < 0x20) {
      out += ' ';
    } else {
      out += c;
    }
  }
  out += '"';
}

void ChaletPage::send_data_(AsyncWebServerRequest *request) {
  std::string out = "{\"v\":{";
  bool first = true;
  for (auto &e : this->sensors_) {
    if (!first)
      out += ',';
    first = false;
    out += '"';
    out += e.key;
    out += "\":";
    append_number(out, e.sensor->has_state() ? e.sensor->get_state() : NAN, e.sensor->get_accuracy_decimals());
  }
  out += "},\"t\":{";
  first = true;
  for (auto &t : this->texts_) {
    if (!first)
      out += ',';
    first = false;
    out += '"';
    out += t.first;
    out += "\":";
    append_string(out, t.second->has_state() ? t.second->get_state() : std::string());
  }
  out += "},\"b\":{";
  first = true;
  for (auto &b : this->binaries_) {
    if (!first)
      out += ',';
    first = false;
    out += '"';
    out += b.first;
    out += "\":";
    out += (b.second->has_state() && b.second->state) ? "true" : "false";
  }
  const char *sd = "desactivee";
  unsigned oldest = 0;
#ifdef USE_CHALET_SD
  if (this->sd_ != nullptr) {
    sd = this->sd_->status();
    oldest = this->oldest_day_;
  }
#endif
  // Génératrice : en marche, heure du démarrage, énergie estimée depuis le démarrage.
  char gen[80] = "null";
  if (this->gen_running_ != nullptr && this->gen_known_) {
    char wh[16] = "null";
    if (!std::isnan(this->gen_wh_))
      snprintf(wh, sizeof(wh), "%.0f", this->gen_wh_);
    snprintf(gen, sizeof(gen), "{\"on\":%s,\"t\":%u,\"wh\":%s}", this->gen_on_ ? "true" : "false",
             (unsigned) this->gen_start_, wh);
  }
  // Appareils installés (page Réglages) : la page masque ce qui est absent.
  char tail[320];
  snprintf(tail, sizeof(tail),
           "},\"up\":%u,\"now\":%u,\"sd\":\"%s\",\"oldest\":%u,\"gen\":%s,\"evn\":%u,"
           "\"cfg\":{\"c2\":%s,\"shunt\":%s,\"fn\":%u,\"cap\":%u}}",
           (unsigned) (millis() / 1000), (unsigned) now_epoch(), sd, oldest, gen, (unsigned) this->ev_seq_,
           this->settings_.classic2[0] ? "true" : "false", this->shunt_enabled_() ? "true" : "false",
           this->settings_.aux_fn, this->settings_.capacity_ah);
  out += tail;
  request->send(200, "application/json", out.c_str());
}

void ChaletPage::set_time_(AsyncWebServerRequest *request) {
  // L'heure du téléphone sert seulement si l'ESP32 ne l'a pas déjà (pas d'Internet).
  auto *param = request->getParam("t");
  if (param != nullptr && now_epoch() == 0) {
    uint32_t t = strtoul(param->value().c_str(), nullptr, 10);
    if (t > 1767225600) {
      struct timeval tv = {static_cast<time_t>(t), 0};
      settimeofday(&tv, nullptr);
      ESP_LOGI(TAG, "Heure prise du navigateur : %u", (unsigned) t);
    }
  }
  request->send(200, "application/json", now_epoch() ? "{\"ok\":true}" : "{\"ok\":false}");
}

#ifdef USE_CHALET_SD
static uint32_t param_u32(AsyncWebServerRequest *request, const char *name) {
  auto *p = request->getParam(name);
  return p == nullptr ? 0 : strtoul(p->value().c_str(), nullptr, 10);
}
#endif

void ChaletPage::send_history_(AsyncWebServerRequest *request) {
  // Une seule courbe par requête (?k=cle) : la réponse reste petite (~5 ko pour 720 points).
  std::string key;
  auto *param = request->getParam("k");
  if (param != nullptr)
    key = param->value();
  const SensorEntry *entry = nullptr;
  for (auto &e : this->sensors_) {
    if (e.history != nullptr && (key.empty() || key == e.key)) {
      entry = &e;
      break;
    }
  }
  if (entry == nullptr) {
    request->send(404);
    return;
  }
  const History *h = entry->history;
#ifdef USE_CHALET_SD
  // Plage demandée (from/to en heure UTC, n points) : lue sur la carte SD.
  uint32_t from = param_u32(request, "from"), to = param_u32(request, "to"), npts = param_u32(request, "n");
  if (this->sd_ != nullptr && this->sd_->mounted() && from && to > from) {
    if (npts < 10 || npts > 1500)
      npts = 720;
    uint32_t base = this->sd_interval_ms_ / 1000;
    uint32_t step = std::max(base, (to - from + npts - 1) / npts);
    step = (step + base - 1) / base * base;  // multiple de l'intervalle d'enregistrement
    // Groupes alignés sur l'horloge : une même période donne toujours la même moyenne,
    // quel que soit le moment où on regarde.
    from -= from % step;
    std::string out;
    char head[160];
    snprintf(head, sizeof(head), "{\"key\":\"%s\",\"start\":%u,\"step\":%u,\"scale\":%g,\"data\":[", entry->key,
             (unsigned) from, (unsigned) step, h->scale);
    out += head;
    if (this->sd_->query(entry->key, from, to, step, out)) {
      out += "]}";
      request->send(200, "application/json", out.c_str());
      return;
    }
  }
#endif
  std::string out;
  out.reserve(96 + h->count * 7);
  char head[128];
  snprintf(head, sizeof(head), "{\"key\":\"%s\",\"interval\":%u,\"age\":%u,\"scale\":%g,\"data\":[", entry->key,
           (unsigned) (this->interval_ms_ / 1000), (unsigned) ((millis() - this->last_push_ms_) / 1000), h->scale);
  out += head;
  // Du plus ancien au plus récent, valeurs entières (diviser par scale).
  size_t n = h->points.size();
  size_t start = (h->head + n - h->count) % n;
  char num[8];
  for (size_t i = 0; i < h->count; i++) {
    if (i)
      out += ',';
    int16_t p = h->points[(start + i) % n];
    if (p == HISTORY_NONE) {
      out += "null";
    } else {
      snprintf(num, sizeof(num), "%d", p);
      out += num;
    }
  }
  out += "]}";
  request->send(200, "application/json", out.c_str());
}

}  // namespace esphome::chalet_page
