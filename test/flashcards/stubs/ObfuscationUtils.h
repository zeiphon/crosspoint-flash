#pragma once

#include <string>

namespace obfuscation {
inline std::string obfuscateToBase64(const std::string& text) { return text; }
inline std::string deobfuscateFromBase64(const char* text) { return text; }
}  // namespace obfuscation
