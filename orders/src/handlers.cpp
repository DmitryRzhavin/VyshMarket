#include "handlers.hpp"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <optional>
#include <string>

#include <userver/formats/common/type.hpp>
#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/http/http_method.hpp>
#include <userver/server/http/http_status.hpp>
#include <userver/storages/postgres/component.hpp>

#include "common.hpp"

namespace vyshmarket::orders {

namespace {

using userver::formats::json::Value;
using userver::formats::json::ValueBuilder;
using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;
using userver::storages::postgres::ClusterHostType;

const userver::storages::postgres::Query kSelectProducts{
    "SELECT id, seller_id, name, description, price_cents "
    "FROM products WHERE deleted_at IS NULL ORDER BY id"};

const userver::storages::postgres::Query kSelectProduct{
    "SELECT seller_id, name, price_cents FROM products "
    "WHERE id = $1 AND deleted_at IS NULL"};

const userver::storages::postgres::Query kGenUuid{
    "SELECT gen_random_uuid()::text"};

const userver::storages::postgres::Query kInsertOrder{
    "INSERT INTO orders (id, user_id, product_id, product_name, seller_id, "
    "quantity, amount_cents, status, pay_at, idempotency_key) "
    "VALUES ($1::uuid, $2, $3, $4, $5, $6, $7, 'NEW', "
    "now() + $9::int * interval '1 second', $8) "
    "ON CONFLICT (user_id, idempotency_key) "
    "WHERE idempotency_key IS NOT NULL DO NOTHING"};

const userver::storages::postgres::Query kInsertOutbox{
    "INSERT INTO outbox (message_id, routing_key, payload, available_at) "
    "SELECT $1::uuid, $2::text, $3::text::jsonb, pay_at "
    "FROM orders WHERE id = $4::uuid"};

const userver::storages::postgres::Query kListOrders{R"(
SELECT id::text AS id, product_id, product_name, quantity, amount_cents,
       status, reason,
       GREATEST(0, CEIL(EXTRACT(EPOCH FROM (pay_at - now()))))::int AS seconds_left,
       to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"') AS created_at
FROM orders WHERE user_id = $1 ORDER BY created_at DESC LIMIT 200
)"};

const userver::storages::postgres::Query kGetOrder{R"(
SELECT id::text AS id, product_id, product_name, quantity, amount_cents,
       status, reason,
       GREATEST(0, CEIL(EXTRACT(EPOCH FROM (pay_at - now()))))::int AS seconds_left,
       to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"') AS created_at
FROM orders WHERE id = $1::uuid AND user_id = $2
)"};

const userver::storages::postgres::Query kGetOrderByKey{R"(
SELECT id::text AS id, product_id, product_name, quantity, amount_cents,
       status, reason,
       GREATEST(0, CEIL(EXTRACT(EPOCH FROM (pay_at - now()))))::int AS seconds_left,
       to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"') AS created_at
FROM orders WHERE user_id = $1 AND idempotency_key = $2
)"};

const userver::storages::postgres::Query kSellerProducts{R"(
SELECT p.id, p.name, p.price_cents,
       COALESCE(SUM(o.quantity) FILTER (WHERE o.status = 'PAID'), 0)::bigint AS sold_quantity,
       COALESCE(SUM(o.amount_cents) FILTER (WHERE o.status = 'PAID'), 0)::bigint AS revenue_cents
FROM products p LEFT JOIN orders o ON o.product_id = p.id
WHERE p.seller_id = $1 AND p.deleted_at IS NULL
GROUP BY p.id, p.name, p.price_cents ORDER BY p.id
)"};

const userver::storages::postgres::Query kSellerStats{R"(
SELECT COUNT(*) FILTER (WHERE status = 'PAID')::bigint      AS paid,
       COUNT(*) FILTER (WHERE status = 'NEW')::bigint       AS pending,
       COUNT(*) FILTER (WHERE status = 'CANCELLED')::bigint AS cancelled,
       COALESCE(SUM(amount_cents) FILTER (WHERE status = 'PAID'), 0)::bigint AS revenue_cents
FROM orders WHERE seller_id = $1
)"};

template <typename Row>
Value OrderJson(const Row& row) {
  ValueBuilder b;
  b["id"] = row["id"].template As<std::string>();
  b["product_id"] = row["product_id"].template As<std::int32_t>();
  b["product_name"] = row["product_name"].template As<std::string>();
  b["quantity"] = row["quantity"].template As<std::int32_t>();
  b["amount_cents"] = row["amount_cents"].template As<std::int64_t>();
  b["status"] = row["status"].template As<std::string>();
  b["seconds_left"] = row["seconds_left"].template As<std::int32_t>();
  const auto reason =
      row["reason"].template As<std::optional<std::string>>();
  if (reason) b["reason"] = *reason;
  b["created_at"] = row["created_at"].template As<std::string>();
  return b.ExtractValue();
}

std::string UserOr400(const HttpRequest& request, bool& ok) {
  std::string user_id = request.GetHeader(kUserHeader);
  ok = ValidUserId(user_id);
  return user_id;
}

constexpr std::string_view kNoUserMsg =
    "Заголовок X-User-Id обязателен (до 100 символов)";

// Пауза между созданием заказа и отправкой оплаты (окно для отмены).
// По умолчанию 30 с, для тестов ORDER_PAY_DELAY_SECONDS=0.
std::int32_t PayDelaySeconds() {
  static const std::int32_t value = [] {
    const char* env = std::getenv("ORDER_PAY_DELAY_SECONDS");
    if (!env) return 30;
    try {
      const int v = std::stoi(env);
      return (v < 0 || v > 3600) ? 30 : v;
    } catch (...) {
      return 30;
    }
  }();
  return value;
}    
}  // namespace

// ---------------- /health ----------------

std::string HealthHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return R"({"service":"orders","status":"ok"})";
}

PgHandler::PgHandler(const userver::components::ComponentConfig& config,
                     const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_(context.FindComponent<userver::components::Postgres>(
                     "orders-database")
              .GetCluster()) {}

// ---------------- GET /catalog ----------------

std::string CatalogHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const auto res = pg_->Execute(ClusterHostType::kMaster, kSelectProducts);
  ValueBuilder arr{userver::formats::common::Type::kArray};
  for (const auto& row : res) {
    ValueBuilder item;
    item["id"] = row["id"].As<std::int32_t>();
    item["seller_id"] = row["seller_id"].As<std::string>();
    item["name"] = row["name"].As<std::string>();
    item["description"] = row["description"].As<std::string>();
    item["price_cents"] = row["price_cents"].As<std::int64_t>();
    arr.PushBack(std::move(item));
  }
  ValueBuilder root;
  root["products"] = arr.ExtractValue();
  return Reply(request, HttpStatus::kOk, root.ExtractValue());
}

// ---------------- /orders ----------------

std::string OrdersHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  bool ok = false;
  const std::string user_id = UserOr400(request, ok);
  if (!ok)
    return Fail(request, HttpStatus::kBadRequest, "invalid_user", kNoUserMsg);

  if (request.GetMethod() == userver::server::http::HttpMethod::kPost)
    return CreateOrder(request, user_id);
  return ListOrders(request, user_id);
}

std::string OrdersHandler::CreateOrder(HttpRequest& request,
                                       const std::string& user_id) const {
  std::int64_t product_id = 0;
  std::int64_t quantity = 0;
  try {
    const auto json = userver::formats::json::FromString(request.RequestBody());
    if (!json.HasMember("product_id") || !json["product_id"].IsInt64() ||
        !json.HasMember("quantity") || !json["quantity"].IsInt64())
      return Fail(request, HttpStatus::kBadRequest, "invalid_body",
                  "Нужны целые поля product_id и quantity");
    product_id = json["product_id"].As<std::int64_t>();
    quantity = json["quantity"].As<std::int64_t>();
  } catch (const std::exception&) {
    return Fail(request, HttpStatus::kBadRequest, "invalid_json",
                "Тело запроса должно быть корректным JSON");
  }
  if (product_id <= 0 || product_id > 2'000'000'000)
    return Fail(request, HttpStatus::kBadRequest, "invalid_product",
                "product_id должен быть положительным числом");
  if (quantity < 1 || quantity > kMaxQuantity)
    return Fail(request, HttpStatus::kBadRequest, "invalid_quantity",
                "Количество должно быть от 1 до 100");
    const std::string idem_key = request.GetHeader("Idempotency-Key");
  if (idem_key.size() > 100)
    return Fail(request, HttpStatus::kBadRequest, "invalid_idempotency_key",
                "Idempotency-Key должен быть не длиннее 100 символов");
  std::optional<std::string> idem_opt;
  if (!idem_key.empty()) idem_opt = idem_key;

  auto tx = pg_->Begin("orders_create", ClusterHostType::kMaster, {});

  const auto product =
      tx.Execute(kSelectProduct, static_cast<std::int32_t>(product_id));
  if (product.IsEmpty()) {
    tx.Rollback();
    return Fail(request, HttpStatus::kNotFound, "product_not_found",
                "Товар не найден в каталоге");
  }
  const auto prow = product.Front();
  const std::string seller_id = prow["seller_id"].As<std::string>();
  const std::string product_name = prow["name"].As<std::string>();
  const std::int64_t amount =
      prow["price_cents"].As<std::int64_t>() * quantity;

  const std::string order_id = tx.Execute(kGenUuid).AsSingleRow<std::string>();
  const std::string message_id =
      tx.Execute(kGenUuid).AsSingleRow<std::string>();

    const auto inserted = tx.Execute(
      kInsertOrder, order_id, user_id, static_cast<std::int32_t>(product_id),
      product_name, seller_id, static_cast<std::int32_t>(quantity), amount,
      idem_opt, PayDelaySeconds());
  if (inserted.RowsAffected() == 0) {
    // Повтор с тем же Idempotency-Key: возвращаем уже созданный заказ.
    tx.Rollback();
    const auto existing = pg_->Execute(ClusterHostType::kMaster,
                                       kGetOrderByKey, user_id, idem_key);
    if (existing.IsEmpty())
      return Fail(request, HttpStatus::kConflict, "idempotency_conflict",
                  "Повторите запрос");
    return Reply(request, HttpStatus::kOk, OrderJson(existing.Front()));
  }

  // Transactional Outbox: событие пишется атомарно вместе с заказом.
  ValueBuilder event;
  event["message_id"] = message_id;
  event["order_id"] = order_id;
  event["user_id"] = user_id;
  event["amount_cents"] = amount;
  tx.Execute(kInsertOutbox, message_id, std::string{"order.created"},
             userver::formats::json::ToString(event.ExtractValue()), order_id);
  tx.Commit();

  ValueBuilder out;
  out["id"] = order_id;
  out["product_id"] = static_cast<std::int32_t>(product_id);
  out["product_name"] = product_name;
  out["quantity"] = static_cast<std::int32_t>(quantity);
  out["amount_cents"] = amount;
  out["status"] = "NEW";
  out["seconds_left"] = PayDelaySeconds();
  return Reply(request, HttpStatus::kCreated, out.ExtractValue());
}

std::string OrdersHandler::ListOrders(HttpRequest& request,
                                      const std::string& user_id) const {
  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kListOrders, user_id);
  ValueBuilder arr{userver::formats::common::Type::kArray};
  for (const auto& row : res) arr.PushBack(ValueBuilder{OrderJson(row)});
  ValueBuilder root;
  root["orders"] = arr.ExtractValue();
  return Reply(request, HttpStatus::kOk, root.ExtractValue());
}

// ---------------- GET /orders/{id} ----------------

std::string OrderGetHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  bool ok = false;
  const std::string user_id = UserOr400(request, ok);
  if (!ok)
    return Fail(request, HttpStatus::kBadRequest, "invalid_user", kNoUserMsg);

  const std::string& id = request.GetPathArg("id");
  if (!IsUuidLike(id))
    return Fail(request, HttpStatus::kBadRequest, "invalid_id",
                "id заказа должен быть UUID");

  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kGetOrder, id, user_id);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kNotFound, "order_not_found",
                "Заказ не найден");
  return Reply(request, HttpStatus::kOk, OrderJson(res.Front()));
}

// ---------------- GET /seller/products ----------------

std::string SellerProductsHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  bool ok = false;
  const std::string user_id = UserOr400(request, ok);
  if (!ok)
    return Fail(request, HttpStatus::kBadRequest, "invalid_user", kNoUserMsg);

  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kSellerProducts, user_id);
  ValueBuilder arr{userver::formats::common::Type::kArray};
  for (const auto& row : res) {
    ValueBuilder item;
    item["id"] = row["id"].As<std::int32_t>();
    item["name"] = row["name"].As<std::string>();
    item["price_cents"] = row["price_cents"].As<std::int64_t>();
    item["sold_quantity"] = row["sold_quantity"].As<std::int64_t>();
    item["revenue_cents"] = row["revenue_cents"].As<std::int64_t>();
    arr.PushBack(std::move(item));
  }
  ValueBuilder root;
  root["seller_id"] = user_id;
  root["products"] = arr.ExtractValue();
  return Reply(request, HttpStatus::kOk, root.ExtractValue());
}

// ---------------- GET /seller/stats ----------------

std::string SellerStatsHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  bool ok = false;
  const std::string user_id = UserOr400(request, ok);
  if (!ok)
    return Fail(request, HttpStatus::kBadRequest, "invalid_user", kNoUserMsg);

  const auto res =
      pg_->Execute(ClusterHostType::kMaster, kSellerStats, user_id);
  const auto row = res.Front();
  ValueBuilder root;
  root["seller_id"] = user_id;
  root["orders_paid"] = row["paid"].As<std::int64_t>();
  root["orders_pending"] = row["pending"].As<std::int64_t>();
  root["orders_cancelled"] = row["cancelled"].As<std::int64_t>();
  root["revenue_cents"] = row["revenue_cents"].As<std::int64_t>();
  return Reply(request, HttpStatus::kOk, root.ExtractValue());
}

}  // namespace vyshmarket::orders
