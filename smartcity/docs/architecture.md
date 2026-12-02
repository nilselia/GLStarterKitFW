# System Architecture — Smart City Connected Waste Bin Pro

## 1. End-to-End Architecture

The system forms a closed-loop, fault-tolerant Smart City IoT node running on **STM32F407G-DISC1 + GlobalLogic Starter Kit (Rev 1.1)** connected over Ethernet/MQTT to a multi-bin **OpenStreetMap Operations Center**.

```text
+-------------------------------------------------------------------+
|  STM32F407VGT6 + GlobalLogic Starter Kit (FreeRTOS V11.3.1)       |
|                                                                   |
|  [Shared I2C1 Bus + FreeRTOS Mutex + 9-Clock Stuck-Bus Recovery]  |
|    ├── PCA9685PW (0x40, PB7 OE#) -> Green/Red LEDs + SG90 Servo   |
|    ├── LSM9DS1   (0x6B / 0x1E)   -> 9-DoF Accel/Gyro/Mag          |
|    └── 24AA02E48 (0x50)          -> Factory EUI-48 Hardware MAC   |
|                                                                   |
|  [SPI1 Bus + FreeRTOS Mutex (PE3 HIGH tri-states DISC1 LIS3DSH)]  |
|    └── SST25VF016B 16-Mbit Flash -> Sector 0: Persistent Config   |
|                                  -> Sectors 1..8: Black-Box Log   |
|                                     (Protected by HW CRC-32)      |
|                                                                   |
|  [Dual-Sensor Climate & Fire Safety]                              |
|    ├── DHT11  (PD11)             -> Primary Temp & Humidity       |
|    └── LM335Z (PB1 / ADC1_IN9)   -> Redundant Fire Cross-Check    |
|                                     (VREFINT-calibrated VDDA)     |
|                                                                   |
|  [Local HMI & Watchdog Supervision]                               |
|    ├── WH1602 16x2 LCD (8 screens via SW1/SW3)                    |
|    ├── SW2 (Green LED), SW4/SW5 (Fill -/+10%), B1 Blue (Cal/CRC)  |
|    └── HealthMonitor + STM32 IWDG (10 s hardware watchdog)        |
+-------------------------------------------------------------------+
                 |  Ethernet RMII (KSZ8081) + FreeRTOS-Plus-TCP
                 |  coreMQTT-Agent (TCP 1883, auto-resubscribe)
                 v
+-------------------------------------------------------------------+
|  MQTT Broker (test.mosquitto.org TCP 1883 / WSS 8081)             |
+-------------------------------------------------------------------+
                 |  MQTT over WebSockets (WSS)
                 v
+-------------------------------------------------------------------+
|  Smart City Waste Operations Center (OpenStreetMap + Leaflet)     |
|    ├── Multi-Bin Fleet Tracker + Strict JSON Payload Validation   |
|    ├── TSP Collection Route Optimizer (Nearest-Neighbor + 2-Opt)  |
|    ├── 3.0 s Black-Box Impact Waveform Viewer + CRC-32 Badge      |
|    ├── Predictive Time-to-Full (ETA) & Live Sparkline Charts      |
|    └── Full Remote Control (Empty/Lock/Unlock/Threshold/Tamper)   |
+-------------------------------------------------------------------+
```

## 2. FreeRTOS Task Architecture

| Task | Priority | Stack (words) | Cadence / Trigger | Responsibility |
|---|---:|---:|---|---|
| `IP-task` / `eth` | 4 / 3 | FreeRTOS+TCP | Event-driven | KSZ8081 RMII Ethernet + TCP/IP stack |
| `mqtt` | 3 | 768 | Command queue | coreMQTT-Agent, auto-reconnect backoff, auto-resubscribe |
| `motion` | 3 | 640 | 20 ms (`50 Hz`) | LSM9DS1 9-DoF sampling, complementary filter, 150-sample ring buffer, shock/tip FSM, SPI Flash Black-Box writer |
| `fill_sensor` | 2 | 384 | Queue-driven | SW4/SW5 & remote commands, PCA9685 PWM LEDs & SG90 servo, fire lock interlock |
| `telemetry` | 1 | 768 | 200 ms poll | Consolidated JSON publishers (`motion`, `status`, `diagnostics`, `incident`) + debounced Sector 0 Flash persistence |
| `health` | 1 | 512 | 50 ms / 500 ms | Task-freshness timestamp supervision, STM32 IWDG kick, LM335Z ADC fire safety, B1 button, heap/stack watermarks |
| `ui` | 1 | 512 | Task notification | 8-screen WH1602 LCD rendering (zero flicker) |
| `dht11` | 1 | 256 | 2000 ms | DHT11 1-wire climate reads |
| `keyboard` | 1 | 256 | EXTI + 20 ms debounce | SW1–SW5 tactile switch decoding |
| `temperature` / `humidity` / `fill_level` / `location` / `leds` / `echo` | 1 | 384–512 | Event + 10 s heartbeat | Backwards-compatible legacy SBC topics + TCP echo |

## 3. Fault Tolerance & Data Integrity

- **Hardware Watchdog (`IWDG`, ~10.0 s nominal / ~6.8 s worst-case LSI)**: Frozen during SWD debug halt (`__HAL_DBGMCU_FREEZE_IWDG`). Serviced by `HealthMonitor` only when `motion` (≤ 1.5 s freshness) and `telemetry` (≤ 8.0 s freshness, tolerating transient 5 s TCP stalls) remain responsive after the 3 s boot grace period.
- **Reset Cause Forensics**: `RCC->CSR` is captured at boot before clearing flags (`POR`, `PIN`, `SW`, `IWDG`, `WWDG`, `BOR`, `LPWR`) and published in `diagnostics`.
- **I2C1 Bus Safety**: All I2C1 slaves (`0x40`, `0x6B`, `0x1E`, `0x50`) share one FreeRTOS mutex. At boot, `I2c1Bus::init()` performs a 9-clock SDA stuck-bus recovery and peripheral silicon reset.
- **Hardware CRC-32 Non-Volatile Storage**: Both Sector 0 (`PersistentBinState`, magic `SBN1`) and Sectors 1–8 (`IncidentRecord`, magic `BBOX`) are signed with STM32F407's hardware CRC unit (`0x04C11DB7`, init `0xFFFFFFFF`). Any single bit flip in Flash immediately triggers `CRC FAIL / TAMPER DETECTED`.
- **Graceful Hardware Degradation**: Every peripheral is probed independently at boot and reported in `hw_mask`. Missing hardware (e.g. disconnected external servo or unpopulated EEPROM) never halts the firmware.
