#pragma once

// Optional on-disk cache for downloaded image bytes. remote_image only talks to
// this interface; a cache component (e.g. sd_photo_cache) registers itself with
// set_photo_cache(). With none registered (the default), remote_image behaves
// exactly as before. All calls happen on the main loop.

#include <cstddef>
#include <cstdio>
#include <string>

namespace esphome {
namespace remote_image {

class PhotoCache {
 public:
  virtual ~PhotoCache() = default;
  /** True once the cache can serve and store files. */
  virtual bool is_ready() const = 0;
  /** Cache hit: an open read handle positioned at the start, size in *size. nullptr on a miss. */
  virtual FILE *open_cached(const std::string &url, size_t *size) = 0;
  /** Start storing a download. Returns a write handle (temp file), or nullptr to skip caching. */
  virtual FILE *begin_store(const std::string &url, std::string *tmp_path) = 0;
  /** Close the handle and commit the temp file (ok) or discard it. */
  virtual void end_store(const std::string &url, FILE *file, const std::string &tmp_path, size_t bytes,
                         bool ok) = 0;
  /** Drop an entry whose file failed to decode. */
  virtual void invalidate(const std::string &url) = 0;
};

PhotoCache *get_photo_cache();
void set_photo_cache(PhotoCache *cache);

}  // namespace remote_image
}  // namespace esphome
