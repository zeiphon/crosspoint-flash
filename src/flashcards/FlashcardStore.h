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
// At the SD root, because the web file manager does not open dot folders.
constexpr char BRIDGE_IMPORT_FILE[] = "/flashcards-bridge.json";

constexpr size_t MAX_CACHED_CARDS = 500;  // per deck; also the largest limit the bridge takes
constexpr size_t MAX_QUEUED_ANSWERS = 1000;
constexpr uint32_t MAX_TIME_TAKEN_MS = 60000;

enum class Orientation : uint8_t { Portrait, Landscape };

struct Settings {
  Orientation orientation = Orientation::Portrait;
  std::string cardFont;     // an SD font family name; empty for the built-in font
  bool boldFront = false;   // draw the front of a card in the font's bold style
  std::string bridgeUrl;    // "http://host" or "https://host", no trailing slash
  std::string apiKey;       // plain in RAM; obfuscated on SD with the chip's MAC, never logged
  bool syncOnSleep = true;  // sync on the way into sleep when answers are waiting
  bool studyAhead = false;  // a sync also fetches upcoming reviews, for time offline
  bool deskMode = false;    // sleep after each grade; the power button wakes onto the answer

  bool bridgeReady() const { return !bridgeUrl.empty() && !apiKey.empty(); }

  // Missing or unreadable file leaves the defaults.
  void load();
  bool save() const;
};

// Trims spaces and trailing slashes from a bridge URL, and adds http:// when no scheme is given.
std::string normalizeBridgeUrl(const std::string& url);

// Reads BRIDGE_IMPORT_FILE, {"url": "...", "api_key": "..."}, into settings and saves them, then
// deletes the file so the plain key does not stay on the card. True when something was imported.
bool importBridgeFile(Settings& settings);

struct DeckInfo {
  int64_t id = 0;
  std::string name;
  uint32_t dueNew = 0;
  uint32_t dueLearning = 0;
  uint32_t dueReview = 0;
};

// Reads decks.json (the last /decks response). False when it is missing or unreadable.
bool loadDecks(std::vector<DeckInfo>& out);

// The deck last opened for study; 0 when none is saved. It has its own file so that this
// automatic write never rewrites settings.json, which holds the API key.
int64_t loadLastDeck();
bool saveLastDeck(int64_t deckId);

// The deck "Study" opens after a sync: the last deck studied if it has cached cards, else the
// first deck that has some. False when no deck has any.
bool pickStudyDeck(DeckInfo& out);

// One cached card as a position in its deck's cache file; the text stays on SD.
struct CardRef {
  int64_t cardId = 0;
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

// In place of a rating: asks the bridge to suspend the card in Anki.
constexpr uint8_t SUSPEND = 0;

// Appends one answer in the POST /answers shape, with a new UUID v4 id. rating is 1 to 4, or
// SUSPEND, which is sent as "action":"suspend" instead of a rating.
bool appendAnswer(const Card& card, uint8_t rating, uint32_t timeTakenMs);

// --- Sync support (FlashcardSync) ---

// Where the study screen picks up after a restart: the silent restart that follows a sync from
// the study screen, or a wake from sleep. cardId 0 means the deck's first card.
struct ResumePoint {
  int64_t deckId = 0;
  std::string deckName;
  int64_t cardId = 0;
  bool showBack = false;  // open on the card's answer
};

// takeResumePoint reads it once and deletes it; false when there is none.
bool setResumePoint(const ResumePoint& point);
bool takeResumePoint(ResumePoint& out);

// Builds a POST /answers body, {"answers": [...]}, from the first `max` readable answers in the
// queue. count is how many it holds; 0 means the queue is empty.
bool readAnswerBatch(size_t max, std::string& body, size_t& count);

// Rewrites the queue without the answers whose ids are in sortedIds, and without unreadable lines.
bool removeAnswers(const std::vector<std::string>& sortedIds);

// Replaces decks.json with a /decks response.
bool saveDecks(const std::string& json);

// Where a deck's /cards/next response is saved while it downloads.
std::string downloadPath(int64_t deckId);

// Turns the response saved at downloadPath(deckId) into the deck's cache, one card a line, and
// deletes the download. count is the number of cards stored.
bool storeCards(int64_t deckId, size_t& count);

// Deletes the cache files of decks that are not in the list, and any leftover downloads.
void pruneCache(const std::vector<DeckInfo>& decks);

}  // namespace flashcards
