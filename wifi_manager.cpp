#include "wifi_manager.h"
#include <esp_task_wdt.h>

String jsonEscape(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    switch (c) {
      case '"':  out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n";  break;
      case '\r': out += "\\r";  break;
      case '\t': out += "\\t";  break;
      default:
        if ((uint8_t)c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out += c;
        }
    }
  }
  return out;
}

WiFiManager::WiFiManager()
  : _mode(WSTATE_NONE), _lastReconnectAttempt(0) {}

void WiFiManager::begin() {
  _hostname = MDNS_HOSTNAME;

  // Load saved credentials from NVS
  if (_loadCredentials() && _ssid.length() > 0) {
    Log.printf("[WiFi] Connecting to '%s'...\n", _ssid.c_str());
    if (_connectStation()) {
      Log.printf("[WiFi] ✓ Connected! IP: %s\n", getIP().c_str());
      return;
    }
    Log.println("[WiFi] ✗ Connection failed, switching to AP setup mode");
  } else {
    Log.println("[WiFi] WiFi not configured, starting AP setup mode");
  }

  _startAP();
}

void WiFiManager::task() {
  if (_mode == WSTATE_STATION && !isConnected()) {
    unsigned long now = millis();
    if (now - _lastReconnectAttempt > RECONNECT_INTERVAL) {
      _lastReconnectAttempt = now;
      Log.println("[WiFi] Connection lost, reconnecting...");
      WiFi.reconnect();
    }
  }
}

bool WiFiManager::setCredentials(const String& ssid, const String& password) {
  String oldSsid = _ssid;
  String oldPass = _password;
  _ssid = ssid;
  _password = password;

  Log.printf("[WiFi] Trying new credentials for '%s'...\n", _ssid.c_str());

  // Stop the AP while we try the station connection
  WiFi.softAPdisconnect(true);

  if (_connectStation()) {
    _saveCredentials();  // only persist credentials that actually work
    Log.printf("[WiFi] ✓ Connected! IP: %s\n", getIP().c_str());
    return true;
  }

  Log.println("[WiFi] ✗ Connection failed, restoring AP mode");
  _ssid = oldSsid;
  _password = oldPass;
  _startAP();
  return false;
}

String WiFiManager::getIP() const {
  if (_mode == WSTATE_STATION) {
    return WiFi.localIP().toString();
  } else if (_mode == WSTATE_AP_SETUP) {
    return WiFi.softAPIP().toString();
  }
  return "0.0.0.0";
}

String WiFiManager::scanNetworks() {
  Log.println("[WiFi] Scanning networks...");
  int n = WiFi.scanNetworks();

  String json = "[";
  for (int i = 0; i < n; i++) {
    if (i > 0) json += ",";
    json += "{\"ssid\":\"" + jsonEscape(WiFi.SSID(i)) + "\",";
    json += "\"rssi\":" + String(WiFi.RSSI(i)) + ",";
    json += "\"secure\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  json += "]";

  WiFi.scanDelete();
  return json;
}

bool WiFiManager::setHostname(const String& nameIn) {
  String name = nameIn;
  name.trim();
  name.toLowerCase();
  if (name.length() < 1 || name.length() > 32) return false;
  if (name[0] == '-' || name[name.length() - 1] == '-') return false;
  for (size_t i = 0; i < name.length(); i++) {
    char c = name[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  if (name == _hostname) return true;

  _hostname = name;
  _prefs.begin(NVS_NAMESPACE, false);
  _prefs.putString(NVS_KEY_HOSTNAME, _hostname);
  _prefs.end();
  _hostnameChanged = true;
  Log.printf("[WiFi] Hostname set to '%s'\n", _hostname.c_str());
  return true;
}

void WiFiManager::reconnect() {
  if (_mode == WSTATE_STATION) {
    WiFi.disconnect();
    delay(500);
    _connectStation();
  }
}

bool WiFiManager::_loadCredentials() {
  _prefs.begin(NVS_NAMESPACE, false);  // read-write: read-only open fails if the namespace doesn't exist yet
  // Check isKey() first so a fresh device doesn't log NVS NOT_FOUND errors
  _ssid = _prefs.isKey(NVS_KEY_SSID) ? _prefs.getString(NVS_KEY_SSID, "") : String("");
  _password = _prefs.isKey(NVS_KEY_PASS) ? _prefs.getString(NVS_KEY_PASS, "") : String("");
  _hostname = _prefs.isKey(NVS_KEY_HOSTNAME) ? _prefs.getString(NVS_KEY_HOSTNAME, MDNS_HOSTNAME) : String(MDNS_HOSTNAME);
  _prefs.end();

  // Migrate the old project-specific default name to the generic one
  if (_hostname == "hl1110") _hostname = MDNS_HOSTNAME;

  return _ssid.length() > 0;
}

void WiFiManager::_saveCredentials() {
  _prefs.begin(NVS_NAMESPACE, false);
  _prefs.putString(NVS_KEY_SSID, _ssid);
  _prefs.putString(NVS_KEY_PASS, _password);
  _prefs.putString(NVS_KEY_HOSTNAME, _hostname);
  _prefs.end();
  Log.println("[WiFi] Credentials saved to NVS");
}

bool WiFiManager::_connectStation() {
  WiFi.mode(WIFI_STA);
  WiFi.setHostname(_hostname.c_str());
  WiFi.begin(_ssid.c_str(), _password.c_str());

  // Wait up to 15 seconds for the connection, feeding the watchdog
  int retries = 30;
  while (WiFi.status() != WL_CONNECTED && retries-- > 0) {
    delay(500);
    Log.print(".");
    if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset();  // only if subscribed
  }
  Log.println();

  if (WiFi.status() == WL_CONNECTED) {
    _mode = WSTATE_STATION;
    return true;
  }

  WiFi.disconnect();
  return false;
}

void WiFiManager::_startAP() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  _mode = WSTATE_AP_SETUP;

  Log.println("[WiFi] AP mode started");
  Log.printf("[WiFi] SSID: %s\n", AP_SSID);
  Log.printf("[WiFi] Password: %s\n", AP_PASSWORD);
  Log.printf("[WiFi] Setup page: http://%s\n", WiFi.softAPIP().toString().c_str());
}
