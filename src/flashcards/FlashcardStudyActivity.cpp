#include "FlashcardStudyActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>

#include "CrossPointSettings.h"
#include "FlashcardDeckListActivity.h"
#include "FlashcardSync.h"
#include "FlashcardSyncActivity.h"
#include "MappedInputManager.h"
#include "activities/util/ConfirmationActivity.h"
#include "fontIds.h"

namespace {

using Button = MappedInputManager::Button;

constexpr unsigned long EXIT_HOLD_MS = 1000;
// Grade presses this soon after the answer appears are ignored: a brushed neighbour of the Show press.
constexpr unsigned long GRADE_GUARD_MS = 400;
constexpr int NO_GRADE = -1;
constexpr int GRADE_CONFLICT = -2;  // two grade buttons down together: record nothing
// Desk mode sleeps after every card; its sleep sync waits for this many answers, or the deck's end.
constexpr size_t DESK_SYNC_ANSWERS = 10;
constexpr int HINT_W = 106;            // matches BaseTheme::drawButtonHints
constexpr int HINT_H_PORTRAIT = 56;    // room for a name and an interval
constexpr int HINT_W_LANDSCAPE = 120;  // the label column on the right edge
constexpr int MARGIN = 16;
constexpr int CORNER_RADIUS = 8;
constexpr const char* GRADE_NAMES[4] = {"Again", "Hard", "Good", "Easy"};
constexpr const char* MENU_ITEMS[] = {"Resume", "Suspend card", "Sync now", "Back to decks", "Exit to Home"};
enum MenuItem : int { MENU_RESUME, MENU_SUSPEND, MENU_SYNC, MENU_DECKS, MENU_HOME };
constexpr int MENU_COUNT = sizeof(MENU_ITEMS) / sizeof(MENU_ITEMS[0]);

// The logical button the user's remapping puts on a physical slot, so a
// grade always follows the button its label is drawn beside.
Button buttonForSlot(const int slot) {
  const uint8_t hw = MappedInputManager::frontButtonsInPhysicalOrder()[slot];
  if (hw == SETTINGS.frontButtonBack) return Button::Back;
  if (hw == SETTINGS.frontButtonConfirm) return Button::Confirm;
  if (hw == SETTINGS.frontButtonLeft) return Button::Left;
  return Button::Right;
}

bool anyButtonReleased(const MappedInputManager& input) {
  for (const Button b : {Button::Back, Button::Confirm, Button::Left, Button::Right, Button::Up, Button::Down}) {
    if (input.wasReleased(b)) return true;
  }
  return false;
}

}  // namespace

FlashcardStudyActivity::FlashcardStudyActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                               const int64_t deckId, std::string deckName, const int64_t resumeCardId,
                                               const bool resumeShowBack)
    : Activity("FlashcardStudy", renderer, mappedInput),
      deckId(deckId),
      deckName(std::move(deckName)),
      resumeCardId(resumeCardId),
      resumeShowBack(resumeShowBack) {}

void FlashcardStudyActivity::onEnter() {
  Activity::onEnter();
  settings.load();
  {
    RenderLock lock;  // the render task reads the renderer's font table
    cardFont.load(renderer, settings.cardFont);
    renderer.setOrientation(landscape() ? GfxRenderer::Orientation::LandscapeCounterClockwise
                                        : GfxRenderer::Orientation::Portrait);
  }

  std::vector<flashcards::CardRef> cached;
  flashcards::loadCardIndex(deckId, cached);
  flashcards::QueueSummary queue;
  flashcards::loadQueue(queue);
  queued = queue.count;
  hadCards = !cached.empty();
  // Writes only on a change: a desk-mode wake reopens the same deck.
  if (flashcards::loadLastDeck() != deckId) flashcards::saveLastDeck(deckId);
  // A card with a queued answer waits for the bridge's verdict before it is shown again.
  for (const auto& ref : cached) {
    if (!queue.hasCard(ref.cardId)) order.push_back(ref);
  }
  // Back from sleep: the card that was on screen comes first, even if a sleep sync reordered the
  // cache. Gone from the cache, it was answered elsewhere, and the deck starts as usual.
  if (resumeCardId != 0) {
    const auto it = std::find_if(order.begin(), order.end(),
                                 [this](const flashcards::CardRef& ref) { return ref.cardId == resumeCardId; });
    if (it != order.end()) std::rotate(order.begin(), it, it + 1);
  }
  loadNext();
  if (resumeShowBack && state == State::Front && card.cardId == resumeCardId) {
    state = State::Back;  // desk mode: the wake press is the reveal
    backShownAtMs = millis();
  }
  requestUpdate();
}

void FlashcardStudyActivity::onExit() {
  // ActivityManager calls onExit with RenderLock held.
  cardFont.unload(renderer);
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  Activity::onExit();
}

void FlashcardStudyActivity::prepareForSleep() {
  // ActivityManager holds RenderLock here; this only touches the SD card.
  const bool onCard = state == State::Front || state == State::Back;
  flashcards::ResumePoint point;
  point.deckId = deckId;
  point.deckName = deckName;
  point.cardId = onCard ? card.cardId : 0;
  // In desk mode a front left on screen is waiting for the power button to show its answer.
  point.showBack = state == State::Back || (state == State::Front && settings.deskMode);
  flashcards::setResumePoint(point);
  if (settings.deskMode && onCard && queued < DESK_SYNC_ANSWERS) flashcards::holdSleepSync();
}

std::unique_ptr<Activity> FlashcardStudyActivity::afterWake(GfxRenderer& renderer, MappedInputManager& mappedInput) {
  flashcards::ResumePoint point;
  // Taken (deleted) before the screen opens, so a crash while loading lands Home next time.
  if (!flashcards::takeResumePoint(point) || mappedInput.isPressed(MappedInputManager::Button::Back)) return nullptr;
  return std::make_unique<FlashcardStudyActivity>(renderer, mappedInput, point.deckId, std::move(point.deckName),
                                                  point.cardId, point.showBack);
}

void FlashcardStudyActivity::loadNext() {
  while (pos < order.size()) {
    if (flashcards::loadCard(deckId, order[pos], card)) {
      state = State::Front;
      freshCard = true;
      shownAtMs = millis();
      return;
    }
    ++pos;  // unreadable line: skip it
  }
  state = State::Done;
}

void FlashcardStudyActivity::grade(const uint8_t rating) {
  if (queued >= flashcards::MAX_QUEUED_ANSWERS) {
    state = State::Error;
    errorText = "Answer queue is full. Sync to continue.";
    return;
  }
  if (!flashcards::appendAnswer(card, rating, static_cast<uint32_t>(millis() - shownAtMs))) {
    state = State::Error;
    errorText = "Could not save the answer. Check the SD card.";
    return;
  }
  ++queued;
  ++pos;
  loadNext();
}

void FlashcardStudyActivity::confirmSuspend() {
  setMenuOpen(false);  // Cancel returns to the card
  auto confirmation = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, "Suspend this card?",
                                                              "It stops coming up until you unsuspend it in Anki.",
                                                              "Cancel", "Suspend");
  if (!confirmation) {
    LOG_ERR("FCARD", "OOM: suspend confirmation");
    return;
  }
  startActivityForResult(std::move(confirmation), [this](const ActivityResult& res) {
    if (res.isCancelled) return;
    {
      RenderLock lock;  // grade() replaces the card render() may be drawing
      grade(flashcards::SUSPEND);
    }
    requestUpdate();
  });
}

void FlashcardStudyActivity::exitToDeckList() {
  activityManager.replaceActivity(std::make_unique<FlashcardDeckListActivity>(renderer, mappedInput));
}

void FlashcardStudyActivity::openSync() {
  activityManager.replaceActivity(std::make_unique<FlashcardSyncActivity>(renderer, mappedInput, deckId, deckName));
}

void FlashcardStudyActivity::loop() {
  if (mappedInput.wasLongPressed(Button::Back, EXIT_HOLD_MS)) {
    exitToDeckList();
    return;
  }
  if (menuOpen) {
    menuLoop();
    return;
  }
  if ((state == State::Front || state == State::Back) &&
      (mappedInput.wasReleased(Button::Up) || mappedInput.wasReleased(Button::Down))) {
    setMenuOpen(true);
    return;
  }
  switch (state) {
    case State::Front:
      if (anyButtonReleased(mappedInput)) {
        {
          RenderLock lock;  // render() reads state and card
          state = State::Back;
        }
        backShownAtMs = millis();
        armedSlot = NO_GRADE;
        requestUpdate();
      }
      break;
    case State::Back:
      gradeLoop();
      break;
    case State::Done:
    case State::Error:
      if (settings.bridgeReady() && mappedInput.wasReleased(Button::Confirm)) {
        openSync();
      } else if (anyButtonReleased(mappedInput)) {
        exitToDeckList();
      }
      break;
  }
}

// A grade counts on release, and only for a button pressed after the answer appeared (past the
// guard) with no other grade button pressed alongside it.
void FlashcardStudyActivity::gradeLoop() {
  const bool guardOver = millis() - backShownAtMs >= GRADE_GUARD_MS;
  for (int slot = 0; slot < 4; ++slot) {
    if (guardOver && mappedInput.wasPressed(buttonForSlot(slot))) {
      armedSlot = armedSlot == NO_GRADE || armedSlot == slot ? slot : GRADE_CONFLICT;
    }
  }
  for (int slot = 0; slot < 4; ++slot) {
    if (armedSlot != slot || !mappedInput.wasReleased(buttonForSlot(slot))) continue;
    armedSlot = NO_GRADE;
    {
      RenderLock lock;  // grade() replaces the card render() may be drawing; render() reads deskSleep
      grade(gradeForSlot(slot));
      deskSleep = settings.deskMode && (state == State::Front || state == State::Done);
    }
    if (deskSleep) {
      requestUpdateAndWait();  // the panel shows the next card before wantsSleepNow() sleeps on it
    } else {
      requestUpdate();
    }
    return;
  }
  if (armedSlot == GRADE_CONFLICT) {
    bool anyHeld = false;
    for (int slot = 0; slot < 4; ++slot) anyHeld = anyHeld || mappedInput.isPressed(buttonForSlot(slot));
    if (!anyHeld) armedSlot = NO_GRADE;  // all let go: the next press counts
  }
}

void FlashcardStudyActivity::setMenuOpen(const bool open) {
  {
    RenderLock lock;  // render() reads menuOpen and menuIndex
    menuOpen = open;
    menuIndex = 0;
  }
  armedSlot = NO_GRADE;  // the press that closes the menu is not a grade
  requestUpdate();
}

const char* FlashcardStudyActivity::menuSlotLabel(const int slot) const {
  const Button b = buttonForSlot(slot);
  if (b == Button::Back) return "Close";
  if (b == Button::Confirm) return "Select";
  // Of the two remaining buttons, the one first in reading order moves up.
  for (int other = 0; other < 4; ++other) {
    const Button ob = buttonForSlot(other);
    if (other != slot && (ob == Button::Left || ob == Button::Right) && gradeForSlot(other) < gradeForSlot(slot)) {
      return "Down";
    }
  }
  return "Up";
}

void FlashcardStudyActivity::menuLoop() {
  if (mappedInput.wasReleased(Button::Back)) {
    setMenuOpen(false);
    return;
  }
  if (mappedInput.wasReleased(Button::Confirm)) {
    switch (menuIndex) {
      case MENU_RESUME:
        setMenuOpen(false);
        break;
      case MENU_SUSPEND:
        confirmSuspend();
        break;
      case MENU_SYNC:
        openSync();
        break;
      case MENU_DECKS:
        exitToDeckList();
        break;
      default:
        activityManager.goHome(HomeMenuItem::FLASHCARDS);
        break;
    }
    return;
  }
  int move = 0;
  if (mappedInput.wasReleased(Button::Up)) move = -1;
  if (mappedInput.wasReleased(Button::Down)) move = 1;
  for (int slot = 0; slot < 4 && move == 0; ++slot) {
    const Button b = buttonForSlot(slot);
    if ((b == Button::Left || b == Button::Right) && mappedInput.wasReleased(b)) {
      move = menuSlotLabel(slot)[0] == 'U' ? -1 : 1;
    }
  }
  if (move != 0) {
    {
      RenderLock lock;
      menuIndex = (menuIndex + move + MENU_COUNT) % MENU_COUNT;
    }
    requestUpdate();
  }
}

void FlashcardStudyActivity::drawMenu(const Rect& area) const {
  constexpr int PAD = 12;
  const int rowH = renderer.getLineHeight(UI_12_FONT_ID) + 16;
  const int w = std::min(area.w, 320);
  const int h = rowH * MENU_COUNT + PAD * 2;
  const int x = area.x + (area.w - w) / 2;
  const int y = area.y + (area.h - h) / 2;
  renderer.fillRoundedRect(x, y, w, h, CORNER_RADIUS, Color::White);
  renderer.drawRoundedRect(x, y, w, h, 2, CORNER_RADIUS, true);
  for (int i = 0; i < MENU_COUNT; ++i) {
    const int rowY = y + PAD + i * rowH;
    const bool selected = i == menuIndex;
    if (selected) renderer.fillRoundedRect(x + PAD, rowY, w - PAD * 2, rowH, CORNER_RADIUS - 2, Color::Black);
    const int textY = rowY + (rowH - renderer.getLineHeight(UI_12_FONT_ID)) / 2;
    renderer.drawText(UI_12_FONT_ID, x + PAD * 2, textY, MENU_ITEMS[i], !selected);
  }
}

FlashcardStudyActivity::Rect FlashcardStudyActivity::slotRect(const int slot) const {
  // Portrait x positions of the four front buttons, as BaseTheme draws its hints.
  static constexpr int NARROW[] = {25, 130, 245, 350};
  static constexpr int WIDE[] = {38, 154, 268, 384};
  const int portraitW = landscape() ? renderer.getScreenHeight() : renderer.getScreenWidth();
  const int x = (portraitW >= 528 ? WIDE : NARROW)[slot];
  if (!landscape()) return {x, renderer.getScreenHeight() - HINT_H_PORTRAIT, HINT_W, HINT_H_PORTRAIT};
  // Turned anticlockwise, the portrait bottom edge is on the right and its
  // left end at the bottom.
  return {renderer.getScreenWidth() - HINT_W_LANDSCAPE, portraitW - x - HINT_W, HINT_W_LANDSCAPE, HINT_W};
}

FlashcardStudyActivity::Rect FlashcardStudyActivity::cardArea(int& statusY) const {
  int insetTop, insetRight, insetBottom, insetLeft;
  renderer.getOrientedViewableTRBL(&insetTop, &insetRight, &insetBottom, &insetLeft);
  const int w = renderer.getScreenWidth();
  const int h = renderer.getScreenHeight();
  statusY = insetTop + 8;
  const int areaTop = statusY + renderer.getLineHeight(SMALL_FONT_ID) + 12;
  const int left = insetLeft + MARGIN;
  if (landscape()) {
    const int right = w - HINT_W_LANDSCAPE - MARGIN;
    return {left, areaTop, right - left, h - insetBottom - MARGIN - areaTop};
  }
  const int right = w - insetRight - MARGIN;
  return {left, areaTop, right - left, h - HINT_H_PORTRAIT - MARGIN - areaTop};
}

void FlashcardStudyActivity::drawHint(const Rect& r, const char* name, const char* sub) const {
  renderer.drawRoundedRect(r.x, r.y, r.w, r.h, 1, CORNER_RADIUS, true);
  const int nameH = renderer.getLineHeight(UI_10_FONT_ID);
  const int subH = sub && *sub ? renderer.getLineHeight(SMALL_FONT_ID) : 0;
  int y = r.y + (r.h - nameH - subH) / 2;
  renderer.drawText(UI_10_FONT_ID, r.x + (r.w - renderer.getTextWidth(UI_10_FONT_ID, name)) / 2, y, name);
  if (subH) {
    y += nameH;
    renderer.drawText(SMALL_FONT_ID, r.x + (r.w - renderer.getTextWidth(SMALL_FONT_ID, sub)) / 2, y, sub);
  }
}

void FlashcardStudyActivity::drawSleepHint(const char* text) const {
  // The band the four hints take up: along the bottom in portrait, down the right in landscape.
  const Rect first = slotRect(0);
  const Rect last = slotRect(3);
  const int x = std::min(first.x, last.x);
  const int y = std::min(first.y, last.y);
  const int w = std::max(first.x + first.w, last.x + last.w) - x;
  const int h = std::max(first.y + first.h, last.y + last.h) - y;
  const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
  const auto lines = renderer.wrappedText(UI_10_FONT_ID, text, w - 16, 3);
  int lineY = y + (h - lineH * static_cast<int>(lines.size())) / 2;
  for (const auto& line : lines) {
    renderer.drawText(UI_10_FONT_ID, x + (w - renderer.getTextWidth(UI_10_FONT_ID, line.c_str())) / 2, lineY,
                      line.c_str());
    lineY += lineH;
  }
}

void FlashcardStudyActivity::render(RenderLock&&) {
  renderer.clearScreen();
  int statusY = 0;
  const Rect area = cardArea(statusY);

  // Status line: deck name, and cards left in this session.
  const std::string left = std::to_string(order.size() > pos ? order.size() - pos : 0) + " left";
  const int leftW = renderer.getTextWidth(SMALL_FONT_ID, left.c_str());
  const std::string name = renderer.truncatedText(SMALL_FONT_ID, deckName.c_str(), area.w - leftW - MARGIN);
  renderer.drawText(SMALL_FONT_ID, area.x, statusY, name.c_str());
  renderer.drawText(SMALL_FONT_ID, area.x + area.w - leftW, statusY, left.c_str());

  const bool newCard = freshCard;
  freshCard = false;
  switch (state) {
    case State::Front: {
      mainText.layout(renderer, card.front.empty() ? "(empty)" : card.front, area.w, area.h, cardFont.largeSteps(),
                      settings.boldFront ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
      mainText.draw(renderer, area.x, area.y, area.w, area.h);
      if (deskSleep) {
        drawSleepHint("Power button: show answer");
      } else if (!menuOpen) {
        for (int slot = 0; slot < 4; ++slot) drawHint(slotRect(slot), "Show", nullptr);
      }
      break;
    }
    case State::Back: {
      // The prompt stays small at the top; the answer takes the rest.
      const int promptMax = area.h / 4;
      promptText.layout(renderer, card.front, area.w, promptMax, cardFont.smallSteps());
      const int promptH = promptText.height();
      promptText.draw(renderer, area.x, area.y, area.w, promptH);
      const int ruleY = area.y + promptH + 8;
      renderer.drawLine(area.x, ruleY, area.x + area.w, ruleY);
      const Rect answer{area.x, ruleY + 8, area.w, area.y + area.h - ruleY - 8};
      mainText.layout(renderer, card.back.empty() ? "(empty)" : card.back, answer.w, answer.h, cardFont.largeSteps());
      mainText.draw(renderer, answer.x, answer.y, answer.w, answer.h);
      for (int slot = 0; slot < 4 && !menuOpen; ++slot) {
        const uint8_t g = gradeForSlot(slot);
        drawHint(slotRect(slot), GRADE_NAMES[g - 1], card.intervals[g - 1]);
      }
      break;
    }
    case State::Done:
    case State::Error: {
      const char* title = state == State::Error ? errorText : hadCards ? "All done for now" : "No cards cached";
      const std::string waiting = std::to_string(queued) + (queued == 1 ? " answer" : " answers") + " waiting to sync";
      const int lineH = renderer.getLineHeight(UI_12_FONT_ID);
      const int y = area.y + area.h / 2 - lineH;
      const auto titleLines = renderer.wrappedText(UI_12_FONT_ID, title, area.w, 2, EpdFontFamily::BOLD);
      int lineY = y - lineH * (static_cast<int>(titleLines.size()) - 1);
      for (const auto& line : titleLines) {
        renderer.drawText(
            UI_12_FONT_ID,
            area.x + (area.w - renderer.getTextWidth(UI_12_FONT_ID, line.c_str(), EpdFontFamily::BOLD)) / 2, lineY,
            line.c_str(), true, EpdFontFamily::BOLD);
        lineY += lineH;
      }
      renderer.drawText(UI_10_FONT_ID, area.x + (area.w - renderer.getTextWidth(UI_10_FONT_ID, waiting.c_str())) / 2,
                        lineY + 8, waiting.c_str());
      if (deskSleep) {
        drawSleepHint("Power button: wake");  // the sleep sync may bring more cards
      } else if (settings.bridgeReady()) {
        // Confirm syncs; any other button goes back to the decks.
        for (int slot = 0; slot < 4 && !menuOpen; ++slot) {
          drawHint(slotRect(slot), buttonForSlot(slot) == Button::Confirm ? "Sync" : "Decks", nullptr);
        }
      } else {
        const char* hint = "Press any button to go back";
        renderer.drawText(SMALL_FONT_ID, area.x + (area.w - renderer.getTextWidth(SMALL_FONT_ID, hint)) / 2,
                          lineY + 16 + renderer.getLineHeight(UI_10_FONT_ID), hint);
      }
      break;
    }
  }

  if (menuOpen) {
    drawMenu(area);
    for (int slot = 0; slot < 4; ++slot) drawHint(slotRect(slot), menuSlotLabel(slot), nullptr);
  }

  // A full refresh on entry (orientation may have changed) and every N new
  // cards, following the reader's refresh setting, clears ghosting.
  HalDisplay::RefreshMode mode = HalDisplay::FAST_REFRESH;
  if (firstRender || (newCard && ++cardsSinceFullRefresh >= SETTINGS.getRefreshFrequency())) {
    mode = HalDisplay::HALF_REFRESH;
    cardsSinceFullRefresh = 0;
  }
  firstRender = false;
  renderer.displayBuffer(mode);
}
