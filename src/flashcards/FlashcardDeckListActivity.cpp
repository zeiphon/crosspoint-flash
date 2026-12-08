#include "FlashcardDeckListActivity.h"

#include <memory>

#include "FlashcardStudyActivity.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

FlashcardDeckListActivity::FlashcardDeckListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("FlashcardDecks", renderer, mappedInput) {}

void FlashcardDeckListActivity::onEnter() {
  settings.load();
  flashcards::loadDecks(decks);
  flashcards::QueueSummary queue;
  flashcards::loadQueue(queue);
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

  fui::ListItem waiting;
  waiting.sectionHeading = "Settings";
  waiting.label = "Answers waiting to sync";
  waiting.value = queuedText.c_str();
  waiting.enabled = false;
  waiting.actionValue = static_cast<int16_t>(items.size());
  items.push_back(waiting);

  fui::ListItem orientation;
  orientation.label = "Study orientation";
  orientation.value = orientationLabel();
  orientationRow = static_cast<int>(items.size());
  orientation.actionValue = static_cast<int16_t>(orientationRow);
  items.push_back(orientation);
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
