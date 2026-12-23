#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "CardFont.h"
#include "CardText.h"
#include "FlashcardStore.h"
#include "activities/Activity.h"

// Studies one deck from its SD cache: front, reveal, back, one of four grades.
// Grades go to the answer queue; nothing here touches the network.
class FlashcardStudyActivity final : public Activity {
 public:
  // resumeCardId puts that card first when it is still cached; resumeShowBack opens on its answer.
  FlashcardStudyActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, int64_t deckId, std::string deckName,
                         int64_t resumeCardId = 0, bool resumeShowBack = false);
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  // Sleep leaves the card on the panel instead of the sleep image.
  bool sleepsOnCurrentScreen() const override { return true; }
  // Desk mode: the next card is drawn, so sleep on it.
  bool wantsSleepNow() const override { return deskSleep; }
  // Notes the deck, card and side so the wake after this sleep comes back to them (afterWake).
  void prepareForSleep() override;

  // On a wake from sleep: this deck's study screen when the device slept on it, else nullptr
  // so upstream routing runs. Holding Back while waking goes Home instead, as for books.
  static std::unique_ptr<Activity> afterWake(GfxRenderer& renderer, MappedInputManager& mappedInput);

 private:
  enum class State : uint8_t { Front, Back, Done, Error };

  struct Rect {
    int x, y, w, h;
  };

  void loadNext();
  // Queues the card's grade (1 to 4) or flashcards::SUSPEND, then shows the next card.
  void grade(uint8_t rating);
  // Asks first; a confirmed suspension is queued like a grade.
  void confirmSuspend();
  // Back of the card: turns front-button presses into grades, guarding against brushed buttons.
  void gradeLoop();
  void exitToDeckList();
  // Syncs; the sync screen's "Study" comes back to this deck.
  void openSync();
  // The side buttons open a menu over the card: resume, suspend, sync, back to decks, Home.
  void menuLoop();
  void setMenuOpen(bool open);
  void drawMenu(const Rect& area) const;
  // The front-button label while the menu is open: Close, Select, Up or Down.
  const char* menuSlotLabel(int slot) const;
  bool landscape() const { return settings.orientation == flashcards::Orientation::Landscape; }
  // Physical front-button slot, 0 = leftmost in portrait.
  Rect slotRect(int slot) const;
  // Grades follow reading order: left to right in portrait, top to bottom in landscape.
  uint8_t gradeForSlot(int slot) const { return landscape() ? 4 - slot : slot + 1; }
  void drawHint(const Rect& r, const char* name, const char* sub) const;
  // Desk mode, before sleeping: one line across the button hints instead of four.
  void drawSleepHint(const char* text) const;
  Rect cardArea(int& statusY) const;

  const int64_t deckId;
  const std::string deckName;
  const int64_t resumeCardId;
  const bool resumeShowBack;
  bool deskSleep = false;  // desk mode: the card after a grade is up; sleep now
  flashcards::Settings settings;
  std::vector<flashcards::CardRef> order;
  size_t pos = 0;
  size_t queued = 0;
  flashcards::Card card;
  State state = State::Front;
  bool menuOpen = false;
  int menuIndex = 0;
  bool freshCard = false;  // the next render shows a newly loaded card
  bool hadCards = false;
  const char* errorText = "";
  unsigned long shownAtMs = 0;
  unsigned long backShownAtMs = 0;
  int armedSlot = -1;  // the slot whose press may grade on release; see gradeLoop()
  int cardsSinceFullRefresh = 0;
  bool firstRender = true;
  flashcards::CardFont cardFont;
  flashcards::CardText mainText;
  flashcards::CardText promptText;
};
