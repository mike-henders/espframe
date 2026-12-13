#include "sd_photo_cache.h"

#include "esphome/components/wifi/wifi_component.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <dirent.h>
#include <sys/stat.h>
#include <utime.h>
#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstring>
#include <vector>

#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

namespace esphome {
namespace sd_photo_cache {

static const char *const TAG = "sd_photo_cache";
static const char *const MOUNT = "/sdcard";
static const char *const ROOT = "/sdcard/pcache";
static constexpr uint8_t MAX_ATTEMPTS = 6;
static constexpr uint32_t RETRY_MS = 10000;
// Keep this much of the card free whatever max_size says.
static constexpr uint64_t MIN_FREE_BYTES = 64ULL << 20;

static esp_err_t host_noop() { return ESP_OK; }
static esp_err_t host_noop_slot(int) { return ESP_OK; }

void SdPhotoCache::setup() { remote_image::set_photo_cache(this); }

void SdPhotoCache::dump_config() {
  ESP_LOGCONFIG(TAG, "SD photo cache: max %" PRIu64 " MB, %s", this->max_size_ >> 20,
                this->mounted_ ? "mounted" : "not mounted yet");
}

void SdPhotoCache::loop() {
  if (this->mounted_ || this->attempts_ >= MAX_ATTEMPTS) {
    this->disable_loop();
    return;
  }
  // ESP-Hosted initialises the SDMMC host before Wi-Fi can connect, so a
  // connected Wi-Fi means slot 0 can be added safely.
  if (wifi::global_wifi_component == nullptr || !wifi::global_wifi_component->is_connected()) return;
  if (millis() < this->next_attempt_ms_) return;
  this->attempts_++;
  if (this->mount_()) {
    this->scan_();
    this->mounted_ = true;
    this->evict_();
  } else if (this->attempts_ < MAX_ATTEMPTS) {
    this->next_attempt_ms_ = millis() + RETRY_MS;
  } else {
    ESP_LOGE(TAG, "Giving up on the SD card after %u attempts; photos load from the network only", MAX_ATTEMPTS);
  }
}

bool SdPhotoCache::mount_() {
  uint32_t t0 = millis();
  sdmmc_host_t host = SDMMC_HOST_DEFAULT();
  host.slot = SDMMC_HOST_SLOT_0;
  host.max_freq_khz = SDMMC_FREQ_DEFAULT;  // 20 MHz; no UHS (it would drop LDO VO4 to 1.8 V)
  host.init = &host_noop;
  host.deinit = &host_noop;
  host.deinit_p = &host_noop_slot;

  sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = 4};
  sd_pwr_ctrl_handle_t pwr = nullptr;
  esp_err_t err = sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "LDO VO4 power control failed: %s", esp_err_to_name(err));
    return false;
  }
  host.pwr_ctrl_handle = pwr;

  sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
  slot.width = 4;
  slot.clk = GPIO_NUM_43;
  slot.cmd = GPIO_NUM_44;
  slot.d0 = GPIO_NUM_39;
  slot.d1 = GPIO_NUM_40;
  slot.d2 = GPIO_NUM_41;
  slot.d3 = GPIO_NUM_42;

  esp_vfs_fat_sdmmc_mount_config_t mount_config = {};
  mount_config.format_if_mount_failed = false;
  mount_config.max_files = 16;  // up to 7 images, each with a read or a temp file open
  mount_config.allocation_unit_size = 16 * 1024;

  sdmmc_card_t *card = nullptr;
  err = esp_vfs_fat_sdmmc_mount(MOUNT, &host, &slot, &mount_config, &card);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "SD mount attempt %u failed: %s", this->attempts_, esp_err_to_name(err));
    sd_pwr_ctrl_del_on_chip_ldo(pwr);
    return false;
  }
  this->card_ = card;
  uint64_t cap = (uint64_t) card->csd.capacity * card->csd.sector_size;
  ESP_LOGI(TAG, "SD card mounted in %" PRIu32 " ms: %s, %" PRIu64 " MB, %d-bit, %d kHz", millis() - t0,
           card->cid.name, cap >> 20, 1 << card->log_bus_width, card->real_freq_khz);
  if (mkdir(ROOT, 0775) != 0 && errno != EEXIST) {
    ESP_LOGE(TAG, "Cannot create %s (errno %d)", ROOT, errno);
    return false;
  }
  return true;
}

void SdPhotoCache::scan_() {
  uint32_t t0 = millis();
  struct Found {
    uint64_t key;
    uint32_t size;
    time_t mtime;
  };
  std::vector<Found> found;
  char path[96];
  for (int d = 0; d < 256; d++) {
    snprintf(path, sizeof(path), "%s/%02x", ROOT, d);
    DIR *dir = opendir(path);
    if (dir == nullptr) continue;
    struct dirent *e;
    while ((e = readdir(dir)) != nullptr) {
      const char *name = e->d_name;
      if (strlen(name) != 20 || strcmp(name + 16, ".img") != 0) continue;
      char *end = nullptr;
      uint64_t key = strtoull(name, &end, 16);
      if (end != name + 16) continue;
      char file[128];
      snprintf(file, sizeof(file), "%s/%s", path, name);
      struct stat st;
      if (stat(file, &st) != 0 || st.st_size <= 0) {
        remove(file);
        continue;
      }
      found.push_back({key, (uint32_t) st.st_size, st.st_mtime});
    }
    closedir(dir);
  }
  // Leftover temp files from a download interrupted by a reboot.
  int stale = 0;
  DIR *root = opendir(ROOT);
  if (root != nullptr) {
    struct dirent *e;
    std::vector<std::string> parts;
    while ((e = readdir(root)) != nullptr) {
      size_t n = strlen(e->d_name);
      if (n > 5 && strcmp(e->d_name + n - 5, ".part") == 0) parts.push_back(std::string(ROOT) + "/" + e->d_name);
    }
    closedir(root);
    for (auto &p : parts) {
      remove(p.c_str());
      stale++;
    }
  }
  std::sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.mtime < b.mtime; });
  this->index_.clear();
  this->total_bytes_ = 0;
  for (auto &f : found) {
    this->index_[f.key] = Entry{f.size, ++this->seq_};
    this->total_bytes_ += f.size;
  }
  ESP_LOGI(TAG, "Cache index: %u files, %.1f MB in %" PRIu32 " ms (removed %d stale temp files); limit %" PRIu64 " MB",
           (unsigned) this->index_.size(), this->used_mb(), millis() - t0, stale, this->max_size_ >> 20);
}

uint64_t SdPhotoCache::key_for_(const std::string &url) {
  size_t start = url.find("/api/");
  if (start == std::string::npos) start = 0;
  uint64_t h = 0xcbf29ce484222325ULL;
  for (size_t i = start; i < url.size(); i++) {
    h ^= (uint8_t) url[i];
    h *= 0x100000001b3ULL;
  }
  return h;
}

std::string SdPhotoCache::path_for_(uint64_t key) const {
  char path[64];
  snprintf(path, sizeof(path), "%s/%02x/%016" PRIx64 ".img", ROOT, (unsigned) (key >> 56), key);
  return path;
}

FILE *SdPhotoCache::open_cached(const std::string &url, size_t *size) {
  if (!this->mounted_) return nullptr;
  uint64_t key = key_for_(url);
  auto it = this->index_.find(key);
  if (it == this->index_.end()) {
    this->misses_++;
    return nullptr;
  }
  std::string path = this->path_for_(key);
  FILE *f = fopen(path.c_str(), "rb");
  if (f == nullptr) {
    this->remove_entry_(key, "missing on card");
    this->misses_++;
    return nullptr;
  }
  it->second.seq = ++this->seq_;
  utime(path.c_str(), nullptr);  // persist "last shown" for the next boot's scan
  this->hits_++;
  *size = it->second.size;
  ESP_LOGD(TAG, "Hit %016" PRIx64 " (%u bytes)", key, (unsigned) it->second.size);
  return f;
}

FILE *SdPhotoCache::begin_store(const std::string &url, std::string *tmp_path) {
  if (!this->mounted_) return nullptr;
  char path[64];
  snprintf(path, sizeof(path), "%s/%" PRIu32 ".part", ROOT, ++this->tmp_counter_);
  FILE *f = fopen(path, "wb");
  if (f == nullptr) {
    ESP_LOGW(TAG, "Cannot create %s (errno %d); not caching", path, errno);
    return nullptr;
  }
  *tmp_path = path;
  return f;
}

void SdPhotoCache::end_store(const std::string &url, FILE *file, const std::string &tmp_path, size_t bytes,
                             bool ok) {
  bool closed_ok = fclose(file) == 0;
  if (!ok || !closed_ok || bytes == 0) {
    remove(tmp_path.c_str());
    return;
  }
  uint64_t key = key_for_(url);
  std::string final_path = this->path_for_(key);
  char dir[48];
  snprintf(dir, sizeof(dir), "%s/%02x", ROOT, (unsigned) (key >> 56));
  if (mkdir(dir, 0775) != 0 && errno != EEXIST) {
    ESP_LOGW(TAG, "Cannot create %s (errno %d)", dir, errno);
    remove(tmp_path.c_str());
    return;
  }
  // Another image slot may have stored the same photo meanwhile; replace it.
  auto it = this->index_.find(key);
  if (it != this->index_.end()) {
    this->total_bytes_ -= it->second.size;
    this->index_.erase(it);
  }
  remove(final_path.c_str());  // FAT rename fails if the target exists
  if (rename(tmp_path.c_str(), final_path.c_str()) != 0) {
    ESP_LOGW(TAG, "Rename to %s failed (errno %d)", final_path.c_str(), errno);
    remove(tmp_path.c_str());
    return;
  }
  this->index_[key] = Entry{(uint32_t) bytes, ++this->seq_};
  this->total_bytes_ += bytes;
  this->stores_++;
  ESP_LOGI(TAG, "Stored %016" PRIx64 " (%u bytes); cache %u files, %.1f MB", key, (unsigned) bytes,
           (unsigned) this->index_.size(), this->used_mb());
  this->evict_();
}

void SdPhotoCache::invalidate(const std::string &url) { this->remove_entry_(key_for_(url), "failed to decode"); }

void SdPhotoCache::remove_entry_(uint64_t key, const char *why) {
  auto it = this->index_.find(key);
  if (it == this->index_.end()) return;
  remove(this->path_for_(key).c_str());
  this->total_bytes_ -= it->second.size;
  this->index_.erase(it);
  ESP_LOGW(TAG, "Removed %016" PRIx64 " (%s)", key, why);
}

void SdPhotoCache::evict_() {
  uint64_t free_bytes = UINT64_MAX;
  uint64_t total = 0, free_b = 0;
  if (esp_vfs_fat_info(MOUNT, &total, &free_b) == ESP_OK) free_bytes = free_b;
  bool over_size = this->total_bytes_ > this->max_size_;
  bool low_space = free_bytes < MIN_FREE_BYTES;
  if (!over_size && !low_space) return;

  uint64_t target = over_size ? this->max_size_ / 10 * 9 : this->total_bytes_;
  uint64_t need_free = low_space ? MIN_FREE_BYTES - free_bytes : 0;
  uint32_t t0 = millis();
  uint32_t removed = 0;
  uint64_t freed = 0;
  while (!this->index_.empty() && (this->total_bytes_ > target || freed < need_free)) {
    auto oldest = std::min_element(this->index_.begin(), this->index_.end(),
                                   [](const auto &a, const auto &b) { return a.second.seq < b.second.seq; });
    uint64_t key = oldest->first;
    uint32_t size = oldest->second.size;
    remove(this->path_for_(key).c_str());
    this->total_bytes_ -= size;
    freed += size;
    this->index_.erase(oldest);
    this->evictions_++;
    removed++;
    ESP_LOGD(TAG, "Evicted %016" PRIx64 " (%u bytes)", key, (unsigned) size);
  }
  ESP_LOGI(TAG, "Evicted %" PRIu32 " least recently shown files (%.1f MB) in %" PRIu32
                " ms; cache %u files, %.1f MB of %" PRIu64 " MB",
           removed, freed / 1048576.0f, millis() - t0, (unsigned) this->index_.size(), this->used_mb(),
           this->max_size_ >> 20);
}

}  // namespace sd_photo_cache
}  // namespace esphome
