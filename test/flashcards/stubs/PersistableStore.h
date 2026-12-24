#pragma once

#include <ArduinoJson.h>
#include <HalStorage.h>

struct PersistableStoreBase {
  static bool writeDocToFile(const char* path, const JsonDocument& doc) {
    auto text = std::make_shared<std::string>();
    serializeJson(doc, *text);
    Storage.files[path] = std::move(text);
    return true;
  }
  static bool readDocFromFile(const char* path, JsonDocument& doc) {
    return Storage.exists(path) && !deserializeJson(doc, *Storage.files[path]);
  }
};
