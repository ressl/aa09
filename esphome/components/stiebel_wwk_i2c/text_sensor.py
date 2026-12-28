import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import ENTITY_CATEGORY_DIAGNOSTIC

from esphome.components import text_sensor

from . import CONF_STIEBEL_WWK_ID, StiebelWWKI2CComponent

DEPENDENCIES = ["stiebel_wwk_i2c"]

CONF_OPERATION_MODE = "operation_mode"
CONF_ROTARY_KNOB = "rotary_knob"
CONF_LED_STATUS = "led_status"
CONF_LAST_ERROR = "last_error"
CONF_ERROR_HISTORY = "error_history"
CONF_RTC_TIME = "rtc_time"
CONF_FIRMWARE_VERSION = "firmware_version"
CONF_SG_READY_STAGE = "sg_ready_stage"
CONF_HYGIENE_REASON = "hygiene_reason"
CONF_WEEKLY_SCHEDULE = "weekly_schedule"
CONF_HOLIDAY_WINDOW = "holiday_window"
CONF_PANEL_VERSION = "panel_version"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_STIEBEL_WWK_ID): cv.use_id(StiebelWWKI2CComponent),
        cv.Optional(CONF_OPERATION_MODE): text_sensor.text_sensor_schema(
            icon="mdi:state-machine",
        ),
        cv.Optional(CONF_ROTARY_KNOB): text_sensor.text_sensor_schema(
            icon="mdi:knob",
        ),
        cv.Optional(CONF_LED_STATUS): text_sensor.text_sensor_schema(
            icon="mdi:led-on",
        ),
        cv.Optional(CONF_LAST_ERROR): text_sensor.text_sensor_schema(
            icon="mdi:alert-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_ERROR_HISTORY): text_sensor.text_sensor_schema(
            icon="mdi:format-list-bulleted",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_RTC_TIME): text_sensor.text_sensor_schema(
            icon="mdi:clock-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_FIRMWARE_VERSION): text_sensor.text_sensor_schema(
            icon="mdi:chip",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_SG_READY_STAGE): text_sensor.text_sensor_schema(
            icon="mdi:solar-power",
        ),
        cv.Optional(CONF_HYGIENE_REASON): text_sensor.text_sensor_schema(
            icon="mdi:shield-check-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_WEEKLY_SCHEDULE): text_sensor.text_sensor_schema(
            icon="mdi:calendar-clock",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_HOLIDAY_WINDOW): text_sensor.text_sensor_schema(
            icon="mdi:beach",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
        cv.Optional(CONF_PANEL_VERSION): text_sensor.text_sensor_schema(
            icon="mdi:information-outline",
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_STIEBEL_WWK_ID])

    for key, setter in [
        (CONF_OPERATION_MODE, "set_operation_mode_text_sensor"),
        (CONF_ROTARY_KNOB, "set_rotary_knob_text_sensor"),
        (CONF_LED_STATUS, "set_led_status_text_sensor"),
        (CONF_LAST_ERROR, "set_last_error_text_sensor"),
        (CONF_ERROR_HISTORY, "set_error_history_text_sensor"),
        (CONF_RTC_TIME, "set_rtc_time_text_sensor"),
        (CONF_FIRMWARE_VERSION, "set_firmware_version_text_sensor"),
        (CONF_SG_READY_STAGE, "set_sg_ready_stage_text_sensor"),
        (CONF_HYGIENE_REASON, "set_hygiene_reason_text_sensor"),
        (CONF_WEEKLY_SCHEDULE, "set_weekly_schedule_text_sensor"),
        (CONF_HOLIDAY_WINDOW, "set_holiday_window_text_sensor"),
        (CONF_PANEL_VERSION, "set_panel_version_text_sensor"),
    ]:
        if key in config:
            sens = await text_sensor.new_text_sensor(config[key])
            cg.add(getattr(hub, setter)(sens))
