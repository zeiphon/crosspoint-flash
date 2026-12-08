#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// SD storage for flash cards. Everything lives under /.flashcards, apart from
// upstream's /.crosspoint. File shapes follow the bridge API (FORK_NOTES.md).
namespace flashcards {

constexpr char DIR[] = "/.flashcards";
constexpr char CACHE_DIR[] = "/.flashcards/cache";
constexpr char DECKS_FILE[] = "/.flashcards/decks.json";
constexpr char QUEUE_FILE[] = "/.flashcards/queue.jsonl";
constexpr char SETTINGS_FILE[] = "/.flashcards/settings.json";

constexpr size_t MAX_CACHED_CARDS = 200;
constexpr size_t MAX_QUEUED_ANSWERS = 1000;
constexpr uint32_t MAX_TIME_TAKEN_MS = 60000;

enum class Orientation : uint8_t { Portrait, Landscape };

struct Settings {
  Orientation orientation = Orientation::Portrait;
  std::string cardFont;    // an SD font family name; empty for the built-in font
  bool boldFront = false;  // draw the front of a card in the font's bold style

  // Missing or unreadable file leaves the defaults.
  void load();
  bool save() const;
};

struct DeckInfo {
  int64_t id = 0;
  std::string name;
  uint32_t dueNew = 0;
  uint32_t dueLearning = 0;
  uint32_t dueReview = 0;
};

// Reads decks.json (the last /decks response). False when it is missing or unreadable.
bool loadDecks(std::vector<DeckInfo>& out);

// One cached card as a position in its deck's cache file; the text stays on SD.
struct CardRef {
  int64_t cardId = 0;
  int64_t mod = 0;
  uint32_t offset = 0;
};

// Indexes /.flashcards/cache/<deck_id>.jsonl, at most MAX_CACHED_CARDS. False when the file is missing.
bool loadCardIndex(int64_t deckId, std::vector<CardRef>& out);
// Number of lines in the deck's cache file, without parsing them.
size_t countCachedCards(int64_t deckId);

struct Card {
  int64_t cardId = 0;
  int64_t mod = 0;
  std::string front;
  std::string back;
  // Anki's button labels for again, hard, good and easy ("10m", "2d"); empty when absent.
  char intervals[4][8] = {};
};

bool loadCard(int64_t deckId, const CardRef& ref, Card& out);

struct QueueSummary {
  size_t count = 0;
  std::vector<int64_t> cardIds;  // sorted, for hasCard()

  bool hasCard(int64_t cardId) const;
};

// Scans queue.jsonl. A missing file is an empty queue.
bool loadQueue(QueueSummary& out);

// Deletes the queue and every answer in it. A missing file counts as cleared.
bool clearQueue();

// Appends one answer in the POST /answers shape, with a new UUID v4 id. rating is 1 to 4.
bool appendAnswer(const Card& card, uint8_t rating, uint32_t timeTakenMs);

}  // namespace flashcards
