// Host tests for the Family photo source (components/espframe/family_source.h).
// Build: npm run test:family-source (needs ArduinoJson; the script uses the
// copy ESPHome downloads for the firmware build).
#define FAMILY_SOURCE_HOST_JSON 1
#include "components/espframe/family_source.h"

#include <cassert>
#include <iostream>
#include <string>

static const std::string MOM = "11111111-1111-4111-8111-111111111111";
static const std::string SIS = "22222222-2222-4222-8222-222222222222";
static const std::string BRO = "33333333-3333-4333-8333-333333333333";
static const std::string A1 = "aaaaaaaa-0000-4000-8000-000000000001";
static const std::string A2 = "aaaaaaaa-0000-4000-8000-000000000002";
static const std::string A3 = "aaaaaaaa-0000-4000-8000-000000000003";
static const std::string A4 = "aaaaaaaa-0000-4000-8000-000000000004";

static bool contains(const std::string &hay, const std::string &needle) {
  return hay.find(needle) != std::string::npos;
}

static FamilySource sample() {
  FamilySource f;
  f.set_albums({{A1, SIS, "Sister", 40}, {A2, BRO, "Brother", 300}, {A3, SIS, "Sister", 12},
                {A4, BRO, "Brother", 0}},
               1000);
  return f;
}

static void test_people_from_album_owners() {
  FamilySource f = sample();
  assert(f.loaded());
  const auto &people = f.people();
  assert(people.size() == 3);
  assert(people[0].id == FAMILY_ME_ID && people[0].name == "My photos");
  assert(people[1].name == "Brother" && people[1].album_count == 2 && people[1].asset_count == 300);
  assert(people[2].name == "Sister" && people[2].album_count == 2 && people[2].asset_count == 52);
}

static void test_before_albums_load_only_my_photos() {
  FamilySource f;
  assert(!f.loaded());
  assert(f.people().size() == 1);
  std::string body = f.search_body(1, true, "", "", "");
  assert(body == "{\"size\":1,\"withExif\":true,\"withPeople\":true,\"filter\":{\"type\":{\"eq\":\"IMAGE\"},"
                 "\"visibility\":{\"eq\":\"timeline\"}}}");
}

static void test_everyone_shown_searches_library_or_albums() {
  FamilySource f = sample();
  std::string body = f.search_body(10, true, "", "", "");
  // Empty album A4 is skipped; own library is an unconfined branch.
  assert(contains(body, "\"or\":[{\"type\":{\"eq\":\"IMAGE\"}},{\"albumIds\":{\"any\":[\"" + A1 + "\",\"" + A2 +
                            "\",\"" + A3 + "\"]}}]"));
  assert(!contains(body, A4));
  // No deprecated flat fields: Immich rejects mixing them with filter.
  assert(!contains(body, "\"albumIds\":[") && !contains(body, "takenAfter") && !contains(body, "\"type\":\"IMAGE\""));
}

static void test_hiding_a_person_drops_their_albums() {
  FamilySource f = sample();
  std::string body = f.search_body(1, false, "", "", SIS);
  assert(contains(body, A2) && !contains(body, A1) && !contains(body, A3));
  assert(contains(body, "\"or\":["));
  assert(!contains(body, "withPeople"));
}

static void test_hiding_my_photos_searches_albums_only() {
  FamilySource f = sample();
  std::string body = f.search_body(1, true, "", "", "me");
  assert(!contains(body, "\"or\""));
  assert(contains(body, ",\"albumIds\":{\"any\":["));
}

static void test_nothing_left_falls_back_to_my_photos() {
  FamilySource f = sample();
  std::string hidden = std::string("me,") + SIS + "," + BRO;
  assert(f.search_album_ids(hidden).empty());
  assert(f.search_own_library(hidden));
  std::string body = f.search_body(1, true, "", "", hidden);
  assert(!contains(body, "albumIds") && !contains(body, "\"or\""));
}

static void test_date_range() {
  FamilySource f = sample();
  std::string body = f.search_body(1, true, "2020-01-01T00:00:00.000Z", "2020-12-31T23:59:59.999Z", "");
  assert(contains(body, "\"takenAt\":{\"gte\":\"2020-01-01T00:00:00.000Z\",\"lte\":\"2020-12-31T23:59:59.999Z\"}"));
  body = f.search_body(1, true, "", "2020-12-31T23:59:59.999Z", "");
  assert(contains(body, "\"takenAt\":{\"lte\":\"2020-12-31T23:59:59.999Z\"}"));
}

static void test_new_sharer_starts_shown() {
  FamilySource f = sample();
  std::string hidden = SIS;
  const std::string DAD = "44444444-4444-4444-8444-444444444444";
  const std::string A5 = "aaaaaaaa-0000-4000-8000-000000000005";
  f.set_albums({{A1, SIS, "Sister", 40}, {A5, DAD, "Dad", 3}}, 2000);
  assert(f.people().size() == 3);
  assert(f.shown(DAD, hidden) && !f.shown(SIS, hidden));
  assert(contains(f.search_body(1, true, "", "", hidden), A5));
  assert(f.shown_count(hidden) == 2);
}

static void test_bad_ids_rejected() {
  FamilySource f;
  f.set_albums({{"x\",\"injected", SIS, "Sister", 4}, {A1, "not-a-uuid", "Bad", 4}, {A2, SIS, "Sister", 4}}, 1);
  assert(f.albums().size() == 1 && f.albums()[0].id == A2);
}

static void test_refresh_and_invalidate() {
  FamilySource f = sample();  // loaded at 1000 ms
  assert(!f.refresh_due(1000 + FAMILY_REFRESH_MS - 1));
  assert(f.refresh_due(1000 + FAMILY_REFRESH_MS));
  f.invalidate();
  assert(!f.loaded() && f.refresh_due(1001));
  assert(f.albums().size() == 4);  // last good list kept for the next search
  f.mark_fetch_failed(5000);
  assert(f.loaded() && !f.refresh_due(5001));
  f.reset();  // API key changed: the list was another user's
  assert(!f.loaded() && f.albums().empty() && f.people().size() == 1);
}

static void test_hidden_csv_edits() {
  assert(family_csv_add("", "me", {}) == "me");
  assert(family_csv_add("me", SIS, {}) == "me," + SIS);
  assert(family_csv_add("me," + SIS, SIS, {}) == "me," + SIS);
  assert(family_csv_remove("me," + SIS, "me") == SIS);
  assert(family_csv_remove(SIS, SIS).empty());
  assert(family_csv_contains(" me , " + SIS, SIS));
  assert(!family_csv_contains("me", "m"));
  // Over 255 chars: people no longer sharing are dropped first.
  std::vector<std::string> gone;
  std::string csv;
  for (int i = 0; i < 6; i++) {
    std::string id = "bbbbbbbb-0000-4000-8000-00000000000" + std::to_string(i);
    gone.push_back(id);
    csv = family_csv_add(csv, id, {});
  }
  assert(csv.size() <= FAMILY_HIDDEN_MAX_LEN);
  std::string kept_id = gone[1];
  csv = family_csv_add(csv, SIS, {kept_id, SIS});
  assert(csv.size() <= FAMILY_HIDDEN_MAX_LEN);
  assert(family_csv_contains(csv, SIS) && family_csv_contains(csv, kept_id));
  assert(!family_csv_contains(csv, gone[0]));
}

static void test_parse_albums_response() {
  // Shape of Immich 3.4 GET /api/albums?isOwned=false (trimmed).
  std::string body = R"([
    {"albumName":"Christmas 2026","description":"","albumThumbnailAssetId":null,
     "createdAt":"2026-12-01T00:00:00.000Z","updatedAt":"2026-12-02T00:00:00.000Z",
     "id":")" + A1 + R"(","shared":true,"hasSharedLink":false,"assetCount":40,
     "albumUsers":[{"user":{"id":")" + SIS + R"(","name":"Sister","email":"s@example.com",
       "profileImagePath":"","avatarColor":"red","profileChangedAt":"2026-01-01T00:00:00.000Z"},"role":"editor"},
       {"user":{"id":")" + MOM + R"(","name":"Mom","email":"m@example.com","profileImagePath":"",
       "avatarColor":"blue","profileChangedAt":"2026-01-01T00:00:00.000Z"},"role":"viewer"}],
     "isActivityEnabled":true,"order":"desc"},
    {"albumName":"Garden","id":")" + A2 + R"(","assetCount":7,"albumUsers":[
       {"user":{"id":")" + BRO + R"(","name":"Brother"},"role":"editor"}]}
  ])";
  std::vector<FamilyAlbum> albums;
  assert(family_parse_albums(body, albums));
  assert(albums.size() == 2);
  assert(albums[0].id == A1 && albums[0].owner_id == SIS && albums[0].owner_name == "Sister" &&
         albums[0].asset_count == 40);
  assert(albums[1].owner_name == "Brother" && albums[1].asset_count == 7);

  assert(family_parse_albums("[]", albums) && albums.empty());
  assert(!family_parse_albums("{\"message\":\"Unauthorized\"}", albums));
  assert(!family_parse_albums(body.substr(0, body.size() / 2), albums));  // truncated
}

int main() {
  test_people_from_album_owners();
  test_before_albums_load_only_my_photos();
  test_everyone_shown_searches_library_or_albums();
  test_hiding_a_person_drops_their_albums();
  test_hiding_my_photos_searches_albums_only();
  test_nothing_left_falls_back_to_my_photos();
  test_date_range();
  test_new_sharer_starts_shown();
  test_bad_ids_rejected();
  test_refresh_and_invalidate();
  test_hidden_csv_edits();
  test_parse_albums_response();
  std::cout << "family source tests passed (12)\n";
  return 0;
}
