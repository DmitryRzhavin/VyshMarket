#include "messaging.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>

#include <userver/engine/deadline.hpp>
#include <userver/formats/json/serialize.hpp>
#include <userver/formats/json/value_builder.hpp>
#include <userver/logging/log.hpp>
#include <userver/storages/postgres/component.hpp>
#include <userver/urabbitmq/component.hpp>
#include <userver/utils/flags.hpp>
#include <userver/utils/uuid4.hpp>

namespace vyshmarket::payments {

namespace {

namespace pg = userver::storages::postgres;
namespace rmq = userver::urabbitmq;
using pg::ClusterHostType;

const pg::Query kInsertInbox{
    "INSERT INTO inbox (message_id, payload) "
    "VALUES ($1::uuid, $2::text::jsonb) ON CONFLICT (message_id) DO NOTHING"};

// Атомарное списание: проверка достаточности средств и вычитание в одной
// инструкции, поэтому параллельные операции не ломают баланс.
const pg::Query kCharge{
    "UPDATE accounts SET balance_cents = balance_cents - $2, "
    "version = version + 1 WHERE user_id = $1 AND balance_cents >= $2 "
    "RETURNING balance_cents"};

const pg::Query kAccountExists{"SELECT 1 FROM accounts WHERE user_id = $1"};

const pg::Query kInsertPayment{
    "INSERT INTO payments (order_id, user_id, amount_cents, status, reason) "
    "VALUES ($1::uuid, $2, $3, $4, $5) ON CONFLICT (order_id) DO NOTHING"};

const pg::Query kInsertOutbox{
    "INSERT INTO outbox (message_id, routing_key, payload) "
    "VALUES ($1::uuid, $2, $3::text::jsonb)"};

const pg::Query kSelectOutbox{
    "SELECT id, routing_key, payload::text AS payload FROM outbox "
    "WHERE published_at IS NULL ORDER BY id LIMIT 50 "
    "FOR UPDATE SKIP LOCKED"};

const pg::Query kMarkPublished{
    "UPDATE outbox SET published_at = now() WHERE id = $1"};

rmq::Exchange Exchange() { return rmq::Exchange{std::string{kExchangeName}}; }

bool LooksLikeUuid(const std::string& s) {
  if (s.size() != 36) return false;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') return false;
    } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                 (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }
  return true;
}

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

OrderCreatedConsumer::OrderCreatedConsumer(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : rmq::ConsumerComponentBase(config, context),
      pg_(context.FindComponent<userver::components::Postgres>(
                     "payments-database")
              .GetCluster()) {
  auto client = context
                    .FindComponent<userver::components::RabbitMQ>(
                        config["rabbit_name"].As<std::string>())
                    .GetClient();
  DeclareTopology(*client);
}

void OrderCreatedConsumer::Process(rmq::ConsumedMessage msg) {
  std::string message_id;
  std::string order_id;
  std::string user_id;
  std::int64_t amount = 0;

  try {
    const auto json = userver::formats::json::FromString(msg.message);
    message_id = json["message_id"].As<std::string>();
    order_id = json["order_id"].As<std::string>();
    user_id = json["user_id"].As<std::string>();
    amount = json["amount_cents"].As<std::int64_t>();
  } catch (const std::exception& ex) {
    LOG_ERROR() << "order.created: malformed message dropped: " << ex.what();
    return;  // ack: повторная доставка битого сообщения бесполезна
  }
  if (!LooksLikeUuid(message_id) || !LooksLikeUuid(order_id) ||
      user_id.empty() || amount <= 0) {
    LOG_ERROR() << "order.created: invalid fields, message dropped";
    return;
  }

  auto tx = pg_->Begin("payments_process_order", ClusterHostType::kMaster, {});

  // 1. Inbox: дубль сообщения -> ничего не делаем.
  if (tx.Execute(kInsertInbox, message_id, msg.message).RowsAffected() == 0) {
    tx.Rollback();
    LOG_INFO() << "order.created: duplicate message " << message_id;
    return;
  }

  // 2. Списание (атомарное, с проверкой остатка).
  std::string status = "SUCCEEDED";
  std::optional<std::string> reason;
  if (tx.Execute(kCharge, user_id, amount).IsEmpty()) {
    status = "FAILED";
    reason = tx.Execute(kAccountExists, user_id).IsEmpty()
                 ? "account_not_found"
                 : "insufficient_funds";
  }

  // 3. Один платёж на заказ. Если он уже есть (другой message_id для того
  // же заказа) - откатываем всё, включая списание.
  if (tx.Execute(kInsertPayment, order_id, user_id, amount, status, reason)
          .RowsAffected() == 0) {
    tx.Rollback();
    LOG_INFO() << "order.created: order " << order_id
               << " already processed, skipped";
    return;
  }

  // 4. Outbox: результат в той же транзакции.
  userver::formats::json::ValueBuilder result;
  const std::string out_id = userver::utils::generators::GenerateUuid();
  result["message_id"] = out_id;
  result["order_id"] = order_id;
  result["user_id"] = user_id;
  result["amount_cents"] = amount;
  result["status"] = status;
  if (reason) result["reason"] = *reason;
  tx.Execute(kInsertOutbox, out_id, std::string{kPaymentResultKey},
             userver::formats::json::ToString(result.ExtractValue()));

  tx.Commit();
  LOG_INFO() << "order " << order_id << " -> " << status;
}

// ---------------- Outbox publisher ----------------

OutboxPublisher::OutboxPublisher(
    const userver::components::ComponentConfig& config,
    const userver::components::ComponentContext& context)
    : ComponentBase(config, context),
      pg_(context.FindComponent<userver::components::Postgres>(
                     "payments-database")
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
    auto tx = pg_->Begin("payments_outbox_publish", ClusterHostType::kMaster,
                         {});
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
    // Транзакция откатится, запись останется неопубликованной -> повтор.
    LOG_WARNING() << "outbox publish failed, will retry: " << ex.what();
  }
}

}  // namespace vyshmarket::payments
