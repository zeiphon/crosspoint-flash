#pragma once

#include <string>
#include <vector>

#include "FlashcardStore.h"
#include "activities/UiListActivity.h"

// Home > Flash cards: the cached decks, then the flash-card settings rows.
class FlashcardDeckListActivity final : public UiListActivity {
 public:
  FlashcardDeckListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;

 private:
  int listCount() const override { return static_cast<int>(items.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  const char* headerTitle() const override { return "Flash cards"; }

  void buildItems();
  const char* orientationLabel() const {
    return settings.orientation == flashcards::Orientation::Landscape ? "Landscape" : "Portrait";
  }

  flashcards::Settings settings;
  std::vector<flashcards::DeckInfo> decks;
  std::vector<std::string> subtitles;
  std::string queuedText;
  std::vector<freeink::ui::ListItem> items;
  int orientationRow = -1;
};
