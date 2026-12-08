#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "FlashcardStore.h"
#include "activities/Activity.h"

namespace flashcards {
class BridgeClient;
}

// Flash cards > Sync now. Joins Wi-Fi, sends the answer queue in batches, then replaces
// decks.json and each deck's card cache from the bridge. Leaving reboots into the
// flash-card list, as upstream's Wi-Fi screens do, to give the heap back.
class FlashcardSyncActivity final : public Activity {
 public:
  FlashcardSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool skipLoopDelay() override { return state == State::Running; }
  bool preventAutoSleep() override { return state == State::Wifi || state == State::Running; }

 private:
  enum class State : uint8_t { Wifi, Running, Done, Failed };

  void run();
  bool sendAnswers(flashcards::BridgeClient& bridge);
  bool fetchDecks(flashcards::BridgeClient& bridge, std::vector<flashcards::DeckInfo>& decks);
  bool fetchCards(flashcards::BridgeClient& bridge, const std::vector<flashcards::DeckInfo>& decks, size_t& cards);
  // Shows progress and waits for the panel, since the next step blocks.
  void showProgress(const char* title, std::string detail);
  // Ends the run with a message for a failed request: unreachable, key refused, busy, and so on.
  void failRequest(int status, const flashcards::BridgeClient& bridge);
  void complete(State end, const char* title, std::string detail);
  void leave();

  State state = State::Wifi;
  bool wifiStarted = false;
  flashcards::Settings settings;
  const char* title = "Connecting";
  std::string detail;
  std::vector<std::string> lines;  // the summary under the title once finished

  size_t answersSent = 0;
  size_t answersNotApplied = 0;
  bool answersHeld = false;  // the bridge needs a full sync, so the queue stays
};
