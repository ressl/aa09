import math

import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_MAX_VALUE, CONF_MIN_VALUE, CONF_STEP

from esphome.components import number

from . import (
    CONF_BANK,
    CONF_CRITICAL,
    CONF_POLL,
    CONF_POLL_ONCE,
    CONF_REGISTER,
    CONF_SCALE,
    CONF_SIGNED,
    CONF_STIEBEL_WWK_ID,
    StiebelWWKI2CComponent,
    stiebel_wwk_ns,
    validate_bank,
)

DEPENDENCIES = ["stiebel_wwk_i2c"]

WWKNumber = stiebel_wwk_ns.class_("WWKNumber", number.Number)


def _validate_register_range(config):
    scale = config[CONF_SCALE]
    minimum, maximum = config[CONF_MIN_VALUE], config[CONF_MAX_VALUE]
    if not math.isfinite(scale) or scale <= 0:
        raise cv.Invalid("scale must be finite and strictly positive")
    if not (math.isfinite(minimum) and math.isfinite(maximum) and minimum <= maximum):
        raise cv.Invalid("Invalid number limits")
    lo, hi = (-32768, 32767) if config[CONF_SIGNED] else (0, 65535)
    if minimum < lo * scale or maximum > hi * scale:
        raise cv.Invalid("Scaled number limits exceed the 16-bit register range")
    return config


CONFIG_SCHEMA = cv.All(
    number.number_schema(WWKNumber).extend(
        {
            cv.GenerateID(CONF_STIEBEL_WWK_ID): cv.use_id(StiebelWWKI2CComponent),
            cv.Required(CONF_REGISTER): cv.hex_uint16_t,
            cv.Optional(CONF_BANK, default="E"): validate_bank,
            cv.Optional(CONF_SIGNED, default=False): cv.boolean,
            cv.Optional(CONF_SCALE, default=1.0): cv.float_,
            cv.Optional(CONF_POLL, default=True): cv.boolean,
            cv.Optional(CONF_POLL_ONCE, default=False): cv.boolean,
            cv.Optional(CONF_CRITICAL, default=False): cv.boolean,
            cv.Required(CONF_MIN_VALUE): cv.float_,
            cv.Required(CONF_MAX_VALUE): cv.float_,
            cv.Optional(CONF_STEP, default=1.0): cv.positive_float,
        }
    ),
    _validate_register_range,
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_STIEBEL_WWK_ID])
    var = await number.new_number(
        config,
        min_value=config[CONF_MIN_VALUE],
        max_value=config[CONF_MAX_VALUE],
        step=config[CONF_STEP],
    )
    cg.add(
        var.configure(
            hub,
            config[CONF_BANK],
            config[CONF_REGISTER],
            config[CONF_SIGNED],
            config[CONF_SCALE],
            config[CONF_CRITICAL],
        )
    )
    cg.add(hub.add_register_number(var, config[CONF_POLL], config[CONF_POLL_ONCE]))
