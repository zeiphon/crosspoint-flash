#include "FlashcardSync.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "FlashcardBridge.h"

namespace flashcards {
namespace {

// The bridge accepts up to 100 (max_batch_size); 50 keeps the request body near 10 KB.
constexpr size_t ANSWER_BATCH = 50;
// The queue holds at most MAX_QUEUED_ANSWERS; a few spare rounds cover answers the bridge skipped.
constexpr int MAX_ANSWER_ROUNDS = static_cast<int>(MAX_QUEUED_ANSWERS / ANSWER_BATCH) + 4;
constexpr int AHEAD_DAYS = 7;            // for Settings::studyAhead; the soonest reviews come first
constexpr size_t OLD_BRIDGE_LIMIT = 50;  // the largest limit of a bridge from before MAX_CACHED_CARDS
constexpr size_t MAX_SMALL_RESPONSE = 16 * 1024;

class SyncRun {
 public:
  SyncRun(const Settings& settings, const SyncProgress& progress)
      : settings(settings), progress(progress), bridge(settings.bridgeUrl, settings.apiKey) {}

  SyncResult run() {
    std::vector<DeckInfo> decks;
    if (!bridge.ready()) {
      fail("Out of memory", "Restart the device and try again.");
    } else if (sendAnswers() && fetchDecks(decks) && fetchCards(decks)) {
      result.ok = true;
      result.decks = decks.size();
    }
    return result;
  }

 private:
  void step(const char* title, const std::string& detail) const {
    if (progress) progress(title, detail);
  }

  bool fail(const char* title, std::string detail) {
    result.ok = false;
    result.failTitle = title;
    result.failDetail = std::move(detail);
    LOG_ERR("FCARD", "Sync failed: %s", title);
    return false;
  }

  // A failed request: unreachable, key refused, busy, and so on.
  bool failRequest(const int status) {
    const std::string& code = bridge.errorCode();
    if (status < 0) return fail("Could not reach the bridge", settings.bridgeUrl);
    if (status == 401) return fail("API key refused", "Check the key in Flash cards, or make a new one on the server.");
    if (status == 503) return fail("Bridge busy", "It is syncing with Anki. Try again in a minute.");
    if (status == 409 && code == "not_logged_in") {
      return fail("Bridge not logged in", "Run anki-bridge-admin login on the server.");
    }
    if (status == 409 && code == "full_sync_required") {
      return fail("Anki needs a full sync", "Run anki-bridge-admin full-sync on the server.");
    }
    return fail("Sync failed", "HTTP " + std::to_string(status) + (code.empty() ? std::string() : " (" + code + ")"));
  }

  bool sendAnswers() {
    // Only the count: the card ids would hold up to 8 KB through the TLS handshake.
    const size_t total = [] {
      QueueSummary queue;
      loadQueue(queue);
      return queue.count;
    }();
    std::string body;
    std::string response;
    for (int round = 0; round < MAX_ANSWER_ROUNDS; ++round) {
      size_t count = 0;
      if (!readAnswerBatch(ANSWER_BATCH, body, count)) {
        return fail("Could not read the answers", "The SD card could not be read.");
      }
      if (count == 0) return true;
      const size_t upTo = result.answersSent + count;
      step("Sending answers", std::to_string(std::min(upTo, total)) + " of " + std::to_string(std::max(total, upTo)));
      const int status = bridge.post("/answers", body, response, MAX_SMALL_RESPONSE);
      if (status == 409 && bridge.errorCode() == "full_sync_required") {
        result.answersHeld = true;  // nothing was applied; cards can still be fetched
        return true;
      }
      if (status != 200) return failRequest(status);

      // Every status is final, so each answer the bridge reports on leaves the queue.
      JsonDocument filter;
      filter["results"][0]["id"] = true;
      filter["results"][0]["status"] = true;
      JsonDocument doc;
      if (deserializeJson(doc, response, DeserializationOption::Filter(filter))) {
        return fail("Sync failed", "The bridge sent an unreadable answer.");
      }
      std::vector<std::string> settled;
      for (JsonVariantConst item : doc["results"].as<JsonArrayConst>()) {
        const char* id = item["id"] | "";
        if (*id == '\0') continue;
        settled.emplace_back(id);
        const char* outcome = item["status"] | "";
        if (strcmp(outcome, "applied") != 0 && strcmp(outcome, "duplicate") != 0) ++result.answersNotApplied;
      }
      if (settled.empty()) return fail("Sync failed", "The bridge did not take the answers.");
      std::sort(settled.begin(), settled.end());
      if (!removeAnswers(settled)) return fail("Could not update the answers", "The SD card could not be written.");
      result.answersSent += settled.size();
    }
    return true;  // whatever is left goes next time
  }

  bool fetchDecks(std::vector<DeckInfo>& decks) {
    step("Getting decks", "");
    std::string body;
    const int status = bridge.get("/decks", body, MAX_SMALL_RESPONSE);
    if (status != 200) return failRequest(status);
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc["decks"].is<JsonArrayConst>()) {
      return fail("Sync failed", "The bridge sent an unreadable deck list.");
    }
    if (!saveDecks(body) || !loadDecks(decks))
      return fail("Could not save the decks", "The SD card could not be written.");
    return true;
  }

  bool fetchCards(const std::vector<DeckInfo>& decks) {
    Storage.mkdir(CACHE_DIR);
    for (const auto& deck : decks) {
      step("Getting cards", deck.name);
      int status = fetchDeck(deck.id, result.oldBridge ? OLD_BRIDGE_LIMIT : MAX_CACHED_CARDS);
      if (status == 400 && !result.oldBridge) {  // the limit is too large for this bridge
        result.oldBridge = true;
        status = fetchDeck(deck.id, OLD_BRIDGE_LIMIT);
      }
      if (status == 404) continue;  // deleted in Anki since /decks
      if (status != 200) return failRequest(status);
      size_t stored = 0;
      if (!storeCards(deck.id, stored)) return fail("Could not save the cards", deck.name);
      result.cards += stored;
    }
    pruneCache(decks);
    return true;
  }

  int fetchDeck(const int64_t deckId, const size_t limit) {
    std::string path = "/cards/next?deck_id=" + std::to_string(deckId) + "&limit=" + std::to_string(limit);
    if (settings.studyAhead) path += "&ahead_days=" + std::to_string(AHEAD_DAYS);
    return bridge.getToFile(path, downloadPath(deckId));
  }

  const Settings& settings;
  const SyncProgress& progress;
  BridgeClient bridge;
  SyncResult result;
};

}  // namespace

SyncResult runSync(const Settings& settings, const SyncProgress& progress) { return SyncRun(settings, progress).run(); }

namespace {
bool sleepSyncHeld = false;  // every wake is a cold boot, so this never outlives one sleep
}  // namespace

void holdSleepSync() { sleepSyncHeld = true; }

bool wantsSleepSync() {
  if (sleepSyncHeld || !Storage.exists(QUEUE_FILE)) return false;  // removeAnswers and clearQueue delete it when empty
  Settings settings;
  settings.load();
  return settings.syncOnSleep && settings.bridgeReady();
}

void syncOnSleep() {
  Settings settings;
  settings.load();
  if (!settings.bridgeReady()) return;
  const SyncResult result = runSync(settings);
  if (result.ok) {
    LOG_INF("FCARD", "Sleep sync: sent %u answers, %u cards in %u decks", static_cast<unsigned>(result.answersSent),
            static_cast<unsigned>(result.cards), static_cast<unsigned>(result.decks));
  }
}

}  // namespace flashcards
