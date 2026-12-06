#include "chalet_page.h"

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#ifdef USE_CAPTIVE_PORTAL
#include "esphome/components/captive_portal/captive_portal.h"
#endif

#include <cmath>
#include <cstdio>
#include <cstring>

namespace esphome::chalet_page {

static const char *const TAG = "chalet_page";

void ChaletPage::add_sensor(const char *key, sensor::Sensor *s, bool history) {
  History *h = nullptr;
  if (history) {
    h = new History();  // NOLINT(cppcoreguidelines-owning-memory)
    h->points.assign(this->size_, NAN);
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
    h->points[h->head] = h->samples ? static_cast<float>(h->sum / h->samples) : NAN;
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
    // "/?diag" : laisser web_server servir sa propre page. Elle doit être à la racine,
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
    request->redirect("/?diag");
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
  std::string out;
  out.reserve(256 + this->size_ * 8 * this->sensors_.size());
  char head[96];
  snprintf(head, sizeof(head), "{\"interval\":%u,\"age\":%u,\"series\":{", (unsigned) (this->interval_ms_ / 1000),
           (unsigned) ((millis() - this->last_push_ms_) / 1000));
  out += head;
  bool first = true;
  for (auto &e : this->sensors_) {
    History *h = e.history;
    if (h == nullptr)
      continue;
    if (!first)
      out += ',';
    first = false;
    out += '"';
    out += e.key;
    out += "\":[";
    // Du plus ancien au plus récent.
    size_t n = h->points.size();
    size_t start = (h->head + n - h->count) % n;
    int dec = e.sensor->get_accuracy_decimals();
    for (size_t i = 0; i < h->count; i++) {
      if (i)
        out += ',';
      append_number(out, h->points[(start + i) % n], dec < 0 ? 1 : dec + 1);
    }
    out += ']';
  }
  out += "}}";
  request->send(200, "application/json", out.c_str());
}

}  // namespace esphome::chalet_page
