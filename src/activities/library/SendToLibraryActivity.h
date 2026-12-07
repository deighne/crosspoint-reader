#pragma once

#include <string>

#include "activities/Activity.h"

class SendToLibraryActivity final : public Activity {
 public:
  explicit SendToLibraryActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string bookPath,
                                 std::string bookTitle)
      : Activity("SendToLibrary", renderer, mappedInput),
        bookPath(std::move(bookPath)),
        bookTitle(std::move(bookTitle)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == State::WIFI || state == State::UPLOADING; }

 private:
  enum class State { WIFI, UPLOADING, DONE, FAILED };

  State state = State::WIFI;
  std::string bookPath;
  std::string bookTitle;
  std::string statusText;
  bool wifiActivated = false;

  void onWifiReady(bool connected);
  void performUpload();
};
