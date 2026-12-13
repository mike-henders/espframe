#pragma once
// microSD photo cache (demo build). See __init__.py for the wiring.
//
// Layout: /sdcard/pcache/<2 hex>/<16 hex>.img, where the 16 hex digits are an
// FNV-1a 64-bit hash of the URL from "/api/" on (so switching between the LAN
// and public Immich address keeps the cache). Downloads are written to
// /sdcard/pcache/<n>.part and renamed into place only after they decoded.
//
// Index: in RAM, rebuilt at mount by scanning the folders (file mtime gives the
// initial "last shown" order). Each hit bumps the entry and the file's mtime.
// Eviction: least recently shown first, from max_size down to 90% of it.
//
// ESP-Hosted owns the SDMMC host for the C6 Wi-Fi link (slot 1), so this only
// initialises slot 0, with no-op host init/deinit, and never unmounts
// (pattern: esp_hosted examples/host_sdcard_with_hosted).

#include "esphome/components/remote_image/photo_cache.h"
#include "esphome/core/component.h"

#include <cstdint>
#include <string>
#include <unordered_map>


namespace esphome {
namespace sd_photo_cache {

class SdPhotoCache : public Component, public remote_image::PhotoCache {
 public:
  /** Cache limit in bytes; evicts at once if the card is mounted and over it. */
  void set_max_size(uint64_t bytes) {
    this->max_size_ = bytes;
    if (this->mounted_) this->evict_();
  }
  float get_setup_priority() const override { return setup_priority::LATE; }
  void setup() override;
  void loop() override;
  void dump_config() override;

  // remote_image::PhotoCache
  bool is_ready() const override { return this->mounted_; }
  FILE *open_cached(const std::string &url, size_t *size) override;
  FILE *begin_store(const std::string &url, std::string *tmp_path) override;
  void end_store(const std::string &url, FILE *file, const std::string &tmp_path, size_t bytes, bool ok) override;
  void invalidate(const std::string &url) override;

  // Stats for template sensors.
  uint32_t files() const { return this->index_.size(); }
  float used_mb() const { return this->total_bytes_ / 1048576.0f; }
  uint32_t hits() const { return this->hits_; }
  uint32_t misses() const { return this->misses_; }
  uint32_t stores() const { return this->stores_; }
  uint32_t evictions() const { return this->evictions_; }
  bool mounted() const { return this->mounted_; }

 protected:
  struct Entry {
    uint32_t size;
    uint32_t seq;  // last-shown order; higher is more recent
  };

  bool mount_();
  void scan_();
  void evict_();
  void remove_entry_(uint64_t key, const char *why);
  static uint64_t key_for_(const std::string &url);
  std::string path_for_(uint64_t key) const;

  uint64_t max_size_{4ULL << 30};
  bool mounted_{false};
  uint8_t attempts_{0};
  uint32_t next_attempt_ms_{0};
  void *card_{nullptr};  // sdmmc_card_t * (anonymous struct, so not forward-declarable)

  std::unordered_map<uint64_t, Entry> index_;
  uint64_t total_bytes_{0};
  uint32_t seq_{0};
  uint32_t tmp_counter_{0};
  uint32_t hits_{0}, misses_{0}, stores_{0}, evictions_{0};
};

}  // namespace sd_photo_cache
}  // namespace esphome
