#include "FlashcardFontActivity.h"

#include <memory>

#include "CardFont.h"
#include "FlashcardDeckListActivity.h"
#include "SdCardFontSystem.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

FlashcardFontActivity::FlashcardFontActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("FlashcardFont", renderer, mappedInput) {}

void FlashcardFontActivity::onEnter() {
  settings.load();
  families.clear();
  families.emplace_back();  // the built-in font
  for (const auto& family : sdFontSystem.registry().getFamilies()) {
    if (flashcards::CardFont::usable(family)) families.push_back(family.name);
  }

  items.clear();
  items.reserve(families.size());
  int current = 0;
  for (size_t i = 0; i < families.size(); ++i) {
    fui::ListItem item;
    item.label = i == 0 ? "Built-in (Noto Sans)" : families[i].c_str();
    if (families[i] == settings.cardFont) {
      item.value = "In use";
      current = static_cast<int>(i);
    }
    item.actionValue = static_cast<int16_t>(i);
    items.push_back(item);
  }
  if (families.size() == 1) {
    items[0].subtitle = "Add .cpfont families to /.fonts, or use Settings > Reader > Manage Fonts";
  }
  UiListActivity::onEnter();
  nav.selected = current;  // the first build scrolls to it
}

void FlashcardFontActivity::activateIndex(const int index) {
  if (index < 0 || index >= static_cast<int>(families.size())) return;
  settings.cardFont = families[index];
  settings.save();
  onBackButton();
}

void FlashcardFontActivity::onBackButton() {
  activityManager.replaceActivity(
      std::make_unique<FlashcardDeckListActivity>(renderer, mappedInput, /*focusCardFont=*/true));
}

void FlashcardFontActivity::buildScreen(UiScreen& screen) {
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
