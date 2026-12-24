#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace freeink {

// A bridge in the test: `server` answers each request with a status and a body.
class SecureHttpClient {
 public:
  using DataCallback = std::function<bool(const uint8_t*, size_t)>;
  using Server = std::function<std::pair<int, std::string>(const std::string& method, const std::string& url)>;

  static inline Server server;
  static inline std::vector<std::string> requests;  // "GET <url>", in order

  void setInsecure() {}
  void setUserAgent(const char*) {}
  bool begin(const std::string& value) {
    url = value;
    return true;
  }
  void end() {}
  void addHeader(const std::string&, const std::string&) {}
  int sendRequest(const char* method, const uint8_t*, size_t, const DataCallback& onData) {
    requests.push_back(std::string(method) + " " + url);
    const auto [status, body] = server(method, url);
    if (!body.empty() && !onData(reinterpret_cast<const uint8_t*>(body.data()), body.size())) return -1;
    return status;
  }
  bool responseComplete() const { return true; }

 private:
  std::string url;
};

}  // namespace freeink
