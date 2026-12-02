# MQTT Protocol & Telemetry Specification

Default broker: `test.mosquitto.org` (TCP `1883` for STM32 & Python tools, WSS `8081` for Web Operations Center). All messages use MQTT 3.1.1 QoS 0.

## 1. Uplink Topics (STM32 -> Broker -> Dashboard)

| Topic | Cadence | Format / Example |
|---|---|---|
| `smartcity/objects/bin-001/location` | 10 s heartbeat | `{"id":"bin-001","type":"waste_bin","name":"Chalmers Trash Can","latitude":57.68947,"longitude":11.97393}` |
| `SBC/<DeviceID>/fill_level` | Immediate on change + 10 s heartbeat | `80` (whole percent `0..100`) |
| `SBC/<DeviceID>/temperature` | On ≥ 0.1 °C change + 10 s heartbeat | `22.6` (°C from DHT11) |
| `SBC/<DeviceID>/humidity` | On ≥ 1% change + 10 s heartbeat | `45` (% RH from DHT11) |
| `SBC/<DeviceID>/leds/green` | On SW2 toggle + 10 s heartbeat | `1` or `0` |
| `SBC/<DeviceID>/status` | Immediate on state/alert change + 5 s | `{"fill":80,"threshold":80,"lid_locked":1,"lock_mode":"auto","collections":5,"fire":0,"tipped":0,"shock":0,"tamper":0,"flash_crc_ok":1,"incidents":2,"analog_temp":22.8}` |
| `SBC/<DeviceID>/motion` | 2 s cadence | `{"ready":1,"mag":1,"cal":1,"ax":0.01,"ay":-0.02,"az":1.00,"g":1.00,"roll":1.2,"pitch":-0.5,"heading":182.4,"tipped":0,"shock":0}` |
| `SBC/<DeviceID>/diagnostics` | 10 s cadence | `{"uptime_s":1842,"heap_free":26480,"heap_min":24112,"min_stack":196,"reset":"POR","iwdg":1,"hw_mask":255,"eui48":"54:10:EC:2A:7B:19"}` |
| `SBC/<DeviceID>/incident` | On shock/tip/fire/tamper or `read_incident` | `{"empty":false,"id":2,"type":"SHOCK","peak_g":3.42,"tilt":14.5,"temp":22.8,"fill":80,"crc_ok":1,"g":[1.00,1.01,...,3.42,...]}` (75 pts @ 25 Hz = 3.0 s) |

### Hardware Bitmask (`hw_mask`)

| Bit | Mask | Peripheral |
|---:|---:|---|
| 0 | `0x01` | `I2C1` Bus |
| 1 | `0x02` | `PCA9685` 16-ch PWM Driver (`0x40`) |
| 2 | `0x04` | `LSM9DS1` Accel + Gyro (`0x6B`) |
| 3 | `0x08` | `LSM9DS1` Magnetometer (`0x1E`) |
| 4 | `0x10` | `SST25VF016B` 16-Mbit SPI NOR Flash |
| 5 | `0x20` | `24AA02E48` I2C EEPROM (`0x50`) |
| 6 | `0x40` | `LM335Z` Analog Temp Sensor (`ADC1_IN9`) |
| 7 | `0x80` | `IWDG` Hardware Independent Watchdog |

## 2. Downlink Topics (Dashboard / CLI -> Broker -> STM32)

The firmware automatically subscribes (and re-subscribes on reconnect) to both:
- `smartcity/objects/bin-001/command`
- `SBC/<DeviceID>/command`

| JSON Payload | Plain-Text Alias | Firmware Action |
|---|---|---|
| `{"action":"empty"}` | `empty` / `reset` | Resets fill to `0%`, increments persistent `collections`, sets auto-lid, unlocks servo, saves to SPI Flash Sector 0 |
| `{"action":"lock"}` | `lock` | Forces lid servo locked (`90°`) and Red LED ON |
| `{"action":"unlock"}` | `unlock` | Forces lid servo open (`0°`) unless Fire Safety Interlock is active |
| `{"action":"auto"}` | `auto` | Returns lid servo to automatic threshold control |
| `{"action":"set_threshold","value":75}` | `threshold:75` | Updates full-bin threshold (`50..95%`), persists to SPI Flash Sector 0 |
| `{"action":"read_incident"}` | `read_incident` | Uploads latest SPI Flash Black-Box record + 75-point waveform + CRC-32 status |
| `{"action":"calibrate"}` | `calibrate` | Re-zeros LSM9DS1 pitch/roll level baseline and persists to Sector 0 |
| `{"action":"tamper_test"}` | `tamper_test` | Flips 1 LSB bit in latest SPI Flash incident sector without updating CRC-32 to demonstrate live tamper detection |
| `{"action":"clear_alerts"}` | `clear_alerts` | Clears latched shock/tamper/fire flags |
