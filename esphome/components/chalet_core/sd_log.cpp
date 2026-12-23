#include "sd_log.h"

#ifdef USE_CHALET_SD

#include "esphome/core/log.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "driver/sdspi_host.h"
#include "driver/spi_common.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "soc/soc_caps.h"

namespace esphome::chalet_core {

static const char *const TAG = "chalet_core.sd";
static const char *const MOUNT = "/sd";
static const char *const DIR_PATH = "/sd/H";
static const char *const EVENTS_PATH = "/sd/EVENTS.TXT";
static constexpr int16_t NONE = INT16_MIN;
#if SOC_SPI_PERIPH_NUM > 2
static constexpr spi_host_device_t SD_SPI_HOST = SPI3_HOST;  // VSPI
#else
static constexpr spi_host_device_t SD_SPI_HOST = SPI2_HOST;  // ESP32-C3, C6 : seul bus SPI libre
#endif

const char *SdLog::status() const {
  if (!this->mounted_)
    return "absente";
  return this->failed_write_ ? "erreur" : "ok";
}

bool SdLog::mount() {
  if (this->mounted_)
    return true;
  std::lock_guard<std::mutex> guard(this->lock_);
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SD_SPI_HOST;
  host.max_freq_khz = this->freq_khz_;
  if (!this->bus_ready_) {
    spi_bus_config_t bus{};
    bus.mosi_io_num = this->mosi_;
    bus.miso_io_num = this->miso_;
    bus.sclk_io_num = this->clk_;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = 4000;
    esp_err_t err = spi_bus_initialize(static_cast<spi_host_device_t>(host.slot), &bus, SDSPI_DEFAULT_DMA);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Bus SPI : %s", esp_err_to_name(err));
      return false;
    }
    this->bus_ready_ = true;
  }
  sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
  slot.gpio_cs = static_cast<gpio_num_t>(this->cs_);
  slot.host_id = static_cast<spi_host_device_t>(host.slot);
  esp_vfs_fat_mount_config_t cfg{};
  cfg.format_if_mount_failed = false;
  cfg.max_files = 3;
  cfg.allocation_unit_size = 16 * 1024;
  esp_err_t err = esp_vfs_fat_sdspi_mount(MOUNT, &host, &slot, &cfg, &this->card_);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Carte SD non montée : %s", esp_err_to_name(err));
    return false;
  }
  mkdir(DIR_PATH, 0775);
  this->mounted_ = true;
  this->failed_write_ = false;
  ESP_LOGI(TAG, "Carte SD montée : %s, %llu Mo", this->card_->cid.name,
           ((uint64_t) this->card_->csd.capacity) * this->card_->csd.sector_size / (1024 * 1024));
  return true;
}

void SdLog::day_path(uint32_t t, char *buf, size_t len) {
  time_t tt = t;
  struct tm tm;
  gmtime_r(&tt, &tm);
  snprintf(buf, len, "%s/%04d%02d%02d.BIN", DIR_PATH, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

bool SdLog::append(uint32_t t, const int16_t *values, size_t n, const std::string &keys, uint16_t interval_s) {
  if (!this->mounted_)
    return false;
  // Mettre l'enregistrement en file ; la garder petite (20 enregistrements = 10 min).
  size_t rec_len = 4 + 2 * n;
  if (this->pending_n_ != n) {
    this->pending_.clear();
    this->pending_n_ = n;
  }
  if (this->pending_.size() >= 20 * rec_len)
    this->pending_.erase(this->pending_.begin(), this->pending_.begin() + rec_len);
  size_t off = this->pending_.size();
  this->pending_.resize(off + rec_len);
  memcpy(&this->pending_[off], &t, 4);
  memcpy(&this->pending_[off + 4], values, 2 * n);

  std::unique_lock<std::mutex> guard(this->lock_, std::try_to_lock);
  if (!guard.owns_lock())
    return true;  // lecture en cours : on écrira au prochain appel
  bool ok = true;
  while (!this->pending_.empty() && ok) {
    uint32_t pt;
    memcpy(&pt, &this->pending_[0], 4);
    ok = this->write_record_(pt, &this->pending_[0], rec_len, n, keys, interval_s);
    if (ok)
      this->pending_.erase(this->pending_.begin(), this->pending_.begin() + rec_len);
  }
  return ok;
}

// Appelé avec le verrou pris.
bool SdLog::write_record_(uint32_t t, const uint8_t *rec, size_t rec_len, size_t n, const std::string &keys,
                          uint16_t interval_s) {
  char path[32];
  day_path(t, path, sizeof(path));
  FILE *f = fopen(path, "ab");
  if (f == nullptr) {
    // Carte retirée ou en erreur : démonter pour réessayer plus tard.
    ESP_LOGW(TAG, "Écriture impossible dans %s", path);
    esp_vfs_fat_sdcard_unmount(MOUNT, this->card_);
    this->card_ = nullptr;
    this->mounted_ = false;
    return false;
  }
  bool ok = true;
  fseek(f, 0, SEEK_END);
  if (ftell(f) == 0) {
    uint8_t header[HEADER_SIZE]{};
    memcpy(header, "OGS1", 4);
    header[4] = static_cast<uint8_t>(n);
    header[6] = interval_s & 0xFF;
    header[7] = interval_s >> 8;
    strncpy(reinterpret_cast<char *>(header + 8), keys.c_str(), HEADER_SIZE - 9);
    ok = fwrite(header, 1, HEADER_SIZE, f) == HEADER_SIZE;
  }
  ok = ok && fwrite(rec, 1, rec_len, f) == rec_len;
  ok = (fclose(f) == 0) && ok;
  this->failed_write_ = !ok;
  return ok;
}

void SdLog::cleanup(uint32_t now, uint32_t retention_days) {
  if (!this->mounted_)
    return;
  std::lock_guard<std::mutex> guard(this->lock_);
  char cutoff[32];
  day_path(now - retention_days * 86400UL, cutoff, sizeof(cutoff));
  const char *cut = cutoff + strlen(DIR_PATH) + 1;  // "AAAAMMJJ.BIN"
  DIR *d = opendir(DIR_PATH);
  if (d == nullptr)
    return;
  std::vector<std::string> old;
  while (struct dirent *e = readdir(d)) {
    if (strlen(e->d_name) == 12 && strncasecmp(e->d_name, cut, 8) < 0)
      old.emplace_back(e->d_name);
  }
  closedir(d);
  for (auto &name : old) {
    std::string p = std::string(DIR_PATH) + "/" + name;
    unlink(p.c_str());
    ESP_LOGI(TAG, "Effacé : %s", name.c_str());
  }
}

uint32_t SdLog::oldest_day() {
  if (!this->mounted_)
    return 0;
  std::lock_guard<std::mutex> guard(this->lock_);
  DIR *d = opendir(DIR_PATH);
  if (d == nullptr)
    return 0;
  uint32_t best = 0;
  while (struct dirent *e = readdir(d)) {
    if (strlen(e->d_name) != 12)
      continue;
    uint32_t v = strtoul(e->d_name, nullptr, 10);
    if (v > 20000000 && (best == 0 || v < best))
      best = v;
  }
  closedir(d);
  return best;
}

bool SdLog::begin(HistoryQuery &q) {
  if (!this->mounted_ || q.end <= q.start || q.step == 0)
    return false;
  q.buckets = (q.end - q.start + q.step - 1) / q.step;
  if (q.buckets > 2000)
    return false;
  q.cur = 0;
  q.sum = 0;
  q.count = 0;
  q.day = q.start / 86400;
  q.offset = 0;
  return true;
}

FILE *SdLog::open_day_(HistoryQuery &q) {
  char path[32];
  day_path(q.day * 86400, path, sizeof(path));
  FILE *f = fopen(path, "rb");
  if (f == nullptr)
    return nullptr;
  if (q.offset != 0) {
    if (fseek(f, q.offset, SEEK_SET) == 0)
      return f;
    fclose(f);
    return nullptr;
  }
  uint8_t header[HEADER_SIZE];
  size_t n = 0;
  if (fread(header, 1, HEADER_SIZE, f) == HEADER_SIZE && memcmp(header, "OGS1", 4) == 0)
    n = header[4];
  // Position de la clé dans la liste de l'en-tête.
  header[HEADER_SIZE - 1] = 0;
  size_t klen = strlen(q.key), i = 0;
  for (const char *p = reinterpret_cast<const char *>(header + 8); i < n; i++) {
    const char *c = strchr(p, ',');
    size_t len = c ? static_cast<size_t>(c - p) : strlen(p);
    if (len == klen && strncmp(p, q.key, len) == 0) {
      q.index = i;
      q.rec_len = 4 + 2 * n;
      q.offset = HEADER_SIZE;
      return f;
    }
    if (c == nullptr)
      break;
    p = c + 1;
  }
  fclose(f);
  return nullptr;
}

bool SdLog::read_next(HistoryQuery &q, std::string &out, size_t max_len) {
  // Écrit les tranches terminées avant `until` ; false si out est plein avant d'y arriver.
  auto emit_until = [&](size_t until) {
    while (q.cur < until) {
      if (out.size() >= max_len)
        return false;
      if (q.cur > 0)
        out += ',';
      if (q.count == 0) {
        out += "null";
      } else {
        char num[12];
        snprintf(num, sizeof(num), "%ld", lroundf(q.sum / q.count));
        out += num;
      }
      q.sum = 0;
      q.count = 0;
      q.cur++;
    }
    return true;
  };

  std::lock_guard<std::mutex> guard(this->lock_);
  while (q.day <= (q.end - 1) / 86400) {
    FILE *f = this->mounted_ ? open_day_(q) : nullptr;
    if (f != nullptr) {
      q.buf.resize(q.rec_len * 64);
      size_t got;
      while ((got = fread(q.buf.data(), 1, q.buf.size(), f)) >= q.rec_len) {
        for (size_t o = 0; o + q.rec_len <= got; o += q.rec_len, q.offset += q.rec_len) {
          uint32_t t;
          int16_t v;
          memcpy(&t, &q.buf[o], 4);
          memcpy(&v, &q.buf[o + 4 + 2 * q.index], 2);
          if (t < q.start || t >= q.end || v == NONE || v <= -32767 || v >= 32767)  // vide ou écrêtée (lecture aberrante)
            continue;
          size_t b = (t - q.start) / q.step;
          if (b < q.cur)
            continue;  // l'horloge a reculé : tranche déjà envoyée
          if (!emit_until(b)) {
            fclose(f);
            return true;  // reprendre à cet enregistrement
          }
          q.sum += v;
          q.count++;
        }
      }
      fclose(f);
    }
    q.day++;
    q.offset = 0;
  }
  return !emit_until(q.buckets);
}

bool SdLog::append_events(const std::string &text) {
  if (!this->mounted_)
    return false;
  std::unique_lock<std::mutex> guard(this->lock_, std::try_to_lock);
  if (!guard.owns_lock())
    return false;
  FILE *f = fopen(EVENTS_PATH, "ab");
  if (f == nullptr) {
    ESP_LOGW(TAG, "Journal d'événements : ouverture impossible");
    return false;
  }
  bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
  ok = (fclose(f) == 0) && ok;
  return ok;
}

bool SdLog::read_events_tail(size_t max_bytes, std::string &out) {
  if (!this->mounted_)
    return false;
  std::lock_guard<std::mutex> guard(this->lock_);
  FILE *f = fopen(EVENTS_PATH, "rb");
  if (f == nullptr)
    return true;  // pas encore d'événement
  fseek(f, 0, SEEK_END);
  long size = ftell(f);
  long start = size > (long) max_bytes ? size - (long) max_bytes : 0;
  fseek(f, start, SEEK_SET);
  out.resize(size - start);
  size_t got = fread(&out[0], 1, out.size(), f);
  out.resize(got);
  fclose(f);
  if (start > 0) {
    // Retirer la première ligne, coupée.
    size_t nl = out.find('\n');
    out.erase(0, nl == std::string::npos ? out.size() : nl + 1);
  }
  return true;
}

}  // namespace esphome::chalet_core

#endif  // USE_CHALET_SD
