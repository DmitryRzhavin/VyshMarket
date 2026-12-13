#include "cancel.hpp"

#include <userver/formats/json/value_builder.hpp>
#include <userver/server/http/http_status.hpp>

#include "common.hpp"

namespace vyshmarket::orders {

namespace {

using userver::formats::json::ValueBuilder;
using userver::server::http::HttpRequest;
using userver::server::http::HttpStatus;
using userver::storages::postgres::ClusterHostType;

const userver::storages::postgres::Query kCancelOrder{
    "UPDATE orders SET status = 'CANCELLED', reason = 'cancelled_by_user', "
    "updated_at = now() "
    "WHERE id = $1::uuid AND user_id = $2 AND status = 'NEW'"};

// Событие удаляется только пока оно не опубликовано.
const userver::storages::postgres::Query kDropOutbox{
    "DELETE FROM outbox "
    "WHERE published_at IS NULL AND payload->>'order_id' = $1::text"};

const userver::storages::postgres::Query kOrderExists{
    "SELECT status FROM orders WHERE id = $1::uuid AND user_id = $2"};

}  // namespace

std::string OrderCancelHandler::HandleRequest(
    HttpRequest& request, userver::server::request::RequestContext&) const {
  const std::string user_id = request.GetHeader(kUserHeader);
  if (!ValidUserId(user_id))
    return Fail(request, HttpStatus::kBadRequest, "invalid_user",
                "Заголовок X-User-Id обязателен");

  const std::string& id = request.GetPathArg("id");
  if (!IsUuidLike(id))
    return Fail(request, HttpStatus::kBadRequest, "invalid_id",
                "id заказа должен быть UUID");

  auto tx = pg_->Begin("orders_cancel", ClusterHostType::kMaster, {});

  if (tx.Execute(kCancelOrder, id, user_id).RowsAffected() == 0) {
    tx.Rollback();
    const auto exists =
        pg_->Execute(ClusterHostType::kMaster, kOrderExists, id, user_id);
    if (exists.IsEmpty())
      return Fail(request, HttpStatus::kNotFound, "order_not_found",
                  "Заказ не найден");
    return Fail(request, HttpStatus::kConflict, "not_cancellable",
                "Этот заказ уже нельзя отменить");
  }

  // Если событие уже ушло в Payments, отмена невозможна: откатываемся.
  if (tx.Execute(kDropOutbox, id).RowsAffected() == 0) {
    tx.Rollback();
    return Fail(request, HttpStatus::kConflict, "too_late",
                "Слишком поздно: оплата уже отправлена");
  }
  tx.Commit();

  ValueBuilder out;
  out["id"] = id;
  out["status"] = "CANCELLED";
  out["reason"] = "cancelled_by_user";
  return Reply(request, HttpStatus::kOk, out.ExtractValue());
}

}  // namespace vyshmarket::orders
