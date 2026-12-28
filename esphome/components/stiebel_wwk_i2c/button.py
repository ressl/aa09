import esphome.codegen as cg
import esphome.config_validation as cv

from esphome.components import button

from . import (
    CONF_BANK,
    CONF_CRITICAL,
    CONF_REGISTER,
    CONF_STIEBEL_WWK_ID,
    StiebelWWKI2CComponent,
    stiebel_wwk_ns,
    validate_bank,
)

DEPENDENCIES = ["stiebel_wwk_i2c"]

WWKButton = stiebel_wwk_ns.class_("WWKButton", button.Button)
ButtonAction = stiebel_wwk_ns.enum("ButtonAction", is_class=True)

CONF_ACTION = "action"
CONF_VALUE = "value"

ACTION_OPTIONS = {
    "refresh_all": ButtonAction.REFRESH_ALL,
    "bench_test_burst": ButtonAction.BENCH_TEST_BURST,
    "write_register": ButtonAction.WRITE_REGISTER,
    "emergency_stop": ButtonAction.EMERGENCY_STOP,
}


def _validate_button(config):
    if config[CONF_ACTION] == "write_register" and CONF_REGISTER not in config:
        raise cv.Invalid("'register' is required when action is 'write_register'")
    return config


CONFIG_SCHEMA = cv.All(
    button.button_schema(WWKButton).extend(
        {
            cv.GenerateID(CONF_STIEBEL_WWK_ID): cv.use_id(StiebelWWKI2CComponent),
            cv.Required(CONF_ACTION): cv.one_of(*ACTION_OPTIONS.keys(), lower=True),
            cv.Optional(CONF_BANK, default="E"): validate_bank,
            cv.Optional(CONF_REGISTER): cv.hex_uint16_t,
            cv.Optional(CONF_VALUE, default=1): cv.uint16_t,
            cv.Optional(CONF_CRITICAL, default=False): cv.boolean,
        }
    ),
    _validate_button,
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_STIEBEL_WWK_ID])
    var = await button.new_button(config)
    cg.add(
        var.configure(
            hub,
            ACTION_OPTIONS[config[CONF_ACTION]],
            config[CONF_BANK],
            config.get(CONF_REGISTER, 0),
            config[CONF_VALUE],
            config[CONF_CRITICAL],
        )
    )
