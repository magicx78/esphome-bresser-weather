# Supported radio protocols

## Bresser: received at the same time

All Bresser sensors share one modulation (868.3 MHz FSK, 8.21 kbps), so every
enabled decoder sees every packet. Nothing is lost by enabling all of them,
which is the default.

| `decoders` | Sensors | Fields besides `rssi` and `battery_ok` |
|---|---|---|
| `5in1` | 5-in-1 stations, professional rain gauge | `temperature`, `humidity`, `wind_*`, `rain` |
| `6in1` | 6-in-1 and newer 5-in-1 stations | as above plus `uv` |
| | Thermo-/hygrometer, pool thermometer | `temperature`, `humidity` |
| | Soil sensor | `temperature`, `soil_moisture` |
| `7in1` | 7-in-1, 3-in-1 and 8-in-1 stations | weather fields, `light`, `uv`, `globe_temperature` (8-in-1) |
| | Air quality PM | `pm_1_0`, `pm_2_5`, `pm_10_0` |
| | CO2 | `co2` |
| | HCHO/VOC | `formaldehyde`, `voc_level` (1 = bad, 5 = very good) |
| `lightning` | Lightning sensor | `lightning_count`, `lightning_distance` |
| `leakage` | Water leakage sensor | `leak` (`binary_sensor:`) |

## Other brands: received in turns

These sensors also transmit near 868.3 MHz but at another bit rate. The SX1276
has one demodulator and can only listen at one bit rate at a time, so the
component switches back and forth. This is off by default:

```yaml
bresser_weather:
  # ...
  extra_protocols: [fineoffset, lacrosse_tx29]
  extra_listen_time: 8s   # default
```

| `extra_protocols` | Sensors | `sensor_id` |
|---|---|---|
| `fineoffset` | Ecowitt / Fine Offset / Froggit WH65, WS69 | `0x240000II` |
| | WH31 thermo-/hygrometer | `0x30000CII` (C = channel 1-8) |
| | WH40 rain gauge | `0x400IIIII` |
| | WH51 soil moisture | `0x51IIIIII` |
| | WS80, WS90 stations | `0x80IIIIII`, `0x90IIIIII` |
| `lacrosse_tx29` | LaCrosse IT+ / TFA TX29 family | `0x290000II` |
| `lacrosse_tx35` | LaCrosse IT+ / TFA TX35 family | `0x350000II` |

The log prints the complete ID, as for Bresser sensors.

How the time is shared:

- After every second Bresser packet the radio listens to the other protocols
  for `extra_listen_time`, then returns. Bresser stations transmit about every
  12 seconds, so with one station and the default time the gap falls between
  two packets.
- With several Bresser sensors, some packets are missed. Each sensor still gets
  through regularly.
- If fewer than two Bresser packets arrive within 30 seconds, it switches anyway.
- The other sensors are heard for roughly a third of the time, so expect them
  to update less often than on their own base station.
- `lacrosse_tx35` needs a third bit rate and takes turns with the other two.

Limits:

- The WH24 uses the same format as the WH65 with different wind and rain
  factors. It is decoded as a WH65, so its wind and rain values are wrong.
- These messages last only a few milliseconds, so `rssi` is often missing or
  close to the noise floor.
- 433 MHz sensors cannot be received with an 868 MHz board.

The decoders are tested against captures published by the
[rtl_433](https://github.com/merbanan/rtl_433) project, not against real
Ecowitt or LaCrosse hardware.
