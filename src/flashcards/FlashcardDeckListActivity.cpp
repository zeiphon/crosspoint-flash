#include "FlashcardDeckListActivity.h"

#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <memory>

#include "FlashcardFontActivity.h"
#include "FlashcardStudyActivity.h"
#include "FlashcardSyncActivity.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

FlashcardDeckListActivity::FlashcardDeckListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                     const bool focusCardFont)
    : UiListActivity("FlashcardDecks", renderer, mappedInput), focusCardFont(focusCardFont) {}

void FlashcardDeckListActivity::onEnter() {
  settings.load();
  flashcards::importBridgeFile(settings);
  flashcards::loadDecks(decks);
  flashcards::QueueSummary queue;
  flashcards::loadQueue(queue);
  queuedCount = queue.count;
  queuedText = std::to_string(queue.count);

  subtitles.clear();
  subtitles.reserve(decks.size());
  for (const auto& deck : decks) {
    subtitles.push_back(std::to_string(deck.dueNew) + " new, " + std::to_string(deck.dueLearning) + " learning, " +
                        std::to_string(deck.dueReview) + " review due; " +
                        std::to_string(flashcards::countCachedCards(deck.id)) + " cached");
  }
  buildItems();
  UiListActivity::onEnter();
  if (focusCardFont) nav.selected = fontRow;  // back from the font picker
}

void FlashcardDeckListActivity::buildItems() {
  items.clear();
  for (size_t i = 0; i < decks.size(); ++i) {
    fui::ListItem item;
    item.label = decks[i].name.c_str();
    item.subtitle = subtitles[i].c_str();
    item.actionValue = static_cast<int16_t>(items.size());
    items.push_back(item);
  }
  if (decks.empty()) {
    fui::ListItem item;
    item.label = "No decks yet";
    item.subtitle = "Sync, or copy decks.json and cache files to /.flashcards";
    item.enabled = false;
    item.actionValue = static_cast<int16_t>(items.size());
    items.push_back(item);
  }

  fui::ListItem sync;
  sync.sectionHeading = "Sync";
  sync.label = "Sync now";
  sync.subtitle = syncSubtitle();
  syncRow = static_cast<int>(items.size());
  sync.actionValue = static_cast<int16_t>(syncRow);
  items.push_back(sync);

  fui::ListItem waiting;
  waiting.label = "Answers waiting to sync";
  waiting.value = queuedText.c_str();
  waiting.enabled = false;
  waiting.actionValue = static_cast<int16_t>(items.size());
  items.push_back(waiting);

  fui::ListItem clear;
  clear.label = "Clear waiting answers";
  clear.enabled = queuedCount > 0;
  clearRow = static_cast<int>(items.size());
  clear.actionValue = static_cast<int16_t>(clearRow);
  items.push_back(clear);

  fui::ListItem url;
  url.label = "Bridge URL";
  url.value = urlLabel();
  urlRow = static_cast<int>(items.size());
  url.actionValue = static_cast<int16_t>(urlRow);
  items.push_back(url);

  fui::ListItem key;
  key.label = "API key";
  key.value = keyLabel();
  keyRow = static_cast<int>(items.size());
  key.actionValue = static_cast<int16_t>(keyRow);
  items.push_back(key);

  fui::ListItem sleepSync;
  sleepSync.label = "Sync when sleeping";
  sleepSync.subtitle = "When answers are waiting and a saved Wi-Fi network is in range";
  sleepSync.value = sleepSyncLabel();
  sleepSyncRow = static_cast<int>(items.size());
  sleepSync.actionValue = static_cast<int16_t>(sleepSyncRow);
  items.push_back(sleepSync);

  fui::ListItem ahead;
  ahead.label = "Study ahead";
  ahead.subtitle = "Each sync also gets the coming week's reviews, for time offline";
  ahead.value = studyAheadLabel();
  studyAheadRow = static_cast<int>(items.size());
  ahead.actionValue = static_cast<int16_t>(studyAheadRow);
  items.push_back(ahead);

  fui::ListItem desk;
  desk.sectionHeading = "Settings";
  desk.label = "Desk mode";
  desk.subtitle = "Sleep after each answer; the power button wakes onto the next answer";
  desk.value = deskLabel();
  deskRow = static_cast<int>(items.size());
  desk.actionValue = static_cast<int16_t>(deskRow);
  items.push_back(desk);

  fui::ListItem orientation;
  orientation.label = "Study orientation";
  orientation.value = orientationLabel();
  orientationRow = static_cast<int>(items.size());
  orientation.actionValue = static_cast<int16_t>(orientationRow);
  items.push_back(orientation);

  fui::ListItem font;
  font.label = "Card font";
  font.value = settings.cardFont.empty() ? "Built-in" : settings.cardFont.c_str();
  fontRow = static_cast<int>(items.size());
  font.actionValue = static_cast<int16_t>(fontRow);
  items.push_back(font);

  fui::ListItem weight;
  weight.label = "Front text";
  weight.value = weightLabel();
  weightRow = static_cast<int>(items.size());
  weight.actionValue = static_cast<int16_t>(weightRow);
  items.push_back(weight);
}

void FlashcardDeckListActivity::activateIndex(const int index) {
  nav.selected = index;
  if (index < static_cast<int>(decks.size())) {
    app.clearTapFlash();
    const auto& deck = decks[index];
    activityManager.replaceActivity(
        std::make_unique<FlashcardStudyActivity>(renderer, mappedInput, deck.id, deck.name));
    return;
  }
  if (index == syncRow) {
    app.clearTapFlash();
    activityManager.replaceActivity(std::make_unique<FlashcardSyncActivity>(renderer, mappedInput));
    return;
  }
  if (index == urlRow) {
    editBridgeUrl();
    return;
  }
  if (index == keyRow) {
    editApiKey();
    return;
  }
  if (index == sleepSyncRow) {
    settings.syncOnSleep = !settings.syncOnSleep;
    settings.save();
    items[sleepSyncRow].value = sleepSyncLabel();
    requestUpdate();
    return;
  }
  if (index == studyAheadRow) {
    settings.studyAhead = !settings.studyAhead;
    settings.save();
    items[studyAheadRow].value = studyAheadLabel();
    requestUpdate();
    return;
  }
  if (index == deskRow) {
    settings.deskMode = !settings.deskMode;
    settings.save();
    items[deskRow].value = deskLabel();
    requestUpdate();
    return;
  }
  if (index == weightRow) {
    settings.boldFront = !settings.boldFront;
    settings.save();
    items[weightRow].value = weightLabel();  // in place, as for orientation
    requestUpdate();
    return;
  }
  if (index == fontRow) {
    activityManager.replaceActivity(std::make_unique<FlashcardFontActivity>(renderer, mappedInput));
    return;
  }
  if (index == clearRow && queuedCount > 0) {
    confirmClear();
    return;
  }
  if (index == orientationRow) {
    settings.orientation = settings.orientation == flashcards::Orientation::Landscape
                               ? flashcards::Orientation::Portrait
                               : flashcards::Orientation::Landscape;
    settings.save();
    // Only the value text changes, so the row storage the render task reads is not reallocated.
    items[orientationRow].value = orientationLabel();
    requestUpdate();
  }
}

void FlashcardDeckListActivity::confirmClear() {
  const std::string heading = "Clear " + std::to_string(queuedCount) + (queuedCount == 1 ? " answer?" : " answers?");
  auto handler = [this](const ActivityResult& res) {
    if (res.isCancelled || !flashcards::clearQueue()) return;
    {
      RenderLock lock(*this);  // the render task reads the row text and state
      queuedCount = 0;
      queuedText = "0";  // fits the existing buffer, so the row's pointer stays valid
      items[clearRow].enabled = false;
    }
    requestUpdate();
  };
  auto confirmation = makeUniqueNoThrow<ConfirmationActivity>(
      renderer, mappedInput, heading, "These answers have not reached Anki yet. They will be lost.", "Cancel", "Clear");
  if (!confirmation) {
    LOG_ERR("FCARD", "OOM: clear confirmation");
    return;
  }
  startActivityForResult(std::move(confirmation), std::move(handler));
}

void FlashcardDeckListActivity::editBridgeUrl() {
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, "Bridge URL",
                                                           settings.bridgeUrl.empty() ? "http://" : settings.bridgeUrl,
                                                           200, InputType::Url);
  if (!keyboard) {
    LOG_ERR("FCARD", "OOM: URL keyboard");
    return;
  }
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& res) {
    if (res.isCancelled) return;
    std::string url = flashcards::normalizeBridgeUrl(std::get<KeyboardResult>(res.data).text);
    {
      RenderLock lock(*this);  // the rows point into settings
      settings.bridgeUrl = std::move(url);
      items[urlRow].value = urlLabel();
      items[syncRow].subtitle = syncSubtitle();
    }
    settings.save();
  });
}

void FlashcardDeckListActivity::editApiKey() {
  // Starts empty: the saved key is never shown. Copying flashcards-bridge.json to the SD card is easier.
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, "API key", "", 128, InputType::Text);
  if (!keyboard) {
    LOG_ERR("FCARD", "OOM: key keyboard");
    return;
  }
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& res) {
    if (res.isCancelled) return;
    std::string key = std::get<KeyboardResult>(res.data).text;
    key.erase(std::remove_if(key.begin(), key.end(), [](const char c) { return c == ' '; }), key.end());
    if (key.empty()) return;  // an empty entry keeps the old key
    {
      RenderLock lock(*this);
      settings.apiKey = std::move(key);
      items[keyRow].value = keyLabel();
      items[syncRow].subtitle = syncSubtitle();
    }
    settings.save();
  });
}

void FlashcardDeckListActivity::onBackButton() { activityManager.goHome(HomeMenuItem::FLASHCARDS); }

void FlashcardDeckListActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  fui::ListProps props;
  props.items = items.data();
  props.count = static_cast<uint16_t>(items.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  syncListViewport(screen, props);
  screen.list(props);
}
