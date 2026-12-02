# Hardware Guide — STM32F407G-DISC1 + GlobalLogic Starter Kit Rev 1.1

All pin assignments below were verified directly against `docs/gl board Schematic_1.1.pdf` and `docs/stm32f4-disco_UM.pdf`.

## 1. Onboard Peripheral Map

| Subsystem | IC / Part | Bus | STM32F407 Pins | Address / CS | Firmware Driver |
|---|---|---|---|---|---|
| Ethernet PHY | `KSZ8081` / `KSZ8021` | RMII + MDIO | `PA1, PA2, PA7, PB11..13, PC1, PC4, PC5, PD10` | PHY addr `3` | `platform/stm32f407/src/ethernet.c` |
| 16-ch PWM Driver | `PCA9685PW` | Shared `I2C1` | `PB6` (SCL), `PB9` (SDA), `PB7` (`OE#` LOW) | `0x40` (7-bit) | `fill_sensor.cpp` via `i2c1_bus.cpp` |
| 9-DoF Motion IMU | `LSM9DS1` | Shared `I2C1` | `PB6` (SCL), `PB9` (SDA) | `0x6B` (A/G), `0x1E` (Mag) | `lsm9ds1.cpp` via `i2c1_bus.cpp` |
| EUI-48 EEPROM | `24AA02E48T-I/OT` | Shared `I2C1` | `PB6` (SCL), `PB9` (SDA) | `0x50` (regs `0xFA..0xFF`) | `eeprom_eui48.cpp` via `i2c1_bus.cpp` |
| 16-Mbit NOR Flash | `SST25VF016B` | `SPI1` | `PA5` (SCK), `PB4` (MISO), `PB5` (MOSI), `PD7` (`CS0#`) | `PD7` LOW (`PE3` kept HIGH) | `spi_flash.cpp` |
| Climate Sensor | `DHT11` | 1-wire OD | `PD11` | — | `dht11.cpp` |
| Analog Temp Sensor | `LM335Z` + `LM431` + `AD8605` | `ADC1` | `PB1` (`ADC1_IN9`) + internal `VREFINT` (`IN17`) | — | `analog_temp.cpp` |
| 16x2 Character LCD | `WH1602B` | 4-bit GPIO | `PE7, PE9..PE15` | — | `wh1602.cpp` |
| 5 Tactile Switches | `SWT1..SWT5` | EXTI GPIO | `PC11, PA15, PC9, PC6, PC8` (active-LOW) | — | `keyboard.cpp` |
| Discovery User Button | `B1` (Blue) | GPIO Input | `PA0` (active-HIGH, external 220k PD) | — | `board.cpp` + `health_monitor.cpp` |
| Discovery LEDs | `LD3..LD6` | GPIO Output | `PD12` (Grn), `PD13` (Org), `PD14` (Red), `PD15` (Blu) | — | `board.cpp` |
| Debug Console | `USART3` | UART TX | `PD8` (`115200 8N1`) | — | `console.cpp` |

### Key Shared-Bus & Conflict Safeguards

1. **Shared `I2C1`**: `PCA9685` (`0x40`), `LSM9DS1` (`0x6B`/`0x1E`), and `24AA02E48` (`0x50`) have unique 7-bit addresses and share one FreeRTOS mutex in `I2c1Bus`. Discovery's `CS43L22` (`0x4A`) remains held in reset by `PD4` pull-down.
2. **SPI1 vs. RMII Ethernet**: On STM32F407G-DISC1, `PA7` is both `RMII_CRS_DV` and the Discovery `LIS3DSH` `MOSI`. The Starter Kit routes `SPI1_MOSI` to `PB5` and `SPI1_MISO` to `PB4`, and `SpiFlash::init_spi1()` explicitly drives `PE3` (`LIS3DSH` CS) HIGH so Ethernet and SPI Flash never collide.
3. **LM335Z Analog Transfer Equation**: From schematic page 5 (`R61 = 20k`, `R63 = 10k`, `LM431 Vref ≈ 2.495 V`):
   - `Vout(T_C) = 2.02 - 0.02 * T_C` (`-24 °C = 2.50 V`, `0 °C = 2.02 V`, `50 °C = 1.02 V`, `100 °C = 0.02 V`)
   - `T_C(Vout) = 101.0 - 50.0 * Vout`
   - `AnalogTempSensor` reads STM32F407's factory `VREFINT_CAL` (`0x1FFF7A2A`) to dynamically calibrate `VDDA` (~3.0 V on Discovery).

## 2. External Actuator Wiring (Green Board PWM Header)

Every channel on the green board's `PWM` header has an onboard **220 Ω** series resistor:

| Component | Wire / Leg | Header Pin | Behavior |
|---|---|---|---|
| **Green LED** | `+` / `-` | `PWM` ch 0 / `GND` | ON when lid is open & bin OK |
| **Red LED** | `+` / `-` | `PWM` ch 1 / `GND` | ON when bin FULL, FIRE alarm, or FORCE_LOCK |
| **SG90 Micro Servo** | Orange / Red / Brown | `PWM` ch 2 / `+5VO` / `GND` | `0°` (~1.0 ms) open, `90°` (~1.5 ms) locked |

## 3. Physical Controls & LED Legend

| Control / LED | Action / Meaning |
|---|---|
| `SW1` / `SW3` | Cycle 8 LCD screens forward / backward (`Network`, `Bin Fill`, `Temp`, `Humidity`, `Tilt/G`, `Heading`, `BlackBox`, `Health`) |
| `SW2` | Toggle Discovery Green LED (`LD4`) & publish `leds/green` |
| `SW4` / `SW5` | Decrease / Increase simulated bin fill level by `-10%` / `+10%` (persisted to SPI Flash Sector 0) |
| Blue Button `B1` (`PA0`) short press | Recalibrate LSM9DS1 level zero-point (`pitch0`, `roll0`) |
| Blue Button `B1` (`PA0`) hold ≥ 1.5 s | Live SPI Flash Hardware CRC-32 tamper self-test (flips 1 LSB bit in Flash) |
| `LD4` Green (`PD12`) | User toggleable status LED |
| `LD5` Red (`PD14`) | Solid ON when bin FULL or lid locked |
| `LD3` Orange (`PD13`) | Blinks on active alert (Fire, Tip-Over, Shock, Tamper) |
| `LD6` Blue (`PD15`) | 1 Hz heartbeat when `HealthMonitor` and `IWDG` are healthy |
