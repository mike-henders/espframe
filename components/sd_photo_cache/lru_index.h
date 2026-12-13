#pragma once
// In-memory index of the photo cache: which keys are on the card, their sizes,
// and the order they were last shown. No ESPHome or filesystem dependencies, so
// the eviction rules can be unit tested on the host (tests/sd_photo_cache_tests.cpp).
// SdPhotoCache owns one and deletes the files for the keys it returns.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace esphome {
namespace sd_photo_cache {

/** FNV-1a 64 of the URL from "/api/" on (the whole URL if absent), so a cached
 *  photo survives switching between the LAN and public Immich address. */
inline uint64_t photo_cache_key(const std::string &url) {
  size_t start = url.find("/api/");
  if (start == std::string::npos) start = 0;
  uint64_t h = 0xcbf29ce484222325ULL;
  for (size_t i = start; i < url.size(); i++) {
    h ^= static_cast<uint8_t>(url[i]);
    h *= 0x100000001b3ULL;
  }
  return h;
}

class LruIndex {
 public:
  struct Entry {
    uint32_t size;
    uint32_t seq;  // higher = shown more recently
  };

  /** Add or replace key as the most recent entry. Returns true if it replaced one. */
  bool put(uint64_t key, uint32_t size) {
    bool replaced = this->erase(key);
    this->entries_[key] = Entry{size, ++this->seq_};
    this->total_ += size;
    return replaced;
  }

  /** Load an entry found on the card at boot. Call in oldest-first order. */
  void load(uint64_t key, uint32_t size) { this->put(key, size); }

  /** Mark key as just shown. Returns false if it isn't cached. */
  bool touch(uint64_t key) {
    auto it = this->entries_.find(key);
    if (it == this->entries_.end()) return false;
    it->second.seq = ++this->seq_;
    return true;
  }

  bool erase(uint64_t key) {
    auto it = this->entries_.find(key);
    if (it == this->entries_.end()) return false;
    this->total_ -= it->second.size;
    this->entries_.erase(it);
    return true;
  }

  bool contains(uint64_t key) const { return this->entries_.count(key) != 0; }
  uint32_t size_of(uint64_t key) const {
    auto it = this->entries_.find(key);
    return it == this->entries_.end() ? 0 : it->second.size;
  }
  size_t count() const { return this->entries_.size(); }
  uint64_t total_bytes() const { return this->total_; }
  void clear() {
    this->entries_.clear();
    this->total_ = 0;
  }

  /**
   * Remove least recently shown entries and return their keys (oldest first)
   * for the caller to delete from the card.
   *  - Over max_size: evict down to 90% of it.
   *  - Card free space below min_free: also evict until that much is freed.
   * Nothing is evicted when neither applies.
   */
  std::vector<uint64_t> evict(uint64_t max_size, uint64_t free_bytes, uint64_t min_free) {
    std::vector<uint64_t> out;
    bool over_size = this->total_ > max_size;
    bool low_space = free_bytes < min_free;
    if (!over_size && !low_space) return out;
    uint64_t target = over_size ? max_size / 10 * 9 : this->total_;
    uint64_t need_free = low_space ? min_free - free_bytes : 0;
    uint64_t freed = 0;
    while (!this->entries_.empty() && (this->total_ > target || freed < need_free)) {
      auto oldest = std::min_element(this->entries_.begin(), this->entries_.end(),
                                     [](const std::pair<const uint64_t, Entry> &a,
                                        const std::pair<const uint64_t, Entry> &b) {
                                       return a.second.seq < b.second.seq;
                                     });
      out.push_back(oldest->first);
      freed += oldest->second.size;
      this->total_ -= oldest->second.size;
      this->entries_.erase(oldest);
    }
    return out;
  }

  /** Up to n keys, most recently shown first (diagnostics). */
  std::vector<uint64_t> newest(size_t n) const {
    std::vector<std::pair<uint32_t, uint64_t>> v;
    v.reserve(this->entries_.size());
    for (auto &e : this->entries_) v.emplace_back(e.second.seq, e.first);
    std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    std::vector<uint64_t> out;
    for (size_t i = 0; i < v.size() && i < n; i++) out.push_back(v[i].second);
    return out;
  }

 private:
  std::unordered_map<uint64_t, Entry> entries_;
  uint64_t total_{0};
  uint32_t seq_{0};
};

}  // namespace sd_photo_cache
}  // namespace esphome
