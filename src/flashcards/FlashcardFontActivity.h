#pragma once

#include <string>
#include <vector>

#include "FlashcardStore.h"
#include "activities/UiListActivity.h"

// Flash cards > Card font: the built-in font, then each SD card font family
// with a size of 12 pt or more. Choosing one saves it and goes back.
class FlashcardFontActivity final : public UiListActivity {
 public:
  FlashcardFontActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;

 private:
  int listCount() const override { return static_cast<int>(items.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  const char* headerTitle() const override { return "Card font"; }

  flashcards::Settings settings;
  std::vector<std::string> families;  // index 0 is the built-in font, stored as ""
  std::vector<freeink::ui::ListItem> items;
};
