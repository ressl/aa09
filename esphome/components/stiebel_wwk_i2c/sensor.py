import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import (
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_HOUR,
)

from esphome.components import sensor

from . import (
    CONF_BANK,
    CONF_FAST_POLL,
    CONF_POLL,
    CONF_POLL_ONCE,
    CONF_REGISTER,
    CONF_SCALE,
    CONF_SIGNED,
    CONF_STIEBEL_WWK_ID,
    StiebelWWKI2CComponent,
    validate_bank,
)

DEPENDENCIES = ["stiebel_wwk_i2c"]

CONF_REGISTERS = "registers"
CONF_COMPRESSOR_HOURS = "compressor_hours"
CONF_HEATER_HOURS = "heater_hours"
CONF_FAN_HOURS = "fan_hours"
CONF_RX_FRAMES = "rx_frames"
CONF_CRC_ERRORS = "crc_errors"
CONF_TX_FRAMES = "tx_frames"
CONF_TX_RETRIES = "tx_retries"
CONF_RX_WATCHDOG_RESETS = "rx_watchdog_resets"
CONF_RX_OVERFLOWS = "rx_overflows"
CONF_TX_ARB_LOST = "tx_arb_lost"
CONF_TX_NACKS = "tx_nacks"
CONF_TX_DROPPED = "tx_dropped"

REGISTER_SENSOR_SCHEMA = sensor.sensor_schema().extend(
    {
        cv.Required(CONF_REGISTER): cv.hex_uint16_t,
        cv.Optional(CONF_BANK, default="E"): validate_bank,
        cv.Optional(CONF_SIGNED, default=False): cv.boolean,
        cv.Optional(CONF_SCALE, default=1.0): cv.float_,
        cv.Optional(CONF_POLL, default=False): cv.boolean,
        cv.Optional(CONF_POLL_ONCE, default=False): cv.boolean,
        cv.Optional(CONF_FAST_POLL, default=False): cv.boolean,
    }
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_STIEBEL_WWK_ID): cv.use_id(StiebelWWKI2CComponent),
        cv.Optional(CONF_REGISTERS, default=[]): cv.ensure_list(REGISTER_SENSOR_SCHEMA),
        cv.Optional(CONF_COMPRESSOR_HOURS): sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            icon="mdi:heat-pump-outline",
        ),
        cv.Optional(CONF_HEATER_HOURS): sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            icon="mdi:heating-coil",
        ),
        cv.Optional(CONF_FAN_HOURS): sensor.sensor_schema(
            unit_of_measurement=UNIT_HOUR,
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            icon="mdi:fan",
        ),
        cv.Optional(CONF_RX_FRAMES): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:counter",
        ),
        cv.Optional(CONF_CRC_ERRORS): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:alert-circle-outline",
        ),
        cv.Optional(CONF_TX_FRAMES): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:send-check-outline",
        ),
        cv.Optional(CONF_TX_RETRIES): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:refresh",
        ),
        cv.Optional(CONF_RX_WATCHDOG_RESETS): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:timer-alert-outline",
        ),
        cv.Optional(CONF_RX_OVERFLOWS): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:tray-alert",
        ),
        cv.Optional(CONF_TX_ARB_LOST): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:swap-horizontal-bold",
        ),
        cv.Optional(CONF_TX_NACKS): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:close-network-outline",
        ),
        cv.Optional(CONF_TX_DROPPED): sensor.sensor_schema(
            accuracy_decimals=0,
            state_class=STATE_CLASS_TOTAL_INCREASING,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
            icon="mdi:delete-alert-outline",
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_STIEBEL_WWK_ID])

    for entry in config[CONF_REGISTERS]:
        sens = await sensor.new_sensor(entry)
        cg.add(
            hub.add_register_sensor(
                sens,
                entry[CONF_BANK],
                entry[CONF_REGISTER],
                entry[CONF_SIGNED],
                entry[CONF_SCALE],
                entry[CONF_POLL],
                entry[CONF_FAST_POLL],
                entry[CONF_POLL_ONCE],
            )
        )

    for key, setter in [
        (CONF_COMPRESSOR_HOURS, "set_compressor_hours_sensor"),
        (CONF_HEATER_HOURS, "set_heater_hours_sensor"),
        (CONF_FAN_HOURS, "set_fan_hours_sensor"),
        (CONF_RX_FRAMES, "set_rx_frames_sensor"),
        (CONF_CRC_ERRORS, "set_crc_errors_sensor"),
        (CONF_TX_FRAMES, "set_tx_frames_sensor"),
        (CONF_TX_RETRIES, "set_tx_retries_sensor"),
        (CONF_RX_WATCHDOG_RESETS, "set_rx_watchdog_resets_sensor"),
        (CONF_RX_OVERFLOWS, "set_rx_overflows_sensor"),
        (CONF_TX_ARB_LOST, "set_tx_arb_lost_sensor"),
        (CONF_TX_NACKS, "set_tx_nacks_sensor"),
        (CONF_TX_DROPPED, "set_tx_dropped_sensor"),
    ]:
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(getattr(hub, setter)(sens))
