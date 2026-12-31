# ESP32 HC-SR04 Ultrasonic Distance Meter — I2C OLED (`SSD1306`)

A clean, **zero-dependency** ultrasonic distance meter built with an **ESP32**, an **HC-SR04** ultrasonic sensor, and a **0.96" I2C SSD1306 OLED display (128×64)**.

No external Arduino libraries are required — it includes a lightweight built-in SSD1306 I2C driver (`ssd1306_i2c.h`) using only the ESP32 core's `Wire.h`. It auto-detects the OLED at `0x3C` or `0x3D`, smooths noisy ultrasonic pings with a **median-of-5 + EMA filter**, shows a live bar graph, and works seamlessly with both **monochrome** and **dual-color yellow/blue** SSD1306 panels.

---

## Features

- **Zero External Libraries:** Uses only built-in `Wire.h` + included `ssd1306_i2c.h` (compiles fast, no Library Manager setup needed).
- **Auto-Detect I2C OLED:** Automatically probes `0x3C` and `0x3D`, retries automatically if plugged in late, and prints an I2C scan to Serial if missing.
- **Stable Readings:** Median-of-5 window + exponential smoothing (`EMA_ALPHA = 0.35`) with safe `60 ms` ping spacing per the HC-SR04 datasheet.
- **4 Display Units:** Cycle between **`CM`**, **`IN`**, **`M`**, and **`MM`** — secondary line always shows two alternate units at the same time.
- **Live Bar Graph:** Bottom `0–200 cm` visual bar with quarter-scale ticks (`0`, `50`, `100`, `150`, `200 cm`).
- **Onboard `BOOT` Button Controls (`GPIO 0`):**
  - **Short press:** Cycle unit (`CM` → `IN` → `M` → `MM`)
  - **Long press (~0.8s):** Toggle **`HOLD`** (freeze/unfreeze the displayed reading)
- **Serial Telemetry (`115200` baud):** Prints `cm | in | m | mm` every `250 ms`. Interactive commands: `u` (cycle unit), `h` (toggle HOLD), `i` (run I2C scan).
- **Dual-Color OLED Friendly:** Header (`DISTANCE` + unit/HOLD badge) sits inside the top yellow band (`y=0..12`), main readout and bar sit in the blue area (`y=16..63`).

---

## Parts Required

| Qty | Component | Notes |
|---|---|---|
| 1 | **ESP32 DevKit** (ESP32-WROOM-32) | Any standard 30-pin or 38-pin ESP32 board |
| 1 | **0.96" I2C OLED Display (`SSD1306`, 128×64)** | 4-pin (`GND`, `VCC`, `SCL`, `SDA`), `0x3C` or `0x3D` |
| 1 | **HC-SR04 Ultrasonic Sensor** | Standard 5V HC-SR04 (or 3.3V-compatible HC-SR04P) |
| 1 | **1 kΩ resistor** (`R1`) | Voltage divider for `ECHO` pin *(required for 5V HC-SR04)* |
| 1 | **2 kΩ** or **2.2 kΩ resistor** (`R2`) | Voltage divider for `ECHO` pin *(required for 5V HC-SR04)* |
| — | Breadboard + jumper wires + USB data cable | |

---

## Wiring & Pinout

> [!WARNING]
> **Protect your ESP32 `ECHO` pin!**
> A standard **HC-SR04** outputs **5V** on its `ECHO` pin, but ESP32 GPIOs are **3.3V ONLY** (not 5V tolerant). Connecting `ECHO` directly to `GPIO 18` can damage the ESP32. Use a simple two-resistor **voltage divider** (`R1 = 1 kΩ`, `R2 = 2 kΩ` or `2.2 kΩ`) to drop `5V` down to **`~3.3V`**.
> *(If you have a 3.3V-compatible **HC-SR04P** or **RCWL-1601** powered from `3V3`, you can wire `ECHO` directly.)*

### Voltage Divider Diagram (`ECHO` → `GPIO 18`)

```text
HC-SR04 ECHO (5V) ──[ R1: 1 kΩ ]──┬──> ESP32 GPIO 18 (~3.3V safe)
                                  │
                            [ R2: 2 kΩ ]   (2.2 kΩ also fine)
                                  │
                                 GND
```

*(Any `1 : 2` resistor ratio works, such as `1 kΩ / 2 kΩ`, `1 kΩ / 2.2 kΩ`, or `10 kΩ / 20 kΩ`.)*

### Complete Pin Table

| Component | Module Pin | ESP32 Pin | Notes |
|---|---|---|---|
| **OLED (`SSD1306`)** | `GND` | `GND` | Common ground |
| | `VCC` | `3V3` | Safe 3.3V logic power |
| | `SCL` | `GPIO 22` | Default ESP32 `I2C0` clock |
| | `SDA` | `GPIO 21` | Default ESP32 `I2C0` data |
| **HC-SR04** | `VCC` | `VIN` / `5V` | Standard HC-SR04 requires 5V |
| | `GND` | `GND` | Common ground |
| | `TRIG` | `GPIO 5` | Direct connection OK (3.3V triggers HC-SR04) |
| | `ECHO` | `GPIO 18` | **Via 1 kΩ / 2 kΩ voltage divider!** |
| **Button** | Onboard `BOOT` | `GPIO 0` | Built-in (`INPUT_PULLUP`), no wiring needed |

> **Alternate OLED Pins:** If your OLED is wired to `I2C1` (`SCL = GPIO 25`, `SDA = GPIO 26`), change `OLED_SDA_PIN` and `OLED_SCL_PIN` at the top of `ESP32_OLED_HCSR04/ESP32_OLED_HCSR04.ino` and recompile from source.

### USB-to-Serial Driver
Most ESP32 DevKits use either **CP2102** or **CH340**. If no COM port shows up when plugged in:
- [CH340 Driver](https://learn.sparkfun.com/tutorials/how-to-install-ch340-drivers/all)
- [CP210x Driver](https://www.silabs.com/developers/usb-to-uart-bridge-vcp-drivers)

---

## Binary vs Source Code — When to Use Each

| Option | Use When… |
|---|---|
| **Pre-built Binary (`build/*.bin`)** | You want the **fastest flash** with zero Arduino setup — works out of the box with the default pinout (`SDA=21, SCL=22, TRIG=5, ECHO=18`). |
| **Source Code (`ESP32_OLED_HCSR04/*.ino, *.h`)** | You want to **change pins**, adjust `BAR_MAX_CM` / `EMA_ALPHA`, or add features (buzzer alarm, WiFi telemetry, etc.). |

---

## Option 1: Upload the Exported Binary (Fastest)

Clone or download this repository, then replace `COM3` with your port (check via `arduino-cli board list` or Device Manager). Close any open Serial Monitor first.

```powershell
git clone https://github.com/supremeyuvraj4/ESP32-OLED-HCSR04-Distance-Meter.git
cd ESP32-OLED-HCSR04-Distance-Meter
```

### Using `esptool` (Single Merged Binary — Recommended)
```powershell
esptool --chip esp32 --port COM3 --baud 921600 write-flash 0x0 build\ESP32_OLED_HCSR04.ino.merged.bin
```

*(If `esptool` is installed as a Python module, use `python -m esptool`. On `esptool` v4, use `write_flash` instead of `write-flash`.)*

### Using `esptool` (Split Binaries)
```powershell
esptool --chip esp32 --port COM3 --baud 921600 write-flash `
  0x1000  build\ESP32_OLED_HCSR04.ino.bootloader.bin `
  0x8000  build\ESP32_OLED_HCSR04.ino.partitions.bin `
  0x10000 build\ESP32_OLED_HCSR04.ino.bin
```

### Using `arduino-cli` (App Binary)
```powershell
arduino-cli upload -p COM3 --fqbn esp32:esp32:esp32:PartitionScheme=default --input-file build\ESP32_OLED_HCSR04.ino.bin
```

*(If upload fails or times out, lower `--baud` to `115200` and hold the `BOOT` button while connecting.)*

---

## Option 2: Compile & Upload from Source

### 1. Requirements
- [Arduino CLI](https://arduino.github.io/arduino-cli/) (or Arduino IDE 2.x)
- **Board core:** `esp32:esp32` (tested on `3.3.12`, `PartitionScheme=default`)
- **Libraries:** **None required!** (`Wire.h` is built in; `ssd1306_i2c.h` is included in the sketch folder.)

```powershell
arduino-cli core install esp32:esp32
```

### 2. Compile & Upload
Run from the repository root folder:

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=default ESP32_OLED_HCSR04
arduino-cli upload -p COM3 --fqbn esp32:esp32:esp32:PartitionScheme=default ESP32_OLED_HCSR04
```

To re-export clean binaries into `build/`:
```powershell
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=default --output-dir build ESP32_OLED_HCSR04
```

---

## Usage & Controls

1. Power on the ESP32 — the OLED shows the **`HC-SR04 / DISTANCE METER`** splash screen for ~1.2 s.
2. Aim the HC-SR04 straight at a flat surface (`2 cm` to `400 cm` range).
3. Press **`BOOT`** briefly to cycle units: **`CM` → `IN` → `M` → `MM`**.
4. Hold **`BOOT`** for ~0.8 s to freeze the current reading (**`HOLD`** badge); hold again to resume live readings.
5. Open the Serial Monitor (`115200` baud) to log readings or send `u` (unit), `h` (hold), or `i` (I2C scan):
   ```powershell
   arduino-cli monitor -p COM3 --config baudrate=115200
   ```

---

## Troubleshooting

- **Blank OLED / `"ERROR: SSD1306 OLED not detected!"`:**
  - Confirm it is a **4-pin I2C** OLED (not 6/7-pin SPI).
  - Double-check `VCC` → `3V3`, `GND` → `GND`, `SCL` → `GPIO 22`, `SDA` → `GPIO 21` (some modules swap `VCC`/`GND` order — read the silkscreen!).
  - Send `i` in the Serial Monitor to run an I2C address scan.
- **Screen shows `---` / `OUT OF RANGE`:**
  - Confirm the HC-SR04 `VCC` is connected to **`5V` / `VIN`** (not `3V3`, unless using HC-SR04P).
  - Check your `ECHO` voltage divider — resistor values reversed (`2 kΩ` on top, `1 kΩ` to GND) drop the signal too low to read as `HIGH`!
  - Make sure the target surface is flat, solid, and between `2 cm` and `400 cm`.
- **Readings jump slightly on soft objects (cloth, foam, angled walls):**
  - Ultrasonic sensors reflect best off flat hard surfaces perpendicular to the sensor. Increase `FILTER_SAMPLES` (e.g., `7`) or lower `EMA_ALPHA` (e.g., `0.2`) for heavier smoothing.
- **Upload fails (`COM3` busy):**
  - Close any open Serial Monitor (`Ctrl+C`), check your port via `arduino-cli board list`, and hold `BOOT` while flashing if needed.

---

## Repository Structure

```text
ESP32-OLED-HCSR04-Distance-Meter/
├── ESP32_OLED_HCSR04/
│   ├── ESP32_OLED_HCSR04.ino              # Main sketch (HC-SR04 filter, UI, BOOT controls, Serial)
│   └── ssd1306_i2c.h                      # Zero-dependency 128x64 SSD1306 I2C driver + 5x7 font
├── build/
│   ├── ESP32_OLED_HCSR04.ino.merged.bin      # All-in-one binary (flash at 0x0)
│   ├── ESP32_OLED_HCSR04.ino.bootloader.bin  # Bootloader (0x1000)
│   ├── ESP32_OLED_HCSR04.ino.partitions.bin  # Partitions (0x8000)
│   └── ESP32_OLED_HCSR04.ino.bin             # App firmware (0x10000)
├── .gitignore
├── LICENSE                                # GPL-3.0
└── README.md
```

## Customization Ideas
- Add an active buzzer alarm when distance drops below a threshold (parking sensor mode).
- Change `BAR_MAX_CM` (default `200.0f`) to match your use case (e.g., `50.0f` for desk ruler or `400.0f` for full sensor range).
- Expose the live reading over WiFi as a tiny ESP32 web dashboard.
