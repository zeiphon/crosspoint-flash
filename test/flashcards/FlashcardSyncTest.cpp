#include <HalStorage.h>
#include <SecureHttpClient.h>
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "flashcards/FlashcardStore.h"
#include "flashcards/FlashcardSync.h"

using namespace flashcards;
using freeink::SecureHttpClient;

namespace {

constexpr char BASE[] = "http://bridge/api/v1";

std::string cardsBody(const int64_t deckId, const int count) {
  std::string body = "{\"deck_id\":" + std::to_string(deckId) + ",\"generated_at_ms\":1,\"cards\":[";
  for (int n = 1; n <= count; ++n) {
    if (n > 1) body += ',';
    body += "{\"card_id\":" + std::to_string(deckId * 1000 + n) + ",\"mod\":1,\"front\":\"f\",\"back\":\"b\"}";
  }
  return body + "]}";
}

// A bridge with two decks. It takes `maxLimit` cards a request at most, as an old one took 50.
void serve(const size_t maxLimit) {
  SecureHttpClient::server = [maxLimit](const std::string&, const std::string& url) -> std::pair<int, std::string> {
    if (url == std::string(BASE) + "/decks") {
      return {200, R"({"decks":[{"id":1,"name":"A","due":{}},{"id":2,"name":"B","due":{}}]})"};
    }
    const size_t deckAt = url.find("deck_id=");
    const size_t limitAt = url.find("limit=");
    if (deckAt == std::string::npos || limitAt == std::string::npos) return {404, ""};
    const int64_t deckId = std::stoll(url.substr(deckAt + 8));
    const size_t limit = std::stoul(url.substr(limitAt + 6));
    if (limit > maxLimit) return {400, R"({"error":{"code":"invalid_request","message":"limit"}})"};
    return {200, cardsBody(deckId, static_cast<int>(limit < 60 ? limit : 60))};
  };
}

Settings bridgeSettings(const bool studyAhead) {
  Settings settings;
  settings.bridgeUrl = "http://bridge";
  settings.apiKey = "key";
  settings.studyAhead = studyAhead;
  return settings;
}

class FlashcardSyncTest : public testing::Test {
 protected:
  void SetUp() override {
    Storage.files.clear();
    SecureHttpClient::requests.clear();
  }
};

TEST_F(FlashcardSyncTest, AsksForAFullDeck) {
  serve(MAX_CACHED_CARDS);
  const SyncResult result = runSync(bridgeSettings(false));
  ASSERT_TRUE(result.ok) << result.failTitle;
  EXPECT_FALSE(result.oldBridge);
  EXPECT_EQ(result.cards, 120u);
  const std::vector<std::string> expected = {
      std::string("GET ") + BASE + "/decks",
      std::string("GET ") + BASE + "/cards/next?deck_id=1&limit=500",
      std::string("GET ") + BASE + "/cards/next?deck_id=2&limit=500",
  };
  EXPECT_EQ(SecureHttpClient::requests, expected);
}

TEST_F(FlashcardSyncTest, StudyAheadAsksForTheComingWeek) {
  serve(MAX_CACHED_CARDS);
  ASSERT_TRUE(runSync(bridgeSettings(true)).ok);
  ASSERT_EQ(SecureHttpClient::requests.size(), 3u);
  EXPECT_EQ(SecureHttpClient::requests[1], std::string("GET ") + BASE + "/cards/next?deck_id=1&limit=500&ahead_days=7");
}

TEST_F(FlashcardSyncTest, AnOldBridgeStillGetsFiftyCardsADeck) {
  serve(50);
  const SyncResult result = runSync(bridgeSettings(true));
  ASSERT_TRUE(result.ok) << result.failTitle;
  EXPECT_TRUE(result.oldBridge);
  EXPECT_EQ(result.cards, 100u);
  EXPECT_EQ(countCachedCards(1), 50u);
  EXPECT_EQ(countCachedCards(2), 50u);
  // One refused request, then the old limit for every deck.
  const std::vector<std::string> expected = {
      std::string("GET ") + BASE + "/decks",
      std::string("GET ") + BASE + "/cards/next?deck_id=1&limit=500&ahead_days=7",
      std::string("GET ") + BASE + "/cards/next?deck_id=1&limit=50&ahead_days=7",
      std::string("GET ") + BASE + "/cards/next?deck_id=2&limit=50&ahead_days=7",
  };
  EXPECT_EQ(SecureHttpClient::requests, expected);
}

TEST_F(FlashcardSyncTest, AnotherRefusalStillFails) {
  serve(0);
  const SyncResult result = runSync(bridgeSettings(false));
  EXPECT_FALSE(result.ok);
  EXPECT_EQ(SecureHttpClient::requests.size(), 3u);  // decks, then the deck at 500 and at 50
}

}  // namespace
