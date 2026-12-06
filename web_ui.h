#ifndef WEB_UI_H
#define WEB_UI_H

#include <Arduino.h>
#include <WebServer.h>
#include "wifi_manager.h"
#include "usb_printer.h"
#include "print_server.h"
#include "config.h"

class WebUI {
public:
  WebUI(WiFiManager& wifi, UsbPrinter& printer, PrintServer& printSvr);

  void begin();
  void task();

private:
  WebServer _server;
  WiFiManager& _wifi;
  UsbPrinter& _printer;
  PrintServer& _printSvr;

  // Route handlers
  void _handleRoot();
  void _handleStatus();
  void _handleWifiScan();
  void _handleWifiConnect();
  void _handleRestart();
  void _handleHostname();
  void _handleLog();
  void _handleUpdateDone();
  void _handleUpdateUpload();

  bool _updateOk = false;
  bool _updateStarted = false;
  bool _updateFirstChunk = true;
  String _updateError;
  void _handleNotFound();

  // Build the HTML page
  String _generatePage();
};

#endif // WEB_UI_H
