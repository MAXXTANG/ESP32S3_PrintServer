#ifndef LOGGER_H
#define LOGGER_H

#include <Arduino.h>
#include <WiFi.h>

// Log sink that tees everything to:
//   1. the serial port (UART),
//   2. a RAM ring buffer (so a late-joining viewer sees recent history, including boot),
//   3. TCP clients on LOG_PORT (connect with: nc <host>.local 23),
//   4. the Web UI log card (/api/log).
// It also captures the ESP-IDF / Arduino log_e()/log_i() output.
class NetLog : public Print {
public:
  // Call once, after Serial.begin()
  void begin();
  // Call once WiFi (STA or AP) is up; starts the TCP log server
  void startServer();
  // Call from loop(): pushes new log bytes to TCP clients
  void task();

  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* buf, size_t size) override;

  // Copy log bytes starting at absolute offset `since`. Returns the text and
  // sets `next` to the offset to ask for next time.
  String read(uint32_t since, uint32_t& next, size_t maxBytes = 8192);

private:
  static const size_t RING_SIZE = 16384;
  static const uint8_t MAX_CLIENTS = 2;

  uint8_t* _ring = nullptr;
  uint32_t _head = 0;               // total bytes ever written
  SemaphoreHandle_t _mutex = nullptr;
  WiFiServer* _server = nullptr;
  WiFiClient _clients[MAX_CLIENTS];
  uint32_t _pos[MAX_CLIENTS] = {0};

  void _copyOut(uint32_t from, uint8_t* dst, size_t n);
  static int _vprintfHook(const char* fmt, va_list args);
};

extern NetLog Log;

#endif // LOGGER_H
