#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace rsn {

struct HttpProgress {
  int64_t received = 0;
  int64_t total = 0;  // -1 when the server does not report a length
};

struct HttpResult {
  bool ok = false;
  long status = 0;
  std::string error;
};

// Downloads a public HTTPS resource into a file. Redirects are followed; the
// caller must still verify the content hash.
HttpResult http_download(const std::string& url, const std::string& destination,
                         const std::function<void(const HttpProgress&)>& progress = {});

// Fetches a small HTTPS resource into memory (used for metadata only).
HttpResult http_get(const std::string& url, std::string& body);

}  // namespace rsn
