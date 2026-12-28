import esphome.codegen as cg
import esphome.config_validation as cv

from esphome.components import select

from . import (
    CONF_BANK,
    CONF_CRITICAL,
    CONF_POLL,
    CONF_POLL_ONCE,
    CONF_REGISTER,
    CONF_STIEBEL_WWK_ID,
    StiebelWWKI2CComponent,
    stiebel_wwk_ns,
    validate_bank,
)

DEPENDENCIES = ["stiebel_wwk_i2c"]

WWKSelect = stiebel_wwk_ns.class_("WWKSelect", select.Select)

CONF_OPTIONS_MAP = "options_map"

CONFIG_SCHEMA = select.select_schema(WWKSelect).extend(
    {
        cv.GenerateID(CONF_STIEBEL_WWK_ID): cv.use_id(StiebelWWKI2CComponent),
        cv.Required(CONF_REGISTER): cv.hex_uint16_t,
        cv.Optional(CONF_BANK, default="E"): validate_bank,
        cv.Optional(CONF_POLL, default=True): cv.boolean,
        cv.Optional(CONF_POLL_ONCE, default=False): cv.boolean,
        cv.Optional(CONF_CRITICAL, default=False): cv.boolean,
        cv.Required(CONF_OPTIONS_MAP): cv.Schema({cv.uint16_t: cv.string_strict}),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_STIEBEL_WWK_ID])
    options_map = config[CONF_OPTIONS_MAP]
    options_list = list(options_map.values())
    var = await select.new_select(config, options=options_list)
    cg.add(var.configure(hub, config[CONF_BANK], config[CONF_REGISTER], config[CONF_CRITICAL]))
    for k, v in options_map.items():
        cg.add(var.add_option(int(k), str(v)))
    cg.add(hub.add_register_select(var, config[CONF_POLL], config[CONF_POLL_ONCE]))
