#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "FlashcardStore.h"
#include "activities/Activity.h"

// Flash cards > Sync now, also opened from the study screen. Joins Wi-Fi and runs
// flashcards::runSync with progress on screen. Leaving goes back to the deck being
// studied, or the flash-card list; when this screen turned Wi-Fi on, it gets there
// through a silent restart, as upstream's Wi-Fi screens do, to give the heap back.
class FlashcardSyncActivity final : public Activity {
 public:
  // A non-zero resumeDeckId returns to studying that deck afterwards.
  FlashcardSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, int64_t resumeDeckId = 0,
                        std::string resumeDeckName = "");
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool skipLoopDelay() override { return state == State::Running; }
  bool preventAutoSleep() override { return state == State::Wifi || state == State::Running; }

  // Where the silent restart after a sync lands: the deck being studied, else the list.
  static std::unique_ptr<Activity> afterRestart(GfxRenderer& renderer, MappedInputManager& mappedInput);

 private:
  enum class State : uint8_t { Wifi, Running, Done, Failed };

  void run();
  void show(State newState, const char* newTitle, std::string newDetail, std::vector<std::string> newLines = {});
  void leave();

  const int64_t resumeDeckId;
  const std::string resumeDeckName;
  State state = State::Wifi;
  bool wifiStarted = false;
  flashcards::Settings settings;
  const char* title = "Connecting";
  std::string detail;
  std::vector<std::string> lines;  // the summary under the title once finished
};
