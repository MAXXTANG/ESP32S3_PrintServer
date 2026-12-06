# ESP32-S3 WiFi Print Server — Complete Guide

> Share any USB printer over WiFi from a Mac

---

## Hardware Requirements

| Item | Spec | Notes |
|------|------|-------|
| Dev board | ESP32-S3-N16R8 (dual Type-C) | |
| Printer | Brother HL-1110 | USB connection |
| USB OTG adapter | Type-C male → USB-A female | **Key part** |
| USB cable | USB-A male → USB-B male | The printer's original cable |
| Power | 5V USB charger + Type-C cable | Powers the ESP32 |

### Wiring

```
[Mac] ~~~WiFi~~~ [ESP32-S3] ---USB OTG--- [Brother HL-1110]
                     |
         (other Type-C port: power / flashing)
```

**The two Type-C ports on the ESP32-S3:**
- **USB port (labelled USB):** OTG adapter → printer (USB Host mode)
- **UART port (labelled COM/UART):** connect to the computer for flashing, then use for power

> ⚠️ **Important:** The adapter must be a real "Type-C male → USB-A female" OTG adapter, not a plain charging cable. Search for "USB-C OTG adapter".

---

## Software Setup

### Option A: PlatformIO (command line)

```bash
pio run -t upload
pio device monitor
```

`platformio.ini` already contains the board settings (16MB flash, OPI PSRAM, 16MB partition table).

### Option B: Arduino IDE

#### Step 1: Install Arduino IDE

1. Download and install [Arduino IDE 2.x](https://www.arduino.cc/en/software)

#### Step 2: Install ESP32 board support (core 3.x)

1. **File → Preferences**
2. Add to **Additional Board Manager URLs**:
   ```
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
3. **Tools → Board → Board Manager**
4. Search `esp32` and install **esp32 by Espressif Systems** (latest version)

#### Step 3: Board settings

Under the **Tools** menu:

| Setting | Value |
|---------|-------|
| Board | ESP32S3 Dev Module |
| USB CDC On Boot | Disabled |
| USB Mode | USB-OTG (TinyUSB) |
| PSRAM | OPI PSRAM |
| Flash Size | 16MB |
| Partition Scheme | 16M Flash (3MB APP/9.9MB FATFS) |
| Upload Mode | UART0 / Hardware CDC |
| Port | Your serial port |

> ⚠️ **Choose USB-OTG (TinyUSB) as the USB Mode**, otherwise the USB port cannot act as a host.

#### Step 4: Open the project

1. Open `ESP32S3_PrintServer.ino` in Arduino IDE
2. The `.h` and `.cpp` files in the same folder load automatically
3. Check that all tabs are present (config.h, usb_printer.h/cpp, wifi_manager.h/cpp, print_server.h/cpp, web_ui.h/cpp)

#### Step 5: Flash

1. Connect the ESP32's **UART port** to your computer with a Type-C cable
2. Click **Upload** (→ button)
3. If flashing fails, hold **BOOT**, tap **RST**, release RST, wait a few seconds, then release BOOT

---

## First-Time Setup

### Step 1: Connect the printer

1. After flashing, connect the printer to the ESP32's **USB port** through the OTG adapter
2. Power the board through the other Type-C port (or keep it on the computer)
3. Open the serial monitor (115200 baud)
4. You should see something like:
   ```
   [USB] New device detected, address: 1
   [USB] VID: 0x04F9, PID: 0x002D
   [USB] Manufacturer: <vendor>
   [USB] Product: <model>
   [USB] ✓ Printer ready
   ```

### Step 2: Configure WiFi

1. On a phone or computer, look for the WiFi network **PrintServer-Setup**
2. Password: **12345678**
3. Open **http://192.168.4.1** in a browser
4. In the web UI:
   - Click **Scan** to find networks
   - Select your WiFi network
   - Enter the password
   - Click **Connect**
5. After a successful connection the page shows the new IP address (your device leaves the setup network at that point, so reconnect to your normal WiFi and open that address)

### Step 3: Set up the Mac

1. Make sure the Brother HL-1110 driver is installed on the Mac
   - Download: [Brother driver download page](https://support.brother.com/g/b/downloadtop.aspx?c=us_ot&lang=en&prod=hl1110_us_eu_as)
   - macOS may already include it

2. Open **System Settings → Printers & Scanners**

3. Click **Add Printer** (+ button)

4. Select the **IP** tab

5. Fill in:
   | Field | Value |
   |-------|-------|
   | Protocol | HP Jetdirect - Socket |
   | Address | `print-server.local` or the ESP32's IP |
   | Queue | leave empty |
   | Name | Network Printer |
   | Use | Select the driver for your printer model |

6. Click **Add**

7. Done! You can now pick this printer from any app.

---

## Daily Use

- **Printing:** like any network printer, just choose it on the Mac
- **Web UI:** open `http://print-server.local` to see the status
- **Printer not responding:** click Restart in the web UI, or replug the ESP32's power
- **Hostname:** change it under Settings in the web UI (default `print-server`)
- **Firmware update:** build a `.bin` (`pio run`, file at `.pio/build/esp32s3/firmware.bin`) and upload it in the web UI's Firmware Update card; the device restarts by itself. `pio run -e ota -t upload --upload-port <ip>` flashes wirelessly from the command line.
- **OTA updates:** in Arduino IDE the network port `printserver` appears in the Port menu for wireless firmware updates

---

## Debugging Without a Serial Cable

All log output (the same lines as the serial monitor, including boot messages and the reset reason) is also available over the network:

- **Web UI:** the **Debug Log** card at the bottom of the dashboard
- **Terminal:** `nc print-server.local 23` (up to 2 viewers, recent history is replayed on connect)

The boot log starts with `Reset reason:`. `BROWNOUT` means the USB power source is too weak: use a proper 5V charger.

---

## Troubleshooting

### Printer not detected

- Make sure you are using an OTG adapter (not a plain charging cable)
- Make sure it is plugged into the USB port (not the UART port)
- Try replugging the USB cable
- Check the serial monitor for `[USB]` messages

### Cannot connect to WiFi

- Check that the SSID and password are correct
- The ESP32 only supports **2.4GHz WiFi**, not 5GHz
- If the saved network is unreachable at boot the device falls back to AP setup mode; connect to `PrintServer-Setup` again to reconfigure

### Mac cannot find the printer

- Make sure the Mac and the ESP32 are on the same WiFi network
- Try the IP address instead of `.local`
- Make sure the Brother driver is installed
- Test the connection in Terminal: `nc -z <ESP32_IP> 9100` (should succeed)

### Garbage or blank pages

- Make sure the Mac uses the Brother HL-1110 driver (not Generic PostScript)
- The protocol must be **HP Jetdirect - Socket**, not IPP or LPD

---

## Advanced: Changing Settings

Edit `config.h` to change:

- `AP_SSID` / `AP_PASSWORD`: name and password of the setup access point
- `MDNS_HOSTNAME`: mDNS name (default `print-server`)
- `RAW_SOCKET_PORT`: print port (default 9100, rarely needs changing)
- `PRINT_BUFFER_SIZE`: print buffer size (default 512KB)
- `USB_BULK_CHUNK_SIZE`: bytes per USB bulk transfer (default 4096)
- `LED_PIN`: status LED pin

---

## Architecture

```
┌─────────────┐         WiFi          ┌──────────────────┐
│    Mac      │ ◄───────────────────► │    ESP32-S3      │
│             │   Raw Socket :9100    │                  │
│ Brother     │                       │ ┌──────────────┐ │     USB      ┌────────────┐
│ Driver      │ ─── print data ─────► │ │ Print Server │ │ ──────────► │ Brother    │
│             │                       │ └──────────────┘ │  USB Host   │ HL-1110    │
│ Safari      │ ◄───── HTTP ────────► │ ┌──────────────┐ │             └────────────┘
│             │   Web UI :80          │ │   Web UI     │ │
└─────────────┘                       │ └──────────────┘ │
                                      │ ┌──────────────┐ │
                                      │ │ WiFi Manager │ │
                                      │ └──────────────┘ │
                                      │ ┌──────────────┐ │
                                      │ │  mDNS + OTA  │ │
                                      │ └──────────────┘ │
                                      └──────────────────┘
```

---

## Parts Shopping Tips

1. **USB-C OTG adapter** (Type-C male → USB-A female)
   - Make sure it supports OTG / Host mode

2. **5V USB charger** (to power the ESP32)
   - Any phone charger, 1A or more

---

*Created: 2026-05-20*
