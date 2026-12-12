#include "chalet_page.h"

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#ifdef USE_CAPTIVE_PORTAL
#include "esphome/components/captive_portal/captive_portal.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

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
      }
    });
  }
  this->sensors_.push_back({key, s, h});
}

void ChaletPage::setup() {
  this->base_->init();
  this->base_->add_handler(this);
  this->last_push_ms_ = millis();
  this->set_interval("history", this->interval_ms_, [this]() { this->push_history_(); });
}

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
      p = static_cast<int16_t>(std::max(-32767.0, std::min(32767.0, v)));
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
         url_is(url.c_str(), url.size(), "/history.json") || url_is(url.c_str(), url.size(), "/diag");
}

void ChaletPage::handleRequest(AsyncWebServerRequest *request) {
  char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(buf);
  if (url_is(url.c_str(), url.size(), "/data.json")) {
    this->send_data_(request);
  } else if (url_is(url.c_str(), url.size(), "/history.json")) {
    this->send_history_(request);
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
  char tail[48];
  snprintf(tail, sizeof(tail), "},\"up\":%u}", (unsigned) (millis() / 1000));
  out += tail;
  request->send(200, "application/json", out.c_str());
}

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
