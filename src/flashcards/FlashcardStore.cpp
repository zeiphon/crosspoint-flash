#include "FlashcardStore.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>
#include <PersistableStore.h>
#include <esp_random.h>

#include <algorithm>
#include <cstring>
#include <ctime>

namespace flashcards {
namespace {

// Buffered byte source for ArduinoJson over a HalFile, tracking the file offset
// so each JSON line's start can be indexed. One HalFile::read() per 512 bytes
// instead of one storage lock per byte.
class FileReader {
 public:
  explicit FileReader(HalFile& file, const uint32_t start = 0) : file(file), base(start) {}

  int read() {
    if (pos == len && !fill()) return -1;
    return static_cast<uint8_t>(buf[pos++]);
  }

  size_t readBytes(char* out, const size_t count) {
    size_t done = 0;
    while (done < count) {
      const int c = read();
      if (c < 0) break;
      out[done++] = static_cast<char>(c);
    }
    return done;
  }

  uint32_t offset() const { return base + pos; }

  // Skips blank space between lines. False at end of file.
  bool skipSpace() {
    for (;;) {
      if (pos == len && !fill()) return false;
      const char c = buf[pos];
      if (c != ' ' && c != '\n' && c != '\r' && c != '\t') return true;
      ++pos;
    }
  }

  // Skips the rest of a bad line. JSON strings cannot hold a raw newline.
  void skipLine() {
    for (int c = read(); c >= 0 && c != '\n'; c = read()) {
    }
  }

 private:
  bool fill() {
    base += len;
    pos = 0;
    const int got = file.read(buf, sizeof(buf));
    len = got > 0 ? static_cast<size_t>(got) : 0;
    return len > 0;
  }

  HalFile& file;
  char buf[512];
  size_t pos = 0;
  size_t len = 0;
  uint32_t base = 0;
};

std::string cachePath(const int64_t deckId) { return std::string(CACHE_DIR) + "/" + std::to_string(deckId) + ".jsonl"; }

void appendUuid(std::string& out) {
  uint8_t b[16];
  esp_fill_random(b, sizeof(b));
  b[6] = (b[6] & 0x0F) | 0x40;  // version 4
  b[8] = (b[8] & 0x3F) | 0x80;  // RFC 4122 variant
  static constexpr char HEX_DIGITS[] = "0123456789abcdef";
  for (int i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) out += '-';
    out += HEX_DIGITS[b[i] >> 4];
    out += HEX_DIGITS[b[i] & 0x0F];
  }
}

int64_t nowMs() {
  // TrustedTime restores a clock floor at boot, so time() is positive once
  // the device has ever had a clock. The bridge clamps a too-early time up to
  // the card's own mod time, so 1 is a safe last resort; 0 would be rejected.
  const time_t now = time(nullptr);
  return now > 0 ? static_cast<int64_t>(now) * 1000 : 1;
}

}  // namespace

void Settings::load() {
  JsonDocument doc;
  if (!PersistableStoreBase::readDocFromFile(SETTINGS_FILE, doc)) return;
  const char* orient = doc["orientation"] | "portrait";
  orientation = strcmp(orient, "landscape") == 0 ? Orientation::Landscape : Orientation::Portrait;
  cardFont = doc["card_font"] | "";
  boldFront = doc["bold_front"] | false;
}

bool Settings::save() const {
  Storage.mkdir(DIR);
  JsonDocument doc;
  doc["orientation"] = orientation == Orientation::Landscape ? "landscape" : "portrait";
  if (!cardFont.empty()) doc["card_font"] = cardFont;
  doc["bold_front"] = boldFront;
  return PersistableStoreBase::writeDocToFile(SETTINGS_FILE, doc);
}

bool loadDecks(std::vector<DeckInfo>& out) {
  out.clear();
  JsonDocument doc;
  if (!PersistableStoreBase::readDocFromFile(DECKS_FILE, doc)) return false;
  for (JsonVariantConst deck : doc["decks"].as<JsonArrayConst>()) {
    DeckInfo info;
    info.id = deck["id"] | static_cast<int64_t>(0);
    if (info.id == 0) continue;
    info.name = deck["name"] | "";
    info.dueNew = deck["due"]["new"] | 0u;
    info.dueLearning = deck["due"]["learning"] | 0u;
    info.dueReview = deck["due"]["review"] | 0u;
    out.push_back(std::move(info));
  }
  return true;
}

bool loadCardIndex(const int64_t deckId, std::vector<CardRef>& out) {
  out.clear();
  HalFile file;
  if (!Storage.openFileForRead("FCARD", cachePath(deckId), file)) return false;

  JsonDocument filter;
  filter["card_id"] = true;
  filter["mod"] = true;

  FileReader reader(file);
  JsonDocument doc;
  while (out.size() < MAX_CACHED_CARDS && reader.skipSpace()) {
    const uint32_t offset = reader.offset();
    const DeserializationError err = deserializeJson(doc, reader, DeserializationOption::Filter(filter));
    if (err) {
      LOG_ERR("FCARD", "Bad cache line at %u: %s", offset, err.c_str());
      reader.skipLine();
      continue;
    }
    CardRef ref;
    ref.cardId = doc["card_id"] | static_cast<int64_t>(0);
    ref.mod = doc["mod"] | static_cast<int64_t>(0);
    ref.offset = offset;
    if (ref.cardId != 0) out.push_back(ref);
  }
  return true;
}

size_t countCachedCards(const int64_t deckId) {
  HalFile file;
  if (!Storage.openFileForRead("FCARD", cachePath(deckId), file)) return 0;
  char buf[512];
  size_t lines = 0;
  char last = '\n';
  for (int got = file.read(buf, sizeof(buf)); got > 0; got = file.read(buf, sizeof(buf))) {
    lines += std::count(buf, buf + got, '\n');
    last = buf[got - 1];
  }
  if (last != '\n') ++lines;  // final line without a newline
  return std::min(lines, MAX_CACHED_CARDS);
}

bool loadCard(const int64_t deckId, const CardRef& ref, Card& out) {
  HalFile file;
  if (!Storage.openFileForRead("FCARD", cachePath(deckId), file) || !file.seek(ref.offset)) return false;
  FileReader reader(file, ref.offset);
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, reader);
  if (err) {
    LOG_ERR("FCARD", "Bad card at %u: %s", ref.offset, err.c_str());
    return false;
  }
  out.cardId = doc["card_id"] | static_cast<int64_t>(0);
  out.mod = doc["mod"] | static_cast<int64_t>(0);
  out.front = doc["front"] | "";
  out.back = doc["back"] | "";
  static constexpr const char* KEYS[4] = {"again", "hard", "good", "easy"};
  for (int i = 0; i < 4; ++i) {
    const char* label = doc["next_intervals"][KEYS[i]] | "";
    strncpy(out.intervals[i], label, sizeof(out.intervals[i]) - 1);
    out.intervals[i][sizeof(out.intervals[i]) - 1] = '\0';
  }
  return out.cardId == ref.cardId;
}

bool QueueSummary::hasCard(const int64_t cardId) const {
  return std::binary_search(cardIds.begin(), cardIds.end(), cardId);
}

bool loadQueue(QueueSummary& out) {
  out.count = 0;
  out.cardIds.clear();
  if (!Storage.exists(QUEUE_FILE)) return true;
  HalFile file;
  if (!Storage.openFileForRead("FCARD", QUEUE_FILE, file)) return false;

  JsonDocument filter;
  filter["card_id"] = true;
  FileReader reader(file);
  JsonDocument doc;
  while (reader.skipSpace()) {
    if (deserializeJson(doc, reader, DeserializationOption::Filter(filter))) {
      reader.skipLine();  // a line cut short by a power loss
      continue;
    }
    ++out.count;
    const int64_t cardId = doc["card_id"] | static_cast<int64_t>(0);
    if (cardId != 0) out.cardIds.push_back(cardId);
  }
  std::sort(out.cardIds.begin(), out.cardIds.end());
  return true;
}

bool clearQueue() {
  if (!Storage.exists(QUEUE_FILE) || Storage.remove(QUEUE_FILE)) return true;
  LOG_ERR("FCARD", "Failed to delete the answer queue");
  return false;
}

bool appendAnswer(const Card& card, const uint8_t rating, const uint32_t timeTakenMs) {
  std::string line;
  line.reserve(200);
  line += "{\"id\":\"";
  appendUuid(line);
  line += "\",\"card_id\":";
  line += std::to_string(card.cardId);
  line += ",\"card_mod\":";
  line += std::to_string(card.mod);
  line += ",\"rating\":";
  line += std::to_string(rating);
  line += ",\"answered_at_ms\":";
  line += std::to_string(nowMs());
  line += ",\"time_taken_ms\":";
  line += std::to_string(std::min(timeTakenMs, MAX_TIME_TAKEN_MS));
  line += "}\n";

  Storage.mkdir(DIR);
  HalFile file = Storage.open(QUEUE_FILE, O_RDWR | O_CREAT | O_APPEND);
  if (!file) {
    LOG_ERR("FCARD", "Failed to open the answer queue");
    return false;
  }
  const size_t sizeBefore = file.size();
  // A power cut can leave an unfinished line, which would swallow this answer.
  char last = '\n';
  if (sizeBefore > 0 && file.seek(sizeBefore - 1)) file.read(&last, 1);
  if (last != '\n') line.insert(line.begin(), '\n');
  const bool written = file.write(line.data(), line.size()) == line.size();
  if (!written) file.truncate(sizeBefore);
  file.close();
  if (!written) LOG_ERR("FCARD", "Failed to append an answer");
  return written;
}

}  // namespace flashcards
