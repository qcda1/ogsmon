// Réglages de l'installation, gardés en flash. Permettent d'utiliser le même firmware
// dans un autre chalet sans ESPHome. Modifiés par le site web ou par l'écran.
#include "chalet_core.h"

#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace esphome::chalet_core {

static const char *const TAG = "chalet_core.cfg";

bool ChaletCore::shunt_enabled() const {
  for (uint8_t b : this->settings_.mac) {
    if (b != 0)
      return true;
  }
  return false;
}

// Lit les réglages en flash (sinon ceux du YAML) et les applique aux appareils.
// Appelé dans setup(), avant celui des Classic.
void ChaletCore::load_settings_() {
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
           this->settings_.classic2[0] ? this->settings_.classic2 : "absent", this->shunt_enabled() ? "oui" : "non",
           this->settings_.aux_fn ? "oui" : "non", this->settings_.capacity_ah);
}

void ChaletCore::reset_password() {
  if (this->password_.text[0] == 0)
    return;
  this->password_ = {};
  this->password_pref_.save(&this->password_);
  global_preferences->sync();
  this->add_event(EV_SETTING, "Mot de passe des réglages effacé (bouton BOOT)");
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

static std::string trim(const std::string &s) {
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

const char *ChaletCore::apply_settings(const SettingsInput &in) {
  Settings st = this->settings_;
  Password pw = this->password_;
  if (in.remove_password) {
    pw = {};
  } else if (!in.password.empty()) {
    snprintf(pw.text, sizeof(pw.text), "%s", in.password.c_str());
  }
  std::string c1 = trim(in.classic1), c2 = trim(in.classic2);
  // Claviers numériques en français : virgule au lieu du point.
  std::replace(c1.begin(), c1.end(), ',', '.');
  std::replace(c2.begin(), c2.end(), ',', '.');
  std::string mac = trim(in.mac), key = trim(in.key);
  if (in.password.size() > 32)
    return "Mot de passe trop long (32 caractères au plus).";
  if (c1.empty() || !valid_host(c1) || !valid_host(c2))
    return "Adresse IP invalide (le CLASSIC1 est obligatoire).";
  if (mac.empty()) {
    memset(st.mac, 0, sizeof(st.mac));
  } else if (!parse_hex(mac, st.mac, 6)) {
    return "Adresse MAC du SmartShunt invalide (ex. AA:BB:CC:DD:EE:FF).";
  } else if (!key.empty() && !parse_hex(key, st.key, 16)) {
    return "Clé du SmartShunt invalide : 32 caractères de 0-9 et A-F.";
  } else if (key.empty() && !this->shunt_enabled()) {
    return "Entrer la clé de chiffrement du SmartShunt.";
  }
  snprintf(st.classic1, sizeof(st.classic1), "%s", c1.c_str());
  snprintf(st.classic2, sizeof(st.classic2), "%s", c2.c_str());
  st.aux_fn = in.generator ? 23 : 0;
  st.capacity_ah = static_cast<uint16_t>(std::min<uint32_t>(20000, in.capacity_ah));
  st.version = SETTINGS_VERSION;

  // Enregistrer et redémarrer depuis la boucle principale (pas depuis le serveur web).
  this->defer([this, st, pw]() {
    this->settings_ = st;
    this->settings_pref_.save(&this->settings_);
    this->password_ = pw;
    this->password_pref_.save(&this->password_);
    global_preferences->sync();
    this->add_event(EV_SETTING, "Réglages de l'appareil modifiés");
    this->set_timeout(2000, []() { App.safe_reboot(); });
  });
  return nullptr;
}

}  // namespace esphome::chalet_core
