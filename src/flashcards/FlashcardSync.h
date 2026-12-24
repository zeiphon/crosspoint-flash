#pragma once

#include <cstddef>
#include <functional>
#include <string>

#include "FlashcardStore.h"

namespace flashcards {

struct SyncResult {
  bool ok = false;
  // When !ok: a short title ("API key refused") and a line of detail.
  const char* failTitle = "";
  std::string failDetail;

  size_t answersSent = 0;
  size_t answersNotApplied = 0;  // stale, not_found or invalid: the card changed in Anki
  bool answersHeld = false;      // the bridge needs a full sync, so the queue was kept
  bool oldBridge = false;        // the bridge takes 50 cards a deck at most, so fewer were cached
  size_t cards = 0;
  size_t decks = 0;
};

// Called before each step that talks to the bridge: ("Sending answers", "50 of 120").
using SyncProgress = std::function<void(const char* title, const std::string& detail)>;

// Sends the answer queue in batches, then replaces decks.json and every deck's card cache.
// Blocking; Wi-Fi must be up. settings must have a bridge URL and key.
SyncResult runSync(const Settings& settings, const SyncProgress& progress = nullptr);

// True when sleep should sync: the setting is on, the bridge is set up and answers are waiting.
bool wantsSleepSync();
// Skips the sleep sync for the sleep under way: desk mode sleeps after every card, and a Wi-Fi
// join each time would cost more battery than the answers are worth.
void holdSleepSync();

// Sync on the way into sleep: no screen, and a failure is only logged. Wi-Fi must be up.
void syncOnSleep();

}  // namespace flashcards
