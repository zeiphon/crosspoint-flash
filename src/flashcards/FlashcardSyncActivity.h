#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "FlashcardStore.h"
#include "activities/Activity.h"

// Flash cards > Sync now, also opened from the study screen. Joins Wi-Fi and runs
// flashcards::runSync with progress on screen. When it finishes, Back goes to the
// flash-card list and Confirm studies a deck; when this screen turned Wi-Fi on, it gets
// there through a silent restart, as upstream's Wi-Fi screens do, to give the heap back.
class FlashcardSyncActivity final : public Activity {
 public:
  // deckId is the deck the sync was started from, if any: "Study" opens it, and a cancelled
  // Wi-Fi join returns to it. Without one, "Study" opens flashcards::pickStudyDeck's choice.
  FlashcardSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, int64_t deckId = 0,
                        std::string deckName = "");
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
  enum class Armed : uint8_t { None, Decks, Study };  // the button pressed on the finished screen

  void run();
  // Shows the finished sync (Done or Failed) and, when no deck was given, picks the one "Study" opens.
  void show(State newState, const char* newTitle, std::string newDetail, std::vector<std::string> newLines = {});
  // Goes to the study screen of studyDeckId when study is set, else to the flash-card list.
  void leave(bool study);

  int64_t studyDeckId;  // 0: no deck to study, so Confirm does nothing
  std::string studyDeckName;
  State state = State::Wifi;
  Armed armed = Armed::None;
  bool wifiStarted = false;
  flashcards::Settings settings;
  const char* title = "Connecting";
  std::string detail;
  std::vector<std::string> lines;  // the summary under the title once finished
};
