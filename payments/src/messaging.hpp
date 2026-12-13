#pragma once

#include <memory>
#include <string_view>

#include <userver/components/component_base.hpp>
#include <userver/components/component_config.hpp>
#include <userver/components/component_context.hpp>
#include <userver/storages/postgres/cluster.hpp>
#include <userver/urabbitmq/client.hpp>
#include <userver/urabbitmq/consumer_component_base.hpp>
#include <userver/urabbitmq/typedefs.hpp>
#include <userver/utils/periodic_task.hpp>

namespace vyshmarket::payments {

inline constexpr std::string_view kExchangeName = "vyshmarket";
inline constexpr std::string_view kOrderCreatedQueue = "payments.order_created";
inline constexpr std::string_view kPaymentResultQueue = "orders.payment_result";
inline constexpr std::string_view kOrderCreatedKey = "order.created";
inline constexpr std::string_view kPaymentResultKey = "payment.result";

// Идемпотентно объявляет exchange, очереди и привязки.
void DeclareTopology(userver::urabbitmq::Client& client);

// Inbox: принимает order.created, списывает деньги ровно один раз,
// кладёт результат в Outbox. Всё в одной транзакции БД.
class OrderCreatedConsumer final
    : public userver::urabbitmq::ConsumerComponentBase {
 public:
  static constexpr std::string_view kName = "order-created-consumer";

  OrderCreatedConsumer(const userver::components::ComponentConfig& config,
                       const userver::components::ComponentContext& context);

 protected:
  using ConsumerComponentBase::Process;
  void Process(userver::urabbitmq::ConsumedMessage msg) override;

 private:
  userver::storages::postgres::ClusterPtr pg_;
};

// Outbox: периодически публикует непубликованные сообщения в брокер.
class OutboxPublisher final : public userver::components::ComponentBase {
 public:
  static constexpr std::string_view kName = "outbox-publisher";

  OutboxPublisher(const userver::components::ComponentConfig& config,
                  const userver::components::ComponentContext& context);
  ~OutboxPublisher() override;

 private:
  void Tick();

  userver::storages::postgres::ClusterPtr pg_;
  std::shared_ptr<userver::urabbitmq::Client> client_;
  userver::utils::PeriodicTask task_;
};

}  // namespace vyshmarket::payments
