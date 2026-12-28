import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import DEVICE_CLASS_CONNECTIVITY, ENTITY_CATEGORY_DIAGNOSTIC

from esphome.components import binary_sensor

from . import (
    CONF_BANK,
    CONF_FAST_POLL,
    CONF_POLL,
    CONF_REGISTER,
    CONF_STIEBEL_WWK_ID,
    StiebelWWKI2CComponent,
    validate_bank,
)

DEPENDENCIES = ["stiebel_wwk_i2c"]

CONF_REGISTERS = "registers"
CONF_BITMASK = "bitmask"
CONF_BUS_ONLINE = "bus_online"

REGISTER_BINARY_SENSOR_SCHEMA = binary_sensor.binary_sensor_schema().extend(
    {
        cv.Required(CONF_REGISTER): cv.hex_uint16_t,
        cv.Optional(CONF_BANK, default="E"): validate_bank,
        cv.Optional(CONF_BITMASK, default=0xFFFF): cv.hex_uint16_t,
        cv.Optional(CONF_POLL, default=False): cv.boolean,
        cv.Optional(CONF_FAST_POLL, default=False): cv.boolean,
    }
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_STIEBEL_WWK_ID): cv.use_id(StiebelWWKI2CComponent),
        cv.Optional(CONF_REGISTERS, default=[]): cv.ensure_list(REGISTER_BINARY_SENSOR_SCHEMA),
        cv.Optional(CONF_BUS_ONLINE): binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_CONNECTIVITY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_STIEBEL_WWK_ID])

    for entry in config[CONF_REGISTERS]:
        sens = await binary_sensor.new_binary_sensor(entry)
        cg.add(
            hub.add_register_binary_sensor(
                sens,
                entry[CONF_BANK],
                entry[CONF_REGISTER],
                entry[CONF_BITMASK],
                entry[CONF_POLL],
                entry[CONF_FAST_POLL],
            )
        )

    if CONF_BUS_ONLINE in config:
        sens = await binary_sensor.new_binary_sensor(config[CONF_BUS_ONLINE])
        cg.add(hub.set_bus_online_binary_sensor(sens))
