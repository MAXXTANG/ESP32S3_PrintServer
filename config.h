#ifndef CONFIG_H
#define CONFIG_H

// ============================================================
// ESP32-S3 WiFi Print Server — configuration
// Works with any USB Printer Class device
// Target board:   ESP32-S3-N16R8
// ============================================================

// --- WiFi defaults ---
// On first boot the device starts in AP mode so you can configure WiFi.
#define DEFAULT_WIFI_SSID     ""
#define DEFAULT_WIFI_PASSWORD ""

// --- AP mode (first-time setup) ---
#define AP_SSID       "PrintServer-Setup"
#define AP_PASSWORD   "12345678"

// --- Print server ---
// Firmware version. Hand builds use this internal version; release builds from
// CI override it with the git tag (-DFW_VERSION="<tag without the v>").
#ifndef FW_VERSION
#define FW_VERSION         "1.2.3-dev"
#endif
#define PRINTER_NAME       "USB_Print_Server"
#define RAW_SOCKET_PORT    9100    // JetDirect / AppSocket port
#define WEB_SERVER_PORT    80      // Web UI port
#define MDNS_HOSTNAME      "print-server"  // default; reachable as print-server.local, changeable in the Web UI

// --- USB Host ---
#define USB_HOST_TASK_PRIORITY    5
#define USB_HOST_TASK_STACK_SIZE  8192
#define USB_BULK_CHUNK_SIZE       4096          // bytes per USB bulk transfer
#define PRINT_BUFFER_SIZE         (512 * 1024)  // 512KB print buffer (PSRAM)

// --- Status LED (optional) ---
// Many ESP32-S3 boards have no plain LED on GPIO2; adjust for your board.
#define LED_PIN           2
#define LED_WIFI_OK       1       // WiFi connected
#define LED_PRINTING      2       // Printing
#define LED_ERROR         3       // Error

// --- Network debug log ---
#define LOG_PORT          23      // plain TCP log stream: nc print-server.local 23

// --- OTA updates ---
#define OTA_HOSTNAME      "printserver"
#define OTA_PASSWORD      ""      // empty = no password

// --- Watchdog ---
#define WDT_TIMEOUT_SEC   30      // watchdog timeout in seconds

// --- NVS storage keys ---
#define NVS_NAMESPACE     "printsvr"
#define NVS_KEY_SSID      "wifi_ssid"
#define NVS_KEY_PASS      "wifi_pass"
#define NVS_KEY_HOSTNAME  "hostname"

#include "logger.h"

#endif // CONFIG_H
