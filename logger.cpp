#include "logger.h"
#include "config.h"
#include <esp_log.h>
#include <stdarg.h>

NetLog Log;

void NetLog::begin() {
  _mutex = xSemaphoreCreateRecursiveMutex();
  _ring = (uint8_t*)ps_malloc(RING_SIZE);
  if (!_ring) _ring = (uint8_t*)malloc(RING_SIZE);
  // Route ESP-IDF / Arduino log_x() output through us as well
  esp_log_set_vprintf(&NetLog::_vprintfHook);
}

int NetLog::_vprintfHook(const char* fmt, va_list args) {
  char buf[256];
  int n = vsnprintf(buf, sizeof(buf), fmt, args);
  if (n > 0) Log.write((const uint8_t*)buf, n < (int)sizeof(buf) ? n : sizeof(buf) - 1);
  return n;
}

size_t NetLog::write(const uint8_t* buf, size_t size) {
  Serial.write(buf, size);
  if (!_ring || !_mutex) return size;

  // Recursive mutex: Serial/log paths may re-enter on the same task
  if (xSemaphoreTakeRecursive(_mutex, pdMS_TO_TICKS(20)) != pdTRUE) return size;
  for (size_t i = 0; i < size; i++) {
    _ring[_head % RING_SIZE] = buf[i];
    _head++;
  }
  xSemaphoreGiveRecursive(_mutex);
  return size;
}

void NetLog::_copyOut(uint32_t from, uint8_t* dst, size_t n) {
  for (size_t i = 0; i < n; i++) dst[i] = _ring[(from + i) % RING_SIZE];
}

String NetLog::read(uint32_t since, uint32_t& next, size_t maxBytes) {
  String out;
  if (!_ring || !_mutex) { next = 0; return out; }
  xSemaphoreTakeRecursive(_mutex, portMAX_DELAY);
  uint32_t oldest = _head > RING_SIZE ? _head - RING_SIZE : 0;
  if (since < oldest || since > _head) since = oldest;  // lagging, or the device rebooted
  size_t n = _head - since;
  if (n > maxBytes) { since = _head - maxBytes; n = maxBytes; }
  if (n > 0) {
    out.reserve(n);
    uint8_t chunk[256];
    size_t done = 0;
    while (done < n) {
      size_t c = min(sizeof(chunk), n - done);
      _copyOut(since + done, chunk, c);
      out.concat((const char*)chunk, c);
      done += c;
    }
  }
  next = _head;
  xSemaphoreGiveRecursive(_mutex);
  return out;
}

void NetLog::startServer() {
  if (_server) return;
  _server = new WiFiServer(LOG_PORT);
  _server->begin();
  _server->setNoDelay(true);
  Log.printf("[Log] Network log listening on port %d (nc <host> %d)\n", LOG_PORT, LOG_PORT);
}

void NetLog::task() {
  if (!_server || !_ring) return;

  // Accept new viewers; replay the buffered history to them
  if (_server->hasClient()) {
    WiFiClient c = _server->accept();
    bool placed = false;
    for (uint8_t i = 0; i < MAX_CLIENTS && !placed; i++) {
      if (!_clients[i] || !_clients[i].connected()) {
        _clients[i] = c;
        _clients[i].setTimeout(150);  // a stuck viewer must not stall the main loop for long
        _clients[i].setNoDelay(true);
        xSemaphoreTakeRecursive(_mutex, portMAX_DELAY);
        _pos[i] = _head > RING_SIZE ? _head - RING_SIZE : 0;
        xSemaphoreGiveRecursive(_mutex);
        placed = true;
      }
    }
    if (!placed) c.stop();
  }

  // Push pending bytes to every connected viewer
  for (uint8_t i = 0; i < MAX_CLIENTS; i++) {
    if (!_clients[i]) continue;
    if (!_clients[i].connected()) { _clients[i].stop(); continue; }

    uint32_t head;
    xSemaphoreTakeRecursive(_mutex, portMAX_DELAY);
    head = _head;
    uint32_t oldest = head > RING_SIZE ? head - RING_SIZE : 0;
    if (_pos[i] < oldest) _pos[i] = oldest;
    xSemaphoreGiveRecursive(_mutex);

    size_t pending = head - _pos[i];
    size_t n = min(pending, (size_t)512);
    if (n > 0) {
      uint8_t chunk[512];
      xSemaphoreTakeRecursive(_mutex, portMAX_DELAY);
      _copyOut(_pos[i], chunk, n);
      xSemaphoreGiveRecursive(_mutex);
      size_t w = _clients[i].write(chunk, n);
      _pos[i] += w;
    }
  }
}
