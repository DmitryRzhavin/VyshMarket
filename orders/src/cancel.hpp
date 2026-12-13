#pragma once

#include <string>
#include <string_view>

#include "handlers.hpp"

namespace vyshmarket::orders {

// POST /orders/{id}/cancel: отмена, пока оплата ещё не отправлена в Payments.
class OrderCancelHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-order-cancel";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

}  // namespace vyshmarket::orders
