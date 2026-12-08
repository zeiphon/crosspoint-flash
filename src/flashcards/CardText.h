#pragma once

#include <EpdFontFamily.h>

#include <string>
#include <vector>

#include "CardFont.h"

class GfxRenderer;

namespace flashcards {

// Card text fitted into a box: wrapped at word boundaries and shrunk one font
// step at a time until it fits; past the smallest step it is cut with an
// ellipsis. The steps come from CardFont, largest first.
class CardText {
 public:
  // Lays out text for a w x h box, choosing the largest step that fits.
  // Runs on the render task: it reads SD font glyphs in as it measures.
  void layout(const GfxRenderer& renderer, const std::string& text, int w, int h, const std::vector<FontStep>& steps,
              EpdFontFamily::Style style = EpdFontFamily::REGULAR);
  // Draws the laid-out lines centred in the box at (x, y).
  void draw(const GfxRenderer& renderer, int x, int y, int w, int h) const;
  // Height of the laid-out block.
  int height() const { return lineHeight * static_cast<int>(lines.size()); }

 private:
  using Step = FontStep;

  int measure(const GfxRenderer& renderer, const Step& step, const std::string& s) const;
  // Wraps into at most maxLines lines; false when the text needs more.
  bool wrap(const GfxRenderer& renderer, const Step& step, const std::string& text, int w, int maxLines);
  void truncateLast(const GfxRenderer& renderer, const Step& step, int w);

  std::vector<std::string> lines;
  Step step{};
  EpdFontFamily::Style style = EpdFontFamily::REGULAR;
  int lineHeight = 0;
  int ascender = 0;
};

}  // namespace flashcards
