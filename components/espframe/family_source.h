#pragma once

// "Family" photo source: the key owner's own library plus every album other
// people share with them, with each person switchable on or off on the frame.
//
// Who counts as a person: the owner of each album shared with the key's user
// (GET /api/albums?isOwned=false; Immich lists the album owner first in
// albumUsers). "My photos" is the key owner's own library, which in Immich
// also includes partners shown in their timeline.
//
// Hidden people are stored as a comma-separated list of user IDs ("me" for
// My photos), so anyone who shares for the first time starts out shown.
//
// The search uses Immich's structured filter (v3.2+). An album-confined branch
// searches the album whoever owns the photos; the older flat fields count only
// the key owner's photos, so shared albums came back empty or short. The flat
// fields are also due to be removed.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

static constexpr const char *FAMILY_ME_ID = "me";
static constexpr const char *FAMILY_ME_LABEL = "My photos";
static constexpr size_t FAMILY_MAX_PEOPLE_ROWS = 8;  // My photos + 7 people
static constexpr size_t FAMILY_MAX_ALBUMS = 200;     // per search request
static constexpr size_t FAMILY_HIDDEN_MAX_LEN = 255; // text entity limit
static constexpr uint32_t FAMILY_REFRESH_MS = 10UL * 60UL * 1000UL;

struct FamilyAlbum {
  std::string id;
  std::string owner_id;
  std::string owner_name;
  uint32_t asset_count = 0;
};

struct FamilyPerson {
  std::string id;    // Immich user ID, or FAMILY_ME_ID
  std::string name;  // shown on the frame
  uint32_t album_count = 0;
  uint32_t asset_count = 0;
};

// IDs go into a JSON body unescaped, so only accept UUID characters.
inline bool family_is_uuid(const std::string &s) {
  if (s.size() != 36) return false;
  for (size_t i = 0; i < s.size(); i++) {
    char c = s[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') return false;
    } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

inline std::vector<std::string> family_csv_split(const std::string &csv) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= csv.size()) {
    size_t end = csv.find(',', start);
    if (end == std::string::npos) end = csv.size();
    std::string item = csv.substr(start, end - start);
    size_t a = item.find_first_not_of(" \t\r\n");
    size_t b = item.find_last_not_of(" \t\r\n");
    if (a != std::string::npos) out.push_back(item.substr(a, b - a + 1));
    start = end + 1;
  }
  return out;
}

inline std::string family_csv_join(const std::vector<std::string> &items) {
  std::string out;
  for (const auto &item : items) {
    if (!out.empty()) out += ",";
    out += item;
  }
  return out;
}

inline bool family_csv_contains(const std::string &csv, const std::string &id) {
  for (const auto &item : family_csv_split(csv))
    if (item == id) return true;
  return false;
}

inline std::string family_csv_remove(const std::string &csv, const std::string &id) {
  std::vector<std::string> kept;
  for (const auto &item : family_csv_split(csv))
    if (item != id) kept.push_back(item);
  return family_csv_join(kept);
}

// Adds id to the hidden list. When the list would pass the text entity's
// length limit, entries for people no longer sharing (not in `current`) are
// dropped first, then the oldest entries.
inline std::string family_csv_add(const std::string &csv, const std::string &id,
                                  const std::vector<std::string> &current) {
  std::vector<std::string> items;
  for (const auto &item : family_csv_split(csv))
    if (item != id) items.push_back(item);
  items.push_back(id);
  auto fits = [&]() { return family_csv_join(items).size() <= FAMILY_HIDDEN_MAX_LEN; };
  for (size_t i = 0; i + 1 < items.size() && !fits();) {
    if (std::find(current.begin(), current.end(), items[i]) == current.end())
      items.erase(items.begin() + i);
    else
      i++;
  }
  while (items.size() > 1 && !fits()) items.erase(items.begin());
  return family_csv_join(items);
}

class FamilySource {
 public:
  FamilySource() { this->rebuild_people_(); }

  // Replaces the shared album list after a successful /api/albums fetch.
  void set_albums(std::vector<FamilyAlbum> albums, uint32_t now_ms) {
    this->albums_.clear();
    for (auto &album : albums) {
      if (!family_is_uuid(album.id) || !family_is_uuid(album.owner_id)) continue;
      this->albums_.push_back(std::move(album));
    }
    this->rebuild_people_();
    this->loaded_ = true;
    this->loaded_ms_ = now_ms;
  }

  // The album list could not be fetched: keep the last good list (or none)
  // and search with it rather than waiting for the next refresh.
  void mark_fetch_failed(uint32_t now_ms) {
    this->loaded_ = true;
    this->loaded_ms_ = now_ms;
  }

  // An album the frame searched for is no longer shared (Immich answers 400):
  // fetch the list again before the next search.
  void invalidate() { this->loaded_ = false; }

  // A different Immich server or API key: the old list belongs to someone
  // else, so drop it and fetch the new user's list before the next search.
  void reset() {
    this->albums_.clear();
    this->rebuild_people_();
    this->loaded_ = false;
  }

  bool loaded() const { return this->loaded_; }
  bool refresh_due(uint32_t now_ms) const {
    return !this->loaded_ || (now_ms - this->loaded_ms_) >= FAMILY_REFRESH_MS;
  }

  const std::vector<FamilyAlbum> &albums() const { return this->albums_; }
  // people()[0] is always My photos; the rest are sorted by name.
  const std::vector<FamilyPerson> &people() const { return this->people_; }

  std::vector<std::string> person_ids() const {
    std::vector<std::string> ids;
    for (const auto &p : this->people_) ids.push_back(p.id);
    return ids;
  }

  bool shown(const std::string &person_id, const std::string &hidden_csv) const {
    return !family_csv_contains(hidden_csv, person_id);
  }

  size_t shown_count(const std::string &hidden_csv) const {
    size_t n = 0;
    for (const auto &p : this->people_)
      if (this->shown(p.id, hidden_csv)) n++;
    return n;
  }

  // Albums to search: shared albums with photos whose owner is shown.
  std::vector<std::string> search_album_ids(const std::string &hidden_csv) const {
    std::vector<std::string> ids;
    for (const auto &album : this->albums_) {
      if (album.asset_count == 0) continue;
      if (!this->shown(album.owner_id, hidden_csv)) continue;
      if (ids.size() >= FAMILY_MAX_ALBUMS) break;
      ids.push_back(album.id);
    }
    return ids;
  }

  // The own library is searched when My photos is shown, and also when
  // nothing else would be (everyone else hidden or their albums empty), so a
  // search never asks for nothing.
  bool search_own_library(const std::string &hidden_csv) const {
    return this->shown(FAMILY_ME_ID, hidden_csv) || this->search_album_ids(hidden_csv).empty();
  }

  // POST body for /api/search/random. taken_after/taken_before are full ISO
  // timestamps or empty.
  std::string search_body(int size, bool with_people, const std::string &taken_after,
                          const std::string &taken_before, const std::string &hidden_csv) const {
    std::string body = "{\"size\":" + std::to_string(size) + ",\"withExif\":true";
    if (with_people) body += ",\"withPeople\":true";
    body += ",\"filter\":{\"type\":{\"eq\":\"IMAGE\"},\"visibility\":{\"eq\":\"timeline\"}";
    if (!taken_after.empty() || !taken_before.empty()) {
      body += ",\"takenAt\":{";
      if (!taken_after.empty()) body += "\"gte\":\"" + taken_after + "\"";
      if (!taken_before.empty()) {
        if (!taken_after.empty()) body += ",";
        body += "\"lte\":\"" + taken_before + "\"";
      }
      body += "}";
    }
    const std::vector<std::string> album_ids = this->search_album_ids(hidden_csv);
    const bool own = this->search_own_library(hidden_csv);
    std::string albums;
    if (!album_ids.empty()) {
      albums = "\"albumIds\":{\"any\":[";
      for (size_t i = 0; i < album_ids.size(); i++) {
        if (i > 0) albums += ",";
        albums += "\"" + album_ids[i] + "\"";
      }
      albums += "]}";
    }
    if (own && !albums.empty()) {
      // Immich limits only the unconfined branch to the key owner's (and
      // partners') photos; the album branch covers whoever owns them.
      body += ",\"or\":[{\"type\":{\"eq\":\"IMAGE\"}},{" + albums + "}]";
    } else if (!albums.empty()) {
      body += "," + albums;
    }
    body += "}}";
    return body;
  }

  std::string summary(const std::string &hidden_csv) const {
    std::string s = std::to_string(this->albums_.size()) + " shared albums from " +
                    std::to_string(this->people_.size() - 1) + " people; showing ";
    bool first = true;
    for (const auto &p : this->people_) {
      if (!this->shown(p.id, hidden_csv)) continue;
      if (!first) s += ", ";
      s += p.name;
      first = false;
    }
    return s;
  }

 protected:
  void rebuild_people_() {
    this->people_.clear();
    this->people_.push_back({FAMILY_ME_ID, FAMILY_ME_LABEL, 0, 0});
    std::vector<FamilyPerson> others;
    for (const auto &album : this->albums_) {
      auto it = std::find_if(others.begin(), others.end(),
                             [&](const FamilyPerson &p) { return p.id == album.owner_id; });
      if (it == others.end()) {
        others.push_back({album.owner_id, album.owner_name.empty() ? "Someone" : album.owner_name, 0, 0});
        it = others.end() - 1;
      }
      it->album_count++;
      it->asset_count += album.asset_count;
    }
    std::sort(others.begin(), others.end(),
              [](const FamilyPerson &a, const FamilyPerson &b) { return a.name < b.name; });
    for (auto &p : others) this->people_.push_back(std::move(p));
  }

  std::vector<FamilyAlbum> albums_;
  std::vector<FamilyPerson> people_;
  bool loaded_ = false;
  uint32_t loaded_ms_ = 0;
};

// Parses GET /api/albums into albums. Returns false when the body is not a
// JSON array (error page, truncated response). Needs ArduinoJson.
#if defined(USE_JSON) || defined(FAMILY_SOURCE_HOST_JSON)
#ifdef USE_JSON
#include "esphome/components/json/json_util.h"
#else
#include <ArduinoJson.h>
#endif

inline bool family_parse_albums(const std::string &body, std::vector<FamilyAlbum> &out) {
  // Keep only the fields used; an album entry is otherwise ~1 kB.
  JsonDocument filter;
  filter[0]["id"] = true;
  filter[0]["assetCount"] = true;
  filter[0]["albumUsers"][0]["user"]["id"] = true;
  filter[0]["albumUsers"][0]["user"]["name"] = true;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err || !doc.is<JsonArray>()) return false;
  out.clear();
  for (JsonObject album : doc.as<JsonArray>()) {
    FamilyAlbum a;
    if (album["id"].is<const char *>()) a.id = album["id"].as<std::string>();
    if (album["assetCount"].is<int>()) a.asset_count = album["assetCount"].as<int>();
    JsonArray users = album["albumUsers"].as<JsonArray>();
    if (!users.isNull() && users.size() > 0) {
      JsonObject owner = users[0]["user"];
      if (owner["id"].is<const char *>()) a.owner_id = owner["id"].as<std::string>();
      if (owner["name"].is<const char *>()) a.owner_name = owner["name"].as<std::string>();
    }
    if (!a.id.empty() && !a.owner_id.empty()) out.push_back(std::move(a));
  }
  return true;
}
#endif
