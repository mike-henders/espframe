#include "jpeg_image.h"
#ifdef USE_REMOTE_IMAGE_JPEG_SUPPORT

#include "esphome/components/display/display_buffer.h"
#include "esphome/core/application.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"

#include "remote_image.h"

#include "soc/soc_caps.h"
#if SOC_JPEG_DECODE_SUPPORTED
#include "driver/jpeg_decode.h"
#include "esp_heap_caps.h"
#endif

// JPEG decoding is handled as a two-stage process: first collect the full file
// into the download buffer because libjpeg-turbo expects seekable memory, then
// decompress scanlines in small chunks so ESPHome's main loop can keep running.
static const char *const TAG = "remote_image.jpeg";

namespace esphome {
namespace remote_image {

static void jpeg_error_exit(j_common_ptr cinfo) {
  auto *err = reinterpret_cast<JpegErrorMgr *>(cinfo->err);
  (*(cinfo->err->format_message))(cinfo, err->message);
  longjmp(err->setjmp_buffer, 1);
}

void JpegDecoder::cleanup_() {
  if (this->cinfo_) {
    jpeg_destroy_decompress(this->cinfo_);
    delete this->cinfo_;
    this->cinfo_ = nullptr;
  }
  if (this->jerr_) {
    delete this->jerr_;
    this->jerr_ = nullptr;
  }
  if (this->row_buffer_) {
    free(this->row_buffer_);
    this->row_buffer_ = nullptr;
  }
  this->phase_ = WAITING;
}

#if SOC_JPEG_DECODE_SUPPORTED
// Finds the frame header. Returns false unless it is baseline (SOF0) with a
// layout the hardware decodes to RGB: 3 components, luma sampled 1x1, 2x1 or
// 2x2 and chroma 1x1. Progressive, grayscale, CMYK and the rest use libjpeg.
static bool hw_jpeg_supported(const uint8_t *data, size_t size, int *width, int *height, int *mcu_w, int *mcu_h) {
  if (size < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
  size_t pos = 2;
  while (pos + 4 <= size) {
    if (data[pos] != 0xFF) return false;
    uint8_t marker = data[pos + 1];
    if (marker == 0xFF) {  // fill byte
      pos++;
      continue;
    }
    size_t len = (static_cast<size_t>(data[pos + 2]) << 8) | data[pos + 3];
    if (len < 2 || pos + 2 + len > size) return false;
    const uint8_t *seg = data + pos + 4;
    if (marker == 0xC0) {
      if (len < 8 + 3 * 3) return false;
      *height = (seg[1] << 8) | seg[2];
      *width = (seg[3] << 8) | seg[4];
      int nf = seg[5];
      if (nf != 3 || *width <= 0 || *height <= 0) return false;
      uint8_t y_samp = seg[7];
      if (y_samp != 0x11 && y_samp != 0x21 && y_samp != 0x22) return false;
      // The decoder pads the output to whole MCUs: 8 pixels per sampling unit.
      *mcu_w = 8 * (y_samp >> 4);
      *mcu_h = 8 * (y_samp & 0x0F);
      return seg[10] == 0x11 && seg[13] == 0x11;
    }
    if ((marker >= 0xC1 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) ||
        marker == 0xDA) {
      return false;  // another frame type, or scan data before any SOF
    }
    pos += 2 + len;
  }
  return false;
}

// Byte order of a YUV444 pixel from the hardware decoder: Cr, Cb, Y (checked
// against a reference decode of the same files).
static constexpr int HW_Y = 2, HW_CB = 1, HW_CR = 0;

static jpeg_decoder_handle_t s_hw_decoder = nullptr;
static bool s_hw_unavailable = false;
// The output buffer (~9.5 MB for a 2160x1440 preview) is kept between photos:
// allocated per photo, PSRAM fragmentation sometimes left no block that big.
static uint8_t *s_hw_out = nullptr;
static size_t s_hw_out_cap = 0;

static uint8_t *hw_output_buffer(size_t need) {
  if (s_hw_out != nullptr && s_hw_out_cap >= need) return s_hw_out;
  if (s_hw_out != nullptr) {
    heap_caps_free(s_hw_out);
    s_hw_out = nullptr;
    s_hw_out_cap = 0;
  }
  jpeg_decode_memory_alloc_cfg_t mem_cfg = {};
  mem_cfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
  size_t cap = 0;
  auto *buf = static_cast<uint8_t *>(jpeg_alloc_decoder_mem(need, &mem_cfg, &cap));
  if (buf == nullptr) return nullptr;
  s_hw_out = buf;
  s_hw_out_cap = cap;
  return buf;
}

int JpegDecoder::decode_hw_(uint8_t *buffer, size_t size) {
  if (s_hw_unavailable || this->image_->image_type() != image::ImageType::IMAGE_TYPE_RGB565) return 0;
  int src_w = 0, src_h = 0, mcu_w = 8, mcu_h = 8;
  if (!hw_jpeg_supported(buffer, size, &src_w, &src_h, &mcu_w, &mcu_h)) {
    ESP_LOGD(TAG, "Hardware decoder can't take this JPEG; using software");
    return 0;
  }
  if (s_hw_decoder == nullptr) {
    jpeg_decode_engine_cfg_t eng_cfg = {};
    eng_cfg.intr_priority = 0;
    eng_cfg.timeout_ms = 2000;
    if (jpeg_new_decoder_engine(&eng_cfg, &s_hw_decoder) != ESP_OK) {
      ESP_LOGW(TAG, "Hardware JPEG decoder unavailable; using software");
      s_hw_decoder = nullptr;
      s_hw_unavailable = true;
      return 0;
    }
  }
  // The decoder pads each dimension up to whole MCUs; the padded width is the
  // row stride of its output (8 for 4:4:4, 16 for 4:2:2/4:2:0 horizontally).
  const int stride = (src_w + mcu_w - 1) / mcu_w * mcu_w;
  const int rows = (src_h + mcu_h - 1) / mcu_h * mcu_h;
  // Sized with 16-pixel padding in both orientations, so a later portrait or
  // landscape of the same size reuses the buffer.
  const size_t side = (std::max(src_w, src_h) + 15) & ~15, other = (std::min(src_w, src_h) + 15) & ~15;
  uint8_t *out = hw_output_buffer(side * other * 3);
  if (out == nullptr) {
    ESP_LOGW(TAG, "No memory for a %dx%d hardware decode (largest PSRAM block %u); using software", src_w, src_h,
             (unsigned) heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    return 0;
  }
  // This photo's size rounded up to 16x16 pixels (a multiple of 768 bytes, so
  // cache-line aligned): the driver syncs the cache over the size given.
  const size_t out_cap = static_cast<size_t>((src_w + 15) & ~15) * ((src_h + 15) & ~15) * 3;
  const uint32_t t0 = millis();
  jpeg_decode_cfg_t cfg = {};
  // YUV 4:4:4, not RGB: the hardware's YUV-to-RGB step uses the limited-range
  // (video) matrix, which crushes blacks and clips highlights in JPEG photos,
  // whose YCbCr is full range. draw_yuv444_frame converts with JFIF's.
  cfg.output_format = JPEG_DECODE_OUT_FORMAT_YUV444;
  cfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;
  cfg.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
  uint32_t out_size = 0;
  esp_err_t err = jpeg_decoder_process(s_hw_decoder, &cfg, buffer, size, out, out_cap, &out_size);
  const uint32_t t1 = millis();
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Hardware decode of %dx%d failed (%s); using software", src_w, src_h, esp_err_to_name(err));
    return 0;
  }
  if (out_size != static_cast<uint32_t>(stride) * rows * 3) {
    ESP_LOGW(TAG, "Hardware decode of %dx%d gave %u bytes, expected %dx%d; using software", src_w, src_h,
             (unsigned) out_size, stride, rows);
    return 0;
  }
  if (!this->set_size(src_w, src_h)) {
    return DECODE_ERROR_OUT_OF_MEMORY;
  }
  this->draw_yuv444_frame(out, stride, src_h, HW_Y, HW_CB, HW_CR);
  const uint32_t t2 = millis();
  ESP_LOGD(TAG, "Hardware decoded %dx%d in %ums, scaled in %ums", src_w, src_h, (unsigned) (t1 - t0),
           (unsigned) (t2 - t1));
  return static_cast<int>(size);
}
#else
int JpegDecoder::decode_hw_(uint8_t *buffer, size_t size) { return 0; }
#endif

int JpegDecoder::prepare(size_t download_size) {
  ImageDecoder::prepare(download_size);
  auto size = this->image_->resize_download_buffer(download_size);
  if (size < download_size) {
    ESP_LOGE(TAG, "Download buffer resize failed!");
    return DECODE_ERROR_OUT_OF_MEMORY;
  }
  return 0;
}

int HOT JpegDecoder::decode(uint8_t *buffer, size_t size) {
  if (this->phase_ == FINISHED) {
    return size;
  }

  if (this->phase_ == WAITING) {
    if (size < this->download_size_) {
      ESP_LOGV(TAG, "Download not complete. Size: %zu/%zu", size, this->download_size_);
      return 0;
    }

    if (!this->hw_tried_) {
      this->hw_tried_ = true;
      int hw = this->decode_hw_(buffer, size);
      if (hw != 0) {
        if (hw > 0) {
          this->phase_ = FINISHED;
          this->decoded_bytes_ = size;
        }
        return hw;
      }
    }

    this->cinfo_ = new jpeg_decompress_struct();
    this->jerr_ = new JpegErrorMgr();

    this->cinfo_->err = jpeg_std_error(&this->jerr_->pub);
    this->jerr_->pub.error_exit = jpeg_error_exit;

    if (setjmp(this->jerr_->setjmp_buffer)) {
      ESP_LOGE(TAG, "JPEG decode error during setup: %s", this->jerr_->message);
      this->cleanup_();
      return DECODE_ERROR_UNSUPPORTED_FORMAT;
    }

    jpeg_create_decompress(this->cinfo_);
    jpeg_mem_src(this->cinfo_, buffer, size);

    if (jpeg_read_header(this->cinfo_, TRUE) != JPEG_HEADER_OK) {
      ESP_LOGE(TAG, "Could not read JPEG header");
      this->cleanup_();
      return DECODE_ERROR_INVALID_TYPE;
    }

    int src_w = this->cinfo_->image_width;
    int src_h = this->cinfo_->image_height;
    ESP_LOGD(TAG, "JPEG header: %dx%d, components=%d, progressive=%s",
             src_w, src_h, this->cinfo_->num_components,
             this->cinfo_->progressive_mode ? "yes" : "no");

    this->cinfo_->out_color_space = JCS_RGB;
    this->cinfo_->dct_method = JDCT_IFAST;

    // Use libjpeg's native IDCT downscaling before ESPFrame scaling. This avoids
    // decoding more pixels than the screen can use, which is important on ESP32
    // memory and watchdog budgets.
    int target_w = this->image_->get_fixed_width();
    int target_h = this->image_->get_fixed_height();
    if (target_w > 0 && target_h > 0) {
      bool fill = this->image_->is_fill_mode();
      constexpr unsigned int denoms[] = {8, 4, 2, 1};
      for (unsigned int denom : denoms) {
        this->cinfo_->scale_num = 1;
        this->cinfo_->scale_denom = denom;
        jpeg_calc_output_dimensions(this->cinfo_);
        int idct_w = static_cast<int>(this->cinfo_->output_width);
        int idct_h = static_cast<int>(this->cinfo_->output_height);
        double fit = fill
          ? std::max(static_cast<double>(target_w) / idct_w,
                     static_cast<double>(target_h) / idct_h)
          : std::min(static_cast<double>(target_w) / idct_w,
                     static_cast<double>(target_h) / idct_h);
        int need_w = static_cast<int>(idct_w * fit);
        int need_h = static_cast<int>(idct_h * fit);
        if (idct_w >= need_w && idct_h >= need_h) break;
      }
    } else {
      jpeg_calc_output_dimensions(this->cinfo_);
    }

    this->out_w_ = this->cinfo_->output_width;
    int out_h = this->cinfo_->output_height;
    if (this->out_w_ != src_w || out_h != src_h) {
      ESP_LOGD(TAG, "Using IDCT downscale: %dx%d -> %dx%d", src_w, src_h, this->out_w_, out_h);
    }

    if (!this->set_size(this->out_w_, out_h)) {
      this->cleanup_();
      return DECODE_ERROR_OUT_OF_MEMORY;
    }

    jpeg_start_decompress(this->cinfo_);

    size_t row_stride = static_cast<size_t>(this->out_w_) * 3;
    this->row_buffer_ = static_cast<uint8_t *>(malloc(row_stride));
    if (this->row_buffer_ == nullptr) {
      this->cleanup_();
      return DECODE_ERROR_OUT_OF_MEMORY;
    }

    this->use_rgb565_ = (this->image_->image_type() == image::ImageType::IMAGE_TYPE_RGB565);
    this->big_endian_ = this->image_->is_big_endian();
    this->scaling_ = (this->x_scale_ != 1.0 || this->y_scale_ != 1.0 ||
                      this->x_offset_ != 0 || this->y_offset_ != 0);
    this->current_scanline_ = 0;
    this->prev_dst_y_ = -1;
    this->phase_ = DECOMPRESSING;
  }

  // DECOMPRESSING phase: process only a small batch of scanlines each call.
  // Returning 0 tells OnlineImage to call us again without discarding bytes.
  if (setjmp(this->jerr_->setjmp_buffer)) {
    ESP_LOGE(TAG, "JPEG decode error: %s", this->jerr_->message);
    this->cleanup_();
    return DECODE_ERROR_UNSUPPORTED_FORMAT;
  }

  int lines_this_chunk = 0;
  // Stop after CHUNK_BUDGET_MS as well as after SCANLINES_PER_CHUNK output
  // rows. A 2160-pixel-wide row takes several ms in software, so 100 output
  // rows blocked the main loop for ~2 s at a time: taps were lost or late,
  // and a tap could be taken for the 3 s hold that puts the screen to sleep.
  // At least one row is decoded per call.
  const uint32_t chunk_start_ms = millis();
  bool decoded_row = false;
  while (this->cinfo_->output_scanline < this->cinfo_->output_height &&
         lines_this_chunk < SCANLINES_PER_CHUNK &&
         (!decoded_row || millis() - chunk_start_ms < CHUNK_BUDGET_MS)) {
    uint8_t *row_ptr = this->row_buffer_;
    jpeg_read_scanlines(this->cinfo_, &row_ptr, 1);
    decoded_row = true;
    this->decode_progress_ = true;

    if ((this->current_scanline_ & 63) == 0) {
      App.feed_wdt();
    }

    int dst_y = static_cast<int>(this->current_scanline_ * this->y_scale_) + this->y_offset_;
    if (dst_y != this->prev_dst_y_) {
      this->prev_dst_y_ = dst_y;
      lines_this_chunk++;

      if (this->use_rgb565_ && this->scaling_) {
        this->draw_rgb888_scaled(this->current_scanline_, this->out_w_, this->row_buffer_, this->big_endian_);
      } else if (this->use_rgb565_) {
        rgb888_row_to_rgb565(this->row_buffer_, this->row_buffer_, this->out_w_, this->big_endian_);
        this->draw_rgb565_block(0, this->current_scanline_, this->out_w_, 1, this->row_buffer_);
      } else {
        for (int x = 0; x < this->out_w_; x++) {
          Color color(this->row_buffer_[x * 3 + 0], this->row_buffer_[x * 3 + 1], this->row_buffer_[x * 3 + 2]);
          this->draw(x, this->current_scanline_, 1, 1, color);
        }
      }

      if (this->y_scale_ > 1.0 && dst_y > prev_gap_end_) {
        int src_row_y = (dst_y >= 0) ? dst_y : prev_gap_end_ - 1;
        this->fill_row_gap(prev_gap_end_, dst_y, src_row_y);
        prev_gap_end_ = dst_y + 1;
      } else if (this->y_scale_ > 1.0) {
        prev_gap_end_ = std::max(dst_y + 1, 0);
      }
    }
    this->current_scanline_++;
  }

  if (this->cinfo_->output_scanline >= this->cinfo_->output_height) {
    jpeg_finish_decompress(this->cinfo_);
    this->cleanup_();
    this->phase_ = FINISHED;
    this->decoded_bytes_ = size;
    return size;
  }

  return 0;
}

}  // namespace remote_image
}  // namespace esphome

#endif  // USE_REMOTE_IMAGE_JPEG_SUPPORT
