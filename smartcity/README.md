# Smart City Connected Waste Bin Pro (STM32F407 + FreeRTOS + OpenStreetMap)

This module extends the STM32F407 Discovery + GlobalLogic Starter Kit firmware into a full **Smart City Waste Operations Platform** combining 9-DoF motion sensing, non-volatile SPI Flash black-box forensics with STM32 Hardware CRC-32 verification, dual-sensor fire safety interlocks, hardware watchdog supervision, and a multi-bin OpenStreetMap Operations Center with TSP route optimization.

## Documentation Index

- **[System Architecture & FreeRTOS Task Design](docs/architecture.md)** — task table, priorities, queues, memory budget, I2C1/SPI1 bus arbitration, and fault tolerance
- **[Hardware & Wiring Guide](docs/hardware_guide.md)** — schematic-verified STM32F407 + Starter Kit Rev 1.1 pinout (`PCA9685`, `LSM9DS1`, `SST25VF016B`, `24AA02E48`, `DHT11`, `LM335Z`, `WH1602`, buttons, LEDs)
- **[MQTT Protocol & Telemetry Schema](docs/mqtt_protocol.md)** — all uplink/downlink topics, JSON formats, `hw_mask` bits, and remote commands

## Quick Start

### 1. Build the STM32F407 Firmware

```sh
cmake --preset debug
cmake --build --preset debug
```

Outputs `build/debug/embedded_workshop.{elf,hex,bin,map}` with zero compiler warnings.

### 2. Open the Smart City Waste Operations Center

Open `smartcity/map/index.html` directly in any browser (works on both `file://` and `http://`), or serve locally:

```sh
python3 -m http.server 8000 --directory smartcity/map
# Open http://localhost:8000
```

Features:
- **Zero-config Device Discovery**: Leave **STM32 Device ID** blank to auto-detect your board's 24-char hex ID as soon as it publishes, or enter it explicitly.
- **One-Click Fleet Demo**: Click **Fleet Demo** to explore 5 Chalmers campus bins, live TSP route optimization, 3.0 s Black-Box impact waveform forensics, and remote controls even without hardware connected (live STM32 MQTT data always overrides demo data).
- **One-Click Route Optimization**: Click **Optimize Route** to draw the Nearest-Neighbor + 2-Opt TSP tour connecting only bins needing service (`fill >= threshold` or active safety alert) and display distance & CO₂ saved.

### 3. Simulated GPS & Multi-Bin Fleet Tools (Python 3 stdlib-only)

```sh
# Publish a single bin location or stream NMEA / FakeGPS waypoints
python3 smartcity/gps_publisher.py --lat 57.68947 --lon 11.97393
python3 smartcity/gps_publisher.py --nmea smartcity/sample_fakegps.nmea --interval 1

# Publish invalid payloads to verify strict map rejection & error banner
python3 smartcity/gps_publisher.py --invalid missing_coords
python3 smartcity/gps_publisher.py --invalid out_of_range
python3 smartcity/gps_publisher.py --invalid bad_json
python3 smartcity/gps_publisher.py --invalid non_numeric

# Simulate a 5-bin Chalmers campus fleet (optionally including a virtual STM32 board)
python3 smartcity/fleet_simulator.py --virtual-board --cycles 5 --interval 4
```

### 4. Automated Unit Tests

```sh
python3 -m unittest discover -s smartcity -p "test_*.py" -v
node --test smartcity/map/validator.test.mjs smartcity/map/analytics.test.mjs
```
