#pragma once

#include <EpdFontFamily.h>

#include <string>
#include <vector>

class GfxRenderer;

namespace flashcards {

// Card text fitted into a box: wrapped at word boundaries and shrunk one font
// step at a time until it fits; past the smallest step it is cut with an
// ellipsis. The largest steps draw the 18 pt reading font scaled up.
class CardText {
 public:
  enum class Size { Large, Small };

  // Lays out text for a w x h box, choosing the largest step that fits.
  void layout(const GfxRenderer& renderer, const std::string& text, int w, int h, Size size,
              EpdFontFamily::Style style = EpdFontFamily::REGULAR);
  // Draws the laid-out lines centred in the box at (x, y).
  void draw(const GfxRenderer& renderer, int x, int y, int w, int h) const;
  // Height of the laid-out block.
  int height() const { return lineHeight * static_cast<int>(lines.size()); }

 private:
  struct Step {
    int fontId;
    int scale256;  // 256 = the font's own size
  };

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
