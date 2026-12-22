[🇮🇹 Versione Italiana](README.md)

# DGT USB e-Board → Bluetooth Classic

DIY, **no-soldering** kit to turn a **DGT USB-connected** electronic chessboard into a
**DGT Bluetooth Classic** board (SPP serial profile), recognized by apps and programs that
support Bluetooth DGT boards.

> **Project status:** working and tested with a DGT USB board (FTDI chip), an ESP32-S3-DevKitC-1 (N16R8,
> two USB-C ports), an ESP32 DevKit with a WROOM-32U module (CP2102), ESP-IDF v5.5.6 on Windows 11, and
> the **MoveAPiece** Android app.
### Prototype photos

![Prototype 1](docs/p1.jpg)
![Prototype 2](docs/p2.jpg)
![Prototype 3](docs/p3.jpg)
---

## Table of Contents

1. [How it works](#1-how-it-works)
2. [What works and what doesn't](#2-what-works-and-what-doesnt)
3. [Parts needed](#3-parts-needed)
4. [Wiring diagram](#4-wiring-diagram)
5. [Install software on your PC](#5-install-software-on-your-pc)
6. [Get the project](#6-get-the-project)
7. [Flash the ESP32 firmware (Bluetooth)](#7-flash-the-esp32-firmware-bluetooth)
8. [Flash the ESP32-S3 firmware (USB)](#8-flash-the-esp32-s3-firmware-usb)
9. [Assembly and first boot](#9-assembly-and-first-boot)
10. [Using the board](#10-using-the-board)
11. [Troubleshooting](#11-troubleshooting)
12. [Customization](#12-customization)
13. [Repository layout](#13-repository-layout)
14. [License, credits, and disclaimers](#14-license-credits-and-disclaimers)

---

## 1. How it works

The DGT USB board speaks **9600 baud serial** through a USB-to-serial chip (FTDI). Making it
Bluetooth requires two things a single chip cannot do together: act as a USB *host* and speak
Bluetooth Classic. That is why the kit uses **two boards**:

```
 DGT USB  ──USB──►  ESP32-S3  ──UART──►  Classic ESP32  ──Bluetooth SPP──►  tablet / PC
 (board)            (USB host)  ◄──────  (BT bridge)    ◄────────────────
```

| Board | Role |
|---|---|
| **ESP32-S3** | Acts as USB host: detects the DGT board, opens its serial port, and forwards every byte bidirectionally over UART. |
| **Classic ESP32** | Receives bytes from UART and sends them over Bluetooth SPP, and vice versa. Advertises as `DGT_BT_12345`. |

Data passes through **unmodified**: the app sees the same serial stream it would see connecting the DGT board to a PC.
The ESP32-S3 is needed because it has USB host but no Bluetooth Classic; the classic ESP32 has Bluetooth Classic but no USB host.

## 2. What works and what doesn't

| Device | Works? | Notes |
|---|---|---|
| Android | ✅ | Tested with MoveAPiece. Pair `DGT_BT_12345` in Bluetooth settings. |
| Windows | ✅ (COM port) | Bluetooth SPP appears as a virtual COM port (see [§10](#10-using-the-board)). |
| iPhone / iPad | ❌ | iOS does not allow generic Bluetooth Classic. A BLE adapter would be required (not included). |

- Only **one Bluetooth device** can be connected at a time.
- The kit is designed for **DGT boards with a USB interface**; not for RS-232 serial DGT boards or boards that already have Bluetooth.

## 3. Parts needed

| Qty | Part | Notes |
|---|---|---|
| 1 | **DGT USB** chessboard | Tested with FTDI chip. CP210x and CH34x are supported by the firmware but untested. |
| 1 | **ESP32-S3** with **two USB-C ports** (e.g. ESP32-S3-DevKitC-1 or clones) | Needs the *native (OTG) USB* port for the DGT board and the *UART/COM* port for flashing. |
| 1 | **Classic ESP32** with ESP32 chip (38-pin DevKit) | Must be the original ESP32, **not** S2/S3/C3: only it has Bluetooth Classic. If the module is a **"32U"**, an **external antenna** on the u.FL connector is required. |
| 1 | **OTG Y-cable** (USB-C OTG with power) | Connects both the DGT board and power to the S3's native port. |
| 1 | **Power bank** with two USB outputs (or two 5 V chargers) | Powers both boards and the DGT board. |
| 2 | **USB-C data cables** (charge-only cables won't work) | One for flashing firmware, one to power the classic ESP32. |
| 3 | **Dupont female-to-female** jumper wires | GND, TX, RX between the two boards. |
| (opt.) | Electronics enclosure | Also works with bare boards. |

No soldering iron, breadboard, or level shifters are needed: both boards run at 3.3 V.

## 4. Wiring diagram

![Wiring diagram](docs/schema_collegamenti.jpg)

*Wire colors are indicative; pin assignments are what matter.*

| ESP32-S3 | Classic ESP32 | Function |
|---|---|---|
| **GPIO17** (TX) | **GPIO16** (RX2) | data from DGT to Bluetooth |
| **GPIO18** (RX) | **GPIO17** (TX2) | commands from app to DGT |
| **GND** | **GND** | common ground (required) |

Standard serial rule: **TX on one board goes to RX on the other**.

**Power**
- ESP32-S3: from the power bank, through the **OTG Y-cable**, into the **native** USB port (the OTG one); the DGT board connects to the data leg of the Y-cable.
- Classic ESP32: from the power bank with a second USB-C cable, into its USB port.
- **Do not tie the 5V pins of the two boards together.** The `5V` / `5Vin` pin on DevKits is meant as an input; the S3 does not power the other board from there. Each board uses its own USB cable.

## 5. Install software on your PC

You need **ESP-IDF v5.5.x** (the 5.5 series). Do not use 6.0: the project relies on the ESP-IDF 5.x USB component.

### Windows 11
1. Download the **ESP-IDF Tools Installer** from the *Get Started* page on `docs.espressif.com` (Windows section).
2. Run it and, when asked for a version, pick **v5.5.x**. Keep the defaults. Installation downloads several components and requires internet access.
3. When finished, you will find a shortcut in the Start menu such as **"ESP-IDF 5.5 PowerShell"** (or "CMD"): this is the **ESP-IDF terminal**, preconfigured with all tools. Run all commands in this guide there.
4. Verify: in the terminal, run `idf.py --version`. It should output `ESP-IDF v5.5…`.

### Linux / macOS
Follow the official ESP-IDF *Get Started* guide for your OS, then use the same `idf.py` commands (after sourcing `. ./export.sh`). This kit has only been tested on Windows.

> Keep the path **short and without spaces**, for example `C:\dev\`. Long paths or spaces can cause build errors.

## 6. Get the project

With Git:
```
cd C:\dev
git clone https://github.com/rebefede81-bit/dgt-bluetooth-classic-adapter.git
cd dgt-bluetooth-classic-adapter
```
Or download the ZIP from GitHub (*Code → Download ZIP*) and extract it to `C:\dev\`.

### Find the boards' COM ports
Plug a board into the PC with a USB-C cable (into the **UART/COM** port, not the native OTG port) and run in the ESP-IDF terminal:
```
[System.IO.Ports.SerialPort]::GetPortNames()
```
You will see a list like `COM3 COM8`. To identify your board, unplug it, re-run the command, and see which port disappears. Below, `COMx` is a placeholder for your port.

## 7. Flash the ESP32 firmware (Bluetooth)

1. Connect the **classic ESP32** to the PC via USB-C. **Disconnect everything else** (no wires to the S3, no power bank).
2. In the ESP-IDF terminal:
```
cd C:\dev\dgt-bluetooth-classic-adapter\esp32_spp
idf.py set-target esp32
idf.py -p COMx flash monitor
```
3. If it stays stuck on `Connecting...`, hold the **BOOT** button on the board and release it as soon as flashing starts.
4. Eventually, you should see these lines in the monitor:
```
I (…) DGT_SPP: In attesa di connessione come "DGT_BT_12345"
I (…) DGT_SPP: Indirizzo Bluetooth: xx:xx:xx:xx:xx:xx
```
5. Press `Ctrl+]` to exit the monitor.

> The first build takes a few minutes. If flashing fails (not compilation), verify you passed the right port with `-p`.

## 8. Flash the ESP32-S3 firmware (USB)

1. Connect the **ESP32-S3** to the PC using the **UART/COM** port. Leave the Y-cable, DGT board, and power bank **disconnected**.
2. In the ESP-IDF terminal:
```
cd C:\dev\dgt-bluetooth-classic-adapter\s3_usb_uart
idf.py set-target esp32s3
idf.py -p COMx flash monitor
```
   The first build downloads USB drivers (CDC-ACM, FTDI, CP210x, CH34x) and the LED driver from the internet: internet access is required and it takes a few minutes.
3. In the monitor you should see:
```
I (…) DGT_USB_UART_Bridge: DGT USB -> UART Bridge - versione 2.0-uart
I (…) DGT_USB_UART_Bridge: UART1: TX=GPIO17 RX=GPIO18 115200 baud
```
   Without the DGT board attached, the board's RGB LED blinks **red** and the monitor prints a USB diagnostic message every 30 seconds: this is normal.

> The USB host portion of this firmware derives from Chessconnect DGTBLE 1.9 (see [§14](#14-license-credits-and-disclaimers)). Here, the original Bluetooth (BLE) link is replaced by forwarding data over UART.

## 9. Assembly and first boot

1. **Unplug everything from the PC.**
2. Wire the **3 Dupont jumpers** between the two boards as shown in the [table](#4-wiring-diagram): GND-GND, GPIO17(S3)→GPIO16(ESP32), GPIO18(S3)←GPIO17(ESP32).
3. Plug the **OTG Y-cable** into the S3's **native USB** port, and connect the DGT board and power bank.
4. Connect the **classic ESP32** to the power bank with its USB-C cable.
5. Turn on the power bank.

**ESP32-S3 LED**

| LED | Meaning |
|---|---|
| Blinking red | No DGT board detected |
| Blinking orange | USB device present but not yet opened |
| **Solid green** | **DGT board recognized and ready** |

If the LED does not turn green, go to [§11](#11-troubleshooting).

## 10. Using the board

### Android (tested with MoveAPiece)
1. Settings → Bluetooth → scan for devices → **`DGT_BT_12345`** → pair (no PIN required).
2. In the app, choose the **DGT Bluetooth** board: the app lists already-paired devices whose name starts with `DGT_BT`.
3. Move a piece: the app should record the move.

The app **does not scan** for new devices; it only sees already-paired ones, so pairing in system settings is mandatory.

### Windows (virtual COM port)
1. **Settings → Bluetooth & devices → Devices → Device settings**: set *Bluetooth devices discovery* to **Advanced** (otherwise Windows won't show the ESP32).
2. **Add device → Bluetooth** and select `DGT_BT_12345`.
3. Under *More Bluetooth settings → COM ports*, look for an **Outgoing** port assigned to `DGT_BT_12345` (e.g. `COM6`). If missing, click *Add → Outgoing* and pick the device.
4. In your chess software, select the DGT board and that COM port. Baud rate: **9600**.

Quick check with a serial monitor (e.g. Arduino IDE): selected COM port, 9600 baud, no line ending. Sending `D` and pressing Enter makes the DGT board start streaming moves, which show up as unreadable characters when you move a piece.

## 11. Troubleshooting

### DGT board is not recognized (red/orange LED, S3)
| S3 monitor message | Likely cause |
|---|---|
| `no device ever seen on the ESP's USB data lines` | Cable in the wrong port (needs the **native/OTG** USB port), charge-only cable, or DGT board not getting 5 V. |
| `device attached (full-speed D+ pull-up)` then `CHECK_SHORT_DEV_DESC FAILED` / `Root port reset failed` / `attached … then lost` | **Loose connection**: Y-cable not seated fully, faulty cable, or voltage sag. In the original prototype it was a loosely seated cable. |

Tests, one at a time: reseat all connectors firmly; try another Y-cable; try another power bank or wall charger; wait 10 seconds after powering the DGT board before plugging the Y-cable into the S3; try a USB flash drive instead of the DGT board to isolate board vs. DGT issues.

### Cannot flash firmware
- `Connecting...` never finishes: hold **BOOT** when flashing starts, and verify the cable is a **data** cable.
- COM port doesn't appear: swap cable; if an unknown device shows up in Device Manager, install the USB-to-serial driver (CP210x or CH340/CH343, printed on the board).
- `FAILED: CMakeFiles/flash` with nothing else: port missing, run with `-p COMx`.
- Build errors: check the version (`idf.py --version`) and try `idf.py fullclean` followed by `idf.py build`.

### Bluetooth
- **Device doesn't show up on PC**: set *Bluetooth devices discovery* to **Advanced** (§10); reboot the ESP32.
- **Doesn't show up on iPhone/iPad**: expected, iOS does not support this Bluetooth profile.
- **Pairs but app can't find it**: name must start with `DGT_BT` (it already does); re-pair the device and reopen the app.
- **Poor range**: if the module is a "32U", attach an external antenna to the u.FL connector.

### App connects but moves don't arrive
Pinpoint where data stops by checking both monitors (connect one board at a time to the PC while the other stays powered by the power bank):

| Where | What you should see | If missing |
|---|---|---|
| **ESP32-S3** monitor | `To USB:` lines when the app connects, and `From USB:` when you move a piece | No `To USB`: commands aren't reaching the S3, check GPIO17/GPIO18 wires. No `From USB`: DGT board isn't replying. |
| **Classic ESP32** monitor | `APP->S3` lines when the app connects, and `S3->UART` when you move a piece | No `S3->UART`: data isn't reaching the ESP32, check S3 GPIO17 → ESP32 GPIO16 wire and GND. No `APP->S3`: Bluetooth isn't passing data. |

The `8e 00 05 …` lines that appear when moving a piece are DGT square-update messages.

### System shuts off on its own
Some power banks turn off under low load: use a model with a "low-current" mode or a wall charger.

## 12. Customization

| What | Where |
|---|---|
| Bluetooth name (must start with `DGT_BT`) | `esp32_spp/main/main.c` → `BT_NAME` |
| Classic ESP32 UART pins | `esp32_spp/main/main.c` → `BRIDGE_RX_GPIO`, `BRIDGE_TX_GPIO` |
| ESP32-S3 UART pins | `s3_usb_uart/main/cc_bridge.h` → `BRIDGE_UART_TX_GPIO`, `BRIDGE_UART_RX_GPIO` |
| Inter-board baud rate (115200 baud) | `BRIDGE_BAUD` / `BRIDGE_UART_BAUD`: must match in both projects |
| Diagnostic logs on classic ESP32 | Set `BRIDGE_HEXDUMP` to `0` to disable them |

After any change, rebuild and re-flash the affected board. On the S3, avoid pins 19 and 20 (native USB), 35–37 (memory), and 43/44 (console).

## 13. Repository layout

```
dgt-bluetooth-classic-adapter/
├── README.md                  this guide
├── LICENSE
├── docs/
│   └── schema_collegamenti.jpg
├── esp32_spp/                 classic ESP32 firmware: UART <-> Bluetooth SPP bridge
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   └── main/main.c
├── s3_usb_uart/               ESP32-S3 firmware: USB host -> UART
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   └── main/
│       ├── main.c, cc_bridge.c, cc_bridge.h     USB <-> UART bridge
│       ├── cc_dgt_usb.c                         USB host & drivers (from Chessconnect)
│       ├── cc_board_led.c, cc_board_led.h       status LED (from Chessconnect)
│       ├── Kconfig.projbuild
│       ├── CMakeLists.txt
│       └── idf_component.yml                    dependencies downloaded on first build
```

## 14. License, credits, and disclaimers

- **License:** files written for this project are licensed under **MIT** (see `LICENSE`).
- **Credits, Chessconnect:** `cc_dgt_usb.c`, `cc_board_led.c`, `cc_board_led.h`, and `Kconfig.projbuild` in `s3_usb_uart/main/` derive from **Chessconnect DGTBLE 1.9** firmware (USB host and LED parts). They are not covered by this repository's MIT license.
- **App:** tested with **MoveAPiece** (Android), which supports Bluetooth DGT boards.
- **Trademarks:** *DGT* is a registered trademark of DGT Projects. This project is not affiliated with or endorsed by DGT Projects; the `DGT_BT_…` name is only for app compatibility.
- **Warranty and risks:** use at your own risk. The kit does not modify the chessboard, but improper power supplies or cables can damage the boards or the DGT board.
