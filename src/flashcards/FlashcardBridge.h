#pragma once

#include <SecureHttpClient.h>

#include <cstddef>
#include <memory>
#include <string>

namespace flashcards {

// Requests to the bridge's /api/v1 over one kept-alive connection. https uses
// setInsecure(), as upstream's clients do. The API key is sent, never logged.
class BridgeClient {
 public:
  BridgeClient(const std::string& baseUrl, const std::string& apiKey);
  ~BridgeClient();
  BridgeClient(const BridgeClient&) = delete;
  BridgeClient& operator=(const BridgeClient&) = delete;

  bool ready() const { return http != nullptr; }

  // Each returns the HTTP status, or -1 when the bridge could not be reached, the response was cut
  // short, or the body was longer than maxBody. path starts after /api/v1, as "/decks".
  int get(const std::string& path, std::string& body, size_t maxBody);
  int post(const std::string& path, const std::string& payload, std::string& body, size_t maxBody);
  // Saves the body to filePath. The file is removed again unless the status is 200.
  int getToFile(const std::string& path, const std::string& filePath);

  // The bridge's error code from the last failed get or post ("full_sync_required"), or "".
  const std::string& errorCode() const { return lastErrorCode; }

 private:
  int send(const char* method, const std::string& path, const std::string& payload,
           const freeink::SecureHttpClient::DataCallback& sink);
  int exchange(const char* method, const std::string& path, const std::string& payload, std::string& body,
               size_t maxBody);
  void readErrorCode(int status, const std::string& body);

  std::string base;
  std::string authorization;
  std::unique_ptr<freeink::SecureHttpClient> http;
  std::string lastErrorCode;
};

}  // namespace flashcards
