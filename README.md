# Project N-Mouse (ZMK Firmware)

Custom ultra-compact wireless mouse firmware powered by **ZMK Firmware (v0.4)** and Zephyr RTOS.

Designed around the **Seeed Studio XIAO nRF52840 (BLE)**, featuring a **PixArt PAW3395** optical sensor, **TTC Green Core mechanical rotary encoder**, and **Kailh Silent Micro Switches**.

> 🇯🇵 **[日本語のドキュメントはこちら (Japanese Documentation)](README_ja.md)**

---

## 🎥 Overview & Demo Video

Check out the project overview and tracking demo on YouTube:

👉 **[Project N-Mouse — Overview & Tracking Demo (YouTube)](https://www.youtube.com/watch?v=XOwZDo6zqsA)**

### 💬 Community Posts (Reddit)
- **[r/MouseModding](https://www.reddit.com/r/MouseModding/s/CooamXHbYd)**
- **[r/MouseReview](https://www.reddit.com/r/MouseReview/s/4KS2bvfzjZ)**

---

## 💡 Concept & Design Inspiration

The physical design and transparent aesthetic of this project were inspired by the charging case of **Nothing Ear**. It aims to bring that minimalist, transparent industrial design language into an open-source, ultra-compact wireless mouse.

<img width="3359" height="2142" alt="Image" src="https://github.com/user-attachments/assets/516aef2c-0d70-4ce6-85a7-541295b95843" />

> ⚠️ **Disclaimer & Project Notice**: 
> - This is an independent, non-commercial DIY maker project. It is **not affiliated with, endorsed by, or associated with Nothing Technology Limited** in any way.
> - **Beginner's Project Notice**: This is my very first custom hardware/firmware project. As a hobbyist build, please be aware that the repository file structure, control logic, and electronic circuit design patterns may deviate from standard engineering conventions or best practices. Use or reference at your own discretion.

---

## 🛠 Hardware Specifications & Pinout

Schematic diagrams, PCB overview, and assembly reference photos are available in the [`hardware/`](hardware/) directory[cite: 2].

### MCU & Indicators
- **MCU**: Seeed Studio XIAO nRF52840 (BLE)
- **Status LED**: Integrated 3-color RGB LED mapped via `zmk-rgbled-widget` (`led-red`, `led-green`, `led-blue`)
- **Battery**: 3.7V 200mAh Li-Po (601230, JST 2.0 2-Pin)

### Pin Assignment Table

| Pin | Function / Target | Component / Description | Type |
| :--- | :--- | :--- | :--- |
| **D0** | Left Click (SW1) | Kailh Silent Micro Switch (6x6x7.3mm) | Direct GPIO (Active Low) |
| **D1** | Right Click (SW2) | Kailh Silent Micro Switch (6x6x7.3mm) | Direct GPIO (Active Low) |
| **D2** | Middle Click (SW3) | Short Tactile Switch (4.5x4.5x4.3mm, TS-4501) | Direct GPIO (Active Low) |
| **D3** | Side Button (SW4) | Kailh Silent Micro Switch (6x6x7.3mm) | Direct GPIO (Active Low) |
| **D4** | Mode Button (SW5) | Tall Tactile Switch (4.5x4.5x5.0mm, TS-4501) | Direct GPIO (Active Low) |
| **D5** | Encoder Phase A | TTC Green Core Rotary Encoder | `zmk,detent-encoder` |
| **D6** | Encoder Phase B | TTC Green Core Rotary Encoder | `zmk,detent-encoder` |
| **D7** | SPI CS | PAW3395 Chip Select | SPI2 (`nordic,nrf-spim`) |
| **D8** | SPI SCK | PAW3395 Clock | Hardware SPI |
| **D9** | SPI MISO | PAW3395 Data In | Hardware SPI |
| **D10** | SPI MOSI | PAW3395 Data Out | Hardware SPI |
| **P0.09** | IRQ / MOTION | PAW3395 Motion Interrupt | Direct GPIO (Active Low) |

---

## 📦 Key Hardware Components (BOM Highlights)

### Active Components & Sensors
- **Sensor**: PixArt PAW3395 (1000 CPI native configuration)
- **Power LDO (U3)**: Texas Instruments TLV74318PDBVR (1.8V Low-Dropout Regulator, SOT-23-5)[cite: 1]
- **Switches (L / R / Side)**: Kailh Silent Micro Switch (6x6x7.3mm, 2-pin) × 3
- **Middle Click Switch**: Short Tactile Switch (4.5x4.5x4.3mm, TS-4501)
- **Mode Switch**: Tall Tactile Switch (4.5x4.5x5.0mm, TS-4501)
- **Power Switch**: Subminiature Slide Switch (MSK12C01 series)
- **Encoder**: TTC Green Core Mechanical Rotary Encoder (12 Pulses / 24 Detents)
- **Battery**: 3.7V 200mAh 601230 Rechargeable Li-Po Battery

### Recommended Passives (0805 SMD)
- **Resistors**: 10kΩ ±1% (R1), 4.7Ω ±1% (R2), 2MΩ ±1% (R3)[cite: 1]
- **Capacitors**: 100nF 50V X7R (C2, C4, C5), 10µF 35V X5R (C3, C6), 47µF 10V X5R (C8), 1µF 50V X7R (C9, C11), 4.7µF 50V X5R (C1)[cite: 1]

---

## ⚙️ Key Technical Implementations

### 1. Detent-Locked Encoder & Custom Integer Scroll (`zmk-detent-encoder` + `behavior_nmouse_scroll.c`)
- **Detent-Locked Driver**: Uses **[hrhmshdm/zmk-detent-encoder](https://github.com/hrhmshdm/zmk-detent-encoder)** (`zmk,detent-encoder`, `mode = "half-step"`, `detents = <24>`) — IRQ-wake + 2 kHz active sampling + 50 ms idle sleep to eliminate missed detents, partial-notch triggers, and 2-pitch coalesced jumps.
- **Direct Integer Dispatch**: Sends direct integer HID scroll reports (`CONFIG_ZMK_POINTING_SMOOTH_SCROLLING` disabled) for consistent stepping across Windows and macOS (`config/src/behavior_nmouse_scroll.c`).
- **Reverse-Glitch Filter & Win L1 Scroll Enhancement**: Suppresses single-tick reverse chattering (default `40 ms`, runtime adjustable) across all layers, and provides mutually exclusive Windows Base (`L1`) scroll modes — **Auto Free-Spin** (3-level constant-rhythm high-speed cruise with instant 0 ms forward/reverse/button/layer brake & re-flick gear-up, default) or classic 2-stage velocity acceleration (`2x` / `4x`), while leaving macOS (`L2`) at `1x` for native OS acceleration.

### 2. Sensor & Motion Processing (PAW3395 Driver)
- **Driver**: Powered by and adapted from **[badjeff/zmk-paw3395-driver](https://github.com/badjeff/zmk-paw3395-driver)**.
- **Clock**: SPI2 running at 4 MHz (`CONFIG_SPI=y`, `CONFIG_INPUT=y`, `CONFIG_PAW3395=y`).
- **Interrupt Routing**: Routed through NFC1 pin (`P0.09`) using `CONFIG_NFCT_PINS_AS_GPIOS=y`.
- **Runtime Rotation & Speed Tuning**: `input_processor_nmouse_tuning.c` provides runtime sensor rotation (`-30°..+30°`, Q10 fixed-point) and pointer speed scaling (`50%..200%`) persisted in flash (`nmouse_tune/cfg`).
- **Drag Scroll (L5 Windows / L6 macOS)**: Re-routes sensor XY delta coordinates via rotation correction, `zip_xy_to_scroll_mapper`, **[kot149/zmk-scroll-snap](https://github.com/kot149/zmk-scroll-snap)** (`&zip_scroll_snap` X/Y axis lock), and runtime drag scroll scaling (`1/1..1/8`, default `1/4`), with Mac scroll directions inverted relative to Windows.

### 3. Bluetooth & Power Management (`xiao_ble.conf`)
- **Dual Profile Pairing**: Limited to 2 paired devices (`CONFIG_BT_MAX_PAIRED=2`) for fast switching.
- **Low Latency BLE & Input**: Tuned connection interval (7.5ms–11.25ms) with 2M PHY enabled, peripheral latency `30`, and asymmetric button debounce (`1 ms` press / `5 ms` release).
- **BLE Congestion Mitigation**: Throttled PAW3395 report interval to 12ms (~83Hz) via `CONFIG_PAW3395_REPORT_INTERVAL_MIN=12`.
- **Power Optimization**:
  - Idle state after 10 seconds of inactivity.
  - Deep sleep triggered after 10 minutes (`CONFIG_ZMK_IDLE_SLEEP_TIMEOUT=600000`), wake-up on click/motion.
  - Reduced BLE transmit power to -4dBm (`CONFIG_BT_CTLR_TX_PWR_MINUS_4=y`).
- **Status Indicator**: Integrated RGB LED for connection and battery level feedback (`zmk-rgbled-widget`).

### 4. Per-Profile Persistent Windows / Mac OS Mode (`config/src/behavior_os_mode.c`)
- **Flash Persistence**: Stores the selected OS mode (Windows / Mac) per Bluetooth profile in internal flash via Zephyr Settings API (`nmouse/os_modes`).
- **Defaults**: **Profile 0 = Windows**, **Profile 1 = Mac**.
- **Auto-Restore**: Automatically activates the matching OS base layer on boot, deep sleep wake, and Bluetooth profile switching (`BT_SEL` / `BT_NXT`).

### 5. Browser Configuration (Web Configurator & ZMK Studio)
- **N-Mouse Web Configurator (`docs/index.html`)**: Open **[https://hrhmshdm.github.io/project-n-mouse/](https://hrhmshdm.github.io/project-n-mouse/)** in Chrome/Edge over USB-C to tune sensor rotation (`-30°..+30°` with horizontal trajectory check pad), pointer speed (`50%..200%`), Windows L1 wheel mode (Auto Free-Spin / Velocity Acceleration / OFF), reverse-glitch filter (`0..60 ms`), and drag scroll speed (`1/1..1/8`) in real time with automatic flash persistence and one-click reset.
- **ZMK Studio**: Enabled (`CONFIG_ZMK_STUDIO=y`, `CONFIG_ZMK_STUDIO_LOCKING=n`, `snippet: studio-rpc-usb-uart`) for live 5-button remapping at **[https://zmk.studio/](https://zmk.studio/)**.

---

## 🖱 Keymap & Operation Layer Guide (Windows / macOS)

> ℹ️ **Note**: This keymap supports both **Windows** and **macOS** with automatic per-profile switching. Existing Windows bindings are preserved, while macOS layers provide native shortcuts (`Cmd+C/V`, `Cmd+[/]` for Safari/Finder Back/Forward, Mission Control, and Screenshot).

### Base Layer — Windows (L1) / macOS (L2)
- **LCLK / RCLK / MCLK**: Standard mouse buttons
- **LCLK + RCLK (Combo)**: Copy (`Ctrl + C` on Windows / `Cmd + C` on macOS)
- **Side Button (Tap)**: Navigate Back (`MB4` on Windows / `Cmd + [` on macOS)
- **Side Button (Hold)**: Momentary switch to **Navigation Layer** (L3 Windows / L4 macOS)
- **Mode Button (SW5 - Tap)**: Switch to next Bluetooth profile (`BT_NXT`)
- **Mode Button (SW5 - Hold 2s)**: Clear pairing for current profile (`BT_CLR`)
- **Wheel**: Vertical scroll (`L1` Windows: Auto Free-Spin / velocity acceleration + reverse-glitch filter / `L2` macOS: inverted, reverse-glitch filter)

### Navigation Layer — Windows (L3) / macOS (L4) (Hold Side Button)
- **Wheel**: Horizontal scroll (`L3` Windows: `SCRL_LEFT` / `SCRL_RIGHT`, `L4` macOS: inverted)
- **LCLK**: Navigate Forward (`MB5` on Windows / `Cmd + ]` on macOS)
- **MCLK**: Task View (`Win + Tab` on Windows) / Mission Control (`Ctrl + ↑` on macOS)
- **RCLK (Tap)**: Paste (`Ctrl + V` on Windows / `Cmd + V` on macOS)
- **RCLK (Hold)**: Momentary switch to **System & Drag Scroll Layer** (`L5` Windows / `L6` macOS)
- **LCLK + RCLK (Combo)**: Snipping Tool (`Win + Shift + S` on Windows) / Screenshot Selection (`Cmd + Shift + 4` on macOS)
- **Mode Button (SW5 - Tap)**: **Toggle Windows / macOS mode** for current BT profile (saved to flash)
- **Mode Button (SW5 - Hold 2s)**: Enter DFU Bootloader mode (`&bootloader`)

### Layer 5 (Windows) / Layer 6 (macOS): BT & Drag Scroll (Hold Side + Hold Right Click)
- **Left Click**: Select Profile 0 (`&bt BT_SEL 0`, Default: Windows)
- **Middle Click**: Select Profile 1 (`&bt BT_SEL 1`, Default: macOS)
- **Sensor Motion**: Axis-snapped drag scroll (`1/1..1/8` runtime adjustable, default `1/4`; `L6` macOS inverted on both X/Y)

---

## 🚀 Building & Flashing

1. Fork or clone this repository.
2. Ensure `config/` matches your board layout.
3. Push to `main` branch to trigger automated GitHub Actions build.
4. Download the generated `zmk.uf2` firmware artifact.
5. Put the XIAO BLE into bootloader mode and drag-and-drop the `.uf2` file.

---

## 🙏 Acknowledgments & Credits

- **[badjeff/zmk-paw3395-driver](https://github.com/badjeff/zmk-paw3395-driver)**: The core PAW3395 optical sensor driver implementation for ZMK.
- **[elek1t](https://github.com/elek1t)**: Reference implementation for the direct 1:1 integer encoder scrolling behavior.
- **[hrhmshdm/zmk-detent-encoder](https://github.com/hrhmshdm/zmk-detent-encoder)**: Standalone detent-locked quadrature rotary encoder sensor driver for ZMK.
- **[kot149/zmk-scroll-snap](https://github.com/kot149/zmk-scroll-snap)**: X/Y axis-snapping input processor for drag scrolling.
- **[zmk-rgbled-widget](https://github.com/caksoylar/zmk-rgbled-widget)**: On-board RGB LED battery and Bluetooth status indicator widget by caksoylar.
- **[ZMK Firmware](https://github.com/zmkfirmware/zmk)**: The underlying open-source keyboard and pointing device firmware project.
- Special thanks to the ZMK Firmware and custom input device communities.

---

## 📄 License & Terms

This project utilizes a dual-licensing model to protect hardware designs while keeping firmware open:

- **Firmware Source Code & Configuration**: Licensed under the **[MIT License](LICENSE)**.
- **Hardware Reference, Schematics, PCB & 3D Enclosure Shapes (`hardware/`)**: Licensed under **[Creative Commons Attribution-NonCommercial-NoDerivatives 4.0 International (CC BY-NC-ND 4.0)](hardware/LICENSE)**.

### 🚫 Restrictions & Prior Contact
- **Allowed**: Personal viewing, learning, and non-commercial reference.
- **Prohibited without Prior Permission**: Commercial use, mass production, kit reselling, or redistributing modified/derivative PCB designs or 3D enclosure shapes.
- **Contact**: If you wish to reuse, modify, or commercially use any hardware design, please contact the author in advance via **[GitHub Issues](https://github.com/hrhmshdm/project-n-mouse/issues)** or **gamiiiiii68@gmail.com**.
