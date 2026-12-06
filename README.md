# ESP32-S3 WiFi Print Server

Turn a USB-only printer into a wireless network printer using an ESP32-S3 dev board.


<p align="center">
  <img src="images/setup.jpg" width="600" alt="ESP32-S3 connected to Brother HL-1110">
</p>

<p align="center">
  <img src="images/hello_world.jpg" width="400" alt="Hello World test print">
</p>

<p align="center"><i>ESP32-S3 + Brother HL-1110 = WiFi Printer. Hello, World!</i></p>

## What It Does

This project turns an **ESP32-S3** into a transparent WiFi-to-USB print bridge. Your computer sends print data over WiFi, and the ESP32 forwards it to the printer via USB Host — no Raspberry Pi needed, just a $10 microcontroller.

```
[Computer] ~~~WiFi~~~ [ESP32-S3] ---USB--- [Printer]
```

Originally built for the **Brother HL-1110**, but should work with any USB printer that supports standard USB Printer Class (most do).

## Features

- **Raw Socket (Port 9100)** — JetDirect/AppSocket protocol, works natively with macOS, Windows, and Linux
- **Web Management UI** — Dark-themed dashboard to monitor printer status, configure WiFi, and restart the device
- **Auto WiFi Setup** — Boots into AP mode on first run; connect and configure via browser
- **mDNS Discovery** — Access via `print-server.local` instead of memorizing IP addresses
- **Network Debug Log** — Serial output mirrored to the web UI and to `nc <host> 23`
- **Web Firmware Update** — Upload a `.bin` from the web UI
- **Configurable Hostname** — Change the `.local` name in the web UI
- **OTA Updates** — Update firmware wirelessly from Arduino IDE
- **PSRAM Buffer** — 512KB print buffer in PSRAM handles large print jobs
- **Auto Reconnect** — Automatically reconnects to WiFi if connection drops
- **Watchdog Timer** — Auto-recovers from crashes

## Hardware Required

| Component | Notes |
|-----------|-------|
| ESP32-S3 dev board (N16R8 recommended) | Dual Type-C, 16MB Flash, 8MB PSRAM |
| USB OTG adapter | Type-C male → USB-A female, **must support OTG/Host mode** |
| USB printer cable | Type-A to Type-B (usually comes with the printer) |
| 5V USB power supply | Any phone charger works |
| **Powered USB hub (recommended)** | Provides VBUS 5V to the printer for reliable detection |

### Wiring

```
ESP32-S3 (Dual Type-C board)
├── USB Port ──► OTG Adapter ──► (Powered USB Hub) ──► Printer USB Cable ──► Printer
└── UART Port ──► 5V Power Supply (or computer for programming)
```

> **Important:** The USB OTG adapter must support Host mode. Regular charging adapters won't work. A powered USB hub between the ESP32 and printer is recommended for reliable USB device detection.

## Software Setup

### 1. Install Arduino IDE

Download [Arduino IDE 2.x](https://www.arduino.cc/en/software) and install the ESP32 board package:

- Go to **File → Preferences**
- Add to **Additional Board Manager URLs**:
  ```
  https://espressif.github.io/arduino-esp32/package_esp32_index.json
  ```
- Go to **Tools → Board → Board Manager**, search `esp32`, install **esp32 by Espressif Systems**

### 2. Board Settings

| Setting | Value |
|---------|-------|
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | Disabled |
| USB Mode | USB-OTG (TinyUSB) |
| PSRAM | OPI PSRAM |
| Flash Size | 16MB (128Mb) |
| Partition Scheme | 16M Flash (3MB APP/9.9MB FATFS) |
| Upload Mode | UART0 / Hardware CDC |

> **USB Mode must be USB-OTG (TinyUSB)** for USB Host to work.

### 3. Upload

1. Connect ESP32's **UART port** to your computer
2. Open `ESP32S3_PrintServer.ino` in Arduino IDE
3. Click **Upload**
4. If upload fails, hold **BOOT**, press **RST**, release RST, wait 2 seconds, release BOOT

## First-Time Setup

### 1. Connect Printer

1. Plug the printer into the ESP32's **USB port** via OTG adapter (use a powered USB hub if needed)
2. Power the ESP32 via the **UART port**
3. Open Serial Monitor (115200 baud) — you should see:
   ```
   [USB] VID: 0x04F9, PID: 0x002D
   [USB] Manufacturer: <vendor>
   [USB] Product: <model>
   [USB] ✓ Printer ready
   ```

### 2. Configure WiFi

1. Connect your phone/computer to WiFi network **PrintServer-Setup** (password: `12345678`)
2. Open **http://192.168.4.1** in your browser
3. Click **Scan** to find available networks
4. Select your WiFi, enter password, click **Connect**
5. The page will show the new IP address

### 3. Add Printer on Mac

1. Open **System Settings → Printers & Scanners**
2. Click **Add Printer**
3. Select the **IP** tab
4. Configure:

| Field | Value |
|-------|-------|
| Protocol | HP Jetdirect - Socket |
| Address | `print-server.local` or the ESP32's IP address |
| Queue | (leave empty) |
| Name | Network Printer |
| Use | Select the driver for your printer model |

5. Click **Add** — done!

### Add Printer on Windows

1. Open **Settings → Devices → Printers & Scanners**
2. Click **Add a printer or scanner**
3. Click **The printer that I want isn't listed**
4. Select **Add a printer using TCP/IP address**
5. Device type: **TCP/IP Device**
6. Hostname or IP address: ESP32's IP
7. Port: `9100`
8. Select the appropriate Brother driver

## Web Management UI

Access the dashboard at `http://print-server.local` (or the ESP32's IP address):

- **Printer Status** — Connected/Disconnected, model info, active print job progress
- **WiFi Config** — Scan and connect to networks, signal strength
- **System Info** — Uptime, memory usage, total print jobs
- **Device Restart** — Remote restart button

## Project Structure

```
ESP32S3_PrintServer/
├── ESP32S3_PrintServer.ino   # Main sketch — setup & loop
├── config.h                  # All configuration constants
├── usb_printer.h / .cpp      # USB Host driver for printer class devices
├── wifi_manager.h / .cpp     # WiFi STA/AP management with NVS persistence
├── print_server.h / .cpp     # Raw Socket server (port 9100)
├── web_ui.h / .cpp           # Web dashboard (HTML/CSS/JS embedded)
└── GUIDE.md                  # Detailed setup guide (Chinese)
```

## Architecture

```
┌─────────────┐        WiFi         ┌──────────────────┐
│  Computer   │ ◄──────────────────► │    ESP32-S3      │
│             │  Raw Socket :9100   │                  │
│  Printer    │                     │ ┌──────────────┐ │    USB     ┌────────────┐
│  Driver     │ ── print data ────► │ │ Print Server │ │ ────────► │  Printer   │
│             │                     │ └──────────────┘ │ USB Host  │            │
│  Browser    │ ◄──── HTTP ───────► │ ┌──────────────┐ │           └────────────┘
│             │  Dashboard :80      │ │   Web UI     │ │
└─────────────┘                     │ └──────────────┘ │
                                    │ ┌──────────────┐ │
                                    │ │ WiFi Manager │ │
                                    │ └──────────────┘ │
                                    │ ┌──────────────┐ │
                                    │ │  mDNS + OTA  │ │
                                    │ └──────────────┘ │
                                    └──────────────────┘
```

## Troubleshooting

**Printer not detected:**
- Make sure you're using a real OTG adapter (not a charging adapter)
- Use a powered USB hub between ESP32 and printer
- Try unplugging and replugging the USB cable after ESP32 boots
- Check Serial Monitor for `[USB]` messages

**Can't connect to WiFi:**
- ESP32 only supports **2.4GHz WiFi** (not 5GHz)
- Check SSID and password are correct
- If stuck, re-flash the firmware to reset WiFi settings

**Mac can't find printer:**
- Make sure Mac and ESP32 are on the same network
- Try using IP address instead of `.local` hostname
- Test connectivity: `nc -z <ESP32_IP> 9100`
- Make sure the Brother driver is installed

**Prints garbled text or blank pages:**
- Use **HP Jetdirect - Socket** protocol (not IPP or LPD)
- Select the correct printer driver (e.g., Brother HL-1110, not Generic PostScript)

## Adapting for Other Printers

This project should work with most USB printers that implement the standard USB Printer Class (bInterfaceClass = 0x07). To adapt:

1. In `usb_printer.cpp`, update the VID/PID identification in `_openDevice()` for your printer model
2. In `config.h`, update `PRINTER_NAME` and `MDNS_HOSTNAME`
3. On your computer, select the correct driver for your printer model

## Configuration

Edit `config.h` to customize:

| Constant | Default | Description |
|----------|---------|-------------|
| `AP_SSID` | `PrintServer-Setup` | AP mode network name |
| `AP_PASSWORD` | `12345678` | AP mode password |
| `MDNS_HOSTNAME` | `print-server` | mDNS hostname (access via `<name>.local`) |
| `RAW_SOCKET_PORT` | `9100` | Print server port |
| `PRINT_BUFFER_SIZE` | `512 * 1024` | Print buffer size (in PSRAM) |
| `LED_PIN` | `2` | Status LED GPIO pin |
| `OTA_PASSWORD` | `""` | OTA update password (empty = no password) |
| `WDT_TIMEOUT_SEC` | `30` | Watchdog timeout in seconds |

## Releases

Pushing a version tag (`vX.Y`, `vX.YZ`, `vX.Y.Z`) builds the firmware in GitHub Actions and publishes a release with two files. The tag (without the `v`) becomes the firmware version shown in the web UI and logs. Builds you make by hand keep the internal version from `config.h` (`FW_VERSION`, e.g. `1.2.3-dev`).

- `print-server-<tag>-update.bin` — upload in the web UI (*Firmware Update*) to upgrade a running device
- `print-server-<tag>-full.bin` — first install / recovery: `esptool.py --chip esp32s3 write_flash 0x0 <file>`

```bash
git tag v1.05 && git push origin v1.05
```

## License

MIT License — see [LICENSE](LICENSE) for details.
