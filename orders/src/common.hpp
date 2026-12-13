#pragma once

#include <string>
#include <string_view>

#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/http/http_request.hpp>
#include <userver/server/http/http_status.hpp>

namespace vyshmarket::orders {

inline constexpr std::string_view kUserHeader = "X-User-Id";
inline constexpr std::int64_t kMaxQuantity = 100;

inline std::string ErrorJson(std::string_view code, std::string_view message) {
  userver::formats::json::ValueBuilder builder;
  builder["error"] = std::string{code};
  builder["message"] = std::string{message};
  return userver::formats::json::ToString(builder.ExtractValue());
}

inline std::string Fail(const userver::server::http::HttpRequest& request,
                        userver::server::http::HttpStatus status,
                        std::string_view code, std::string_view message) {
  request.SetResponseStatus(status);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return ErrorJson(code, message);
}

inline std::string Reply(const userver::server::http::HttpRequest& request,
                         userver::server::http::HttpStatus status,
                         const userver::formats::json::Value& body) {
  request.SetResponseStatus(status);
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return userver::formats::json::ToString(body);
}

inline bool ValidUserId(const std::string& id) {
  return !id.empty() && id.size() <= 100;
}

// UUID в каноничном виде (36 символов) или без дефисов (32 символа).
inline bool IsUuidLike(const std::string& s) {
  if (s.size() != 36 && s.size() != 32) return false;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (s.size() == 36 && (i == 8 || i == 13 || i == 18 || i == 23)) {
      if (c != '-') return false;
    } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                 (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

}  // namespace vyshmarket::orders
