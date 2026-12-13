#include "messaging.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>

#include <userver/engine/deadline.hpp>
#include <userver/formats/json/serialize.hpp>
#include <userver/logging/log.hpp>
#include <userver/storages/postgres/component.hpp>
#include <userver/urabbitmq/component.hpp>
#include <userver/utils/flags.hpp>

#include "common.hpp"

namespace vyshmarket::orders {

namespace {

namespace pg = userver::storages::postgres;
namespace rmq = userver::urabbitmq;
using pg::ClusterHostType;

const pg::Query kInsertInbox{
    "INSERT INTO inbox (message_id) VALUES ($1::uuid) "
    "ON CONFLICT (message_id) DO NOTHING"};

// Статус меняется только у заказа в NEW: повторы безвредны.
const pg::Query kApplyResult{
    "UPDATE orders SET status = $2, reason = $3, updated_at = now() "
    "WHERE id = $1::uuid AND status = 'NEW'"};

const pg::Query kSelectOutbox{
    "SELECT id, routing_key, payload::text AS payload FROM outbox "
        "WHERE published_at IS NULL AND available_at <= now() ORDER BY id LIMIT 50 "
    "FOR UPDATE SKIP LOCKED"};

const pg::Query kMarkPublished{
    "UPDATE outbox SET published_at = now() WHERE id = $1"};

rmq::Exchange Exchange() { return rmq::Exchange{std::string{kExchangeName}}; }

}  // namespace

void DeclareTopology(rmq::Client& client) {
  const auto deadline =
      userver::engine::Deadline::FromDuration(std::chrono::seconds{10});
  const userver::utils::Flags<rmq::Exchange::Flags> exchange_flags{
      rmq::Exchange::Flags::kDurable};
  const userver::utils::Flags<rmq::Queue::Flags> queue_flags{
      rmq::Queue::Flags::kDurable};

  client.DeclareExchange(Exchange(), rmq::Exchange::Type::kDirect,
                         exchange_flags, deadline);

  const rmq::Queue order_q{std::string{kOrderCreatedQueue}};
  const rmq::Queue result_q{std::string{kPaymentResultQueue}};
  client.DeclareQueue(order_q, queue_flags, deadline);
  client.DeclareQueue(result_q, queue_flags, deadline);
  client.BindQueue(Exchange(), order_q, std::string{kOrderCreatedKey},
                   deadline);
  client.BindQueue(Exchange(), result_q, std::string{kPaymentResultKey},
                   deadline);
}

// ---------------- Inbox consumer ----------------

PaymentResultConsumer::PaymentResultConsumer(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : rmq::ConsumerComponentBase(config, context),
      pg_(context.FindComponent<userver::components::Postgres>(
                     "orders-database")
              .GetCluster()) {
  auto client = context
                    .FindComponent<userver::components::RabbitMQ>(
                        config["rabbit_name"].As<std::string>())
                    .GetClient();
  DeclareTopology(*client);
}

void PaymentResultConsumer::Process(rmq::ConsumedMessage msg) {
  std::string message_id;
  std::string order_id;
  std::string payment_status;
  std::string reason;

  try {
    const auto json = userver::formats::json::FromString(msg.message);
    message_id = json["message_id"].As<std::string>();
    order_id = json["order_id"].As<std::string>();
    payment_status = json["status"].As<std::string>();
    reason = json["reason"].As<std::string>("");
  } catch (const std::exception& ex) {
    LOG_ERROR() << "payment.result: malformed message dropped: " << ex.what();
    return;
  }
  if (!IsUuidLike(message_id) || !IsUuidLike(order_id) ||
      (payment_status != "SUCCEEDED" && payment_status != "FAILED")) {
    LOG_ERROR() << "payment.result: invalid fields, message dropped";
    return;
  }
  const std::string new_status =
      payment_status == "SUCCEEDED" ? "PAID" : "CANCELLED";
  std::optional<std::string> reason_opt;
  if (!reason.empty()) reason_opt = reason;

  auto tx = pg_->Begin("orders_apply_payment", ClusterHostType::kMaster, {});
  if (tx.Execute(kInsertInbox, message_id).RowsAffected() == 0) {
    tx.Rollback();
    LOG_INFO() << "payment.result: duplicate message " << message_id;
    return;
  }
  const auto updated =
      tx.Execute(kApplyResult, order_id, new_status, reason_opt);
  tx.Commit();
  LOG_INFO() << "order " << order_id << " -> " << new_status
             << (updated.RowsAffected() == 0 ? " (already final)" : "");
}

// ---------------- Outbox publisher ----------------

OutboxPublisher::OutboxPublisher(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : ComponentBase(config, context),
      pg_(context.FindComponent<userver::components::Postgres>(
                     "orders-database")
              .GetCluster()),
      client_(context.FindComponent<userver::components::RabbitMQ>("rabbit")
                  .GetClient()) {
  DeclareTopology(*client_);
  task_.Start("outbox-publisher",
              userver::utils::PeriodicTask::Settings{
                  std::chrono::milliseconds{300}},
              [this] { Tick(); });
}

OutboxPublisher::~OutboxPublisher() { task_.Stop(); }

void OutboxPublisher::Tick() {
  try {
    auto tx =
        pg_->Begin("orders_outbox_publish", ClusterHostType::kMaster, {});
    const auto rows = tx.Execute(kSelectOutbox);
    if (rows.IsEmpty()) {
      tx.Rollback();
      return;
    }
    for (const auto& row : rows) {
      const auto id = row["id"].As<std::int64_t>();
      const auto routing_key = row["routing_key"].As<std::string>();
      const auto payload = row["payload"].As<std::string>();
      client_->PublishReliable(
          Exchange(), routing_key, payload, rmq::MessageType::kPersistent,
          userver::engine::Deadline::FromDuration(std::chrono::seconds{5}));
      tx.Execute(kMarkPublished, id);
    }
    tx.Commit();
  } catch (const std::exception& ex) {
    LOG_WARNING() << "outbox publish failed, will retry: " << ex.what();
  }
}

}  // namespace vyshmarket::orders
