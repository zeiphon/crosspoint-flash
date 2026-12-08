#include "CardText.h"

#include <EpdFontData.h>
#include <GfxRenderer.h>
#include <Utf8.h>

#include <climits>

#include "fontIds.h"

namespace flashcards {
namespace {

constexpr char ELLIPSIS[] = "\xE2\x80\xA6";  // U+2026

}  // namespace

int CardText::measure(const GfxRenderer& renderer, const Step& s, const std::string& text) const {
  if (s.scale256 == 256) return renderer.getTextWidth(s.fontId, text.c_str(), style);
  // Scaled steps draw glyph by glyph, so they measure the same way. A glyph the
  // font lacks would draw as nothing, so such text never fits a scaled step and
  // falls through to the unscaled fonts, which have fallback.
  int width = 0;
  const auto* p = reinterpret_cast<const unsigned char*>(text.c_str());
  while (*p) {
    const uint32_t cp = utf8NextCodepoint(&p);
    int32_t advanceFP = 0;
    int top = 0;
    if (!renderer.getCodepointMetrics(s.fontId, cp, style, advanceFP, top)) return INT_MAX / 2;
    width += fp4::toPixel(advanceFP * s.scale256 / 256);
  }
  return width;
}

bool CardText::wrap(const GfxRenderer& renderer, const Step& s, const std::string& text, const int w,
                    const int maxLines) {
  lines.clear();
  const auto full = [&] { return static_cast<int>(lines.size()) > maxLines; };

  size_t paraStart = 0;
  while (paraStart <= text.size()) {
    size_t paraEnd = text.find('\n', paraStart);
    if (paraEnd == std::string::npos) paraEnd = text.size();
    const std::string para = text.substr(paraStart, paraEnd - paraStart);
    paraStart = paraEnd + 1;

    std::string current;
    size_t wordStart = 0;
    while (wordStart <= para.size()) {
      size_t wordEnd = para.find(' ', wordStart);
      if (wordEnd == std::string::npos) wordEnd = para.size();
      std::string word = para.substr(wordStart, wordEnd - wordStart);
      wordStart = wordEnd + 1;
      if (word.empty()) continue;

      std::string candidate = current.empty() ? word : current + " " + word;
      if (measure(renderer, s, candidate) <= w) {
        current = std::move(candidate);
        continue;
      }
      if (!current.empty()) {
        lines.push_back(std::move(current));
        current.clear();
        if (full()) return false;
      }
      // A word wider than the box is split between codepoints.
      while (measure(renderer, s, word) > w) {
        std::string piece;
        const auto* p = reinterpret_cast<const unsigned char*>(word.c_str());
        while (*p) {
          const auto* next = p;
          const uint32_t cp = utf8NextCodepoint(&next);
          std::string grown = piece;
          utf8AppendCodepoint(cp, grown);
          if (!piece.empty() && measure(renderer, s, grown) > w) break;
          piece = std::move(grown);
          p = next;
        }
        word.erase(0, piece.size());
        lines.push_back(std::move(piece));
        if (full()) return false;
      }
      current = std::move(word);
    }
    lines.push_back(std::move(current));  // an empty paragraph keeps its blank line
    if (full()) return false;
  }
  while (!lines.empty() && lines.back().empty()) lines.pop_back();
  return true;
}

void CardText::truncateLast(const GfxRenderer& renderer, const Step& s, const int w) {
  if (lines.empty()) return;
  std::string& last = lines.back();
  while (!last.empty() && measure(renderer, s, last + ELLIPSIS) > w) utf8RemoveLastChar(last);
  last += ELLIPSIS;
}

void CardText::layout(const GfxRenderer& renderer, const std::string& text, const int w, const int h, const Size size,
                      const EpdFontFamily::Style textStyle) {
#ifndef OMIT_FONTS
  static constexpr Step LARGE[] = {{NOTOSANS_18_FONT_ID, 512}, {NOTOSANS_18_FONT_ID, 384}, {NOTOSANS_18_FONT_ID, 320},
                                   {NOTOSANS_18_FONT_ID, 256}, {NOTOSANS_16_FONT_ID, 256}, {NOTOSANS_14_FONT_ID, 256},
                                   {NOTOSANS_12_FONT_ID, 256}};
  static constexpr Step SMALL[] = {{NOTOSANS_14_FONT_ID, 256}, {NOTOSANS_12_FONT_ID, 256}};
#else
  static constexpr Step LARGE[] = {{NOTOSANS_14_FONT_ID, 512}, {NOTOSANS_14_FONT_ID, 384}, {NOTOSANS_14_FONT_ID, 256}};
  static constexpr Step SMALL[] = {{NOTOSANS_14_FONT_ID, 256}};
#endif
  const Step* steps = size == Size::Large ? LARGE : SMALL;
  const int count = size == Size::Large ? sizeof(LARGE) / sizeof(LARGE[0]) : sizeof(SMALL) / sizeof(SMALL[0]);
  style = textStyle;

  for (int i = 0; i < count; ++i) {
    step = steps[i];
    lineHeight = renderer.getLineHeight(step.fontId) * step.scale256 / 256;
    ascender = renderer.getFontAscenderSize(step.fontId) * step.scale256 / 256;
    const int maxLines = lineHeight > 0 ? h / lineHeight : 0;
    if (maxLines < 1) continue;
    if (wrap(renderer, step, text, w, maxLines)) return;
    if (i == count - 1) {
      lines.resize(maxLines);
      truncateLast(renderer, step, w);
      return;
    }
  }
  lines.clear();  // the box is shorter than one line of the smallest step
}

void CardText::draw(const GfxRenderer& renderer, const int x, const int y, const int w, const int h) const {
  int lineY = y + (h - height()) / 2;
  for (const std::string& line : lines) {
    if (!line.empty()) {
      const int lineX = x + (w - measure(renderer, step, line)) / 2;
      if (step.scale256 == 256) {
        renderer.drawText(step.fontId, lineX, lineY, line.c_str(), true, style);
      } else {
        int penX = lineX;
        const auto* p = reinterpret_cast<const unsigned char*>(line.c_str());
        while (*p) {
          penX += renderer.drawScaledCodepoint(step.fontId, utf8NextCodepoint(&p), style, penX, lineY + ascender,
                                               step.scale256);
        }
      }
    }
    lineY += lineHeight;
  }
}

}  // namespace flashcards
