#pragma once

#include "esphome/core/defines.h"
#ifdef USE_CHALET_SD

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "sd_protocol_types.h"  // sdmmc_card_t (ESP-IDF)

namespace esphome::chalet_page {

// Journal de l'historique sur carte SD (SPI), un fichier binaire par jour (UTC) :
//   /sd/H/AAAAMMJJ.BIN
//   en-tête de 128 octets : "OGS1", n (1 octet), 0, intervalle en s (2 octets),
//                           clés séparées par des virgules (complétées par des 0)
//   puis des enregistrements de 4 + 2n octets : heure UTC (uint32), n valeurs int16
//   (valeur × échelle de la courbe, INT16_MIN = pas de donnée).
// Les écritures viennent de la boucle principale, les lectures du serveur web :
// un verrou protège les accès aux fichiers.
class SdLog {
 public:
  static constexpr size_t HEADER_SIZE = 128;

  void set_pins(int cs, int clk, int mosi, int miso) {
    this->cs_ = cs;
    this->clk_ = clk;
    this->mosi_ = mosi;
    this->miso_ = miso;
  }
  void set_frequency_khz(int khz) { this->freq_khz_ = khz; }

  /// Monte la carte (réessayé plus tard si elle est absente). Boucle principale.
  bool mount();
  bool mounted() const { return this->mounted_; }
  const char *status() const;

  /// Ajoute un enregistrement au fichier du jour. Boucle principale.
  /// Si une lecture est en cours (serveur web), l'enregistrement attend le prochain appel
  /// au lieu de bloquer la boucle principale.
  bool append(uint32_t t, const int16_t *values, size_t n, const std::string &keys, uint16_t interval_s);

  /// Efface les fichiers plus vieux que retention_days. Boucle principale.
  void cleanup(uint32_t now, uint32_t retention_days);

  /// Moyenne de la courbe `key` par tranches de `step` s entre from et to.
  /// Écrit dans out les valeurs entières séparées par des virgules ("null" sans donnée).
  /// Appelé depuis le serveur web.
  bool query(const char *key, uint32_t from, uint32_t to, uint32_t step, std::string &out);

  /// Plus ancienne date enregistrée (AAAAMMJJ), 0 si aucune.
  uint32_t oldest_day();

  /// Ajoute du texte à la fin du journal d'événements (/sd/EVENTS.TXT). Boucle principale.
  /// Retourne false si la carte est occupée ou en erreur (réessayer plus tard).
  bool append_events(const std::string &text);
  /// Lit au plus max_bytes à la fin du journal d'événements. Boucle principale.
  bool read_events_tail(size_t max_bytes, std::string &out);

 protected:
  static void day_path(uint32_t t, char *buf, size_t len);
  bool write_record_(uint32_t t, const uint8_t *rec, size_t rec_len, size_t n, const std::string &keys,
                     uint16_t interval_s);

  int cs_{5}, clk_{18}, mosi_{23}, miso_{19};
  int freq_khz_{10000};
  bool bus_ready_{false};
  bool mounted_{false};
  bool failed_write_{false};
  sdmmc_card_t *card_{nullptr};
  std::vector<uint8_t> pending_;  // enregistrements en attente (heure + valeurs)
  size_t pending_n_{0};
  std::mutex lock_;
};

}  // namespace esphome::chalet_page

#endif  // USE_CHALET_SD
