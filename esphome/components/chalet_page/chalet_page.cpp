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
#include <vector>

#ifndef ESPHOME_PROJECT_VERSION
#define ESPHOME_PROJECT_VERSION "inconnue"
#endif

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
    "</style></head><body><nav><a href='/'>&lsaquo; Accueil</a><span>Diagnostic et journal</span>"
    "<a href='/maj' style='margin-left:auto'>Mise à jour</a></nav>"
    "<iframe src='/?diag=1'></iframe></body></html>";

using namespace chalet_core;

void ChaletPage::setup() {
  // Pas de base_->init() ici : le réseau n'est pas encore prêt. web_server ou captive_portal
  // démarre le serveur ensuite, avec nos pages déjà inscrites.
  this->base_->add_handler(this);
}

// Point d'accès « Chalet-Energie » ouvert : le téléphone vient choisir le Wi-Fi.
static bool portal_active() {
#ifdef USE_CAPTIVE_PORTAL
  return captive_portal::global_captive_portal != nullptr && captive_portal::global_captive_portal->is_active();
#else
  return false;
#endif
}

static void send_gz(AsyncWebServerRequest *request, const uint8_t *data, size_t size) {
  AsyncWebServerResponse *response = request->beginResponse(200, "text/html", data, size);
  response->addHeader("Content-Encoding", "gzip");
  response->addHeader("Cache-Control", "no-cache");
  request->send(response);
}

static bool url_is(const char *url, size_t len, const char *what) {
  size_t n = strlen(what);
  return len == n && memcmp(url, what, n) == 0;
}

bool ChaletPage::canHandle(AsyncWebServerRequest *request) const {
  char buf[AsyncWebServerRequest::URL_BUF_SIZE];
  StringRef url = request->url_to(buf);
  // En mode point d'accès, toute adresse mène au choix du Wi-Fi (c'est ainsi que le téléphone
  // ouvre la page tout seul). captive_portal garde la liste des réseaux et l'enregistrement.
  if (portal_active()) {
    return request->method() == HTTP_GET && !url_is(url.c_str(), url.size(), "/config.json") &&
           !url_is(url.c_str(), url.size(), "/wifisave");
  }
  if (url_is(url.c_str(), url.size(), "/")) {
    // "/?diag=1" (dans le cadre de /diag) : laisser web_server servir sa propre page. La valeur est requise :
    // httpd ne reconnaît pas un paramètre sans "=". La page doit être à la racine,
    // car elle construit ses adresses (/events, /sensor/...) à partir du chemin de la page.
    return !const_cast<AsyncWebServerRequest *>(request)->hasParam("diag");
  }
  return url_is(url.c_str(), url.size(), "/data.json") ||
         url_is(url.c_str(), url.size(), "/history.json") || url_is(url.c_str(), url.size(), "/diag") ||
         url_is(url.c_str(), url.size(), "/settime") || url_is(url.c_str(), url.size(), "/events.json") ||
         url_is(url.c_str(), url.size(), "/reglages") || url_is(url.c_str(), url.size(), "/maj");
}

void ChaletPage::handleRequest(AsyncWebServerRequest *request) {
  if (portal_active()) {
    send_gz(request, PORTAIL_GZ, PORTAIL_GZ_SIZE);
    return;
  }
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
  } else if (url_is(url.c_str(), url.size(), "/maj")) {
    // Mise à jour du logiciel, envoyée à /update (composant ota.web_server).
    send_gz(request, MAJ_GZ, MAJ_GZ_SIZE);
  } else {
    send_gz(request, PAGE_GZ, PAGE_GZ_SIZE);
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
  for (auto &e : this->core_->sensors()) {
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
  for (auto &t : this->core_->text_sensors()) {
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
  for (auto &b : this->core_->binary_sensors()) {
    if (!first)
      out += ',';
    first = false;
    out += '"';
    out += b.first;
    out += "\":";
    out += (b.second->has_state() && b.second->state) ? "true" : "false";
  }
  const char *sd = this->core_->sd_status();
  unsigned oldest = this->core_->sd_oldest_day();
  // Génératrice : en marche, heure du démarrage, énergie estimée depuis le démarrage.
  char gen[80] = "null";
  if (this->core_->generator_enabled() && this->core_->generator_known()) {
    char wh[16] = "null";
    double gwh = this->core_->generator_wh();
    if (!std::isnan(gwh))
      snprintf(wh, sizeof(wh), "%.0f", gwh);
    snprintf(gen, sizeof(gen), "{\"on\":%s,\"t\":%u,\"wh\":%s}", this->core_->generator_on() ? "true" : "false",
             (unsigned) this->core_->generator_start(), wh);
  }
  // Appareils installés (page Réglages) : la page masque ce qui est absent.
  const Settings &st = this->core_->settings();
  char tail[400];
  snprintf(tail, sizeof(tail),
           "},\"up\":%u,\"now\":%u,\"sd\":\"%s\",\"oldest\":%u,\"gen\":%s,\"evn\":%u,"
           "\"ver\":\"%s\",\"chip\":%u,\"cfg\":{\"c2\":%s,\"shunt\":%s,\"fn\":%u,\"cap\":%u}}",
           (unsigned) (millis() / 1000), (unsigned) ChaletCore::now_epoch(), sd, oldest, gen,
           (unsigned) this->core_->events_seq(), ESPHOME_PROJECT_VERSION,
           (unsigned) CONFIG_IDF_FIRMWARE_CHIP_ID, st.classic2[0] ? "true" : "false",
           this->core_->shunt_enabled() ? "true" : "false", st.aux_fn, st.capacity_ah);
  out += tail;
  request->send(200, "application/json", out.c_str());
}

void ChaletPage::set_time_(AsyncWebServerRequest *request) {
  // L'heure du téléphone sert seulement si l'ESP32 ne l'a pas déjà (pas d'Internet).
  auto *param = request->getParam("t");
  bool ok = this->core_->set_time_if_unknown(param != nullptr ? strtoul(param->value().c_str(), nullptr, 10) : 0);
  request->send(200, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
}

static uint32_t param_u32(AsyncWebServerRequest *request, const char *name) {
  auto *p = request->getParam(name);
  return p == nullptr ? 0 : strtoul(p->value().c_str(), nullptr, 10);
}

void ChaletPage::send_history_(AsyncWebServerRequest *request) {
  // Une seule courbe par requête (?k=cle) : la réponse reste petite (~5 ko pour 720 points).
  std::string key;
  auto *param = request->getParam("k");
  if (param != nullptr)
    key = param->value();
  const SensorEntry *entry = this->core_->history_entry(key);
  if (entry == nullptr) {
    request->send(404);
    return;
  }
  const History *h = entry->history;
  // Plage demandée (from/to en heure UTC, n points) : lue sur la carte SD.
  uint32_t from = param_u32(request, "from"), to = param_u32(request, "to"), npts = param_u32(request, "n");
  if (from && to > from) {
    std::string data;
    uint32_t start = 0, step = 0;
    if (this->core_->sd_query(*entry, from, to, npts, start, step, data)) {
      char head[160];
      snprintf(head, sizeof(head), "{\"key\":\"%s\",\"start\":%u,\"step\":%u,\"scale\":%g,\"data\":[", entry->key,
               (unsigned) start, (unsigned) step, h->scale);
      std::string out = head;
      out += data;
      out += "]}";
      request->send(200, "application/json", out.c_str());
      return;
    }
  }
  std::string out;
  out.reserve(96 + h->count * 7);
  char head[128];
  snprintf(head, sizeof(head), "{\"key\":\"%s\",\"interval\":%u,\"age\":%u,\"scale\":%g,\"data\":[", entry->key,
           (unsigned) (this->core_->history_interval_ms() / 1000), (unsigned) (this->core_->history_age_ms() / 1000),
           h->scale);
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

void ChaletPage::send_events_(AsyncWebServerRequest *request) {
  std::vector<Event> events = this->core_->events_copy();
  std::string out = "{\"e\":[";
  out.reserve(32 + events.size() * 90);
  bool first = true;
  for (const auto &e : events) {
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
  out += "]}";
  request->send(200, "application/json", out.c_str());
}

}  // namespace esphome::chalet_page
