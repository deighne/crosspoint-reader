#include "RemoteDebugServer.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>
#include <WebServer.h>
#include <WiFi.h>

#include <cstring>
#include <memory>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "WifiCredentialStore.h"

namespace {
constexpr uint16_t REMOTE_DEBUG_PORT = 8181;
constexpr unsigned long WIFI_RETRY_INTERVAL_MS = 15000;

std::unique_ptr<WebServer> server;
bool mdnsStarted = false;
bool paused = false;
unsigned long lastWifiAttemptMs = 0;
bool injectedThisTick = false;

void writeBmpHeader1Bit(uint8_t* hdr, int phyWidth, int phyHeight) {
  const uint32_t rowSizePadded = ((phyWidth + 31) / 32) * 4;
  const uint32_t dataSize = rowSizePadded * static_cast<uint32_t>(phyHeight);
  const uint32_t fileSize = 62 + dataSize;
  std::memset(hdr, 0, 62);
  hdr[0] = 'B';
  hdr[1] = 'M';
  std::memcpy(&hdr[2], &fileSize, 4);
  uint32_t offset = 62;
  std::memcpy(&hdr[10], &offset, 4);
  uint32_t dib = 40;
  std::memcpy(&hdr[14], &dib, 4);
  int32_t w = phyWidth;
  int32_t h = phyHeight;
  std::memcpy(&hdr[18], &w, 4);
  std::memcpy(&hdr[22], &h, 4);
  uint16_t planes = 1;
  uint16_t bpp = 1;
  std::memcpy(&hdr[26], &planes, 2);
  std::memcpy(&hdr[28], &bpp, 2);
  std::memcpy(&hdr[34], &dataSize, 4);
  // Palette: index 0 = black (0x000000), index 1 = white (0xFFFFFF) matching ScreenshotUtil.cpp
  hdr[54] = 0x00;
  hdr[55] = 0x00;
  hdr[56] = 0x00;
  hdr[57] = 0x00;
  hdr[58] = 0xFF;
  hdr[59] = 0xFF;
  hdr[60] = 0xFF;
  hdr[61] = 0x00;
}

void sendScreenshotBmp(GfxRenderer& renderer) {
  const uint8_t* fb = renderer.getFrameBuffer();
  if (!fb) {
    server->send(500, "text/plain", "Framebuffer unavailable");
    return;
  }
  const int width = renderer.getDisplayWidth();
  const int height = renderer.getDisplayHeight();
  const int phyWidth = height;
  const int phyHeight = width;
  const uint32_t rowSizePadded = ((phyWidth + 31) / 32) * 4;
  constexpr size_t kMaxRowSize = 68;
  if (rowSizePadded > kMaxRowSize) {
    server->send(500, "text/plain", "Row size too large");
    return;
  }

  uint8_t hdr[62];
  writeBmpHeader1Bit(hdr, phyWidth, phyHeight);
  const size_t totalBytes = sizeof(hdr) + rowSizePadded * static_cast<size_t>(phyHeight);

  server->setContentLength(totalBytes);
  server->send(200, "image/bmp", "");
  WiFiClient client = server->client();
  client.write(hdr, sizeof(hdr));

  uint8_t rowBuffer[kMaxRowSize];
  for (int outY = 0; outY < phyHeight; ++outY) {
    std::memset(rowBuffer, 0, rowSizePadded);
    const int srcX = width - 1 - outY;
    for (int outX = 0; outX < phyWidth; ++outX) {
      const int srcY = phyWidth - 1 - outX;
      const int fbIndex = srcY * (width / 8) + (srcX / 8);
      const uint8_t pixel = (fb[fbIndex] >> (7 - (srcX % 8))) & 0x01;
      rowBuffer[outX / 8] |= pixel << (7 - (outX % 8));
    }
    client.write(rowBuffer, rowSizePadded);
  }
}

bool parseButtonKey(const String& key, MappedInputManager::Button& out) {
  if (key == "confirm" || key == "ok" || key == "enter") {
    out = MappedInputManager::Button::Confirm;
  } else if (key == "back" || key == "esc") {
    out = MappedInputManager::Button::Back;
  } else if (key == "up") {
    out = MappedInputManager::Button::Up;
  } else if (key == "down") {
    out = MappedInputManager::Button::Down;
  } else if (key == "left") {
    out = MappedInputManager::Button::Left;
  } else if (key == "right") {
    out = MappedInputManager::Button::Right;
  } else if (key == "power") {
    out = MappedInputManager::Button::Power;
  } else {
    return false;
  }
  return true;
}

void ensureWifiConnected() {
  if (WiFi.status() == WL_CONNECTED) return;
  const unsigned long now = millis();
  if (lastWifiAttemptMs != 0 && (now - lastWifiAttemptMs) < WIFI_RETRY_INTERVAL_MS) return;
  lastWifiAttemptMs = now;

  WIFI_STORE.loadFromFile();
  auto cred = WIFI_STORE.findCredential(WIFI_STORE.getLastConnectedSsid());
  if (!cred && WIFI_STORE.getCredentialCount() > 0) {
    cred = WIFI_STORE.getCredentialAt(0);
  }
  if (!cred || cred->ssid.empty()) return;

  LOG_INF("RDBG", "Connecting Wi-Fi to %s for Remote Debug", cred->ssid.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.begin(cred->ssid.c_str(), cred->password.c_str());
}

void startServer(GfxRenderer& renderer, MappedInputManager& mappedInput) {
  server = std::make_unique<WebServer>(REMOTE_DEBUG_PORT);
  server->on("/status", HTTP_GET, []() {
    char buf[192];
    std::snprintf(buf, sizeof(buf), "{\"ip\":\"%s\",\"rssi\":%d,\"freeHeap\":%u}",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI(), static_cast<unsigned>(ESP.getFreeHeap()));
    server->send(200, "application/json", buf);
  });
  server->on("/screenshot.bmp", HTTP_GET, [&renderer]() { sendScreenshotBmp(renderer); });
  server->on("/api/screenshot", HTTP_GET, [&renderer]() { sendScreenshotBmp(renderer); });
  const auto handleBtn = [&mappedInput]() {
    String key = server->arg("key");
    key.toLowerCase();
    MappedInputManager::Button btn;
    if (!parseButtonKey(key, btn)) {
      server->send(400, "application/json", "{\"error\":\"unknown key\"}");
      return;
    }
    const bool isLong = (server->arg("long") == "1" || server->arg("long") == "true");
    mappedInput.injectVirtualButton(btn, isLong);
    injectedThisTick = true;
    server->send(200, "application/json", "{\"ok\":true}");
  };
  server->on("/btn", HTTP_POST, handleBtn);
  server->on("/btn", HTTP_GET, handleBtn);
  server->on("/file", HTTP_GET, []() {
    String path = server->arg("path");
    if (path.isEmpty()) {
      server->send(400, "text/plain", "missing path");
      return;
    }
    HalFile f;
    if (!Storage.openFileForRead("RDBG", path.c_str(), f)) {
      server->send(404, "text/plain", "not found");
      return;
    }
    const size_t sz = static_cast<size_t>(f.size());
    server->setContentLength(sz);
    server->send(200, "application/octet-stream", "");
    WiFiClient client = server->client();
    uint8_t buf[1024];
    while (f.available()) {
      const int n = f.read(buf, sizeof(buf));
      if (n <= 0) break;
      client.write(buf, static_cast<size_t>(n));
    }
    f.close();
  });
  server->begin();
  if (!mdnsStarted) {
    mdnsStarted = MDNS.begin("crosspoint");
  }
  LOG_INF("RDBG", "Remote debug HTTP server started on http://%s:%u", WiFi.localIP().toString().c_str(),
          REMOTE_DEBUG_PORT);
}
}  // namespace

bool RemoteDebugServer::tick(GfxRenderer& renderer, MappedInputManager& mappedInput) {
  if (!SETTINGS.remoteDebug || paused) {
    if (server) stop();
    return false;
  }

  ensureWifiConnected();
  if (WiFi.status() != WL_CONNECTED) {
    if (server) stop();
    return false;
  }

  if (!server) {
    startServer(renderer, mappedInput);
  }

  injectedThisTick = false;
  server->handleClient();
  return injectedThisTick;
}

void RemoteDebugServer::setPaused(const bool p) {
  paused = p;
  if (paused) stop();
}

void RemoteDebugServer::stop() {
  if (server) {
    server->stop();
    server.reset();
  }
}

bool RemoteDebugServer::isRunning() { return server != nullptr; }
