#pragma once

#include <string>

#include "OpdsServerStore.h"
#include "activities/Activity.h"

class QuickFetchPaperActivity final : public Activity {
 public:
  explicit QuickFetchPaperActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("QuickFetchPaper", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == State::WIFI || state == State::DOWNLOADING; }

 private:
  enum class State { WIFI, DOWNLOADING, FAILED };

  State state = State::WIFI;
  OpdsServer server;
  std::string downloadUrl;
  std::string statusText;
  int percent = 0;
  bool wifiActivated = false;
  bool openReaderOnExit = false;

  bool resolveCrossPaperServer();
  void onWifiReady(bool connected);
  void performDownload();
  void exitHome();
};
