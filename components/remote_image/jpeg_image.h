#pragma once

#include "image_decoder.h"
#include "esphome/core/defines.h"
#ifdef USE_REMOTE_IMAGE_JPEG_SUPPORT
#include <jpeglib.h>
#include <csetjmp>

namespace esphome {
namespace remote_image {

struct JpegErrorMgr {
  jpeg_error_mgr pub;
  jmp_buf setjmp_buffer;
  char message[JMSG_LENGTH_MAX];
};

class JpegDecoder : public ImageDecoder {
 public:
  JpegDecoder(OnlineImage *image) : ImageDecoder(image) {}
  ~JpegDecoder() override { cleanup_(); }

  int prepare(size_t download_size) override;
  int HOT decode(uint8_t *buffer, size_t size) override;

 private:
  enum Phase { WAITING, DECOMPRESSING, FINISHED };

  void cleanup_();
  // Hardware JPEG decoder (ESP32-P4). Returns the bytes consumed on success,
  // 0 to fall back to libjpeg (unsupported JPEG, no memory, driver error).
  int decode_hw_(uint8_t *buffer, size_t size);
  bool hw_tried_ = false;

  Phase phase_ = WAITING;
  jpeg_decompress_struct *cinfo_ = nullptr;
  JpegErrorMgr *jerr_ = nullptr;
  uint8_t *row_buffer_ = nullptr;
  int out_w_ = 0;
  int current_scanline_ = 0;
  int prev_dst_y_ = -1;
  int prev_gap_end_ = 0;
  bool use_rgb565_ = false;
  bool big_endian_ = false;
  bool scaling_ = false;

  static constexpr int SCANLINES_PER_CHUNK = 100;
  static constexpr uint32_t CHUNK_BUDGET_MS = 50;
};

}  // namespace remote_image
}  // namespace esphome

#endif  // USE_REMOTE_IMAGE_JPEG_SUPPORT
