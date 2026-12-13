// Host tests for the microSD photo cache's index and eviction rules
// (components/sd_photo_cache/lru_index.h). Run: npm run test:photo-cache
#include <cassert>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "components/sd_photo_cache/lru_index.h"

using esphome::sd_photo_cache::LruIndex;
using esphome::sd_photo_cache::photo_cache_key;

static constexpr uint64_t MB = 1ULL << 20;
static constexpr uint64_t PLENTY_FREE = 1ULL << 40;
static constexpr uint64_t MIN_FREE = 64 * MB;

static void test_key_ignores_host_and_scheme() {
  const std::string path = "/api/assets/0b6f3c1e-1111-2222-3333-444455556666/thumbnail?size=preview&c=abc%2B";
  uint64_t lan = photo_cache_key("http://192.168.1.10:2283" + path);
  uint64_t pub = photo_cache_key("https://photos.example.com" + path);
  assert(lan == pub);
  // Changing the thumbhash cache key changes the cache key (edited photo = new file).
  assert(photo_cache_key("http://h" + path) != photo_cache_key("http://h" + path + "X"));
  // Different assets differ.
  assert(photo_cache_key("http://h/api/assets/a/thumbnail") != photo_cache_key("http://h/api/assets/b/thumbnail"));
  // No "/api/": the whole URL is the key.
  assert(photo_cache_key("http://a/x.jpg") != photo_cache_key("http://b/x.jpg"));
  // Known FNV-1a 64 value, so a change of hash (which would orphan every
  // cached file) is a deliberate one.
  assert(photo_cache_key("") == 0xcbf29ce484222325ULL);
  assert(photo_cache_key("/api/a") == photo_cache_key("http://x/api/a"));
}

static void test_no_eviction_under_limit() {
  LruIndex idx;
  idx.put(1, 1 * MB);
  idx.put(2, 1 * MB);
  assert(idx.total_bytes() == 2 * MB);
  assert(idx.evict(4 * MB, PLENTY_FREE, MIN_FREE).empty());
  // Exactly at the limit is not over it.
  idx.put(3, 2 * MB);
  assert(idx.total_bytes() == 4 * MB);
  assert(idx.evict(4 * MB, PLENTY_FREE, MIN_FREE).empty());
  assert(idx.count() == 3);
}

static void test_evicts_oldest_first_down_to_90_percent() {
  LruIndex idx;
  for (uint64_t k = 1; k <= 10; k++) idx.put(k, 1 * MB);  // 10 MB, oldest = 1
  auto out = idx.evict(8 * MB, PLENTY_FREE, MIN_FREE);     // target 90% of 8 MB = 7.2 MB
  std::vector<uint64_t> expected = {1, 2, 3};               // 10 -> 7 MB
  assert(out == expected);
  assert(idx.total_bytes() == 7 * MB);
  assert(idx.total_bytes() <= 8 * MB / 10 * 9);
  assert(!idx.contains(1) && !idx.contains(3) && idx.contains(4) && idx.contains(10));
}

static void test_hit_protects_from_eviction() {
  LruIndex idx;
  for (uint64_t k = 1; k <= 5; k++) idx.put(k, 1 * MB);
  assert(idx.touch(1));      // shown again: now the most recent
  assert(!idx.touch(99));    // not cached
  auto out = idx.evict(4 * MB, PLENTY_FREE, MIN_FREE);  // 5 -> <=3.6 MB: two go
  std::vector<uint64_t> expected = {2, 3};
  assert(out == expected);
  assert(idx.contains(1));
  assert(idx.newest(1) == std::vector<uint64_t>{1});
}

static void test_replace_keeps_byte_total_right() {
  LruIndex idx;
  idx.put(1, 3 * MB);
  idx.put(2, 1 * MB);
  assert(idx.put(1, 2 * MB));  // replaced
  assert(!idx.put(3, 1 * MB));
  assert(idx.count() == 3);
  assert(idx.total_bytes() == 4 * MB);
  // The replaced entry moved to newer than 2, so 2 is the oldest: 2 then 1 go.
  auto out = idx.evict(3 * MB, PLENTY_FREE, MIN_FREE);  // 4 -> <=2.7 MB
  assert((out == std::vector<uint64_t>{2, 1}));
  assert(idx.total_bytes() == 1 * MB);
  assert(idx.erase(3));
  assert(!idx.erase(3));
  assert(idx.count() == 0 && idx.total_bytes() == 0);
}

static void test_low_card_space_evicts_even_under_limit() {
  LruIndex idx;
  for (uint64_t k = 1; k <= 6; k++) idx.put(k, 10 * MB);  // 60 MB, far under the limit
  // Card has 40 MB free, rule wants 64 MB: free at least 24 MB -> 3 files.
  auto out = idx.evict(4096 * MB, 40 * MB, MIN_FREE);
  std::vector<uint64_t> expected = {1, 2, 3};
  assert(out == expected);
  assert(idx.total_bytes() == 30 * MB);
  // Enough free space: nothing more.
  assert(idx.evict(4096 * MB, 100 * MB, MIN_FREE).empty());
}

static void test_low_space_and_over_limit_together() {
  LruIndex idx;
  for (uint64_t k = 1; k <= 10; k++) idx.put(k, 1 * MB);
  // Over 8 MB limit (needs 3 out) and needs 5 MB freed for space: 5 out.
  auto out = idx.evict(8 * MB, MIN_FREE - 5 * MB, MIN_FREE);
  assert(out.size() == 5);
  assert(out.front() == 1 && out.back() == 5);
}

static void test_single_file_larger_than_limit() {
  LruIndex idx;
  idx.put(1, 1 * MB);
  idx.put(2, 6 * MB);  // newest, bigger than the whole limit
  auto out = idx.evict(4 * MB, PLENTY_FREE, MIN_FREE);
  // Evicts everything rather than leave the cache over its limit.
  assert(out.size() == 2);
  assert(idx.count() == 0 && idx.total_bytes() == 0);
  assert(idx.evict(4 * MB, PLENTY_FREE, MIN_FREE).empty());  // empty index is fine
}

static void test_boot_load_order_is_eviction_order() {
  // At boot the files are loaded oldest-mtime first; that order must be the
  // eviction order until something is shown.
  LruIndex idx;
  idx.load(30, 1 * MB);
  idx.load(10, 1 * MB);
  idx.load(20, 1 * MB);
  auto out = idx.evict(1 * MB, PLENTY_FREE, MIN_FREE);  // 3 MB -> <=0.9 MB: all three, in load order
  std::vector<uint64_t> expected = {30, 10, 20};
  assert(out == expected);
  idx.load(30, 1 * MB);
  idx.load(10, 1 * MB);
  idx.load(20, 1 * MB);
  out = idx.evict(2 * MB + MB / 2, PLENTY_FREE, MIN_FREE);  // 3 -> <=2.25 MB: one out
  assert(out == std::vector<uint64_t>{30});
}

static void test_newest_lists_most_recent_first() {
  LruIndex idx;
  for (uint64_t k = 1; k <= 4; k++) idx.put(k, 1);
  idx.touch(2);
  assert((idx.newest(3) == std::vector<uint64_t>{2, 4, 3}));
  assert(idx.newest(10).size() == 4);
  assert(idx.newest(0).empty());
}

int main() {
  test_key_ignores_host_and_scheme();
  test_no_eviction_under_limit();
  test_evicts_oldest_first_down_to_90_percent();
  test_hit_protects_from_eviction();
  test_replace_keeps_byte_total_right();
  test_low_card_space_evicts_even_under_limit();
  test_low_space_and_over_limit_together();
  test_single_file_larger_than_limit();
  test_boot_load_order_is_eviction_order();
  test_newest_lists_most_recent_first();
  std::cout << "sd_photo_cache tests passed\n";
  return 0;
}
