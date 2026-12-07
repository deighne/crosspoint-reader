#include "SendToLibraryActivity.h"

#include <Arduino.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <KOReaderCredentialStore.h>
#include <Logging.h>
#include <SecureHttpClient.h>
#include <WiFi.h>
#include <esp_heap_caps.h>

#include <cstdlib>

#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr size_t MAX_UPLOAD_BYTES = 16 * 1024 * 1024;
}

void SendToLibraryActivity::onEnter() {
  Activity::onEnter();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);

  if (!FsHelpers::checkFileExtension(bookPath, ".epub")) {
    state = State::FAILED;
    statusText = "Only EPUB files can be sent to library.";
    requestUpdate();
    return;
  }

  if (!KOREADER_STORE.hasCredentials() || KOREADER_STORE.getServerUrl().empty()) {
    state = State::FAILED;
    statusText = "Configure sync server & login first.";
    requestUpdate();
    return;
  }

  wifiActivated = true;
  if (WiFi.status() == WL_CONNECTED) {
    onWifiReady(true);
    return;
  }

  statusText = "Connecting to Wi-Fi...";
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiReady(!result.isCancelled); });
}

void SendToLibraryActivity::onExit() {
  Activity::onExit();
  if (wifiActivated) {
    WiFi.disconnect(false);
    WiFi.mode(WIFI_OFF);
    wifiActivated = false;
  }
}

void SendToLibraryActivity::onWifiReady(const bool connected) {
  if (!connected || WiFi.status() != WL_CONNECTED) {
    state = State::FAILED;
    statusText = "Wi-Fi connection cancelled.";
    requestUpdate();
    return;
  }

  state = State::UPLOADING;
  statusText = "Sending to Jellyfin library...";
  requestUpdate();
  performUpload();
}

void SendToLibraryActivity::performUpload() {
  GUI.drawPopup(renderer, "Sending to library...");

  HalFile file;
  if (!Storage.openFileForRead("SEND", bookPath, file)) {
    state = State::FAILED;
    statusText = "Could not open EPUB on SD card.";
    requestUpdate();
    return;
  }

  const uint64_t fileSize64 = file.size();
  if (fileSize64 == 0 || fileSize64 > MAX_UPLOAD_BYTES) {
    file.close();
    state = State::FAILED;
    statusText = "EPUB is empty or exceeds 16 MB limit.";
    requestUpdate();
    return;
  }

  const size_t fileSize = static_cast<size_t>(fileSize64);
  uint8_t* buffer = static_cast<uint8_t*>(heap_caps_malloc(fileSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!buffer) {
    buffer = static_cast<uint8_t*>(std::malloc(fileSize));
  }
  if (!buffer) {
    file.close();
    state = State::FAILED;
    statusText = "Not enough memory to buffer EPUB.";
    requestUpdate();
    return;
  }

  size_t totalRead = 0;
  while (totalRead < fileSize) {
    const int n = file.read(buffer + totalRead, fileSize - totalRead);
    if (n <= 0) break;
    totalRead += static_cast<size_t>(n);
  }
  file.close();

  if (totalRead != fileSize) {
    std::free(buffer);
    state = State::FAILED;
    statusText = "Failed reading EPUB from SD card.";
    requestUpdate();
    return;
  }

  std::string url = KOREADER_STORE.getServerUrl();
  while (!url.empty() && url.back() == '/') url.pop_back();
  url += "/api/v1/library/upload";

  const size_t slash = bookPath.find_last_of('/');
  const std::string filename = (slash == std::string::npos) ? bookPath : bookPath.substr(slash + 1);

  freeink::SecureHttpClient http;
  if (!http.begin(url)) {
    std::free(buffer);
    state = State::FAILED;
    statusText = "Invalid sync server URL.";
    requestUpdate();
    return;
  }
  for (const auto& header : KOREADER_STORE.getCustomHeaders()) {
    if (!header.name.empty()) http.addHeader(header.name, header.value);
  }
  http.addHeader("x-auth-user", KOREADER_STORE.getUsername());
  http.addHeader("x-auth-key", KOREADER_STORE.getMd5Password());
  http.addHeader("X-Book-Filename", filename);
  http.addHeader("Content-Type", "application/epub+zip");

  const int status = http.sendRequest("POST", buffer, fileSize);
  std::free(buffer);

  if (status >= 200 && status < 300) {
    state = State::DONE;
    statusText = "Sent to Jellyfin: " + filename;
  } else {
    state = State::FAILED;
    statusText = "Upload failed (HTTP " + std::to_string(status) + ").";
    LOG_ERR("SEND", "Library upload failed HTTP %d", status);
  }
  requestUpdate();
}

void SendToLibraryActivity::loop() {
  if (state == State::DONE || state == State::FAILED) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      finish();
    }
  }
}

void SendToLibraryActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto area = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  GUI.drawHeader(renderer, Rect{0, 0, renderer.getScreenWidth(), UITheme::getInstance().getMetrics().headerHeight},
                 "Send to Library", nullptr, false);

  const int midY = area.y + area.height / 2 - 20;
  UITheme::drawCenteredWrappedText(renderer, Rect{area.x + 16, midY - 40, area.width - 32, 40}, UI_12_FONT_ID,
                                   bookTitle.c_str(), 2, true, EpdFontFamily::BOLD);
  UITheme::drawCenteredWrappedText(renderer, Rect{area.x + 16, midY + 10, area.width - 32, 60}, UI_10_FONT_ID,
                                   statusText.c_str(), 3, true, EpdFontFamily::REGULAR);

  if (state == State::DONE || state == State::FAILED) {
    GUI.drawButtonHints(renderer, "Back", "", "", "");
  }
  renderer.displayBuffer();
}
