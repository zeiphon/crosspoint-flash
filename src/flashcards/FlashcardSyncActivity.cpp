#include "FlashcardSyncActivity.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <WiFi.h>

#include <memory>
#include <utility>

#include "FlashcardDeckListActivity.h"
#include "FlashcardStudyActivity.h"
#include "FlashcardSync.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

std::string plural(const size_t n, const char* one, const char* many) {
  return std::to_string(n) + " " + (n == 1 ? one : many);
}

}  // namespace

FlashcardSyncActivity::FlashcardSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const int64_t deckId, std::string deckName)
    : Activity("FlashcardSync", renderer, mappedInput), studyDeckId(deckId), studyDeckName(std::move(deckName)) {}

std::unique_ptr<Activity> FlashcardSyncActivity::afterRestart(GfxRenderer& renderer, MappedInputManager& mappedInput) {
  flashcards::ResumePoint point;
  if (flashcards::takeResumePoint(point)) {
    return std::make_unique<FlashcardStudyActivity>(renderer, mappedInput, point.deckId, std::move(point.deckName));
  }
  return std::make_unique<FlashcardDeckListActivity>(renderer, mappedInput);
}

void FlashcardSyncActivity::onEnter() {
  Activity::onEnter();
  settings.load();
  if (!settings.bridgeReady()) {
    show(State::Failed, "Bridge not set up",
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
                             // show() has not run, so studyDeckId is still the deck the sync came from.
                             leave(studyDeckId != 0);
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
    silentRestartToFlashcards();  // lands on afterRestart()
  }
}

void FlashcardSyncActivity::leave(const bool study) {
  const bool restarting = wifiStarted && WiFi.getMode() != WIFI_MODE_NULL;
  if (study && restarting) {
    flashcards::ResumePoint point;
    point.deckId = studyDeckId;
    point.deckName = studyDeckName;
    flashcards::setResumePoint(point);
  }
  if (study && !restarting) {
    activityManager.replaceActivity(
        std::make_unique<FlashcardStudyActivity>(renderer, mappedInput, studyDeckId, studyDeckName));
  } else {
    activityManager.replaceActivity(std::make_unique<FlashcardDeckListActivity>(renderer, mappedInput));
  }
}

void FlashcardSyncActivity::loop() {
  if (state == State::Running) {
    run();
    return;
  }
  // Leaves on the release of a press seen here. A release left over from the Wi-Fi screen's
  // save prompt (it acts on press) is ignored, and the next screen never gets this one.
  if (state == State::Done || state == State::Failed) {
    using Button = MappedInputManager::Button;
    if (mappedInput.wasPressed(Button::Back)) {
      armed = Armed::Decks;
    } else if (studyDeckId != 0 && mappedInput.wasPressed(Button::Confirm)) {
      armed = Armed::Study;
    }
    if (armed == Armed::Decks && mappedInput.wasReleased(Button::Back)) {
      leave(false);
    } else if (armed == Armed::Study && mappedInput.wasReleased(Button::Confirm)) {
      leave(true);
    }
  }
}

void FlashcardSyncActivity::show(const State newState, const char* newTitle, std::string newDetail,
                                 std::vector<std::string> newLines) {
  flashcards::DeckInfo deck;
  const bool pickDeck = studyDeckId == 0 && flashcards::pickStudyDeck(deck);
  {
    RenderLock lock(*this);  // render() reads all of these
    if (pickDeck) {
      studyDeckId = deck.id;
      studyDeckName = std::move(deck.name);
    }
    state = newState;
    title = newTitle;
    detail = std::move(newDetail);
    lines = std::move(newLines);
  }
  requestUpdate();
}

void FlashcardSyncActivity::run() {
  requestUpdateAndWait();  // show "Connecting" before the first request blocks
  const flashcards::SyncResult result =
      flashcards::runSync(settings, [this](const char* stepTitle, const std::string& stepDetail) {
        {
          RenderLock lock(*this);
          title = stepTitle;
          detail = stepDetail;
        }
        requestUpdateAndWait();  // the next request blocks, so draw now
      });
  if (!result.ok) {
    show(State::Failed, result.failTitle, result.failDetail);
    return;
  }

  std::vector<std::string> summary;
  if (result.answersSent > 0) {
    summary.push_back("Sent " + plural(result.answersSent, "answer", "answers"));
    if (result.answersNotApplied > 0) {
      summary.push_back(std::to_string(result.answersNotApplied) + " not applied: the card changed in Anki");
    }
  } else if (!result.answersHeld) {
    summary.push_back("No answers to send");
  }
  if (result.answersHeld) summary.push_back("Answers kept: run anki-bridge-admin full-sync on the server");
  if (result.oldBridge) summary.push_back("Update the bridge to cache up to 500 cards a deck");
  show(State::Done, "Sync finished",
       plural(result.cards, "card", "cards") + " ready in " + plural(result.decks, "deck", "decks"),
       std::move(summary));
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
    const auto labels = mappedInput.mapLabels("Decks", studyDeckId != 0 ? "Study" : "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer();
}
