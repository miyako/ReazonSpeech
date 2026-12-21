#include "common/http.hpp"

#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>
#endif

namespace rsn {
namespace {

struct ParsedUrl {
  std::string scheme;
  std::string host;
  std::string port;
  std::string path;
};

bool parse_url(const std::string& url, ParsedUrl& parsed) {
  const size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos) {
    return false;
  }
  parsed.scheme = url.substr(0, scheme_end);
  if (parsed.scheme != "https" && parsed.scheme != "http") {
    return false;
  }
  const size_t authority_begin = scheme_end + 3;
  size_t authority_end = url.find_first_of("/?#", authority_begin);
  if (authority_end == std::string::npos) {
    authority_end = url.size();
  }
  const std::string authority = url.substr(authority_begin, authority_end - authority_begin);
  const size_t colon = authority.rfind(':');
  if (colon != std::string::npos) {
    parsed.host = authority.substr(0, colon);
    parsed.port = authority.substr(colon + 1);
  } else {
    parsed.host = authority;
    parsed.port = parsed.scheme == "https" ? "443" : "80";
  }
  parsed.path = authority_end < url.size() ? url.substr(authority_end) : "/";
  return !parsed.host.empty();
}

#ifndef _WIN32

struct CurlGlobal {
  CurlGlobal() { curl_global_init(CURL_GLOBAL_DEFAULT); }
  ~CurlGlobal() { curl_global_cleanup(); }
};

void ensure_curl_global() { static CurlGlobal global; }

struct WriteContext {
  std::FILE* file = nullptr;
  std::string* memory = nullptr;
  bool failed = false;
};

size_t write_callback(char* data, size_t size, size_t count, void* userdata) {
  WriteContext* context = static_cast<WriteContext*>(userdata);
  const size_t bytes = size * count;
  if (context->file != nullptr) {
    if (std::fwrite(data, 1, bytes, context->file) != bytes) {
      context->failed = true;
      return 0;
    }
  } else if (context->memory != nullptr) {
    context->memory->append(data, bytes);
  }
  return bytes;
}

struct ProgressContext {
  int64_t received = 0;
  const std::function<void(const HttpProgress&)>* progress = nullptr;
};

int progress_callback(void* userdata, curl_off_t dltotal, curl_off_t dlnow, curl_off_t, curl_off_t) {
  ProgressContext* context = static_cast<ProgressContext*>(userdata);
  if (*context->progress) {
    HttpProgress update;
    update.received = static_cast<int64_t>(dlnow);
    update.total = static_cast<int64_t>(dltotal);
    (*context->progress)(update);
  }
  return 0;
}

HttpResult transfer(const std::string& url, WriteContext& context,
                    const std::function<void(const HttpProgress&)>& progress) {
  ensure_curl_global();
  HttpResult result;
  CURL* handle = curl_easy_init();
  if (handle == nullptr) {
    result.error = "cannot initialize the transfer library";
    return result;
  }
  ProgressContext progress_context;
  progress_context.progress = &progress;
  curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
  curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 10L);
  curl_easy_setopt(handle, CURLOPT_FAILONERROR, 0L);
  curl_easy_setopt(handle, CURLOPT_USERAGENT, "reazonspeech-cli");
  curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, write_callback);
  curl_easy_setopt(handle, CURLOPT_WRITEDATA, &context);
  curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 30L);
  curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1024L);
  curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 60L);
  curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, progress_callback);
  curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &progress_context);
  const CURLcode code = curl_easy_perform(handle);
  if (code != CURLE_OK) {
    result.error = curl_easy_strerror(code);
  } else {
    long status = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
    result.status = status;
    result.ok = status >= 200 && status < 300 && !context.failed;
    if (!result.ok && result.error.empty()) {
      result.error = context.failed ? "cannot write the downloaded data"
                                    : "unexpected HTTP status " + std::to_string(status);
    }
  }
  curl_easy_cleanup(handle);
  return result;
}

#else  // _WIN32

std::wstring widen(const std::string& text) {
  if (text.empty()) {
    return std::wstring();
  }
  const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  std::wstring wide(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, wide.data(), size);
  if (!wide.empty() && wide.back() == L'\0') {
    wide.pop_back();
  }
  return wide;
}

HttpResult transfer(const std::string& url, std::FILE* file, std::string* memory,
                    const std::function<void(const HttpProgress&)>& progress) {
  HttpResult result;
  ParsedUrl parsed;
  if (!parse_url(url, parsed)) {
    result.error = "unsupported URL: " + url;
    return result;
  }
  if (parsed.scheme != "https") {
    result.error = "only HTTPS downloads are supported";
    return result;
  }
  HINTERNET session = WinHttpOpen(L"reazonspeech-cli/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (session == nullptr) {
    result.error = "cannot create a WinHTTP session";
    return result;
  }
  WinHttpSetTimeouts(session, 30000, 30000, 60000, 60000);
  const std::wstring host = widen(parsed.host);
  const INTERNET_PORT port = static_cast<INTERNET_PORT>(std::stoi(parsed.port));
  HINTERNET connection = WinHttpConnect(session, host.c_str(), port, 0);
  if (connection == nullptr) {
    result.error = "cannot connect to " + parsed.host;
    WinHttpCloseHandle(session);
    return result;
  }
  const std::wstring path = widen(parsed.path);
  HINTERNET request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         WINHTTP_FLAG_SECURE);
  if (request == nullptr) {
    result.error = "cannot create a WinHTTP request";
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return result;
  }
  DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
  WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy,
                   sizeof(redirect_policy));
  bool ok = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != FALSE &&
            WinHttpReceiveResponse(request, nullptr) != FALSE;
  if (!ok) {
    result.error = "HTTP request failed for " + url;
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return result;
  }
  DWORD status = 0;
  DWORD status_size = sizeof(status);
  WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                      WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                      WINHTTP_NO_HEADER_INDEX);
  result.status = static_cast<long>(status);
  int64_t total = -1;
  {
    wchar_t length_text[64] = {0};
    DWORD length_size = sizeof(length_text) - sizeof(wchar_t);
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH,
                            WINHTTP_HEADER_NAME_BY_INDEX, length_text, &length_size,
                            WINHTTP_NO_HEADER_INDEX)) {
      total = _wtoi64(length_text);
    }
  }
  int64_t received = 0;
  char buffer[64 * 1024];
  while (true) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request, &available)) {
      result.error = "cannot read the response body";
      break;
    }
    if (available == 0) {
      break;
    }
    const DWORD chunk = available < sizeof(buffer) ? available : sizeof(buffer);
    DWORD read = 0;
    if (!WinHttpReadData(request, buffer, chunk, &read) || read == 0) {
      result.error = "cannot read the response body";
      break;
    }
    if (file != nullptr) {
      if (std::fwrite(buffer, 1, read, file) != read) {
        result.error = "cannot write the downloaded data";
        break;
      }
    } else if (memory != nullptr) {
      memory->append(buffer, read);
    }
    received += read;
    if (progress) {
      HttpProgress update;
      update.received = received;
      update.total = total;
      progress(update);
    }
  }
  WinHttpCloseHandle(request);
  WinHttpCloseHandle(connection);
  WinHttpCloseHandle(session);
  if (result.error.empty() && status >= 200 && status < 300) {
    result.ok = true;
  } else if (result.error.empty()) {
    result.error = "unexpected HTTP status " + std::to_string(status);
  }
  return result;
}

#endif

}  // namespace

HttpResult http_download(const std::string& url, const std::string& destination,
                         const std::function<void(const HttpProgress&)>& progress) {
  std::FILE* file = std::fopen(destination.c_str(), "wb");
  if (file == nullptr) {
    HttpResult result;
    result.error = "cannot create: " + destination;
    return result;
  }
  HttpResult result;
#ifdef _WIN32
  result = transfer(url, file, nullptr, progress);
#else
  WriteContext context;
  context.file = file;
  result = transfer(url, context, progress);
#endif
  const bool flushed = std::fflush(file) == 0;
  std::fclose(file);
  if (result.ok && !flushed) {
    result.ok = false;
    result.error = "cannot flush: " + destination;
  }
  return result;
}

HttpResult http_get(const std::string& url, std::string& body) {
  HttpResult result;
#ifdef _WIN32
  result = transfer(url, nullptr, &body, {});
#else
  WriteContext context;
  context.memory = &body;
  result = transfer(url, context, {});
#endif
  return result;
}

}  // namespace rsn
