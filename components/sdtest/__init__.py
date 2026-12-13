"""SD card probe for the Guition JC8012P4A1 (demo build only, not upstream).

Re-enables the IDF FAT components ESPHome strips by default, then the C++ side
mounts the TF slot (SDMMC slot 0, GPIO39-44, power from on-chip LDO VO4 at 3.3 V)
once and logs card info and the root listing. It only reads.
"""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components.esp32 import (
    include_builtin_idf_component,
    require_fatfs,
    require_vfs_dir,
)
from esphome.const import CONF_ID

DEPENDENCIES = ["esp32"]

sdtest_ns = cg.esphome_ns.namespace("sdtest")
SdTest = sdtest_ns.class_("SdTest", cg.Component)

def _require_storage(config):
    # Must run at validation time, before esp32 writes sdkconfig (see openthread).
    require_fatfs()
    require_vfs_dir()
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema({cv.GenerateID(): cv.declare_id(SdTest)}).extend(cv.COMPONENT_SCHEMA),
    _require_storage,
)


async def to_code(config):
    include_builtin_idf_component("fatfs")
    include_builtin_idf_component("wear_levelling")
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
