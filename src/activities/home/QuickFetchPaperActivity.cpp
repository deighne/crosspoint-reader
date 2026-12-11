#include "QuickFetchPaperActivity.h"

#include <Arduino.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <WiFi.h>

#include <algorithm>
#include <cctype>

#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "network/WifiPowerSaveGuard.h"
#include "util/BookCacheUtils.h"
#include "util/ScreenshotUtil.h"

namespace {
constexpr const char* DEST_PATH = "/Today's CrossPaper.epub";

bool containsIgnoreCase(const std::string& haystack, const char* needle) {
  const size_t nLen = strlen(needle);
  if (nLen == 0 || haystack.size() < nLen) return false;
  for (size_t i = 0; i + nLen <= haystack.size(); ++i) {
    bool match = true;
    for (size_t j = 0; j < nLen; ++j) {
      if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
          std::tolower(static_cast<unsigned char>(needle[j]))) {
        match = false;
        break;
      }
    }
    if (match) return true;
  }
  return false;
}
}  // namespace

bool QuickFetchPaperActivity::resolveCrossPaperServer() {
  const auto& servers = OPDS_STORE.getServers();
  for (const auto& s : servers) {
    if (containsIgnoreCase(s.name, "crosspaper") || containsIgnoreCase(s.url, "crosspaper") ||
        containsIgnoreCase(s.name, "paper") || containsIgnoreCase(s.url, "newspaper")) {
      server = s;
      std::string base = server.url;
      while (!base.empty() && base.back() == '/') base.pop_back();
      if (containsIgnoreCase(base, ".epub")) {
        downloadUrl = base;
      } else {
        downloadUrl = base + "/today.epub";
      }
      return true;
    }
  }
  return false;
}

void QuickFetchPaperActivity::onEnter() {
  Activity::onEnter();
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);

  if (!resolveCrossPaperServer()) {
    state = State::FAILED;
    statusText = "No CrossPaper OPDS server configured.";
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

void QuickFetchPaperActivity::onExit() {
  Activity::onExit();
  if (wifiActivated) {
    WiFi.disconnect(false);
    delay(30);
    if (openReaderOnExit) {
      silentRestartToReader();
    } else {
      silentRestart();
    }
  }
}

void QuickFetchPaperActivity::exitHome() { activityManager.goHome(); }

void QuickFetchPaperActivity::onWifiReady(const bool connected) {
  if (!connected) {
    exitHome();
    return;
  }
  WiFi.setSleep(false);
  {
    RenderLock lock(*this);
    state = State::DOWNLOADING;
    statusText = "Downloading Today's CrossPaper...";
    percent = 5;
  }
  requestUpdateAndWait();
  performDownload();
}

void QuickFetchPaperActivity::performDownload() {
  WifiPowerSaveGuard psGuard;
  if (auto* fcm = renderer.getFontCacheManager()) {
    fcm->releaseSdFontCaches();
  }

  unsigned long lastPaintMs = 0;
  const auto res = HttpDownloader::downloadToFile(
      downloadUrl, DEST_PATH,
      [this, &lastPaintMs](size_t downloaded, size_t total) {
        const unsigned long now = millis();
        if (now - lastPaintMs < 350) return;
        lastPaintMs = now;
        const int p = total > 0 ? static_cast<int>(std::min<size_t>(99, (downloaded * 100) / total)) : 50;
        {
          RenderLock lock(*this);
          percent = p;
        }
        requestUpdate(true);
      },
      nullptr, server.username, server.password, server.activeCustomHeaders());

  if (res != HttpDownloader::OK) {
    RenderLock lock(*this);
    state = State::FAILED;
    statusText = "Download failed (HTTP " + std::to_string(HttpDownloader::lastStatus()) + ").";
    requestUpdate(true);
    return;
  }

  uint8_t magic[4] = {0};
  {
    HalFile check;
    if (Storage.openFileForRead("PAPER", DEST_PATH, check)) {
      check.read(magic, sizeof(magic));
    }
    if (check.isOpen()) check.close();
  }
  if (!(magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4)) {
    Storage.remove(DEST_PATH);
    RenderLock lock(*this);
    state = State::FAILED;
    statusText = "Downloaded file was not a valid EPUB.";
    requestUpdate(true);
    return;
  }

  clearBookCache(DEST_PATH);
  library::markLibraryIndexDirty();
  APP_STATE.openEpubPath = DEST_PATH;
  APP_STATE.saveToFile();
  openReaderOnExit = true;
  activityManager.goToReader(DEST_PATH);
}

void QuickFetchPaperActivity::loop() {
  if (state == State::FAILED) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      exitHome();
    }
  }
}

void QuickFetchPaperActivity::render(RenderLock&&) {
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  const int w = renderer.getScreenWidth();
  const int h = renderer.getScreenHeight();

  renderer.clearScreen();
  renderer.fillRectDither(0, 0, w, h, Color::LightGray);

  // Comic popup card
  const int cardW = w - 64;
  const int cardH = 196;
  const int cardX = 28;
  const int cardY = (h - cardH) / 2;

  renderer.fillRect(cardX + 6, cardY + 6, cardW, cardH, true);
  renderer.fillRect(cardX, cardY, cardW, cardH, false);
  renderer.drawRect(cardX, cardY, cardW, cardH, 3, true);

  // Header banner
  renderer.fillRect(cardX, cardY, cardW, 42, true);
  const char* banner = (state == State::FAILED) ? "CROSSPAPER FETCH FAILED" : "FETCHING CROSSPAPER";
  const int bw = renderer.getTextWidth(NOTOSANS_14_FONT_ID, banner, EpdFontFamily::BOLD);
  const int bh = renderer.getLineHeight(NOTOSANS_14_FONT_ID);
  renderer.drawText(NOTOSANS_14_FONT_ID, cardX + (cardW - bw) / 2, cardY + (42 - bh) / 2, banner, false,
                    EpdFontFamily::BOLD);

  UITheme::drawCenteredWrappedText(renderer, Rect{cardX + 18, cardY + 52, cardW - 36, 58}, UI_12_FONT_ID,
                                   statusText.c_str(), 2, true, EpdFontFamily::REGULAR);

  if (state == State::DOWNLOADING) {
    const int barX = cardX + 28;
    const int barY = cardY + 132;
    const int barW = cardW - 56;
    const int barH = 22;
    renderer.drawRect(barX, barY, barW, barH, 2, true);
    const int fillW = std::max(4, ((barW - 6) * std::clamp(percent, 0, 100)) / 100);
    renderer.fillRect(barX + 3, barY + 3, fillW, barH - 6, true);
  } else if (state == State::FAILED) {
    const char* hint = "Press Back or OK to return";
    const int hw = renderer.getTextWidth(SMALL_FONT_ID, hint, EpdFontFamily::REGULAR);
    renderer.drawText(SMALL_FONT_ID, cardX + (cardW - hw) / 2, cardY + 148, hint, true, EpdFontFamily::REGULAR);
  }

  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  if (state == State::DOWNLOADING && percent >= 30) {
    static bool capturedDownloadScreen = false;
    if (!capturedDownloadScreen) {
      capturedDownloadScreen = true;
      ScreenshotUtil::saveFramebufferAsBmp("/screenshots/crosspaper_fetch.bmp", renderer.getFrameBuffer(),
                                           renderer.getDisplayWidth(), renderer.getDisplayHeight());
    }
  }
}
