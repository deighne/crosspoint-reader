#pragma once

class GfxRenderer;
class MappedInputManager;

class RemoteDebugServer {
 public:
  // Call once per main loop pass after mappedInput.update().
  // Returns true if a remote button press was injected on this frame.
  static bool tick(GfxRenderer& renderer, MappedInputManager& mappedInput);
  static void setPaused(bool paused);
  static void stop();
  static bool isRunning();
};
