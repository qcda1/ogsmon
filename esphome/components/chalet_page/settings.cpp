// Page /reglages : réglages de l'installation, gardés en flash.
// Permet d'utiliser le même firmware dans un autre chalet sans ESPHome.
#include "chalet_page.h"

#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace esphome::chalet_page {

static const char *const TAG = "chalet_page.cfg";

bool ChaletPage::shunt_enabled_() const {
  for (uint8_t b : this->settings_.mac) {
    if (b != 0)
      return true;
  }
  return false;
}

// Lit les réglages en flash (sinon ceux du YAML) et les applique aux appareils.
// Appelé dans setup(), avant celui des Classic.
void ChaletPage::load_settings_() {
  this->settings_pref_ = global_preferences->make_preference<Settings>(fnv1_hash("chalet_cfg"), true);
  Settings saved{};
  if (this->settings_pref_.load(&saved) && saved.version == SETTINGS_VERSION) {
    saved.classic1[sizeof(saved.classic1) - 1] = 0;
    saved.classic2[sizeof(saved.classic2) - 1] = 0;
    this->settings_ = saved;
    ESP_LOGI(TAG, "Réglages lus en flash");
  }
  this->password_pref_ = global_preferences->make_preference<Password>(fnv1_hash("chalet_pwd"), true);
  if (!this->password_pref_.load(&this->password_))
    this->password_ = {};
  this->password_.text[sizeof(this->password_.text) - 1] = 0;
  if (this->apply_c1_)
    this->apply_c1_(this->settings_.classic1);
  if (this->apply_c2_)
    this->apply_c2_(this->settings_.classic2);
  if (this->apply_shunt_) {
    uint64_t mac = 0;
    for (uint8_t b : this->settings_.mac)
      mac = (mac << 8) | b;
    std::array<uint8_t, 16> key;
    memcpy(key.data(), this->settings_.key, 16);
    this->apply_shunt_(mac, key);
  }
  ESP_LOGI(TAG, "CLASSIC1 %s, CLASSIC2 %s, SmartShunt %s, génératrice %s, batterie %u Ah",
           this->settings_.classic1[0] ? this->settings_.classic1 : "absent",
           this->settings_.classic2[0] ? this->settings_.classic2 : "absent", this->shunt_enabled_() ? "oui" : "non",
           this->settings_.aux_fn ? "oui" : "non", this->settings_.capacity_ah);
}

static void html_escape(std::string &out, const char *s) {
  for (; *s; s++) {
    switch (*s) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      default: out += *s;
    }
  }
}

static const char *const PAGE_HEAD =
    "<!DOCTYPE html><html lang=fr><head><meta charset=utf-8>"
    "<meta name=viewport content='width=device-width,initial-scale=1'><title>Réglages</title><style>"
    "body{margin:0;background:#14171c;color:#e8eaed;font:16px/1.4 -apple-system,BlinkMacSystemFont,sans-serif;padding:12px}"
    "main{max-width:560px;margin:auto}h1{font-size:20px;font-weight:600}"
    "a{color:#58a6ff;text-decoration:none}"
    "fieldset{background:#1d2128;border:1px solid #2b313b;border-radius:14px;padding:12px 14px;margin:0 0 12px}"
    "legend{font-size:13px;letter-spacing:.06em;text-transform:uppercase;color:#9aa3ae;padding:0 6px}"
    "label{display:block;margin:8px 0 4px;color:#9aa3ae;font-size:14px}"
    "input[type=text],input[type=password],input[type=number]{width:100%;box-sizing:border-box;background:#232831;"
    "color:#e8eaed;border:1px solid #2b313b;border-radius:8px;padding:9px;font-size:16px}"
    ".chk{display:flex;gap:10px;align-items:center;color:#e8eaed;font-size:16px}.chk input{width:22px;height:22px}"
    ".note{font-size:13px;color:#9aa3ae;margin:4px 0 0}"
    "button{width:100%;padding:12px;border:0;border-radius:10px;background:#f5b400;color:#14171c;font-size:17px;font-weight:650}"
    ".msg{background:#1d2128;border:1px solid #2b313b;border-radius:10px;padding:10px;margin:0 0 12px}"
    ".err{border-color:#f85149;color:#f85149}"
    "</style></head><body><main><p><a href='/'>&lsaquo; Accueil</a></p><h1>Réglages</h1>";

void ChaletPage::reset_password() {
  if (this->password_.text[0] == 0)
    return;
  this->password_ = {};
  this->password_pref_.save(&this->password_);
  global_preferences->sync();
  this->add_event(EV_SETTING, "Mot de passe de la page Réglages effacé (bouton BOOT)");
}

// Authentification « Basic » du navigateur : seul le mot de passe compte (nom au choix).
bool ChaletPage::check_password_(AsyncWebServerRequest *request) {
  if (this->password_.text[0] == 0)
    return true;
  auto header = request->get_header("Authorization");
  if (header.has_value() && header->rfind("Basic ", 0) == 0) {
    uint8_t buf[128];
    size_t n = base64_decode(header->substr(6), buf, sizeof(buf) - 1);
    buf[n] = 0;
    const char *colon = strchr(reinterpret_cast<const char *>(buf), ':');
    if (colon != nullptr && strcmp(colon + 1, this->password_.text) == 0)
      return true;
  }
  AsyncWebServerResponse *response = request->beginResponse(
      401, "text/html",
      "<!DOCTYPE html><meta charset=utf-8><p>Mot de passe requis. Oublié ? Tenir le bouton BOOT de l'ESP32 "
      "enfoncé 10 secondes pour l'effacer.</p><p><a href='/'>Accueil</a></p>");
  response->addHeader("WWW-Authenticate", "Basic realm=\"Reglages\", charset=\"UTF-8\"");
  request->send(response);
  return false;
}

void ChaletPage::send_settings_(AsyncWebServerRequest *request) {
  if (!this->check_password_(request))
    return;
  const Settings &st = this->settings_;
  std::string out = PAGE_HEAD;
  out += "<form method=post action='/reglages'>"
         "<fieldset><legend>Contrôleurs MidNite Classic</legend>"
         "<label for=c1>Adresse IP du CLASSIC1 (avec le WhizBang Jr, s'il y en a un)</label>"
         "<input type=text id=c1 name=c1 inputmode=decimal autocomplete=off value=\"";
  html_escape(out, st.classic1);
  out += "\"><label for=c2>Adresse IP du CLASSIC2</label>"
         "<input type=text id=c2 name=c2 inputmode=decimal autocomplete=off value=\"";
  html_escape(out, st.classic2);
  out += "\"><p class=note>Laisser vide s'il n'y a pas de CLASSIC2.</p></fieldset>"
         "<fieldset><legend>SmartShunt Victron (Bluetooth)</legend>"
         "<label for=mac>Adresse MAC</label><input type=text id=mac name=mac autocomplete=off "
         "placeholder='AA:BB:CC:DD:EE:FF' value=\"";
  if (this->shunt_enabled_()) {
    char b[20];
    snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", st.mac[0], st.mac[1], st.mac[2], st.mac[3], st.mac[4],
             st.mac[5]);
    out += b;
  }
  out += "\"><label for=key>Clé de chiffrement (32 caractères)</label>"
         "<input type=password id=key name=key autocomplete=off placeholder='";
  out += this->shunt_enabled_() ? "inchangée" : "";
  out += "'><p class=note>Laisser l'adresse vide s'il n'y a pas de SmartShunt. Adresse et clé : application "
         "VictronConnect, SmartShunt, réglages, Produit, « Données instantanées » (Instant readout).</p></fieldset>"
         "<fieldset><legend>Génératrice</legend><label class=chk><input type=checkbox name=gen value=1";
  if (st.aux_fn)
    out += " checked";
  out += "> Démarrage automatique par la sortie AUX1 du CLASSIC1</label>"
         "<p class=note>AUX1 attendue en mode Auto, fonction 23 (SOC% Low). Sinon, l'affichage est en rouge.</p>"
         "</fieldset><fieldset><legend>Batterie</legend>"
         "<label for=cap>Capacité totale (Ah)</label><input type=number id=cap name=cap min=0 max=20000 value=\"";
  out += std::to_string(st.capacity_ah);
  out += "\"></fieldset><fieldset><legend>Mot de passe de cette page</legend>"
         "<label for=pwd>Nouveau mot de passe</label>"
         "<input type=password id=pwd name=pwd autocomplete=new-password maxlength=32 placeholder='";
  out += this->password_.text[0] ? "inchangé" : "aucun : page non protégée";
  out += "'>";
  if (this->password_.text[0])
    out += "<label class=chk><input type=checkbox name=nopwd value=1> Supprimer le mot de passe</label>";
  out += "<p class=note>Le navigateur le demande à l'ouverture de cette page (nom d'utilisateur au choix). "
         "Oublié : tenir le bouton BOOT de l'ESP32 enfoncé 10 secondes.</p></fieldset>"
         "<button type=submit>Enregistrer et redémarrer</button></form>"
         "<p class=note>Le réseau Wi-Fi se change par le point d'accès « Chalet-Energie », qui s'ouvre si "
         "l'appareil ne trouve pas son réseau.</p></main></body></html>";
  AsyncWebServerResponse *response = request->beginResponse(200, "text/html", out.c_str());
  response->addHeader("Cache-Control", "no-cache");
  request->send(response);
}

static bool valid_host(const std::string &h) {
  if (h.size() >= sizeof(Settings::classic1))
    return false;
  for (char c : h) {
    if (!isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-')
      return false;
  }
  return true;
}

static std::string trim(std::string s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

static bool parse_hex(const std::string &s, uint8_t *out, size_t n) {
  std::string hex;
  for (char c : s) {
    if (isxdigit(static_cast<unsigned char>(c))) {
      hex += c;
    } else if (c != ':' && c != '-' && c != ' ') {
      return false;
    }
  }
  if (hex.size() != 2 * n)
    return false;
  for (size_t i = 0; i < n; i++)
    out[i] = static_cast<uint8_t>(strtoul(hex.substr(2 * i, 2).c_str(), nullptr, 16));
  return true;
}

void ChaletPage::save_settings_(AsyncWebServerRequest *request) {
  if (!this->check_password_(request))
    return;
  Settings st = this->settings_;
  Password pw = this->password_;
  std::string new_pwd = request->arg("pwd");
  if (request->arg("nopwd") == "1") {
    pw = {};
  } else if (!new_pwd.empty()) {
    snprintf(pw.text, sizeof(pw.text), "%s", new_pwd.c_str());
  }
  std::string c1 = trim(request->arg("c1")), c2 = trim(request->arg("c2"));
  std::string mac = trim(request->arg("mac")), key = trim(request->arg("key"));
  const char *error = nullptr;
  if (new_pwd.size() > 32) {
    error = "Mot de passe trop long (32 caractères au plus).";
  } else if (c1.empty() || !valid_host(c1) || !valid_host(c2)) {
    error = "Adresse IP invalide (le CLASSIC1 est obligatoire).";
  } else if (mac.empty()) {
    memset(st.mac, 0, sizeof(st.mac));
  } else if (!parse_hex(mac, st.mac, 6)) {
    error = "Adresse MAC du SmartShunt invalide (ex. AA:BB:CC:DD:EE:FF).";
  } else if (!key.empty() && !parse_hex(key, st.key, 16)) {
    error = "Clé du SmartShunt invalide : 32 caractères de 0-9 et A-F.";
  } else if (key.empty() && !this->shunt_enabled_()) {
    error = "Entrer la clé de chiffrement du SmartShunt.";
  }
  if (error != nullptr) {
    std::string out = PAGE_HEAD;
    out += "<p class='msg err'>";
    out += error;
    out += "</p><p><a href='/reglages'>Retour aux réglages</a></p></main></body></html>";
    request->send(400, "text/html", out.c_str());
    return;
  }
  snprintf(st.classic1, sizeof(st.classic1), "%s", c1.c_str());
  snprintf(st.classic2, sizeof(st.classic2), "%s", c2.c_str());
  st.aux_fn = request->arg("gen") == "1" ? 23 : 0;
  st.capacity_ah = static_cast<uint16_t>(std::min(20000UL, strtoul(request->arg("cap").c_str(), nullptr, 10)));
  st.version = SETTINGS_VERSION;

  std::string out = PAGE_HEAD;
  out += "<p class=msg>Réglages enregistrés. L'appareil redémarre ; la page d'accueil revient dans une "
         "trentaine de secondes.</p><p><a href='/'>Accueil</a></p>"
         "<script>setTimeout(function(){location.href='/'},30000)</script></main></body></html>";
  request->send(200, "text/html", out.c_str());

  // Enregistrer et redémarrer depuis la boucle principale (pas depuis le serveur web).
  this->defer([this, st, pw]() {
    this->settings_ = st;
    this->settings_pref_.save(&this->settings_);
    this->password_ = pw;
    this->password_pref_.save(&this->password_);
    global_preferences->sync();
    this->add_event(EV_SETTING, "Réglages de l'appareil modifiés par la page Réglages");
    this->set_timeout(2000, []() { App.safe_reboot(); });
  });
}

}  // namespace esphome::chalet_page
