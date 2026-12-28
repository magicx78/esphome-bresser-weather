# esphome-bresser-weather

ESPHome external component that receives Bresser 868 MHz weather sensors
(5-in-1 / 6-in-1 / 7-in-1) over an SX1276 / RFM95W LoRa radio and exposes
them via the ESPHome native API to Home Assistant.

Built around a vendored, ESPHome-shimmed fork of
[matthias-bs/BresserWeatherSensorReceiver](https://github.com/matthias-bs/BresserWeatherSensorReceiver)
v0.44.1. Target hardware: LilyGO TTGO LoRa32 **T3 v1.6.1** (ESP32-PICO-D4
+ SX1276 @ 868 MHz).

## Hardware

- **Board**: LilyGO TTGO LoRa32 **T3 v1.6.1**, SX1276 variant (868 MHz EU).
  *The visually-identical SX1278 variant is 433 MHz and unsuitable for
  Bresser — verify the chip print before flashing.*
- **Sensor**: at least one Bresser 5-in-1 / 6-in-1 / 7-in-1 weather
  transmitter within ~30 m, batteries fresh.
- See [`docs/pinout-t3-v1.6.1.md`](docs/pinout-t3-v1.6.1.md) for the full pinout.

Other ESP32 + SX1276 boards work too — the component takes all radio pins
as YAML, no board macros required.

## Quick start

```bash
# 1. Install ESPHome
python -m venv .venv
.venv/bin/pip install esphome     # or .venv\Scripts\pip on Windows

# 2. Copy + fill in your secrets
cp secrets.example.yaml secrets.yaml
$EDITOR secrets.yaml

# 3. Discovery flash (sensor: block empty in example.yaml)
esphome run example.yaml --device /dev/ttyUSB0      # COM3 on Windows

# 4. Watch the log for: [D][bresser_weather] RX id=0x12345678 type=1 ...
# 5. Edit example.yaml: replace 0x12345678 with your discovered sensor_id
# 6. Re-flash, the entities appear in Home Assistant
```

## Using in your config

```yaml
esp32:
  board: esp32dev
  toolchain: esp-idf      # "platformio" is deprecated, removed in ESPHome 2027.2.0
  framework:
    type: arduino         # required by this component

external_components:
  - source: github://magicx78/esphome-bresser-weather
    components: [bresser_weather]

bresser_weather:
  id: bresser_hub
  sck_pin: 5
  miso_pin: 19
  mosi_pin: 27
  cs_pin: 18
  rst_pin: 23
  dio0_pin: 26
  dio1_pin: 33
  decoders: [5in1, 6in1, 7in1]

sensor:
  - platform: bresser_weather
    sensor_id: 0x12345678
    temperature: {name: "Garden Temperature"}
    humidity: {name: "Garden Humidity"}
    # ... see example.yaml for the full field list

binary_sensor:
  - platform: bresser_weather
    sensor_id: 0x12345678
    battery_low: {name: "Bresser Battery Low"}
```

## Available fields

Which sensor provides which field is listed in [`docs/protocols.md`](docs/protocols.md).

Each `sensor:` block exposes the following optional fields. Omit fields
your sensor doesn't transmit.

| Field | Unit | Notes |
|---|---|---|
| `temperature` | °C | always present on weather sensors |
| `humidity` | % | weather sensors |
| `wind_speed` | m/s | average wind speed |
| `wind_gust` | m/s | |
| `wind_direction` | ° | |
| `rain` | mm | accumulated total since sensor power-on |
| `uv` | UV index | 7-in-1 with UV sensor |
| `light` | lx | 7-in-1 with light sensor |
| `rssi` | dBm | signal strength while the message is on air (diagnostic) |
| `battery_ok` | 0/1 | battery flag (diagnostic); prefer `battery_low` below |
| `globe_temperature` | °C | 8-in-1 |
| `soil_moisture` | % | soil sensors |
| `pm_1_0`, `pm_2_5`, `pm_10_0` | µg/m³ | air quality sensor PM |
| `co2` | ppm | CO2 sensor |
| `formaldehyde`, `voc_level` | ppb, 1-5 | HCHO/VOC sensor, 5 = very good air |
| `lightning_count`, `lightning_distance` | –, km | lightning sensor |

As `binary_sensor:`

| Field | Notes |
|---|---|
| `battery_low` | on = transmitter reports a weak battery |
| `leak` | on = water detected (leakage sensor) |

Values outside of the sensors' measuring range are ignored. After `timeout`
without reception, all values except `rain`, `battery_ok` and `battery_low`
become unknown.

## Full 20-entity reference config

[`reference.yaml`](reference.yaml) ships a complete setup that adds on top
of the raw fields:

- **5 comfort indices** (dewpoint, windchill, heat index, humidex, feels-like)
  computed inline with meteo-standard formulas
- **2 wind helpers**: Beaufort scale, compass-text direction (N/NNO/NO/…)
- **4 rainfall windows**: last 1 h and 24 h (sliding, 10 min resolution), today,
  yesterday — backed by persistent `globals:` so they survive reboots
- **SSD1306 OLED display** layout for the T3 v1.6.1's on-board 128×64 panel

## Configuration reference

### `bresser_weather:` (hub, required)

| Key | Type | Default | Description |
|---|---|---|---|
| `id` | id | — | required hub id |
| `sck_pin` | int | — | SX1276 SPI clock pin |
| `miso_pin` | int | — | SX1276 SPI MISO pin |
| `mosi_pin` | int | — | SX1276 SPI MOSI pin |
| `cs_pin` | int | — | SX1276 chip-select pin |
| `rst_pin` | int | — | SX1276 reset pin |
| `dio0_pin` | int | — | SX1276 DIO0 (RX-done IRQ) |
| `dio1_pin` | int | — | SX1276 DIO1 (FIFO level, RadioLib needs it) |
| `decoders` | list | all | `5in1`, `6in1`, `7in1`, `lightning`, `leakage`; all are received at the same time |
| `max_sensors` | int | 8 | size of the receive table |
| `timeout` | time | `30min` | values become unknown after this time without reception, `never` disables it |
| `extra_protocols` | list | none | sensors of other brands: `fineoffset` (Ecowitt), `lacrosse_tx29`, `lacrosse_tx35`; the radio takes turns, see [`docs/protocols.md`](docs/protocols.md) |
| `extra_listen_time` | time | `8s` | how long to listen to the other brands at a time |

### `sensor:` (per physical sensor)

| Key | Description |
|---|---|
| `sensor_id` | 32-bit hex ID printed on each frame, e.g. `0x12345678` |
| any field name above | sensor schema (name, id, filters, etc.) |

## Troubleshooting

- **`Radio init failed, code=-2`** — SX1276 not responding. Verify chip
  variant (SX1276 vs SX1278) and that pin numbers in YAML match
  [`docs/pinout-t3-v1.6.1.md`](docs/pinout-t3-v1.6.1.md).
- **`Radio init OK` but no `RX id=` lines** — radio works, no sensor in
  range. Check sensor batteries, move sensor closer (<30 m), wait 5 min.
- **Values are "unknown"** — nothing was received for `timeout`. Check the
  batteries (`battery_low`) and the distance. If no valid frame arrives at all
  for 10 minutes, the radio is re-initialized automatically.
- **RSSI consistently below -110 dBm** — antenna is the limit; the T3
  v1.6.1 comes with a tiny rubber-duck. An external 868 MHz antenna or
  even a quarter-wave wire on the SMA connector typically gains 10-15 dB.
- **Sensor IDs change after battery swap** — by design; Bresser
  transmitters re-roll the ID on power-up. Re-run the discovery flash
  and update your `sensor_id` values.

See also [`docs/finding-sensor-ids.md`](docs/finding-sensor-ids.md).

## How it's wired together

```
ESPHome 2026.x
  └── components/bresser_weather/         ← ESPHome external component
      │   bresser_weather.{h,cpp}         ← glue around WeatherSensor
      │   __init__.py, sensor.py,
      │   binary_sensor.py                ← codegen, schema
      │
      └── (local library)
          BresserWeatherSensorReceiver/   ← vendored PIO library
              library.json
              src/WeatherSensor.{h,cpp}   ← upstream demodulator + decoders
              src/WeatherSensorCfg.h      ← ESPHome shim: pins via -D flags
              src/RainGauge, Lightning, … ← upstream helpers
              + dependencies: RadioLib 8.0.0, ArduinoJson 7.4.3,
                Preferences, SPI
```

With `toolchain: esp-idf`, `__init__.py` registers the vendored library through
a `file://` URL. With the deprecated `toolchain: platformio` it uses
`lib_extra_dirs` and `lib_ldf_mode: chain+`; values you set yourself under
`esphome: platformio_options:` are kept.

## Tests

`tests/run.sh` builds the real decoder and component code on a PC (only a C++
compiler needed) and feeds recorded and generated frames through it.

## Upgrading

- Entity names and IDs stay the same. `wind_direction`, `rain`, `rssi` and
  `battery_ok` got proper Home Assistant classes; Home Assistant may ask once to
  adjust the statistics of the wind direction.
- RSSI values will be noticeably higher than before: earlier versions measured
  the noise after the message instead of the message itself.
- If you copied `reference.yaml`, also take over the new rain and `interval:`
  sections. The old "24h" and "1h" values were not sliding windows.

## Credits

- Demodulation + decoders: [matthias-bs/BresserWeatherSensorReceiver](https://github.com/matthias-bs/BresserWeatherSensorReceiver) (MIT)
- Radio driver: [jgromes/RadioLib](https://github.com/jgromes/RadioLib)
- Comfort-index formulas: NWS / NOAA standard

## License

- ESPHome component glue, example YAMLs, docs: BSD-2-Clause — see [LICENSE](LICENSE).
- Vendored library at [`BresserWeatherSensorReceiver/`](BresserWeatherSensorReceiver):
  MIT, by Matthias Prinke — see [`BresserWeatherSensorReceiver/LICENSE`](BresserWeatherSensorReceiver/LICENSE).
