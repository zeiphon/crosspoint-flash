#include <HalStorage.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "flashcards/FlashcardStore.h"

using namespace flashcards;

namespace {

constexpr int64_t DECK = 1733600000001;

// A /cards/next response with cards numbered from 1. Texts differ in length, so offsets do too.
void saveResponse(const int cards) {
  std::string body = "{\"deck_id\":" + std::to_string(DECK) + ",\"generated_at_ms\":1,\"cards\":[";
  for (int n = 1; n <= cards; ++n) {
    if (n > 1) body += ',';
    body += "{\"card_id\":" + std::to_string(n) + ",\"mod\":" + std::to_string(1000 + n) + ",\"front\":\"señal " +
            std::to_string(n) + "\",\"back\":\"" + std::string(n % 700, 'x') +
            "\\n\\\"cards\\\"\",\"next_intervals\":{\"good\":\"" + std::to_string(n % 30) + "d\"}}";
  }
  body += "]}";
  Storage.files[downloadPath(DECK)] = std::make_shared<std::string>(std::move(body));
}

class FlashcardStoreTest : public testing::Test {
 protected:
  void SetUp() override { Storage.files.clear(); }
};

TEST_F(FlashcardStoreTest, FullDeckIsStoredIndexedAndReadBack) {
  saveResponse(MAX_CACHED_CARDS);
  size_t stored = 0;
  ASSERT_TRUE(storeCards(DECK, stored));
  EXPECT_EQ(stored, MAX_CACHED_CARDS);
  EXPECT_EQ(countCachedCards(DECK), MAX_CACHED_CARDS);
  EXPECT_FALSE(Storage.exists(downloadPath(DECK).c_str()));

  std::vector<CardRef> index;
  ASSERT_TRUE(loadCardIndex(DECK, index));
  ASSERT_EQ(index.size(), MAX_CACHED_CARDS);
  for (size_t i = 0; i < index.size(); ++i) {
    const int64_t n = static_cast<int64_t>(i) + 1;
    Card card;
    ASSERT_EQ(index[i].cardId, n);
    ASSERT_TRUE(loadCard(DECK, index[i], card));
    EXPECT_EQ(card.mod, 1000 + n);
    EXPECT_EQ(card.front, "señal " + std::to_string(n));
    EXPECT_EQ(card.back.size(), n % 700 + 8);
    EXPECT_EQ(card.intervals[2], std::to_string(n % 30) + "d");
  }
}

TEST_F(FlashcardStoreTest, CardsPastTheLimitAreDropped) {
  saveResponse(MAX_CACHED_CARDS + 5);
  size_t stored = 0;
  ASSERT_TRUE(storeCards(DECK, stored));
  EXPECT_EQ(stored, MAX_CACHED_CARDS);
  std::vector<CardRef> index;
  ASSERT_TRUE(loadCardIndex(DECK, index));
  EXPECT_EQ(index.size(), MAX_CACHED_CARDS);
}

TEST_F(FlashcardStoreTest, ACutShortDownloadKeepsTheOldCache) {
  saveResponse(3);
  size_t stored = 0;
  ASSERT_TRUE(storeCards(DECK, stored));
  saveResponse(MAX_CACHED_CARDS);
  auto& body = *Storage.files[downloadPath(DECK)];
  body.resize(body.size() / 2);
  EXPECT_FALSE(storeCards(DECK, stored));
  EXPECT_EQ(countCachedCards(DECK), 3u);
}

TEST_F(FlashcardStoreTest, AnAnswerCarriesTheCardsMod) {
  saveResponse(2);
  size_t count = 0;
  ASSERT_TRUE(storeCards(DECK, count));
  std::vector<CardRef> index;
  ASSERT_TRUE(loadCardIndex(DECK, index));
  Card card;
  ASSERT_TRUE(loadCard(DECK, index[1], card));
  ASSERT_TRUE(appendAnswer(card, 3, 4200));

  std::string body;
  ASSERT_TRUE(readAnswerBatch(50, body, count));
  EXPECT_EQ(count, 1u);
  EXPECT_NE(body.find("\"card_id\":2,\"card_mod\":1002,\"rating\":3"), std::string::npos) << body;
  QueueSummary queue;
  ASSERT_TRUE(loadQueue(queue));
  EXPECT_TRUE(queue.hasCard(2));
  EXPECT_FALSE(queue.hasCard(1));
}

TEST_F(FlashcardStoreTest, StudyAheadIsOffUntilSaved) {
  Settings settings;
  settings.load();
  EXPECT_FALSE(settings.studyAhead);
  settings.studyAhead = true;
  ASSERT_TRUE(settings.save());
  Settings again;
  again.load();
  EXPECT_TRUE(again.studyAhead);
}

}  // namespace
