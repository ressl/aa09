import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

from esphome import pins

CODEOWNERS = ["@ressl"]
DEPENDENCIES = ["esp32"]

CONF_STIEBEL_WWK_ID = "stiebel_wwk_id"
CONF_SDA_PIN = "sda_pin"
CONF_SCL_PIN = "scl_pin"
CONF_OWN_ADDRESS = "own_address"
CONF_LISTEN_ONLY = "listen_only"
CONF_ACK_GENERAL_CALL = "ack_general_call"
CONF_HW_SLAVE_RX = "hw_slave_rx"
CONF_LOG_RAW_FRAMES = "log_raw_frames"
CONF_POLL_INTERVAL = "poll_interval"
CONF_FAST_POLL_INTERVAL = "fast_poll_interval"

CONF_BANK = "bank"
CONF_REGISTER = "register"
CONF_SIGNED = "signed"
CONF_SCALE = "scale"
CONF_POLL = "poll"
CONF_POLL_ONCE = "poll_once"
CONF_FAST_POLL = "fast_poll"
CONF_CRITICAL = "critical"

stiebel_wwk_ns = cg.esphome_ns.namespace("stiebel_wwk_i2c")
StiebelWWKI2CComponent = stiebel_wwk_ns.class_("StiebelWWKI2CComponent", cg.Component)
RegBank = stiebel_wwk_ns.enum("RegBank", is_class=True)

BANK_OPTIONS = {
    "E": RegBank.BANK_E,
    "0xE": RegBank.BANK_E,
    "F": RegBank.BANK_F,
    "0xF": RegBank.BANK_F,
}


def _normalize_bank(value):
    if isinstance(value, int) and not isinstance(value, bool):
        if value == 0xE:
            return "E"
        if value == 0xF:
            return "F"
    if isinstance(value, str):
        key = value.strip().upper()
        if key in ("E", "0XE"):
            return "E"
        if key in ("F", "0XF"):
            return "F"
    return value


validate_bank = cv.All(_normalize_bank, cv.enum(BANK_OPTIONS, upper=False))


def _validate_write_address(value):
    address = cv.int_range(min=0x02, max=0xFE)(value)
    if address & 1:
        raise cv.Invalid("own_address must be an even 8-bit I2C write address")
    return address


CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(StiebelWWKI2CComponent),
        cv.Required(CONF_SDA_PIN): pins.internal_gpio_output_pin_number,
        cv.Required(CONF_SCL_PIN): pins.internal_gpio_output_pin_number,
        cv.Optional(CONF_OWN_ADDRESS, default=0x32): _validate_write_address,
        cv.Optional(CONF_LISTEN_ONLY, default=False): cv.boolean,
        cv.Optional(CONF_ACK_GENERAL_CALL, default=True): cv.boolean,
        cv.Optional(CONF_HW_SLAVE_RX, default=False): cv.boolean,
        cv.Optional(CONF_LOG_RAW_FRAMES, default=False): cv.boolean,
        cv.Optional(CONF_POLL_INTERVAL, default="60s"): cv.positive_time_period_milliseconds,
        cv.Optional(CONF_FAST_POLL_INTERVAL, default="15s"): cv.positive_time_period_milliseconds,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_sda_pin(config[CONF_SDA_PIN]))
    cg.add(var.set_scl_pin(config[CONF_SCL_PIN]))
    cg.add(var.set_own_address(config[CONF_OWN_ADDRESS]))
    cg.add(var.set_listen_only(config[CONF_LISTEN_ONLY]))
    cg.add(var.set_ack_general_call(config[CONF_ACK_GENERAL_CALL]))
    cg.add(var.set_hw_slave_rx(config[CONF_HW_SLAVE_RX]))
    cg.add(var.set_log_raw_frames(config[CONF_LOG_RAW_FRAMES]))
    cg.add(var.set_poll_interval_ms(config[CONF_POLL_INTERVAL]))
    cg.add(var.set_fast_poll_interval_ms(config[CONF_FAST_POLL_INTERVAL]))
