"""Binary sensors for bresser_weather, bound to a transmitter ID like sensor.py."""

import esphome.codegen as cg
from esphome.components import binary_sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_BATTERY,
    DEVICE_CLASS_MOISTURE,
    ENTITY_CATEGORY_DIAGNOSTIC,
)

from . import (
    CONF_BRESSER_WEATHER_ID,
    CONF_SENSOR_ID,
    BresserField,
    BresserWeatherHub,
    sensor_id_validator,
)

CONF_BATTERY_LOW = "battery_low"
CONF_LEAK = "leak"

FIELDS = {
    # On = battery low (Home Assistant convention for device class "battery")
    CONF_BATTERY_LOW: (
        "FIELD_BATTERY_LOW",
        binary_sensor.binary_sensor_schema(
            device_class=DEVICE_CLASS_BATTERY,
            entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
        ),
    ),
    # On = water detected
    CONF_LEAK: (
        "FIELD_LEAK",
        binary_sensor.binary_sensor_schema(device_class=DEVICE_CLASS_MOISTURE),
    ),
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(CONF_BRESSER_WEATHER_ID): cv.use_id(BresserWeatherHub),
        cv.Required(CONF_SENSOR_ID): sensor_id_validator,
        **{cv.Optional(key): schema for key, (_, schema) in FIELDS.items()},
    }
)


async def to_code(config):
    hub = await cg.get_variable(config[CONF_BRESSER_WEATHER_ID])
    for key, (field_enum, _) in FIELDS.items():
        if key not in config:
            continue
        sens = await binary_sensor.new_binary_sensor(config[key])
        cg.add(
            hub.register_binary_sensor(
                config[CONF_SENSOR_ID], getattr(BresserField, field_enum), sens
            )
        )
