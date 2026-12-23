#pragma once

#include "esphome/core/defines.h"

#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace esphome::chalet_core {

// Lecture d'une courbe sur la carte SD, par morceaux (voir SdLog::read_next). Garde seulement
// la tranche en cours : la mémoire utilisée ne dépend pas de la longueur de la période.
struct HistoryQuery {
  // Demande
  const char *key{nullptr};
  uint32_t start{0};  // heure UTC de la première tranche
  uint32_t end{0};
  uint32_t step{0};   // durée d'une tranche (s)
  // État de la lecture
  size_t buckets{0};
  size_t cur{0};      // tranche en cours
  float sum{0};
  uint32_t count{0};
  uint32_t day{0};    // fichier en cours (jours depuis 1970)
  uint32_t offset{0};  // prochain octet à lire dans ce fichier, 0 = en-tête pas encore lu
  size_t rec_len{0};
  size_t index{0};    // position de la courbe dans un enregistrement
  std::vector<uint8_t> buf;
};

}  // namespace esphome::chalet_core

#ifdef USE_CHALET_SD

#include "sd_protocol_types.h"  // sdmmc_card_t (ESP-IDF)

namespace esphome::chalet_core {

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

  /// Prépare la lecture des moyennes de la courbe q.key par tranches de q.step s, de q.start à q.end.
  bool begin(HistoryQuery &q);
  /// Ajoute à out les valeurs suivantes, entières et séparées par des virgules ("null" sans donnée),
  /// jusqu'à ce que out atteigne environ max_len octets. Retourne false quand tout est lu.
  /// Le verrou n'est pris que pendant l'appel : la réponse s'envoie sans bloquer la carte.
  /// Appelé depuis le serveur web.
  bool read_next(HistoryQuery &q, std::string &out, size_t max_len);

  /// Plus ancienne date enregistrée (AAAAMMJJ), 0 si aucune.
  uint32_t oldest_day();

  /// Ajoute du texte à la fin du journal d'événements (/sd/EVENTS.TXT). Boucle principale.
  /// Retourne false si la carte est occupée ou en erreur (réessayer plus tard).
  bool append_events(const std::string &text);
  /// Lit au plus max_bytes à la fin du journal d'événements. Boucle principale.
  bool read_events_tail(size_t max_bytes, std::string &out);

 protected:
  /// Ouvre le fichier du jour q.day à q.offset (lit l'en-tête au besoin). nullptr si inutilisable.
  static FILE *open_day_(HistoryQuery &q);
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

}  // namespace esphome::chalet_core

#endif  // USE_CHALET_SD
