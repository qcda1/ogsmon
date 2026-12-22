// Page /reglages : formulaire des réglages de l'installation (gardés en flash par le noyau).
#include "chalet_page.h"

#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <cstdio>
#include <cstring>

namespace esphome::chalet_page {

using namespace chalet_core;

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

// Authentification « Basic » du navigateur : seul le mot de passe compte (nom au choix).
bool ChaletPage::check_password_(AsyncWebServerRequest *request) {
  if (!this->core_->has_password())
    return true;
  auto header = request->get_header("Authorization");
  if (header.has_value() && header->rfind("Basic ", 0) == 0) {
    uint8_t buf[128];
    size_t n = base64_decode(header->substr(6), buf, sizeof(buf) - 1);
    buf[n] = 0;
    const char *colon = strchr(reinterpret_cast<const char *>(buf), ':');
    if (colon != nullptr && this->core_->password_ok(colon + 1))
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
  const Settings &st = this->core_->settings();
  std::string out = PAGE_HEAD;
  // Clavier numérique de l'iPhone en français : une virgule, pas de point. On la remplace
  // pendant la saisie (apply_settings() le fait aussi).
  out += "<script>function pt(e){var p=e.selectionStart,v=e.value.replace(/,/g,'.');"
         "if(v!==e.value){e.value=v;e.setSelectionRange(p,p)}}</script>"
         "<form method=post action='/reglages'>"
         "<fieldset><legend>Contrôleurs MidNite Classic</legend>"
         "<label for=c1>Adresse IP du CLASSIC1 (avec le WhizBang Jr, s'il y en a un)</label>"
         "<input type=text id=c1 name=c1 inputmode=decimal autocomplete=off oninput='pt(this)' value=\"";
  html_escape(out, st.classic1);
  out += "\"><label for=c2>Adresse IP du CLASSIC2</label>"
         "<input type=text id=c2 name=c2 inputmode=decimal autocomplete=off oninput='pt(this)' value=\"";
  html_escape(out, st.classic2);
  out += "\"><p class=note>Laisser vide s'il n'y a pas de CLASSIC2.</p></fieldset>"
         "<fieldset><legend>SmartShunt Victron (Bluetooth)</legend>"
         "<label for=mac>Adresse MAC</label><input type=text id=mac name=mac autocomplete=off autocapitalize=characters "
         "autocorrect=off spellcheck=false placeholder='AA:BB:CC:DD:EE:FF' value=\"";
  if (this->core_->shunt_enabled()) {
    char b[20];
    snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", st.mac[0], st.mac[1], st.mac[2], st.mac[3], st.mac[4],
             st.mac[5]);
    out += b;
  }
  out += "\"><label for=key>Clé de chiffrement (32 caractères)</label>"
         "<input type=password id=key name=key autocomplete=off placeholder='";
  out += this->core_->shunt_enabled() ? "inchangée" : "";
  out += "'><p class=note>Laisser l'adresse vide s'il n'y a pas de SmartShunt. Adresse et clé : application "
         "VictronConnect, SmartShunt, réglages, Produit, « Données instantanées » (Instant readout).</p></fieldset>"
         "<fieldset><legend>Génératrice</legend><label class=chk><input type=checkbox name=gen value=1";
  if (st.aux_fn)
    out += " checked";
  out += "> Démarrage automatique par la sortie AUX1 du CLASSIC1</label>"
         "<p class=note>AUX1 attendue en mode Auto, fonction 23 (SOC% Low). Sinon, l'affichage est en rouge.</p>"
         "</fieldset><fieldset><legend>Batterie</legend>"
         "<label for=cap>Capacité totale (Ah)</label><input type=number inputmode=numeric id=cap name=cap min=0 max=20000 value=\"";
  out += std::to_string(st.capacity_ah);
  out += "\"></fieldset><fieldset><legend>Mot de passe de cette page</legend>"
         "<label for=pwd>Nouveau mot de passe</label>"
         "<input type=password id=pwd name=pwd autocomplete=new-password maxlength=32 placeholder='";
  out += this->core_->has_password() ? "inchangé" : "aucun : page non protégée";
  out += "'>";
  if (this->core_->has_password())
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

void ChaletPage::save_settings_(AsyncWebServerRequest *request) {
  if (!this->check_password_(request))
    return;
  SettingsInput in;
  in.classic1 = request->arg("c1");
  in.classic2 = request->arg("c2");
  in.mac = request->arg("mac");
  in.key = request->arg("key");
  in.generator = request->arg("gen") == "1";
  in.capacity_ah = strtoul(request->arg("cap").c_str(), nullptr, 10);
  in.password = request->arg("pwd");
  in.remove_password = request->arg("nopwd") == "1";
  const char *error = this->core_->apply_settings(in);
  if (error != nullptr) {
    std::string out = PAGE_HEAD;
    out += "<p class='msg err'>";
    out += error;
    out += "</p><p><a href='/reglages'>Retour aux réglages</a></p></main></body></html>";
    request->send(400, "text/html", out.c_str());
    return;
  }
  std::string out = PAGE_HEAD;
  out += "<p class=msg>Réglages enregistrés. L'appareil redémarre ; la page d'accueil revient dans une "
         "trentaine de secondes.</p><p><a href='/'>Accueil</a></p>"
         "<script>setTimeout(function(){location.href='/'},30000)</script></main></body></html>";
  request->send(200, "text/html", out.c_str());
}

}  // namespace esphome::chalet_page
