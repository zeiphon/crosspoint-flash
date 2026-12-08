#include "FlashcardBridge.h"

#include <ArduinoJson.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

namespace flashcards {

BridgeClient::BridgeClient(const std::string& baseUrl, const std::string& apiKey)
    : base(baseUrl + "/api/v1"), authorization("Bearer " + apiKey) {
  http = makeUniqueNoThrow<freeink::SecureHttpClient>();
  if (!http) return;
  http->setInsecure();
  http->setUserAgent("CrossPoint-Flashcards");
}

BridgeClient::~BridgeClient() {
  if (http) http->end();
}

int BridgeClient::send(const char* method, const std::string& path, const std::string& payload,
                       const freeink::SecureHttpClient::DataCallback& sink) {
  lastErrorCode.clear();
  if (!http || !http->begin(base + path)) {
    LOG_ERR("FCARD", "Bad bridge URL");
    return -1;
  }
  http->addHeader("Authorization", authorization);
  http->addHeader("Accept", "application/json");
  if (!payload.empty()) http->addHeader("Content-Type", "application/json");
  const int status = http->sendRequest(method, reinterpret_cast<const uint8_t*>(payload.data()), payload.size(), sink);
  if (status < 0 || !http->responseComplete()) {
    LOG_ERR("FCARD", "%s %s: HTTP %d (complete=%d)", method, path.c_str(), status, http->responseComplete());
    return -1;
  }
  LOG_INF("FCARD", "%s %s: HTTP %d", method, path.c_str(), status);
  return status;
}

void BridgeClient::readErrorCode(const int status, const std::string& body) {
  if (status == 200 || body.empty()) return;
  JsonDocument doc;
  if (deserializeJson(doc, body)) return;
  lastErrorCode = doc["error"]["code"] | "";
  if (!lastErrorCode.empty()) LOG_INF("FCARD", "Bridge error: %s", lastErrorCode.c_str());
}

int BridgeClient::get(const std::string& path, std::string& body, const size_t maxBody) {
  return exchange("GET", path, std::string(), body, maxBody);
}

int BridgeClient::post(const std::string& path, const std::string& payload, std::string& body, const size_t maxBody) {
  return exchange("POST", path, payload, body, maxBody);
}

int BridgeClient::exchange(const char* method, const std::string& path, const std::string& payload, std::string& body,
                           const size_t maxBody) {
  body.clear();
  const int status = send(method, path, payload, [&](const uint8_t* data, const size_t len) {
    if (body.size() + len > maxBody) return false;
    body.append(reinterpret_cast<const char*>(data), len);
    return true;
  });
  if (status > 0) readErrorCode(status, body);
  return status;
}

int BridgeClient::getToFile(const std::string& path, const std::string& filePath) {
  HalFile file;
  if (!Storage.openFileForWrite("FCARD", filePath, file)) return -1;
  bool written = true;
  const int status = send("GET", path, std::string(), [&](const uint8_t* data, const size_t len) {
    written = file.write(data, len) == len;
    return written;
  });
  file.close();
  if (status != 200 || !written) {
    Storage.remove(filePath.c_str());
    return written ? status : -1;
  }
  return status;
}

}  // namespace flashcards
