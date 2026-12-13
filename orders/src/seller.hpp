#pragma once

#include <string>
#include <string_view>

#include "handlers.hpp"

namespace vyshmarket::orders {

// POST /seller/product?name=&description=&price_cents=  (тело: png/jpeg, необязательно)
class SellerProductCreateHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-seller-product-create";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

// DELETE /seller/product/{id}  (мягкое удаление)
class SellerProductDeleteHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-seller-product-delete";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

// GET /seller/sales: итоги и список продаж продавца
class SellerSalesHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-seller-sales";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

}  // namespace vyshmarket::orders
