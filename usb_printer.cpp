#include "usb_printer.h"
#include "config.h"
#include <esp_task_wdt.h>

UsbPrinter::UsbPrinter()
  : _state(PRINTER_DISCONNECTED),
    _clientHandle(nullptr),
    _deviceHandle(nullptr),
    _epOut(0), _epIn(0), _epOutMPS(64),
    _ifaceNum(0), _ifaceClaimed(false),
    _pendingOpenAddr(0), _pendingClose(false), _sending(false) {}

bool UsbPrinter::begin() {
  // Install the USB Host library
  usb_host_config_t hostConfig = {};
  hostConfig.skip_phy_setup = false;
  hostConfig.intr_flags = ESP_INTR_FLAG_LEVEL1;

  esp_err_t err = usb_host_install(&hostConfig);
  if (err != ESP_OK) {
    Log.printf("[USB] Host install failed: %s\n", esp_err_to_name(err));
    return false;
  }

  // Register a USB Host client
  usb_host_client_config_t clientConfig = {};
  clientConfig.is_synchronous = false;
  clientConfig.max_num_event_msg = 5;
  clientConfig.async.client_event_callback = _clientEventCallback;
  clientConfig.async.callback_arg = this;

  err = usb_host_client_register(&clientConfig, &_clientHandle);
  if (err != ESP_OK) {
    Log.printf("[USB] Client register failed: %s\n", esp_err_to_name(err));
    return false;
  }

  Log.println("[USB] Host initialized, waiting for a printer...");
  return true;
}

void UsbPrinter::task() {
  if (_clientHandle == nullptr) return;

  // One-time hint if nothing ever enumerates (usually a VBUS power problem)
  static bool everSawDevice = false, warned = false;
  if (_pendingOpenAddr != 0 || _deviceHandle != nullptr) everSawDevice = true;
  if (!everSawDevice && !warned && millis() > 20000) {
    warned = true;
    Log.println("[USB] ⚠ No USB device seen after 20s. The printer needs 5V on VBUS from the");
    Log.println("[USB]   board's USB port: bridge the board's USB-OTG/VBUS jumper or use a");
    Log.println("[USB]   powered OTG adapter/hub, then replug the printer.");
  }

  // Pump USB Host library events
  uint32_t flags = 0;
  usb_host_lib_handle_events(0, &flags);

  // Pump client events (this invokes _clientEventCallback and transfer callbacks)
  usb_host_client_handle_events(_clientHandle, 10);

  // Deferred work requested by the callbacks. Never blocks inside a callback.
  if (_pendingClose && !_sending) {
    _pendingClose = false;
    _closeDevice();
  }
  if (_pendingOpenAddr != 0 && _deviceHandle == nullptr && !_pendingClose) {
    uint8_t addr = _pendingOpenAddr;
    _pendingOpenAddr = 0;
    _openDevice(addr);
  }
}

void UsbPrinter::_clientEventCallback(const usb_host_client_event_msg_t* eventMsg, void* arg) {
  UsbPrinter* self = (UsbPrinter*)arg;
  self->_handleClientEvent(eventMsg);
}

// Runs inside usb_host_client_handle_events(): only record what happened.
void UsbPrinter::_handleClientEvent(const usb_host_client_event_msg_t* eventMsg) {
  switch (eventMsg->event) {
    case USB_HOST_CLIENT_EVENT_NEW_DEV:
      Log.printf("[USB] New device detected, address: %d\n", eventMsg->new_dev.address);
      _pendingOpenAddr = eventMsg->new_dev.address;
      break;

    case USB_HOST_CLIENT_EVENT_DEV_GONE:
      Log.println("[USB] Device disconnected");
      if (_deviceHandle != nullptr) {
        _state = PRINTER_DISCONNECTED;
        _pendingClose = true;
      }
      _pendingOpenAddr = 0;
      break;

    default:
      break;
  }
}

bool UsbPrinter::_openDevice(uint8_t devAddr) {
  esp_err_t err = usb_host_device_open(_clientHandle, devAddr, &_deviceHandle);
  if (err != ESP_OK) {
    Log.printf("[USB] Failed to open device: %s\n", esp_err_to_name(err));
    _deviceHandle = nullptr;
    return false;
  }

  _state = PRINTER_CONNECTED;

  // Read the device descriptor
  const usb_device_desc_t* devDesc = nullptr;
  err = usb_host_get_device_descriptor(_deviceHandle, &devDesc);
  if (err != ESP_OK || devDesc == nullptr) {
    Log.printf("[USB] Failed to read device descriptor: %s\n", esp_err_to_name(err));
    _closeDevice();
    return false;
  }
  Log.printf("[USB] VID: 0x%04X, PID: 0x%04X\n", devDesc->idVendor, devDesc->idProduct);

  // Provisional name from VID/PID; replaced by the printer's own IEEE 1284
  // Device ID (MFG/MDL) below when it can be read.
  char ids[24];
  snprintf(ids, sizeof(ids), "%04X:%04X", devDesc->idVendor, devDesc->idProduct);
  _manufacturer = _vendorName(devDesc->idVendor);
  _product = String("USB printer ") + ids;

  // Best source: the string descriptors the printer reports about itself.
  // The host stack already read and cached them during enumeration.
  usb_device_info_t info;
  if (usb_host_device_info(_deviceHandle, &info) == ESP_OK) {
    String m = _usbString(info.str_desc_manufacturer);
    String p = _usbString(info.str_desc_product);
    String sn = _usbString(info.str_desc_serial_num);
    if (m.length()) _manufacturer = m;
    if (p.length()) _product = p;
    Log.printf("[USB] Descriptor strings: manufacturer='%s' product='%s' serial='%s'\n",
               m.c_str(), p.c_str(), sn.c_str());
  }

  // Find the Printer interface
  if (!_findPrinterInterface()) {
    Log.println("[USB] No Printer interface found, not a printer");
    _closeDevice();
    return false;
  }

  // Claim the interface
  if (!_claimInterface()) {
    Log.println("[USB] Failed to claim the printer interface");
    _closeDevice();
    return false;
  }

  // Read the IEEE 1284 Device ID (optional) and use it to name the printer
  if (_getDeviceId()) {
    String mfg = _deviceIdField("MFG:", "MANUFACTURER:");
    String mdl = _deviceIdField("MDL:", "MODEL:");
    if (mfg.length()) _manufacturer = mfg;
    if (mdl.length()) _product = mdl;
  }
  Log.printf("[USB] Manufacturer: %s\n", _manufacturer.c_str());
  Log.printf("[USB] Product: %s\n", _product.c_str());

  _state = PRINTER_READY;
  Log.println("[USB] ✓ Printer ready");
  return true;
}

// Convert a cached USB string descriptor (UTF-16LE) to a UTF-8 String
String UsbPrinter::_usbString(const usb_str_desc_t* d) {
  String out;
  if (d == nullptr || d->bLength < 4) return out;
  int n = (d->bLength - 2) / 2;
  for (int i = 0; i < n; i++) {
    uint16_t c = d->wData[i];
    if (c == 0) break;
    if (c < 0x80) {
      out += (char)c;
    } else if (c < 0x800) {
      out += (char)(0xC0 | (c >> 6));
      out += (char)(0x80 | (c & 0x3F));
    } else {
      out += (char)(0xE0 | (c >> 12));
      out += (char)(0x80 | ((c >> 6) & 0x3F));
      out += (char)(0x80 | (c & 0x3F));
    }
  }
  out.trim();
  return out;
}

// Friendly name for common printer vendors (fallback when no Device ID is available)
String UsbPrinter::_vendorName(uint16_t vid) {
  switch (vid) {
    case 0x03F0: return "HP";
    case 0x04F9: return "Brother";
    case 0x04A9: return "Canon";
    case 0x04B8: return "Epson";
    case 0x04E8: return "Samsung";
    case 0x043D: return "Lexmark";
    case 0x0924: return "Xerox";
    case 0x05CA: return "Ricoh";
    case 0x0482: return "Kyocera";
    case 0x04DA: return "Panasonic";
    case 0x06BC: return "Oki";
    default: {
      char buf[16];
      snprintf(buf, sizeof(buf), "VID 0x%04X", vid);
      return String(buf);
    }
  }
}

// Extract a "KEY:value;" field from the IEEE 1284 Device ID string
String UsbPrinter::_deviceIdField(const char* key1, const char* key2) {
  const char* keys[2] = {key1, key2};
  for (int k = 0; k < 2; k++) {
    int start = _deviceId.indexOf(keys[k]);
    if (start < 0) continue;
    start += strlen(keys[k]);
    int end = _deviceId.indexOf(';', start);
    if (end < 0) end = _deviceId.length();
    String v = _deviceId.substring(start, end);
    v.trim();
    if (v.length()) return v;
  }
  return "";
}

bool UsbPrinter::_findPrinterInterface() {
  const usb_config_desc_t* configDesc = nullptr;
  esp_err_t err = usb_host_get_active_config_descriptor(_deviceHandle, &configDesc);
  if (err != ESP_OK || configDesc == nullptr) {
    Log.printf("[USB] Failed to read config descriptor: %s\n", esp_err_to_name(err));
    return false;
  }

  _epIn = 0;
  _epOut = 0;

  const uint8_t* p = (const uint8_t*)configDesc;
  const uint16_t totalLen = configDesc->wTotalLength;
  int offset = 0;

  // Walk all descriptors looking for a Printer-class interface (alt setting 0)
  while (offset + 2 <= totalLen) {
    const usb_standard_desc_t* desc = (const usb_standard_desc_t*)(p + offset);
    if (desc->bLength < 2) break;

    if (desc->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
      const usb_intf_desc_t* ifaceDesc = (const usb_intf_desc_t*)desc;

      if (ifaceDesc->bInterfaceClass == USB_CLASS_PRINTER &&
          ifaceDesc->bInterfaceSubClass == USB_SUBCLASS_PRINTER &&
          ifaceDesc->bAlternateSetting == 0) {

        _ifaceNum = ifaceDesc->bInterfaceNumber;
        Log.printf("[USB] Found Printer interface #%d, protocol: %d\n",
                      _ifaceNum, ifaceDesc->bInterfaceProtocol);

        // Scan the endpoints that follow, up to the next interface descriptor
        int epOffset = offset + desc->bLength;
        while (epOffset + 2 <= totalLen) {
          const usb_standard_desc_t* epDescRaw = (const usb_standard_desc_t*)(p + epOffset);
          if (epDescRaw->bLength < 2) break;
          if (epDescRaw->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) break;

          if (epDescRaw->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
            const usb_ep_desc_t* epDesc = (const usb_ep_desc_t*)epDescRaw;

            if ((epDesc->bmAttributes & USB_BM_ATTRIBUTES_XFERTYPE_MASK) == USB_BM_ATTRIBUTES_XFER_BULK) {
              if (epDesc->bEndpointAddress & 0x80) {
                _epIn = epDesc->bEndpointAddress;
                Log.printf("[USB] Bulk IN endpoint: 0x%02X\n", _epIn);
              } else {
                _epOut = epDesc->bEndpointAddress;
                _epOutMPS = epDesc->wMaxPacketSize & 0x7FF;
                if (_epOutMPS == 0) _epOutMPS = 64;
                Log.printf("[USB] Bulk OUT endpoint: 0x%02X, MPS: %d\n", _epOut, _epOutMPS);
              }
            }
          }
          epOffset += epDescRaw->bLength;
        }

        return (_epOut != 0);  // the OUT endpoint is mandatory
      }
    }
    offset += desc->bLength;
  }

  return false;
}

bool UsbPrinter::_claimInterface() {
  esp_err_t err = usb_host_interface_claim(_clientHandle, _deviceHandle, _ifaceNum, 0);
  if (err != ESP_OK) {
    Log.printf("[USB] Failed to claim interface: %s\n", esp_err_to_name(err));
    return false;
  }
  _ifaceClaimed = true;
  Log.printf("[USB] Claimed interface #%d\n", _ifaceNum);
  return true;
}

void UsbPrinter::_closeDevice() {
  if (_deviceHandle != nullptr) {
    if (_ifaceClaimed) {
      usb_host_interface_release(_clientHandle, _deviceHandle, _ifaceNum);
      _ifaceClaimed = false;
    }
    usb_host_device_close(_clientHandle, _deviceHandle);
    _deviceHandle = nullptr;
  }
  _state = PRINTER_DISCONNECTED;
  _epOut = 0;
  _epIn = 0;
  _deviceId = "";
  _manufacturer = "";
  _product = "";
  Log.println("[USB] Device closed");
}

// Wait for a transfer callback to set `done`. When called from the USB host
// task we must pump events ourselves; from other tasks the host task does it.
bool UsbPrinter::_waitFor(volatile bool& done, uint32_t timeoutMs, bool pumpEvents) {
  uint32_t start = millis();
  while (!done && (millis() - start) < timeoutMs) {
    if (pumpEvents) {
      usb_host_client_handle_events(_clientHandle, 10);
    } else {
      if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset();  // long prints must not trip the watchdog
      vTaskDelay(pdMS_TO_TICKS(1));
    }
  }
  return done;
}

// Called from the USB host task only.
bool UsbPrinter::_getDeviceId() {
  if (_deviceHandle == nullptr) return false;

  usb_transfer_t* transfer = nullptr;
  esp_err_t err = usb_host_transfer_alloc(sizeof(usb_setup_packet_t) + 256, 0, &transfer);
  if (err != ESP_OK) return false;

  volatile bool done = false;
  transfer->device_handle = _deviceHandle;
  transfer->bEndpointAddress = 0;
  transfer->callback = [](usb_transfer_t* t) { *(volatile bool*)t->context = true; };
  transfer->context = (void*)&done;
  transfer->timeout_ms = 3000;

  // Setup packet for GET_DEVICE_ID
  usb_setup_packet_t* setup = (usb_setup_packet_t*)transfer->data_buffer;
  setup->bmRequestType = USB_BM_REQUEST_TYPE_DIR_IN |
                         USB_BM_REQUEST_TYPE_TYPE_CLASS |
                         USB_BM_REQUEST_TYPE_RECIP_INTERFACE;
  setup->bRequest = USB_PRINTER_GET_DEVICE_ID;
  setup->wValue = 0;           // config index
  setup->wIndex = (uint16_t)(_ifaceNum << 8);  // GET_DEVICE_ID: interface in the high byte, alt setting 0 in the low byte
  setup->wLength = 256;
  transfer->num_bytes = sizeof(usb_setup_packet_t) + 256;

  err = usb_host_transfer_submit_control(_clientHandle, transfer);
  if (err != ESP_OK) {
    usb_host_transfer_free(transfer);
    return false;
  }

  if (!_waitFor(done, 4000, true)) {
    // Never free a transfer that may still be in flight
    Log.println("[USB] GET_DEVICE_ID timed out");
    return false;
  }

  if (transfer->status == USB_TRANSFER_STATUS_COMPLETED &&
      transfer->actual_num_bytes > (int)sizeof(usb_setup_packet_t) + 2) {
    uint8_t* data = transfer->data_buffer + sizeof(usb_setup_packet_t);
    int avail = transfer->actual_num_bytes - sizeof(usb_setup_packet_t);
    int len = (data[0] << 8) | data[1];  // big-endian length, includes the 2 length bytes
    if (len > avail) len = avail;
    if (len > 2) {
      _deviceId = String((const char*)(data + 2)).substring(0, len - 2);
      Log.printf("[USB] Device ID: %s\n", _deviceId.c_str());
    }
  }

  usb_host_transfer_free(transfer);
  return _deviceId.length() > 0;
}

// Called from the main loop task. Does not pump USB events; the USB host task
// does that and fires the transfer callbacks.
int UsbPrinter::sendData(const uint8_t* data, size_t length) {
  if (_state != PRINTER_READY || _deviceHandle == nullptr || _epOut == 0) {
    return -1;
  }

  _sending = true;
  _state = PRINTER_BUSY;

  usb_transfer_t* transfer = nullptr;
  if (usb_host_transfer_alloc(USB_BULK_CHUNK_SIZE, 0, &transfer) != ESP_OK) {
    if (_state == PRINTER_BUSY) _state = PRINTER_READY;
    _sending = false;
    return -1;
  }

  volatile bool done = false;
  transfer->device_handle = _deviceHandle;
  transfer->bEndpointAddress = _epOut;
  transfer->timeout_ms = 0;  // printers legitimately NAK while busy; we time out ourselves
  transfer->callback = [](usb_transfer_t* t) { *(volatile bool*)t->context = true; };
  transfer->context = (void*)&done;

  size_t totalSent = 0;
  bool leaked = false;

  while (totalSent < length && _state == PRINTER_BUSY) {
    size_t chunk = min((size_t)USB_BULK_CHUNK_SIZE, length - totalSent);
    memcpy(transfer->data_buffer, data + totalSent, chunk);
    transfer->num_bytes = chunk;
    done = false;

    if (usb_host_transfer_submit(transfer) != ESP_OK) {
      Log.println("[USB] Transfer submit failed");
      break;
    }

    // The printer may need a long time to drain its buffer (page printing)
    if (!_waitFor(done, 60000, false)) {
      Log.println("[USB] Transfer timed out, flushing endpoint");
      usb_host_endpoint_halt(_deviceHandle, _epOut);
      usb_host_endpoint_flush(_deviceHandle, _epOut);
      if (!_waitFor(done, 2000, false)) {
        leaked = true;  // still owned by the host stack; do not free
      }
      usb_host_endpoint_clear(_deviceHandle, _epOut);
      break;
    }

    if (transfer->status != USB_TRANSFER_STATUS_COMPLETED) {
      Log.printf("[USB] Transfer failed (status %d), sent %d / %d bytes\n",
                    (int)transfer->status, (int)totalSent, (int)length);
      break;
    }

    totalSent += transfer->actual_num_bytes;
  }

  if (!leaked) usb_host_transfer_free(transfer);
  if (_state == PRINTER_BUSY) _state = PRINTER_READY;
  _sending = false;
  return (int)totalSent;
}

// Must be called from the USB host task (it pumps events while waiting).
bool UsbPrinter::softReset() {
  if (_deviceHandle == nullptr) return false;

  usb_transfer_t* transfer = nullptr;
  esp_err_t err = usb_host_transfer_alloc(sizeof(usb_setup_packet_t), 0, &transfer);
  if (err != ESP_OK) return false;

  volatile bool done = false;
  transfer->device_handle = _deviceHandle;
  transfer->bEndpointAddress = 0;
  transfer->callback = [](usb_transfer_t* t) { *(volatile bool*)t->context = true; };
  transfer->context = (void*)&done;
  transfer->timeout_ms = 1000;

  usb_setup_packet_t* setup = (usb_setup_packet_t*)transfer->data_buffer;
  setup->bmRequestType = USB_BM_REQUEST_TYPE_DIR_OUT |
                         USB_BM_REQUEST_TYPE_TYPE_CLASS |
                         USB_BM_REQUEST_TYPE_RECIP_INTERFACE;
  setup->bRequest = USB_PRINTER_SOFT_RESET;
  setup->wValue = 0;
  setup->wIndex = _ifaceNum;
  setup->wLength = 0;
  transfer->num_bytes = sizeof(usb_setup_packet_t);

  err = usb_host_transfer_submit_control(_clientHandle, transfer);
  if (err != ESP_OK) {
    usb_host_transfer_free(transfer);
    return false;
  }

  if (!_waitFor(done, 1500, true)) return false;  // leave in-flight transfer alone

  bool success = (transfer->status == USB_TRANSFER_STATUS_COMPLETED);
  usb_host_transfer_free(transfer);

  if (success) Log.println("[USB] Printer reset");
  return success;
}
