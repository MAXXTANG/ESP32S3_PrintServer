#include "print_server.h"

PrintServer::PrintServer(UsbPrinter& printer)
  : _printer(printer),
    _server(RAW_SOCKET_PORT),
    _totalJobs(0), _totalBytes(0),
    _buffer(nullptr), _bufferSize(0) {

  _currentJob = {false, 0, 0, 0, ""};
}

bool PrintServer::begin() {
  // Allocate the print buffer in PSRAM
  _bufferSize = PRINT_BUFFER_SIZE;
  _buffer = (uint8_t*)ps_malloc(_bufferSize);

  if (_buffer == nullptr) {
    // PSRAM unavailable: fall back to a small heap buffer
    _bufferSize = 8192;
    _buffer = (uint8_t*)malloc(_bufferSize);
    Log.println("[Print] ⚠ PSRAM unavailable, using an 8KB buffer");
  } else {
    Log.printf("[Print] ✓ Allocated %dKB buffer in PSRAM\n", (int)(_bufferSize / 1024));
  }

  if (_buffer == nullptr) {
    Log.println("[Print] ✗ Failed to allocate buffer!");
    return false;
  }

  _server.begin();
  _server.setNoDelay(true);
  Log.printf("[Print] ✓ Raw Socket server started on port %d\n", RAW_SOCKET_PORT);
  return true;
}

void PrintServer::task() {
  // New incoming connection?
  if (_server.hasClient()) {
    if (_client && _client.connected()) {
      // A job is already in progress, reject the newcomer
      WiFiClient rejected = _server.accept();
      Log.printf("[Print] Rejected connection from %s (printer busy)\n",
                    rejected.remoteIP().toString().c_str());
      rejected.stop();
    } else {
      // Finish bookkeeping for a previous job whose client already vanished
      if (_currentJob.active) _finishJob();
      _client = _server.accept();
      if (_client) {
        _currentJob = {
          true,
          0, 0,
          millis(),
          _client.remoteIP().toString()
        };
        Log.printf("[Print] ← New print job from %s\n", _currentJob.clientIP.c_str());
      }
    }
  }

  // Service the active job
  if (_client && _client.connected()) {
    _handleClient();
  } else if (_currentJob.active) {
    // Drain any data that arrived right before the client closed
    if (_client && _client.available()) {
      _handleClient();
    } else {
      _finishJob();
    }
  }
}

void PrintServer::_finishJob() {
  unsigned long elapsed = millis() - _currentJob.startTime;
  Log.printf("[Print] ✓ Job finished: %u bytes received, %u sent, took %lums\n",
                (unsigned)_currentJob.bytesReceived, (unsigned)_currentJob.bytesSent, elapsed);
  _totalJobs++;
  _totalBytes += _currentJob.bytesReceived;
  _currentJob.active = false;
  _client.stop();
}

void PrintServer::_handleClient() {
  if (!_client.available()) return;

  // Is a printer attached at all? (BUSY/READY both count as attached)
  if (!_printer.isConnected()) {
    Log.println("[Print] ✗ Printer not connected, discarding data");
    while (_client.available()) {
      int n = _client.read(_buffer, min((size_t)_client.available(), _bufferSize));
      if (n <= 0) break;
      _currentJob.bytesReceived += n;
    }
    return;
  }

  // Read data and forward it to the printer
  while (_client.available()) {
    size_t available = _client.available();
    size_t toRead = min(available, _bufferSize);
    int bytesRead = _client.read(_buffer, toRead);
    if (bytesRead <= 0) break;

    _currentJob.bytesReceived += bytesRead;

    // Send to the USB printer (blocks until the printer has accepted it all)
    int sent = _printer.sendData(_buffer, bytesRead);
    if (sent > 0) _currentJob.bytesSent += sent;
    if (sent < bytesRead) {
      Log.printf("[Print] ⚠ USB send incomplete (%d of %d bytes), %u bytes received so far\n",
                    sent < 0 ? 0 : sent, bytesRead, (unsigned)_currentJob.bytesReceived);
      if (!_printer.isConnected()) break;  // printer gone, stop pushing data
    }

    // Progress report roughly every 100KB
    if (_currentJob.bytesReceived % (100 * 1024) < (size_t)bytesRead) {
      Log.printf("[Print] Progress: %uKB received / %uKB sent\n",
                    (unsigned)(_currentJob.bytesReceived / 1024),
                    (unsigned)(_currentJob.bytesSent / 1024));
    }

    yield();
  }
}
