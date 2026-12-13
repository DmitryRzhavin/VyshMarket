#pragma once

#include <string>
#include <string_view>

#include "handlers.hpp"

namespace vyshmarket::orders {

// /auth/{register|login|forgot|logout|verify}
class AuthHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-auth";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  std::string Register(userver::server::http::HttpRequest& request) const;
  std::string Login(userver::server::http::HttpRequest& request) const;
  std::string Forgot(userver::server::http::HttpRequest& request) const;
  std::string Logout(userver::server::http::HttpRequest& request) const;
  std::string Verify(userver::server::http::HttpRequest& request) const;
};

}  // namespace vyshmarket::orders
