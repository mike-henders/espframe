#pragma once
// SD probe for the demo build (see __init__.py). Pattern follows esp_hosted's
// examples/host_sdcard_with_hosted: ESP-Hosted owns the SDMMC host (slot 1,
// the C6 link), so host init/deinit are no-ops here and only slot 0 is touched.
// Never unmounts: that path would deinit the host and drop Wi-Fi.

#include "esphome/core/component.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"

#include <dirent.h>
#include <sys/stat.h>
#include "driver/sdmmc_host.h"
#include "esp_vfs_fat.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

namespace esphome {
namespace sdtest {

static const char *const TAG = "sdtest";
static const char *const MOUNT = "/sdcard";

static esp_err_t host_noop() { return ESP_OK; }
static esp_err_t host_noop_slot(int) { return ESP_OK; }

class SdTest : public Component {
 public:
  float get_setup_priority() const override { return setup_priority::LATE; }

  void loop() override {
    if (this->done_ || millis() < 20000) return;
    this->done_ = true;
    this->run_();
  }

 protected:
  bool done_{false};

  void run_() {
    ESP_LOGI(TAG, "SD probe: slot 0, CLK43 CMD44 D0-3=39-42, LDO VO4 @3.3V, 20 MHz, 4-bit");

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;  // 20 MHz, no UHS (UHS would drop LDO VO4 to 1.8 V)
    host.init = &host_noop;
    host.deinit = &host_noop;
    host.deinit_p = &host_noop_slot;

    sd_pwr_ctrl_ldo_config_t ldo_config = {.ldo_chan_id = 4};
    sd_pwr_ctrl_handle_t pwr = nullptr;
    esp_err_t err = sd_pwr_ctrl_new_on_chip_ldo(&ldo_config, &pwr);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "LDO VO4 power control failed: %s", esp_err_to_name(err));
      return;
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
    mount_config.max_files = 4;
    mount_config.allocation_unit_size = 16 * 1024;

    sdmmc_card_t *card = nullptr;
    uint32_t t0 = millis();
    err = esp_vfs_fat_sdmmc_mount(MOUNT, &host, &slot, &mount_config, &card);
    if (err != ESP_OK) {
      ESP_LOGE(TAG, "Mount failed after %u ms: %s", (unsigned) (millis() - t0), esp_err_to_name(err));
      return;
    }
    ESP_LOGI(TAG, "Mounted at %s in %u ms", MOUNT, (unsigned) (millis() - t0));

    uint64_t cap = (uint64_t) card->csd.capacity * card->csd.sector_size;
    ESP_LOGI(TAG, "Card: name=%s type=%s mfg_id=0x%02x oem=0x%04x date=%d/%d",
             card->cid.name, (card->ocr & (1 << 30)) ? "SDHC/SDXC" : "SDSC", card->cid.mfg_id,
             card->cid.oem_id, card->cid.date >> 4 ? 2000 + (card->cid.date >> 4) : 0,
             card->cid.date & 0xf);
    ESP_LOGI(TAG, "Capacity %llu MB, bus %d-bit, freq %d kHz (card max %u kHz)",
             (unsigned long long) (cap / (1024 * 1024)), 1 << card->log_bus_width, card->real_freq_khz,
             (unsigned) card->max_freq_khz);

    uint64_t total = 0, free_b = 0;
    if (esp_vfs_fat_info(MOUNT, &total, &free_b) == ESP_OK) {
      ESP_LOGI(TAG, "FAT: total %llu MB, free %llu MB", (unsigned long long) (total / (1024 * 1024)),
               (unsigned long long) (free_b / (1024 * 1024)));
    }

    DIR *dir = opendir(MOUNT);
    if (dir == nullptr) {
      ESP_LOGE(TAG, "opendir failed");
      return;
    }
    int n = 0;
    struct dirent *e;
    while ((e = readdir(dir)) != nullptr && n < 40) {
      char path[300];
      snprintf(path, sizeof(path), "%s/%s", MOUNT, e->d_name);
      struct stat st;
      long size = stat(path, &st) == 0 ? (long) st.st_size : -1;
      ESP_LOGI(TAG, "  %s %s (%ld bytes)", e->d_type == DT_DIR ? "[dir]" : "     ", e->d_name, size);
      n++;
    }
    closedir(dir);
    ESP_LOGI(TAG, "SD probe done: %d entries listed (card stays mounted)", n);
  }
};

}  // namespace sdtest
}  // namespace esphome
