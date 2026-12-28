"""ESPHome external component for Bresser 868 MHz weather sensors.

Wraps the vendored BresserWeatherSensorReceiver library (lives at the
repo root as a proper PlatformIO library) for SX1276/RFM95W radios on
LilyGO TTGO LoRa32 T3 v1.6.1 and similar ESP32 boards.
"""

from pathlib import Path

from esphome import pins
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import CONF_ID

CODEOWNERS = ["@magicx78"]
DEPENDENCIES = ["esp32"]
MULTI_CONF = False

# Resolve the vendored library directory. __file__ is
# <repo>/components/bresser_weather/__init__.py — the library lives two
# levels up at <repo>/BresserWeatherSensorReceiver/. Works for both
# `source: components` (local checkout) and `source: github://...`
# (ESPHome clones the whole repo into its external_components cache).
_THIS_FILE = Path(__file__).resolve()
_LIB_DIR = _THIS_FILE.parent.parent.parent / "BresserWeatherSensorReceiver"

bresser_weather_ns = cg.esphome_ns.namespace("bresser_weather")
BresserWeatherHub = bresser_weather_ns.class_("BresserWeatherHub", cg.Component)
BresserField = bresser_weather_ns.enum("BresserField")

CONF_SCK_PIN = "sck_pin"
CONF_MISO_PIN = "miso_pin"
CONF_MOSI_PIN = "mosi_pin"
CONF_CS_PIN = "cs_pin"
CONF_RST_PIN = "rst_pin"
CONF_DIO0_PIN = "dio0_pin"
CONF_DIO1_PIN = "dio1_pin"
CONF_DECODERS = "decoders"
CONF_MAX_SENSORS = "max_sensors"
CONF_EXTRA_PROTOCOLS = "extra_protocols"
CONF_EXTRA_LISTEN_TIME = "extra_listen_time"

DECODER_FLAGS = {
    "5in1": "BRESSER_5_IN_1",
    "6in1": "BRESSER_6_IN_1",
    "7in1": "BRESSER_7_IN_1",
    "lightning": "BRESSER_LIGHTNING",
    "leakage": "BRESSER_LEAKAGE",
}

# Non-Bresser sensors with a different bit rate. The radio can only listen to
# one bit rate at a time, so enabling these makes it alternate.
# Values match ExtraProtocol in extra_protocols.h.
EXTRA_PROTOCOLS = {
    "fineoffset": 1 << 0,
    "lacrosse_tx29": 1 << 1,
    "lacrosse_tx35": 1 << 2,
}

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(BresserWeatherHub),
        cv.Required(CONF_SCK_PIN): pins.internal_gpio_output_pin_number,
        cv.Required(CONF_MISO_PIN): pins.internal_gpio_input_pin_number,
        cv.Required(CONF_MOSI_PIN): pins.internal_gpio_output_pin_number,
        cv.Required(CONF_CS_PIN): pins.internal_gpio_output_pin_number,
        cv.Required(CONF_RST_PIN): pins.internal_gpio_output_pin_number,
        cv.Required(CONF_DIO0_PIN): pins.internal_gpio_input_pin_number,
        cv.Required(CONF_DIO1_PIN): pins.internal_gpio_input_pin_number,
        cv.Optional(CONF_DECODERS, default=list(DECODER_FLAGS.keys())): cv.ensure_list(
            cv.one_of(*DECODER_FLAGS.keys(), lower=True)
        ),
        cv.Optional(CONF_MAX_SENSORS, default=8): cv.int_range(min=1, max=32),
        cv.Optional(CONF_EXTRA_PROTOCOLS, default=[]): cv.ensure_list(
            cv.one_of(*EXTRA_PROTOCOLS, lower=True)
        ),
        cv.Optional(CONF_EXTRA_LISTEN_TIME, default="8s"): cv.All(
            cv.positive_time_period_milliseconds,
            cv.Range(
                min=cv.TimePeriod(seconds=1),
                max=cv.TimePeriod(seconds=60),
            ),
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)

    cg.add(var.set_sck_pin(config[CONF_SCK_PIN]))
    cg.add(var.set_miso_pin(config[CONF_MISO_PIN]))
    cg.add(var.set_mosi_pin(config[CONF_MOSI_PIN]))
    cg.add(var.set_cs_pin(config[CONF_CS_PIN]))

    extra_mask = 0
    for protocol in config[CONF_EXTRA_PROTOCOLS]:
        extra_mask |= EXTRA_PROTOCOLS[protocol]
    cg.add(var.set_extra_protocols(extra_mask))
    cg.add(var.set_extra_listen_time(config[CONF_EXTRA_LISTEN_TIME]))

    cg.add_build_flag(f"-DPIN_RECEIVER_CS={config[CONF_CS_PIN]}")
    cg.add_build_flag(f"-DPIN_RECEIVER_IRQ={config[CONF_DIO0_PIN]}")
    cg.add_build_flag(f"-DPIN_RECEIVER_GPIO={config[CONF_DIO1_PIN]}")
    cg.add_build_flag(f"-DPIN_RECEIVER_RST={config[CONF_RST_PIN]}")
    cg.add_build_flag("-DUSE_SX1276")
    cg.add_build_flag(f"-DMAX_SENSORS_DEFAULT={config[CONF_MAX_SENSORS]}")
    for decoder in config[CONF_DECODERS]:
        cg.add_build_flag(f"-D{DECODER_FLAGS[decoder]}")

    # Lightning/RainGauge inline setUpdateRate() references members that
    # only exist when the *_USE_PREFS flag is set — make NVS persistence the
    # default rather than carrying a separate header patch.
    cg.add_build_flag("-DLIGHTNING_USE_PREFS")
    cg.add_build_flag("-DRAINGAUGE_USE_PREFS")

    # Make the vendored BresserWeatherSensorReceiver library discoverable
    # by PlatformIO. lib_extra_dirs (rather than a file:// URL on lib_deps)
    # sidesteps PIO's broken Windows file-URI parser.
    cg.add_platformio_option("lib_extra_dirs", str(_LIB_DIR.parent.resolve()))
    cg.add_library("BresserWeatherSensorReceiver", None)

    # PIO auto-resolves library.json dependencies only for libs fetched from
    # the registry or git, not for libs discovered via lib_extra_dirs — so we
    # mirror the deps here. library.json keeps them documented for humans.
    cg.add_library("RadioLib", "7.6.0")
    cg.add_library("bblanchon/ArduinoJson", "7.2.0")
    # Preferences and SPI are bundled with the arduino-esp32 framework
    # (no separate PIO lib_deps entry needed).

    # chain+ makes PIO also scan project-level lib_deps when resolving
    # transitive includes from our local lib's .cpp files. Without this,
    # BresserWeatherSensorReceiver/src/WeatherSensorConfig.cpp can't find
    # <ArduinoJson.h> even though the library is installed.
    cg.add_platformio_option("lib_ldf_mode", "chain+")
