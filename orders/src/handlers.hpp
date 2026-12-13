#pragma once

#include <string>
#include <string_view>

#include <userver/components/component_config.hpp>
#include <userver/components/component_context.hpp>
#include <userver/server/handlers/http_handler_base.hpp>
#include <userver/storages/postgres/cluster.hpp>

namespace vyshmarket::orders {

class HealthHandler final : public userver::server::handlers::HttpHandlerBase {
 public:
  static constexpr std::string_view kName = "handler-health";
  using HttpHandlerBase::HttpHandlerBase;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

// Общая основа: все остальные хендлеры ходят в orders_db.
class PgHandler : public userver::server::handlers::HttpHandlerBase {
 public:
  PgHandler(const userver::components::ComponentConfig& config,
            const userver::components::ComponentContext& context);

 protected:
  userver::storages::postgres::ClusterPtr pg_;
};

class CatalogHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-catalog";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

// GET /orders (список) и POST /orders (создание).
class OrdersHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-orders";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;

 private:
  std::string CreateOrder(userver::server::http::HttpRequest& request,
                          const std::string& user_id) const;
  std::string ListOrders(userver::server::http::HttpRequest& request,
                         const std::string& user_id) const;
};

class OrderGetHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-order-get";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

class SellerProductsHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-seller-products";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

class SellerStatsHandler final : public PgHandler {
 public:
  static constexpr std::string_view kName = "handler-seller-stats";
  using PgHandler::PgHandler;

  std::string HandleRequest(
      userver::server::http::HttpRequest& request,
      userver::server::request::RequestContext&) const override;
};

}  // namespace vyshmarket::orders
