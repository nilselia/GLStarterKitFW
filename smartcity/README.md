# Smart City Object Map (MQTT + Simulated GPS + OpenStreetMap)

This module extends the STM32F407 Starter Kit project with a Smart City application that tracks a city object's simulated GPS location over MQTT and displays it on an OpenStreetMap-based map.

## 1. Object Definition & MQTT Specification

Default object (stored in `object_spec.json`):

| Field | Value |
|---|---|
| `id` | `bin-001` |
| `type` | `waste_bin` |
| `name` | `Chalmers Trash Can` |

### Topic

```text
smartcity/objects/<object-id>/location
```

Default topic: `smartcity/objects/bin-001/location`

### Payload (JSON)

```json
{"id":"bin-001","type":"waste_bin","name":"Chalmers Trash Can","latitude":57.68947,"longitude":11.97393}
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

## 6. STM32F407 Hardware Expansion (Green Board PWM Header: LEDs + SG90 Lid Servo)

The firmware includes a Smart Waste Bin controller (`FillSensor` + `FillLevelPublisher`) that uses the green Starter Kit board's full-height **16-channel `PWM` header** (`PCA9685PW` on `I2C1` `0x40`, enabled via `PB7` LOW). Every pin on the `PWM` row has a built-in **220 Ohm** series resistor, so Elegoo LEDs and an SG90 micro servo plug in directly using Female Dupont wires.

### Wiring (Green Board 3-Row `PWM` / `+5VO` / `GND` Header)

| Elegoo Component | Wire / Leg | Green Board Header Pin |
|---|---|---|
| **Green LED** (OK, `< 80%`) | Long leg (`+`) / Short leg (`-`) | `PWM` ch 0 (pin 1) / `GND` (pin 1) |
| **Red LED** (FULL, `>= 80%`) | Long leg (`+`) / Short leg (`-`) | `PWM` ch 1 (pin 2) / `GND` (pin 2) |
| **SG90 Micro Servo** (Lid Lock) | Orange (signal) / Red (`5V`) / Brown (`GND`) | `PWM` ch 2 (pin 3) / `+5VO` (pin 3) / `GND` (pin 3) |

The onboard Discovery red LED (`LD5` on `PD14`) also turns on when the bin is `>= 80%` full.

### Controls, LCD & MQTT Topic

- **`SW5`** increases bin fill level by `+10%`; **`SW4`** decreases it by `-10%` (starts at `20%`).
- **`SW1` / `SW3`** cycles the WH1602 LCD to the **`Bin Fill %`** screen (`<percent> OK` or `<percent> FULL`).
- At `>= 80%`: Green LED turns OFF, Red LED + onboard `LD5` turn ON, and the SG90 servo rotates to `90 deg` (lid locked).
- Publishes whole-percent fill level to `SBC/<Device ID>/fill_level` over MQTT.
- Subscribes to `smartcity/objects/bin-001/command` over MQTT: clicking **Empty & Unlock Bin** in the map UI (or publishing `{"action":"empty"}` / `empty` / `unlock`) remotely resets the bin to `0%`, turns the green LED back ON, unlocks the SG90 lid servo (`0 deg`), updates the LCD, and publishes `0` back to the map.
- Automatically publishes its own simulated GPS location to `smartcity/objects/bin-001/location` every 10 seconds (`LocationPublisher`), so the marker appears on OpenStreetMap without running a separate Python script (you can still use `gps_publisher.py` to test moving the bin or invalid payloads).
- Enter your board's 24-char hex **Device ID** in the map UI to see the live fill level and color-coded marker (green = OK, red = FULL).

