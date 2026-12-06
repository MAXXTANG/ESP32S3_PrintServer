// ============================================================
//  ESP32-S3 WiFi Print Server
//  Share any USB printer over WiFi (Raw Socket / JetDirect)
//
//  Hardware: ESP32-S3-N16R8 (16MB Flash / 8MB PSRAM)
//  How it works: ESP32-S3 USB Host -> printer
//                WiFi Raw Socket (port 9100) <- Mac
//                mDNS discovery + Web UI + OTA
//
//  Author: MassTang
//  Date:   2026-05
// ============================================================

#include <WiFi.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "usb_printer.h"
#include "wifi_manager.h"
#include "print_server.h"
#include "web_ui.h"

// --- Global objects ---
UsbPrinter   usbPrinter;
WiFiManager  wifiMgr;
PrintServer  printSvr(usbPrinter);
WebUI        webUI(wifiMgr, usbPrinter, printSvr);

// --- USB Host background task ---
TaskHandle_t usbTaskHandle = NULL;

void usbHostTask(void* param) {
  Log.println("[Task] USB Host task started");

  while (true) {
    usbPrinter.task();
    vTaskDelay(pdMS_TO_TICKS(10));  // 10ms interval
  }
}

// --- mDNS setup ---
void setupMDNS() {
  String hostStr = wifiMgr.getHostname();  // keep alive: c_str() of a temporary would dangle
  const char* host = hostStr.c_str();
  MDNS.end();  // no-op on first start; needed when the hostname changes
  if (MDNS.begin(host)) {
    // Advertise the Raw Socket print service
    MDNS.addService("pdl-datastream", "tcp", RAW_SOCKET_PORT);

    // Advertise the HTTP management UI
    MDNS.addService("http", "tcp", WEB_SERVER_PORT);

    Log.printf("[mDNS] ✓ Registered %s.local\n", host);
    Log.printf("[mDNS]   Print: socket://%s.local:%d\n", host, RAW_SOCKET_PORT);
    Log.printf("[mDNS]   Admin: http://%s.local\n", host);
  } else {
    Log.println("[mDNS] ✗ Failed to start");
  }
}

// --- OTA setup ---
void setupOTA() {
  ArduinoOTA.setHostname(OTA_HOSTNAME);

  if (strlen(OTA_PASSWORD) > 0) {
    ArduinoOTA.setPassword(OTA_PASSWORD);
  }

  ArduinoOTA.onStart([]() {
    String type = (ArduinoOTA.getCommand() == U_FLASH)
                  ? "sketch" : "filesystem";
    Log.printf("[OTA] Starting update: %s\n", type.c_str());
  });

  ArduinoOTA.onEnd([]() {
    Log.println("\n[OTA] Update complete!");
  });

  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    Log.printf("[OTA] Progress: %u%%\r", (progress / (total / 100)));
  });

  ArduinoOTA.onError([](ota_error_t error) {
    Log.printf("[OTA] Error [%u]: ", error);
    switch (error) {
      case OTA_AUTH_ERROR:    Log.println("Auth failed"); break;
      case OTA_BEGIN_ERROR:   Log.println("Begin failed"); break;
      case OTA_CONNECT_ERROR: Log.println("Connect failed"); break;
      case OTA_RECEIVE_ERROR: Log.println("Receive failed"); break;
      case OTA_END_ERROR:     Log.println("End failed"); break;
    }
  });

  ArduinoOTA.begin();
  Log.println("[OTA] ✓ OTA updates enabled");
}

// --- LED status ---
void setLED(int mode) {
  switch (mode) {
    case LED_WIFI_OK:
      digitalWrite(LED_PIN, HIGH);
      break;
    case LED_PRINTING:
      // Blinking is handled in loop()
      break;
    case LED_ERROR:
      digitalWrite(LED_PIN, LOW);
      break;
  }
}

// ============================================================
//  setup()
// ============================================================
void setup() {
  Serial.begin(115200);
  Log.begin();  // from here on all output is also available over the network
  delay(1000);

  Log.println();
  Log.println("╔══════════════════════════════════════╗");
  Log.printf("║   ESP32-S3 WiFi Print Server v%-5s ║\n", FW_VERSION);
  Log.println("║   USB printer -> WiFi bridge        ║");
  Log.println("╚══════════════════════════════════════╝");
  Log.println();

  // Why did we (re)boot? A brownout here points at a weak USB power source.
  {
    esp_reset_reason_t rr = esp_reset_reason();
    const char* names[] = {"unknown","power-on","external pin","software","panic/exception","interrupt WDT",
                           "task WDT","other WDT","deep sleep","BROWNOUT","SDIO","USB","JTAG","eFuse","power glitch","CPU lock-up"};
    Log.printf("[SYS] Reset reason: %s (%d)\n", (int)rr < 16 ? names[(int)rr] : "?", (int)rr);
  }

  // LED
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  // Memory info
  Log.printf("[SYS] Free Heap:  %d KB\n", ESP.getFreeHeap() / 1024);
  Log.printf("[SYS] Free PSRAM: %d KB\n", ESP.getFreePsram() / 1024);
  Log.printf("[SYS] Flash Size: %d MB\n", ESP.getFlashChipSize() / (1024 * 1024));
  Log.println();

  // 1. Initialize USB Host
  Log.println("=== Initializing USB Host ===");
  if (usbPrinter.begin()) {
    // Create the USB Host background task on core 1
    xTaskCreatePinnedToCore(
      usbHostTask,
      "usb_host",
      USB_HOST_TASK_STACK_SIZE,
      NULL,
      USB_HOST_TASK_PRIORITY,
      &usbTaskHandle,
      1  // core 1
    );
  } else {
    Log.println("[USB] ✗ USB Host init failed! Check the wiring");
  }
  Log.println();

  // 2. Initialize WiFi
  Log.println("=== Initializing WiFi ===");
  wifiMgr.begin();
  Log.println();

  Log.startServer();  // network log viewer (works in STA and AP mode)

  // 3. Network services (mDNS/OTA) start from loop() once WiFi is connected
  //    (so they also work after WiFi is configured through the Web UI)

  // 4. Start the print server
  Log.println("=== Initializing print server ===");
  printSvr.begin();
  Log.println();

  // 5. Start the Web UI
  Log.println("=== Initializing Web UI ===");
  webUI.begin();
  Log.println();

  // 6. Start the watchdog. The Arduino core may already have initialized the
  //    task watchdog, in which case esp_task_wdt_init() fails: reconfigure instead.
  esp_task_wdt_config_t wdtConfig = {};
  wdtConfig.timeout_ms = WDT_TIMEOUT_SEC * 1000;
  wdtConfig.idle_core_mask = 0;   // only watch the Arduino loop task
  wdtConfig.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&wdtConfig) != ESP_OK) {
    esp_task_wdt_init(&wdtConfig);
  }
  esp_task_wdt_add(NULL);  // harmless if the loop task is already subscribed

  // Done
  Log.println("════════════════════════════════════════");
  Log.println("  System ready!");
  if (wifiMgr.isConnected()) {
    Log.printf("  Print address: socket://%s:%d\n", wifiMgr.getIP().c_str(), RAW_SOCKET_PORT);
    Log.printf("  Web UI: http://%s.local\n", wifiMgr.getHostname().c_str());
  } else {
    Log.printf("  Connect to WiFi '%s' to set up\n", AP_SSID);
    Log.printf("  Setup page: http://%s\n", wifiMgr.getIP().c_str());
  }
  Log.println("════════════════════════════════════════");

  setLED(wifiMgr.isConnected() ? LED_WIFI_OK : LED_ERROR);
}

// ============================================================
//  loop()
// ============================================================
void loop() {
  // Feed the watchdog
  esp_task_wdt_reset();

  // WiFi management (auto-reconnect)
  wifiMgr.task();

  // Network log viewer
  Log.task();

  // Print server
  printSvr.task();

  // Web UI
  webUI.task();

  // Start mDNS + OTA once WiFi is up (retried if WiFi comes up later)
  static bool netServicesStarted = false;
  if (wifiMgr.isConnected()) {
    if (!netServicesStarted) {
      netServicesStarted = true;
      setupMDNS();
      setupOTA();
      setLED(LED_WIFI_OK);
    }
    ArduinoOTA.handle();

    // Hostname changed from the Web UI: re-announce over mDNS
    if (wifiMgr.takeHostnameChanged()) setupMDNS();
  }

  // Blink the LED while printing, restore the idle state afterwards
  static unsigned long lastBlink = 0;
  static bool wasPrinting = false;
  bool printing = printSvr.getCurrentJob().active;
  if (printing) {
    if (millis() - lastBlink > 200) {
      lastBlink = millis();
      digitalWrite(LED_PIN, !digitalRead(LED_PIN));
    }
  } else if (wasPrinting) {
    setLED(wifiMgr.isConnected() ? LED_WIFI_OK : LED_ERROR);
  }
  wasPrinting = printing;

  // Short delay so the CPU doesn't spin flat out
  delay(1);
}
