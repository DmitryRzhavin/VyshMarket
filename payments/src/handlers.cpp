#include "handlers.hpp"

#include <cstdint>
#include <exception>

#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/http/content_type.hpp>
#include <userver/server/http/http_status.hpp>
#include <userver/storages/postgres/component.hpp>

#include "common.hpp"

namespace vyshmarket::payments {

namespace {

using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;
using userver::storages::postgres::ClusterHostType;

const userver::storages::postgres::Query kInsertAccount{
    "INSERT INTO accounts (user_id) VALUES ($1) "
    "ON CONFLICT (user_id) DO NOTHING RETURNING balance_cents"};

// Атомарное пополнение: баланс меняется одной инструкцией, гонок нет.
const userver::storages::postgres::Query kTopUp{
    "UPDATE accounts SET balance_cents = balance_cents + $2, "
    "version = version + 1 WHERE user_id = $1 RETURNING balance_cents"};

const userver::storages::postgres::Query kSelectBalance{
    "SELECT balance_cents FROM accounts WHERE user_id = $1"};

userver::formats::json::Value AccountJson(const std::string& user_id,
                                          std::int64_t balance_cents) {
  userver::formats::json::ValueBuilder b;
  b["user_id"] = user_id;
  b["balance_cents"] = balance_cents;
  return b.ExtractValue();
}

}  // namespace

// ---------------- /health ----------------

std::string HealthHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  request.GetHttpResponse().SetContentType(
      userver::http::content_type::kApplicationJson);
  return R"({"service":"payments","status":"ok"})";
}

// ---------------- POST /accounts ----------------

AccountCreateHandler::AccountCreateHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "payments-database")
                      .GetCluster()) {}

std::string AccountCreateHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string user_id = request.GetHeader(kUserHeader);
  if (!ValidUserId(user_id))
    return Fail(request, HttpStatus::kBadRequest, "invalid_user",
                "Заголовок X-User-Id обязателен (до 100 символов)");

  const auto res =
      pg_cluster_->Execute(ClusterHostType::kMaster, kInsertAccount, user_id);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kConflict, "account_exists",
                "Счёт для этого пользователя уже создан");

  return Reply(request, HttpStatus::kCreated,
               AccountJson(user_id, res.AsSingleRow<std::int64_t>()));
}

// ---------------- POST /accounts/topup ----------------

AccountTopUpHandler::AccountTopUpHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "payments-database")
                      .GetCluster()) {}

std::string AccountTopUpHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string user_id = request.GetHeader(kUserHeader);
  if (!ValidUserId(user_id))
    return Fail(request, HttpStatus::kBadRequest, "invalid_user",
                "Заголовок X-User-Id обязателен (до 100 символов)");

  std::int64_t amount = 0;
  try {
    const auto json = userver::formats::json::FromString(request.RequestBody());
    if (!json.HasMember("amount_cents") || !json["amount_cents"].IsInt64())
      return Fail(request, HttpStatus::kBadRequest, "invalid_amount",
                  "Нужно поле amount_cents (целое число копеек)");
    amount = json["amount_cents"].As<std::int64_t>();
  } catch (const std::exception&) {
    return Fail(request, HttpStatus::kBadRequest, "invalid_json",
                "Тело запроса должно быть корректным JSON");
  }
  if (amount <= 0 || amount > kMaxTopUpCents)
    return Fail(request, HttpStatus::kBadRequest, "invalid_amount",
                "Сумма должна быть положительной и не больше 10 млрд руб.");

  const auto res =
      pg_cluster_->Execute(ClusterHostType::kMaster, kTopUp, user_id, amount);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kNotFound, "account_not_found",
                "Счёт не найден: сначала создайте его");

  return Reply(request, HttpStatus::kOk,
               AccountJson(user_id, res.AsSingleRow<std::int64_t>()));
}

// ---------------- GET /accounts/balance ----------------

AccountBalanceHandler::AccountBalanceHandler(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : HttpHandlerBase(config, context),
      pg_cluster_(context.FindComponent<userver::components::Postgres>(
                          "payments-database")
                      .GetCluster()) {}

std::string AccountBalanceHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string user_id = request.GetHeader(kUserHeader);
  if (!ValidUserId(user_id))
    return Fail(request, HttpStatus::kBadRequest, "invalid_user",
                "Заголовок X-User-Id обязателен (до 100 символов)");

  const auto res = pg_cluster_->Execute(ClusterHostType::kMaster,
                                        kSelectBalance, user_id);
  if (res.IsEmpty())
    return Fail(request, HttpStatus::kNotFound, "account_not_found",
                "Счёт не найден");

  return Reply(request, HttpStatus::kOk,
               AccountJson(user_id, res.AsSingleRow<std::int64_t>()));
}

}  // namespace vyshmarket::payments
