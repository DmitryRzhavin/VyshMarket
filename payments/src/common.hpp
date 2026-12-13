#pragma once

#include <string>
#include <string_view>

#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/http/http_request.hpp>
#include <userver/server/http/http_status.hpp>

namespace vyshmarket::payments {

inline constexpr std::string_view kUserHeader = "X-User-Id";
inline constexpr std::int64_t kMaxTopUpCents = 1'000'000'000'000LL;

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

}  // namespace vyshmarket::payments
