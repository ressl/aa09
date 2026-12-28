import esphome.codegen as cg
import esphome.config_validation as cv

from esphome.components import switch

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

WWKSwitch = stiebel_wwk_ns.class_("WWKSwitch", switch.Switch)

CONF_ON_VALUE = "on_value"
CONF_OFF_VALUE = "off_value"
CONF_BENCH_TEST = "bench_test"
CONF_EXPERT_UNLOCK = "expert_unlock"
CONF_MAX_ON_TIME = "max_on_time"


def _validate_switch(config):
    modes = sum(
        [
            bool(config[CONF_BENCH_TEST]),
            bool(config[CONF_EXPERT_UNLOCK]),
            CONF_REGISTER in config,
        ]
    )
    if modes != 1:
        raise cv.Invalid(
            "Must specify exactly one of 'register', 'bench_test: true', or 'expert_unlock: true'"
        )
    return config


CONFIG_SCHEMA = cv.All(
    switch.switch_schema(WWKSwitch).extend(
        {
            cv.GenerateID(CONF_STIEBEL_WWK_ID): cv.use_id(StiebelWWKI2CComponent),
            cv.Optional(CONF_REGISTER): cv.hex_uint16_t,
            cv.Optional(CONF_BANK, default="E"): validate_bank,
            cv.Optional(CONF_ON_VALUE, default=1): cv.uint16_t,
            cv.Optional(CONF_OFF_VALUE, default=0): cv.uint16_t,
            cv.Optional(CONF_POLL, default=True): cv.boolean,
            cv.Optional(CONF_POLL_ONCE, default=False): cv.boolean,
            cv.Optional(CONF_CRITICAL, default=False): cv.boolean,
            cv.Optional(CONF_BENCH_TEST, default=False): cv.boolean,
            cv.Optional(CONF_EXPERT_UNLOCK, default=False): cv.boolean,
            cv.Optional(CONF_MAX_ON_TIME, default="0s"): cv.positive_time_period_milliseconds,
        }
    ),
    _validate_switch,
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_STIEBEL_WWK_ID])
    var = await switch.new_switch(config)
    if config[CONF_BENCH_TEST]:
        cg.add(var.configure_bench_test(hub))
        cg.add(hub.add_register_switch(var, False, False))
    elif config[CONF_EXPERT_UNLOCK]:
        cg.add(var.configure_expert_unlock(hub))
        cg.add(hub.set_expert_unlock_switch(var))
    else:
        cg.add(
            var.configure_register(
                hub,
                config[CONF_BANK],
                config[CONF_REGISTER],
                config[CONF_ON_VALUE],
                config[CONF_OFF_VALUE],
                config[CONF_CRITICAL],
                config[CONF_MAX_ON_TIME].total_milliseconds,
            )
        )
        cg.add(hub.add_register_switch(var, config[CONF_POLL], config[CONF_POLL_ONCE]))
