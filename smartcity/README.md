# Smart City Object Map (MQTT + Simulated GPS + OpenStreetMap)

This module extends the STM32F407 Starter Kit project with a Smart City application that tracks a city object's simulated GPS location over MQTT and displays it on an OpenStreetMap-based map.

## 1. Object Definition & MQTT Specification

Default object (stored in `object_spec.json`):

| Field | Value |
|---|---|
| `id` | `bin-001` |
| `type` | `waste_bin` |
| `name` | `Central Park Bin` |

### Topic

```text
smartcity/objects/<object-id>/location
```

Default topic: `smartcity/objects/bin-001/location`

### Payload (JSON)

```json
{"id":"bin-001","type":"waste_bin","name":"Central Park Bin","latitude":52.5200,"longitude":13.4050}
```

Required fields:
- `id` (non-empty string)
- `type` (non-empty string)
- `name` (non-empty string)
- `latitude` (finite number in `[-90, 90]`)
- `longitude` (finite number in `[-180, 180]`)

## 2. Broker Configuration

By default, both the STM32F407 firmware (`include/settings.hpp`) and this Smart City app use the public Mosquitto test broker:

- **MQTT over TCP** (STM32 firmware & `gps_publisher.py`): `test.mosquitto.org:1883`
- **MQTT over WebSockets** (browser map app): `wss://test.mosquitto.org:8081`

> **Note:** `test.mosquitto.org` is a public broker—do not publish sensitive data. If the public broker is unreachable, you can run a local Mosquitto broker with TCP `1883` and WebSockets `9001` enabled, then pass `--broker 127.0.0.1` to `gps_publisher.py` and enter `ws://127.0.0.1:9001` in the map UI.

## 3. Running the OpenStreetMap View

Open `smartcity/map/index.html` directly in any modern browser, or serve the folder locally:

```sh
python3 -m http.server 8000 --directory smartcity/map
# Then open http://localhost:8000
```

The map renders OpenStreetMap data via **OpenFreeMap** (no API key required, works on both `file://` and `http://localhost`).

1. Confirm **Broker WS URL** (`wss://test.mosquitto.org:8081`) and **Object ID** (`bin-001`).
2. *(Optional)* Enter your STM32F407 board's 24-character hex **Device ID** to overlay live temperature, humidity, and green LED telemetry (`SBC/<Device ID>/#`) inside the map marker popup.
3. Click **Connect**. Until a valid location arrives, the banner displays a waiting message and no marker is placed.

## 4. Running the Simulated GPS Publisher

`smartcity/gps_publisher.py` uses only the Python 3 standard library (no `pip install` needed).

### Publish a single location

```sh
python3 smartcity/gps_publisher.py --lat 52.5200 --lon 13.4050
```

### Move the marker to a new location

```sh
python3 smartcity/gps_publisher.py --lat 52.5245 --lon 13.4105
```

### Stream simulated GPS waypoints

```sh
python3 smartcity/gps_publisher.py --simulate --interval 2
```

### Feed coordinates from FakeGPS (NMEA `$GPGGA`/`$GPRMC` or `lat,lon` lines)

```sh
python3 smartcity/gps_publisher.py --nmea smartcity/sample_fakegps.nmea --interval 1
# or pipe directly from stdin:
echo "57.6897,11.9742" | python3 smartcity/gps_publisher.py --stdin
```

### Publish directly with `mosquitto_pub` (alternative)

```sh
mosquitto_pub -h test.mosquitto.org -p 1883 \
  -t "smartcity/objects/bin-001/location" \
  -m '{"id":"bin-001","type":"waste_bin","name":"Central Park Bin","latitude":52.5200,"longitude":13.4050}'
```

## 5. Testing Invalid Payloads & Acceptance Criteria

Run the built-in invalid-payload tests while watching the map:

```sh
python3 smartcity/gps_publisher.py --invalid missing_coords
python3 smartcity/gps_publisher.py --invalid out_of_range
python3 smartcity/gps_publisher.py --invalid bad_json
python3 smartcity/gps_publisher.py --invalid non_numeric
```

Expected results:
1. Before any message arrives, the banner states that no location data has been received yet, and no marker is shown.
2. Publishing valid coordinates places the marker at that exact location with a popup identifying `Central Park Bin` (`bin-001`, `waste_bin`).
3. Publishing new valid coordinates moves the marker and pans the map.
4. Publishing any invalid payload displays a red error banner explaining why it was rejected and never places or moves a misleading marker.
5. Automated unit tests can be run locally without hardware:

```sh
python3 -m unittest discover -s smartcity -p "test_*.py"
node --test smartcity/map/validator.test.mjs
```

## 6. STM32F407 Hardware Expansion (Potentiometer + Green/Red LEDs)

The firmware includes a Smart Waste Bin fill-level sensor (`FillSensor`) and MQTT publisher (`FillLevelPublisher`) using a 10 kOhm potentiometer and two LEDs (for example from an Elegoo UNO R3 Starter Kit).

### Wiring (STM32F407-DISC1 Headers `P1` / `P2`)

> **Important:** Power the potentiometer from **`3V`** only—**never `5V`**, because STM32F407 ADC inputs are not 5 V tolerant in analog mode.

| Component | Pin / Leg | STM32F407 Pin | Discovery Header |
|---|---|---|---|
| 10 kOhm Potentiometer | Outer pin 1 | `3V` | `P2` pin 5 or 6 |
| 10 kOhm Potentiometer | Outer pin 2 | `GND` | `P1`/`P2` pin 1 or 2 |
| 10 kOhm Potentiometer | Middle (wiper) | `PA3` (`ADC1_IN3`) | `P1` pin 13 |
| Green LED (OK, `< 80%`) | Anode (`+`) via `220 Ohm` resistor | `PB14` | `P1` pin 38 |
| Red LED (FULL, `>= 80%`) | Anode (`+`) via `220 Ohm` resistor | `PB15` | `P1` pin 39 |
| Both LEDs | Cathodes (`-`) | `GND` | `P1`/`P2` GND |

The onboard red LED (`LD5` on `PD14`) also turns on when the bin is `>= 80%` full.

### Firmware Behavior & MQTT Topic

- Samples `PA3` (`ADC1_IN3`) every `250 ms` (8-sample average) -> `0..100 %`.
- Updates `PB14` (green) and `PB15` + `PD14` (red) immediately at the `80 %` threshold.
- Adds a **Bin Fill** screen to the WH1602 LCD (cycle with `SW1` / `SW3`) showing `<percent> OK` or `<percent> FULL`.
- Publishes whole-percent fill level to `SBC/<Device ID>/fill_level` on change (`>= 2 %`).
- Enter your board's 24-char hex **Device ID** in the map UI to see the live fill level and color-coded marker (green = OK, red = FULL).

