#include "FlashcardSyncActivity.h"

#include <ArduinoJson.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>
#include <WiFi.h>

#include <algorithm>
#include <cstring>
#include <memory>

#include "FlashcardBridge.h"
#include "FlashcardDeckListActivity.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

// The bridge accepts up to 100 (max_batch_size); 50 keeps the request body near 10 KB.
constexpr size_t ANSWER_BATCH = 50;
// The queue holds at most MAX_QUEUED_ANSWERS; a few spare rounds cover answers the bridge skipped.
constexpr int MAX_ANSWER_ROUNDS = static_cast<int>(flashcards::MAX_QUEUED_ANSWERS / ANSWER_BATCH) + 4;
constexpr int CARDS_PER_DECK = 50;  // the bridge's largest limit
constexpr size_t MAX_SMALL_RESPONSE = 16 * 1024;

std::string plural(const size_t n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

}  // namespace

FlashcardSyncActivity::FlashcardSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("FlashcardSync", renderer, mappedInput) {}

void FlashcardSyncActivity::onEnter() {
  Activity::onEnter();
  settings.load();
  if (!settings.bridgeReady()) {
    complete(State::Failed, "Bridge not set up",
             "Add the bridge URL and API key in Flash cards, or copy flashcards-bridge.json to the SD card.");
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    state = State::Running;
    requestUpdate();
    return;
  }
  wifiStarted = true;
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             leave();
                             return;
                           }
                           state = State::Running;
                         });
}

void FlashcardSyncActivity::onExit() {
  Activity::onExit();
  if (wifiStarted && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestartToFlashcards();
  }
}

void FlashcardSyncActivity::leave() {
  activityManager.replaceActivity(std::make_unique<FlashcardDeckListActivity>(renderer, mappedInput));
}

void FlashcardSyncActivity::loop() {
  if (state == State::Running) {
    run();
    return;
  }
  if (state == State::Done || state == State::Failed) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Back) ||
        mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      leave();
    }
  }
}

void FlashcardSyncActivity::showProgress(const char* newTitle, std::string newDetail) {
  {
    RenderLock lock(*this);
    title = newTitle;
    detail = std::move(newDetail);
  }
  requestUpdateAndWait();
}

void FlashcardSyncActivity::complete(const State end, const char* newTitle, std::string newDetail) {
  {
    RenderLock lock(*this);
    state = end;
    title = newTitle;
    detail = std::move(newDetail);
  }
  requestUpdate();
}

void FlashcardSyncActivity::failRequest(const int status, const flashcards::BridgeClient& bridge) {
  const std::string& code = bridge.errorCode();
  if (status < 0) {
    complete(State::Failed, "Could not reach the bridge", settings.bridgeUrl);
  } else if (status == 401) {
    complete(State::Failed, "API key refused", "Check the key in Flash cards, or make a new one on the server.");
  } else if (status == 503) {
    complete(State::Failed, "Bridge busy", "It is syncing with Anki. Try again in a minute.");
  } else if (status == 409 && code == "not_logged_in") {
    complete(State::Failed, "Bridge not logged in", "Run anki-bridge-admin login on the server.");
  } else if (status == 409 && code == "full_sync_required") {
    complete(State::Failed, "Anki needs a full sync", "Run anki-bridge-admin full-sync on the server.");
  } else {
    complete(State::Failed, "Sync failed",
             "HTTP " + std::to_string(status) + (code.empty() ? std::string() : " (" + code + ")"));
  }
}

void FlashcardSyncActivity::run() {
  requestUpdateAndWait();  // show "Connecting" before the first request blocks
  flashcards::BridgeClient bridge(settings.bridgeUrl, settings.apiKey);
  if (!bridge.ready()) {
    complete(State::Failed, "Out of memory", "Restart the device and try again.");
    return;
  }
  std::vector<flashcards::DeckInfo> decks;
  size_t cards = 0;
  if (!sendAnswers(bridge) || !fetchDecks(bridge, decks) || !fetchCards(bridge, decks, cards)) return;

  std::vector<std::string> summary;
  if (answersSent > 0) {
    summary.push_back("Sent " + plural(answersSent, "answer", "answers"));
    if (answersNotApplied > 0) {
      summary.push_back(std::to_string(answersNotApplied) + " not applied: the card changed in Anki");
    }
  } else if (!answersHeld) {
    summary.push_back("No answers to send");
  }
  if (answersHeld) summary.push_back("Answers kept: run anki-bridge-admin full-sync on the server");
  {
    RenderLock lock(*this);
    lines = std::move(summary);
  }
  complete(State::Done, "Sync finished",
           plural(cards, "card", "cards") + " ready in " + plural(decks.size(), "deck", "decks"));
}

bool FlashcardSyncActivity::sendAnswers(flashcards::BridgeClient& bridge) {
  flashcards::QueueSummary queue;
  flashcards::loadQueue(queue);
  const size_t total = queue.count;
  std::string body;
  std::string response;
  for (int round = 0; round < MAX_ANSWER_ROUNDS; ++round) {
    size_t count = 0;
    if (!flashcards::readAnswerBatch(ANSWER_BATCH, body, count)) {
      complete(State::Failed, "Could not read the answers", "The SD card could not be read.");
      return false;
    }
    if (count == 0) return true;
    showProgress("Sending answers", std::to_string(std::min(answersSent + count, total)) + " of " +
                                        std::to_string(std::max(total, answersSent + count)));
    const int status = bridge.post("/answers", body, response, MAX_SMALL_RESPONSE);
    if (status == 409 && bridge.errorCode() == "full_sync_required") {
      answersHeld = true;  // nothing was applied; cards can still be fetched
      return true;
    }
    if (status != 200) {
      failRequest(status, bridge);
      return false;
    }

    // Every status is final, so each answer the bridge reports on leaves the queue.
    JsonDocument filter;
    filter["results"][0]["id"] = true;
    filter["results"][0]["status"] = true;
    JsonDocument doc;
    if (deserializeJson(doc, response, DeserializationOption::Filter(filter))) {
      complete(State::Failed, "Sync failed", "The bridge sent an unreadable answer.");
      return false;
    }
    std::vector<std::string> settled;
    for (JsonVariantConst result : doc["results"].as<JsonArrayConst>()) {
      const char* id = result["id"] | "";
      if (*id == '\0') continue;
      settled.emplace_back(id);
      const char* outcome = result["status"] | "";
      if (strcmp(outcome, "applied") != 0 && strcmp(outcome, "duplicate") != 0) ++answersNotApplied;
    }
    if (settled.empty()) {
      complete(State::Failed, "Sync failed", "The bridge did not take the answers.");
      return false;
    }
    std::sort(settled.begin(), settled.end());
    if (!flashcards::removeAnswers(settled)) {
      complete(State::Failed, "Could not update the answers", "The SD card could not be written.");
      return false;
    }
    answersSent += settled.size();
  }
  return true;  // whatever is left goes next time
}

bool FlashcardSyncActivity::fetchDecks(flashcards::BridgeClient& bridge, std::vector<flashcards::DeckInfo>& decks) {
  showProgress("Getting decks", "");
  std::string body;
  const int status = bridge.get("/decks", body, MAX_SMALL_RESPONSE);
  if (status != 200) {
    failRequest(status, bridge);
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc["decks"].is<JsonArrayConst>()) {
    complete(State::Failed, "Sync failed", "The bridge sent an unreadable deck list.");
    return false;
  }
  if (!flashcards::saveDecks(body) || !flashcards::loadDecks(decks)) {
    complete(State::Failed, "Could not save the decks", "The SD card could not be written.");
    return false;
  }
  return true;
}

bool FlashcardSyncActivity::fetchCards(flashcards::BridgeClient& bridge, const std::vector<flashcards::DeckInfo>& decks,
                                       size_t& cards) {
  Storage.mkdir(flashcards::CACHE_DIR);
  cards = 0;
  for (const auto& deck : decks) {
    showProgress("Getting cards", deck.name);
    const std::string path =
        "/cards/next?deck_id=" + std::to_string(deck.id) + "&limit=" + std::to_string(CARDS_PER_DECK);
    const int status = bridge.getToFile(path, flashcards::downloadPath(deck.id));
    if (status == 404) continue;  // deleted in Anki since /decks
    if (status != 200) {
      failRequest(status, bridge);
      return false;
    }
    size_t stored = 0;
    if (!flashcards::storeCards(deck.id, stored)) {
      complete(State::Failed, "Could not save the cards", deck.name);
      return false;
    }
    cards += stored;
  }
  flashcards::pruneCache(decks);
  return true;
}

void FlashcardSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int width = renderer.getScreenWidth();
  const int midY = renderer.getScreenHeight() / 2;

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, width, metrics.headerHeight}, "Sync");

  renderer.drawCenteredText(UI_12_FONT_ID, midY - 40, title, true, EpdFontFamily::BOLD);
  int y = midY - 5;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID) + 4;
  const int textWidth = width - 2 * 24;
  const auto drawWrapped = [&](const std::string& text) {
    for (const auto& part : renderer.wrappedText(UI_10_FONT_ID, text.c_str(), textWidth, 3)) {
      renderer.drawCenteredText(UI_10_FONT_ID, y, part.c_str());
      y += lineHeight;
    }
    y += 6;
  };
  if (!detail.empty()) drawWrapped(detail);
  for (const auto& line : lines) drawWrapped(line);

  if (state == State::Done || state == State::Failed) {
    const auto labels = mappedInput.mapLabels("Back", "OK", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer();
}
