#pragma once

// Batched random search: one /api/search/random call returns BATCH_SIZE photos
// and the slideshow takes them one at a time, searching again only when the
// batch is used up. Each search blocks the main loop for 0.3-0.8 s (a new
// HTTPS connection every time), which made taps feel unresponsive; batching
// cuts searches about twentyfold.
//
// The batch belongs to one request: its key is the exact search body plus the
// orientation filter. Any change of source, date filter, Family album list or
// hidden people changes the body, so the next fetch sees a different key and
// searches afresh. A different API key does not change the body, so the
// connection-settings script clears the batch explicitly.

#include "immich_helpers.h"

#include <cstddef>
#include <deque>
#include <string>
#include <utility>
#include <vector>

static constexpr int IMMICH_BATCH_SIZE = 20;

struct ImmichBatchItem {
  ImmichAssetMeta meta;
  std::string url;
};

// Sources whose photos come from /api/search/random and can be batched.
// Memories falls back to random search but keeps single requests.
inline bool immich_source_uses_batch(const std::string &photo_source) {
  return photo_source == "All Photos" || photo_source == "Favorites" || photo_source == "Family";
}

inline std::string immich_batch_key(const std::string &body, const std::string &orientation) {
  return body + "|" + orientation;
}

class ImmichPhotoBatch {
 public:
  bool has(const std::string &key) const { return key == this->key_ && !this->items_.empty(); }
  size_t size() const { return this->items_.size(); }
  const std::string &key() const { return this->key_; }

  void clear() {
    this->items_.clear();
    this->key_.clear();
    this->source_.clear();
  }

  // source: the photo source the search was made for, so a partner portrait
  // is only taken from a batch of the source being shown.
  void set(const std::string &key, std::vector<ImmichBatchItem> items,
           const std::string &source = "") {
    this->items_.clear();
    for (auto &item : items) this->items_.push_back(std::move(item));
    this->key_ = key;
    this->source_ = source;
  }

  // Partner for a portrait that has no same-day partner: the first portrait
  // left in the batch, other than the photo itself. It is removed, so it is
  // not shown again on its own.
  bool take_portrait(const std::string &source, const std::string &exclude_asset_id,
                     ImmichBatchItem &out) {
    if (source.empty() || source != this->source_) return false;
    for (auto it = this->items_.begin(); it != this->items_.end(); ++it) {
      if (it->url.empty() || !it->meta.orientation_known || !it->meta.is_portrait) continue;
      if (it->meta.asset_id == exclude_asset_id) continue;
      out = std::move(*it);
      this->items_.erase(it);
      return true;
    }
    return false;
  }

  // Next photo matching the orientation filter. Photos that do not match are
  // dropped: the filter is part of the key, so they could never be used.
  bool pop(const std::string &orientation, ImmichBatchItem &out) {
    while (!this->items_.empty()) {
      ImmichBatchItem item = std::move(this->items_.front());
      this->items_.pop_front();
      if (item.url.empty() || !photo_orientation_matches(item.meta, orientation)) continue;
      out = std::move(item);
      return true;
    }
    return false;
  }

 protected:
  std::deque<ImmichBatchItem> items_;
  std::string key_;
  std::string source_;
};

#ifdef USE_JSON
// Parses a /api/search/random response (JSON array) into batch items.
inline std::vector<ImmichBatchItem> parse_immich_asset_batch(const std::string &body,
                                                             const std::string &base_url) {
  std::vector<ImmichBatchItem> items;
  auto doc = esphome::json::parse_json(body);
  if (doc.isNull() || !doc.is<JsonArray>()) return items;
  for (JsonObject asset : doc.as<JsonArray>()) {
    ImmichBatchItem item;
    item.url = parse_immich_asset_object(asset, base_url, &item.meta);
    if (!item.url.empty()) items.push_back(std::move(item));
  }
  return items;
}
#endif
