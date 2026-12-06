#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include "config.h"

enum WifiState {
  WSTATE_NONE,
  WSTATE_AP_SETUP,   // AP mode (setup)
  WSTATE_STATION     // connected to the home WiFi
};

class WiFiManager {
public:
  WiFiManager();

  // Init: try the saved WiFi, fall back to AP mode on failure
  void begin();

  // Main loop handler (auto-reconnect)
  void task();

  // Try new credentials; they are saved only if the connection succeeds
  bool setCredentials(const String& ssid, const String& password);

  // State accessors
  WifiState getMode() const { return _mode; }
  bool isConnected() const { return WiFi.status() == WL_CONNECTED; }
  String getIP() const;
  String getSSID() const { return _ssid; }
  String getHostname() const { return _hostname; }

  // Validate, store and apply a new mDNS/DHCP hostname (a-z, 0-9, '-', 1-32 chars).
  // Returns false if the name is invalid. Sets the "changed" flag for the main loop.
  bool setHostname(const String& name);
  bool takeHostnameChanged() { bool c = _hostnameChanged; _hostnameChanged = false; return c; }
  int getRSSI() const { return WiFi.RSSI(); }

  // Scan for networks (returns a JSON array)
  String scanNetworks();

  // Restart the connection
  void reconnect();

private:
  WifiState _mode;
  String _ssid;
  String _password;
  String _hostname;
  volatile bool _hostnameChanged = false;
  Preferences _prefs;

  unsigned long _lastReconnectAttempt;
  static const unsigned long RECONNECT_INTERVAL = 10000;  // 10 seconds

  bool _loadCredentials();
  void _saveCredentials();
  bool _connectStation();
  void _startAP();
};

// Escape a string for embedding in a JSON string literal
String jsonEscape(const String& in);

#endif // WIFI_MANAGER_H
