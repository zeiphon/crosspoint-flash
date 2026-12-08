#include "CardFont.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <Logging.h>
#include <SdCardFontRegistry.h>

#include <algorithm>
#include <functional>
#include <utility>

#include "SdCardFontSystem.h"
#include "fontIds.h"

namespace flashcards {
namespace {

constexpr uint8_t MIN_SIZE = 12;
constexpr size_t MAX_SIZES = 8;
// Each size keeps its interval tables resident; stop loading sizes on a tight heap,
// as SdCardFontSystem does for reader variants.
constexpr size_t MIN_FREE_BLOCK = 48 * 1024;
// Renderer ids for the loaded sizes: base + point size. The built-in ids are hashes.
constexpr int FONT_ID_BASE = 0x46430000;
// Point sizes the largest real size is scaled up to, for short cards.
constexpr int SCALE_TARGETS[] = {36, 28, 22};

}  // namespace

bool CardFont::usable(const SdCardFontFamilyInfo& family) {
  if (family.vector) return false;  // TTF needs the vector engine, which the X4 lacks
  return std::any_of(family.files.begin(), family.files.end(),
                     [](const SdCardFontFileInfo& f) { return f.pointSize >= MIN_SIZE; });
}

void CardFont::useBuiltin() {
#ifndef OMIT_FONTS
  large = {{NOTOSANS_18_FONT_ID, 512}, {NOTOSANS_18_FONT_ID, 384}, {NOTOSANS_18_FONT_ID, 320},
           {NOTOSANS_18_FONT_ID, 256}, {NOTOSANS_16_FONT_ID, 256}, {NOTOSANS_14_FONT_ID, 256},
           {NOTOSANS_12_FONT_ID, 256}};
  small = {{NOTOSANS_14_FONT_ID, 256}, {NOTOSANS_12_FONT_ID, 256}};
#else
  large = {{NOTOSANS_14_FONT_ID, 512}, {NOTOSANS_14_FONT_ID, 384}, {NOTOSANS_14_FONT_ID, 256}};
  small = {{NOTOSANS_14_FONT_ID, 256}};
#endif
}

void CardFont::load(GfxRenderer& renderer, const std::string& family) {
  unload(renderer);
  useBuiltin();
  if (family.empty()) return;
  const SdCardFontFamilyInfo* info = sdFontSystem.registry().findFamily(family);
  if (!info || !usable(*info)) {
    LOG_ERR("FCARD", "Card font %s is not installed; using the built-in font", family.c_str());
    return;
  }

  std::vector<uint8_t> sizes = info->availableSizes();
  std::sort(sizes.begin(), sizes.end(), std::greater<>());
  std::vector<std::pair<uint8_t, int>> loaded;  // point size, font id; largest first
  for (const uint8_t size : sizes) {
    if (size < MIN_SIZE || loaded.size() >= MAX_SIZES) continue;
    if (ESP.getMaxAllocHeap() < MIN_FREE_BLOCK) {
      LOG_DBG("FCARD", "Card font: heap too tight for more sizes");
      break;
    }
    const int id = FONT_ID_BASE + size;
    if (manager.loadFamilyVariant(*info, renderer, size, id)) {
      loaded.emplace_back(size, id);
      loadedIds.push_back(id);
    }
  }
  if (loaded.empty()) {
    LOG_ERR("FCARD", "Card font %s failed to load; using the built-in font", family.c_str());
    return;
  }

  large.clear();
  small.clear();
  const uint8_t top = loaded.front().first;
  for (const int target : SCALE_TARGETS) {
    if (target * 10 > top * 11) large.push_back({loaded.front().second, target * 256 / top});
  }
  for (const auto& [size, id] : loaded) large.push_back({id, 256});
  for (const auto& [size, id] : loaded) {
    if (size <= 14) small.push_back({id, 256});
  }
  if (small.empty()) small.push_back({loaded.back().second, 256});
}

void CardFont::unload(GfxRenderer& renderer) {
  if (!loadedIds.empty()) manager.unloadAll(renderer);
  loadedIds.clear();
}

}  // namespace flashcards
