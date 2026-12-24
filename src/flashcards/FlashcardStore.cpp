#include "FlashcardStore.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>
#include <ObfuscationUtils.h>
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

  int peek() {
    if (pos == len && !fill()) return -1;
    return static_cast<uint8_t>(buf[pos]);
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

std::string trimmed(const std::string& s) {
  constexpr char SPACE[] = " \t\r\n";
  const size_t first = s.find_first_not_of(SPACE);
  if (first == std::string::npos) return "";
  return s.substr(first, s.find_last_not_of(SPACE) - first + 1);
}

// Writes text to path through a temporary file, so a failed write keeps the old file.
bool replaceWith(const char* path, const char* tmpPath, const std::string& text) {
  HalFile file;
  if (!Storage.openFileForWrite("FCARD", tmpPath, file)) return false;
  const bool written = file.write(text.data(), text.size()) == text.size();
  file.close();
  if (!written || !Storage.replaceFile(tmpPath, path)) {
    Storage.remove(tmpPath);
    LOG_ERR("FCARD", "Failed to write %s", path);
    return false;
  }
  return true;
}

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
  bridgeUrl = doc["bridge_url"] | "";
  apiKey = obfuscation::deobfuscateFromBase64(doc["api_key_obf"] | "");
  syncOnSleep = doc["sync_on_sleep"] | true;
  studyAhead = doc["study_ahead"] | false;
  deskMode = doc["desk_mode"] | false;
}

bool Settings::save() const {
  Storage.mkdir(DIR);
  JsonDocument doc;
  doc["orientation"] = orientation == Orientation::Landscape ? "landscape" : "portrait";
  if (!cardFont.empty()) doc["card_font"] = cardFont;
  doc["bold_front"] = boldFront;
  if (!bridgeUrl.empty()) doc["bridge_url"] = bridgeUrl;
  if (!apiKey.empty()) doc["api_key_obf"] = obfuscation::obfuscateToBase64(apiKey);
  doc["sync_on_sleep"] = syncOnSleep;
  doc["study_ahead"] = studyAhead;
  doc["desk_mode"] = deskMode;
  return PersistableStoreBase::writeDocToFile(SETTINGS_FILE, doc);
}

std::string normalizeBridgeUrl(const std::string& url) {
  std::string out = trimmed(url);
  while (!out.empty() && out.back() == '/') out.pop_back();
  if (out.empty() || out.back() == ':') return "";  // nothing, or only the "http://" prefill
  if (out.find("://") == std::string::npos) out.insert(0, "http://");
  return out;
}

bool importBridgeFile(Settings& settings) {
  if (!Storage.exists(BRIDGE_IMPORT_FILE)) return false;
  JsonDocument doc;
  const bool read = PersistableStoreBase::readDocFromFile(BRIDGE_IMPORT_FILE, doc);
  bool changed = false;
  if (read) {
    const std::string url = normalizeBridgeUrl(doc["url"] | "");
    const std::string key = trimmed(doc["api_key"] | "");
    if (!url.empty()) {
      settings.bridgeUrl = url;
      changed = true;
    }
    if (!key.empty()) {
      settings.apiKey = key;
      changed = true;
    }
  }
  if (changed && !settings.save()) {
    LOG_ERR("FCARD", "Bridge settings import: save failed; keeping %s", BRIDGE_IMPORT_FILE);
    return false;
  }
  // Delete it even when unreadable: it may hold a key, and a broken file would be retried forever.
  Storage.remove(BRIDGE_IMPORT_FILE);
  LOG_INF("FCARD", "Bridge settings import: %s", changed ? "done" : "nothing usable");
  return changed;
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

constexpr char LAST_DECK_FILE[] = "/.flashcards/last_deck.json";

int64_t loadLastDeck() {
  JsonDocument doc;
  if (!PersistableStoreBase::readDocFromFile(LAST_DECK_FILE, doc)) return 0;
  return doc["deck_id"] | static_cast<int64_t>(0);
}

bool saveLastDeck(const int64_t deckId) {
  Storage.mkdir(DIR);
  JsonDocument doc;
  doc["deck_id"] = deckId;
  return PersistableStoreBase::writeDocToFile(LAST_DECK_FILE, doc);
}

bool pickStudyDeck(DeckInfo& out) {
  std::vector<DeckInfo> decks;
  loadDecks(decks);
  const int64_t lastDeckId = loadLastDeck();
  const auto hasCards = [](const DeckInfo& deck) { return countCachedCards(deck.id) > 0; };
  auto it = std::find_if(decks.begin(), decks.end(),
                         [&](const DeckInfo& deck) { return deck.id == lastDeckId && hasCards(deck); });
  if (it == decks.end()) it = std::find_if(decks.begin(), decks.end(), hasCards);
  if (it == decks.end()) return false;
  out = std::move(*it);
  return true;
}

bool loadCardIndex(const int64_t deckId, std::vector<CardRef>& out) {
  out.clear();
  HalFile file;
  if (!Storage.openFileForRead("FCARD", cachePath(deckId), file)) return false;

  JsonDocument filter;
  filter["card_id"] = true;

  [[maybe_unused]] const unsigned long startMs = millis();  // unused when debug logs are compiled out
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
    ref.offset = offset;
    if (ref.cardId != 0) out.push_back(ref);
  }
  LOG_DBG("FCARD", "Indexed %u cards in %lu ms", static_cast<unsigned>(out.size()), millis() - startMs);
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
  if (rating == SUSPEND) {
    line += ",\"action\":\"suspend\"";
  } else {
    line += ",\"rating\":";
    line += std::to_string(rating);
  }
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

constexpr char RESUME_FILE[] = "/.flashcards/resume.json";

bool setResumePoint(const ResumePoint& point) {
  Storage.mkdir(DIR);
  JsonDocument doc;
  doc["deck_id"] = point.deckId;
  doc["name"] = point.deckName;
  if (point.cardId != 0) doc["card_id"] = point.cardId;
  if (point.showBack) doc["show_back"] = true;
  return PersistableStoreBase::writeDocToFile(RESUME_FILE, doc);
}

bool takeResumePoint(ResumePoint& out) {
  JsonDocument doc;
  if (!PersistableStoreBase::readDocFromFile(RESUME_FILE, doc)) return false;
  Storage.remove(RESUME_FILE);
  out.deckId = doc["deck_id"] | static_cast<int64_t>(0);
  out.deckName = doc["name"] | "";
  out.cardId = doc["card_id"] | static_cast<int64_t>(0);
  out.showBack = doc["show_back"] | false;
  return out.deckId != 0;
}

bool readAnswerBatch(const size_t max, std::string& body, size_t& count) {
  count = 0;
  body = "{\"answers\":[";
  if (!Storage.exists(QUEUE_FILE)) {
    body += "]}";
    return true;
  }
  HalFile file;
  if (!Storage.openFileForRead("FCARD", QUEUE_FILE, file)) return false;
  FileReader reader(file);
  JsonDocument doc;
  std::string line;
  while (count < max && reader.skipSpace()) {
    if (deserializeJson(doc, reader) || !doc["id"].is<const char*>()) {
      reader.skipLine();  // a line cut short by a power loss; removeAnswers drops it
      continue;
    }
    line.clear();
    serializeJson(doc, line);
    if (count > 0) body += ',';
    body += line;
    ++count;
  }
  body += "]}";
  return true;
}

bool removeAnswers(const std::vector<std::string>& sortedIds) {
  constexpr char TMP[] = "/.flashcards/queue.tmp";
  HalFile in;
  if (!Storage.openFileForRead("FCARD", QUEUE_FILE, in)) return !Storage.exists(QUEUE_FILE);
  HalFile out;
  if (!Storage.openFileForWrite("FCARD", TMP, out)) return false;
  FileReader reader(in);
  JsonDocument doc;
  std::string line;
  size_t kept = 0;
  bool written = true;
  while (written && reader.skipSpace()) {
    if (deserializeJson(doc, reader) || !doc["id"].is<const char*>()) {
      reader.skipLine();
      continue;
    }
    if (std::binary_search(sortedIds.begin(), sortedIds.end(), std::string(doc["id"].as<const char*>()))) continue;
    line.clear();
    serializeJson(doc, line);
    line += '\n';
    written = out.write(line.data(), line.size()) == line.size();
    ++kept;
  }
  out.close();
  in.close();
  if (!written) {
    Storage.remove(TMP);
    LOG_ERR("FCARD", "Failed to rewrite the answer queue");
    return false;
  }
  if (kept == 0) {
    Storage.remove(TMP);
    return clearQueue();
  }
  return Storage.replaceFile(TMP, QUEUE_FILE);
}

bool saveDecks(const std::string& json) {
  Storage.mkdir(DIR);
  return replaceWith(DECKS_FILE, "/.flashcards/decks.tmp", json);
}

std::string downloadPath(const int64_t deckId) {
  return std::string(CACHE_DIR) + "/" + std::to_string(deckId) + ".part";
}

bool storeCards(const int64_t deckId, size_t& count) {
  count = 0;
  const std::string partPath = downloadPath(deckId);
  const std::string finalPath = cachePath(deckId);
  const std::string tmpPath = finalPath + ".tmp";
  bool ok = false;
  {
    HalFile in;
    HalFile out;
    if (!Storage.openFileForRead("FCARD", partPath, in) || !Storage.openFileForWrite("FCARD", tmpPath, out)) {
      Storage.remove(partPath.c_str());
      return false;
    }
    FileReader reader(in);
    // The response is {"deck_id":..,"generated_at_ms":..,"cards":[...]}. Numbers come before
    // "cards", so its first appearance is the key.
    static constexpr char KEY[] = "\"cards\"";
    size_t matched = 0;
    for (int c = reader.read(); c >= 0 && KEY[matched] != '\0'; c = reader.read()) {
      matched = c == KEY[matched] ? matched + 1 : (c == KEY[0] ? 1 : 0);
      if (KEY[matched] == '\0') break;
    }
    bool inArray = false;
    if (KEY[matched] == '\0' && reader.skipSpace() && reader.read() == ':' && reader.skipSpace()) {
      inArray = reader.read() == '[';
    }
    JsonDocument doc;
    std::string line;
    bool written = true;
    bool closed = false;
    while (inArray && written && reader.skipSpace()) {
      if (reader.peek() == ']') {
        closed = true;
        break;
      }
      if (deserializeJson(doc, reader)) break;
      if (count < MAX_CACHED_CARDS) {
        line.clear();
        serializeJson(doc, line);
        line += '\n';
        written = out.write(line.data(), line.size()) == line.size();
        ++count;
      }
      if (!reader.skipSpace()) break;
      const int sep = reader.read();
      if (sep == ']') {
        closed = true;
        break;
      }
      if (sep != ',') break;
    }
    out.close();
    ok = written && closed;
    if (!ok) LOG_ERR("FCARD", "Bad /cards/next response for deck %lld", static_cast<long long>(deckId));
  }
  Storage.remove(partPath.c_str());
  if (!ok || !Storage.replaceFile(tmpPath.c_str(), finalPath.c_str())) {
    Storage.remove(tmpPath.c_str());
    return false;
  }
  return true;
}

void pruneCache(const std::vector<DeckInfo>& decks) {
  std::vector<std::string> doomed;
  {
    HalFile dir = Storage.open(CACHE_DIR);
    if (!dir || !dir.isDirectory()) return;
    char name[64];
    for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      if (entry.isDirectory() || entry.getName(name, sizeof(name)) == 0) continue;
      const char* dot = strchr(name, '.');
      bool keep = false;
      if (dot && strcmp(dot, ".jsonl") == 0) {
        const int64_t id = strtoll(name, nullptr, 10);
        keep = std::any_of(decks.begin(), decks.end(), [id](const DeckInfo& d) { return d.id == id; });
      }
      if (!keep) doomed.push_back(std::string(CACHE_DIR) + "/" + name);
    }
  }
  for (const auto& path : doomed) {
    LOG_INF("FCARD", "Removing %s", path.c_str());
    Storage.remove(path.c_str());
  }
}

}  // namespace flashcards
