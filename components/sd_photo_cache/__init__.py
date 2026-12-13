"""microSD photo cache for the Guition JC8012P4A1 (demo build only, not upstream).

Mounts the TF slot (SDMMC slot 0, CLK GPIO43, CMD GPIO44, D0-D3 GPIO39-42,
power from on-chip LDO VO4 at 3.3 V) once Wi-Fi is up, then registers with
remote_image as its PhotoCache: images load from the card when cached, and
fresh downloads are stored there. Least recently shown files are evicted when
the cache passes max_size.
"""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components.esp32 import (
    add_idf_sdkconfig_option,
    include_builtin_idf_component,
    require_fatfs,
    require_vfs_dir,
)
from esphome.const import CONF_ID

DEPENDENCIES = ["esp32", "wifi", "remote_image"]

CONF_MAX_SIZE = "max_size"
# Test builds only: behave as if the slot is empty (mount fails with a timeout).
CONF_SIMULATE_NO_CARD = "simulate_no_card"

sd_photo_cache_ns = cg.esphome_ns.namespace("sd_photo_cache")
SdPhotoCache = sd_photo_cache_ns.class_("SdPhotoCache", cg.Component)


def _require_storage(config):
    # Must run at validation time, before esp32 writes sdkconfig.
    require_fatfs()
    require_vfs_dir()
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(SdPhotoCache),
            cv.Optional(CONF_MAX_SIZE, default="4GB"): lambda v: _parse_size(cv.string(v)),
            cv.Optional(CONF_SIMULATE_NO_CARD, default=False): cv.boolean,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    _require_storage,
)


def _parse_size(value):
    v = value.strip().upper().replace(" ", "")
    for suffix, mult in (("GB", 1 << 30), ("MB", 1 << 20), ("KB", 1 << 10), ("B", 1)):
        if v.endswith(suffix):
            num = float(v[: -len(suffix)])
            size = int(num * mult)
            if size < (1 << 20):
                raise cv.Invalid("max_size must be at least 1MB")
            return size
    raise cv.Invalid("max_size needs a unit: B, KB, MB or GB")


async def to_code(config):
    include_builtin_idf_component("fatfs")
    include_builtin_idf_component("wear_levelling")
    # require_fatfs() only clears CONFIG_FATFS_LFN_NONE; pick a long-filename
    # mode explicitly or Kconfig falls back to none (8.3 names only).
    add_idf_sdkconfig_option("CONFIG_FATFS_LFN_HEAP", True)
    var = cg.new_Pvariable(config[CONF_ID])
    cg.add(var.set_max_size(config[CONF_MAX_SIZE]))
    if config[CONF_SIMULATE_NO_CARD]:
        cg.add_define("SD_PHOTO_CACHE_SIMULATE_NO_CARD")
    await cg.register_component(var, config)
