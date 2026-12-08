#pragma once

#include <string>
#include <vector>

#include "FlashcardStore.h"
#include "activities/UiListActivity.h"

// Home > Flash cards: the cached decks, then the flash-card settings rows.
class FlashcardDeckListActivity final : public UiListActivity {
 public:
  FlashcardDeckListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool focusCardFont = false);
  void onEnter() override;

 private:
  int listCount() const override { return static_cast<int>(items.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  const char* headerTitle() const override { return "Flash cards"; }

  void buildItems();
  void confirmClear();
  const char* orientationLabel() const {
    return settings.orientation == flashcards::Orientation::Landscape ? "Landscape" : "Portrait";
  }

  const char* weightLabel() const { return settings.boldFront ? "Bold" : "Regular"; }

  flashcards::Settings settings;
  std::vector<flashcards::DeckInfo> decks;
  std::vector<std::string> subtitles;
  size_t queuedCount = 0;
  std::string queuedText;
  std::vector<freeink::ui::ListItem> items;
  const bool focusCardFont;
  int clearRow = -1;
  int orientationRow = -1;
  int fontRow = -1;
  int weightRow = -1;
};
