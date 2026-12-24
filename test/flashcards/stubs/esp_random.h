#pragma once

#include <cstddef>
#include <cstdint>
#include <random>

inline void esp_fill_random(void* out, const size_t count) {
  static std::mt19937 generator;
  for (size_t i = 0; i < count; ++i) static_cast<uint8_t*>(out)[i] = static_cast<uint8_t>(generator());
}
