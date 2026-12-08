#pragma once

#include <SdCardFontManager.h>

#include <string>
#include <vector>

class GfxRenderer;
struct SdCardFontFamilyInfo;

namespace flashcards {

// One size CardText may try: a font, drawn at scale256 / 256 of its own size.
struct FontStep {
  int fontId;
  int scale256;
};

// The fonts card text is drawn in: the built-in NotoSans, or an SD card
// .cpfont family loaded at every size it ships from 12 pt up. Steps run
// largest first. The largest size is also scaled up for short cards.
class CardFont {
 public:
  CardFont() = default;
  CardFont(const CardFont&) = delete;
  CardFont& operator=(const CardFont&) = delete;
  ~CardFont() = default;

  // Loads `family`, or keeps the built-in font when it is empty, not
  // installed, or fails to load. The caller holds RenderLock.
  void load(GfxRenderer& renderer, const std::string& family);
  // Unregisters and frees the SD sizes. The caller holds RenderLock.
  void unload(GfxRenderer& renderer);

  const std::vector<FontStep>& largeSteps() const { return large; }
  const std::vector<FontStep>& smallSteps() const { return small; }
  // True when an SD family is loaded; its glyphs are read from SD as needed.
  bool fromSd() const { return !loadedIds.empty(); }

  // Families the picker offers: .cpfont families with a size of 12 pt or more.
  static bool usable(const SdCardFontFamilyInfo& family);

 private:
  void useBuiltin();

  SdCardFontManager manager;
  std::vector<int> loadedIds;
  std::vector<FontStep> large;
  std::vector<FontStep> small;
};

}  // namespace flashcards
