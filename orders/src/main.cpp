#include <userver/clients/dns/component.hpp>
#include <userver/components/minimal_server_component_list.hpp>
#include <userver/storages/postgres/component.hpp>
#include <userver/storages/secdist/component.hpp>
#include <userver/storages/secdist/provider_component.hpp>
#include <userver/testsuite/testsuite_support.hpp>
#include <userver/urabbitmq/component.hpp>
#include <userver/utils/daemon_run.hpp>

#include "auth.hpp"
#include "cancel.hpp"
#include "seller.hpp"
#include "handlers.hpp"
#include "messaging.hpp"

int main(int argc, char* argv[]) {
  namespace o = vyshmarket::orders;
  const auto component_list =
      userver::components::MinimalServerComponentList()
          .Append<o::HealthHandler>()
          .Append<o::CatalogHandler>()
          .Append<o::OrdersHandler>()
          .Append<o::OrderGetHandler>()
          .Append<o::SellerProductsHandler>()
          .Append<o::SellerStatsHandler>()
          .Append<o::AuthHandler>()
          .Append<o::OrderCancelHandler>()
          .Append<o::SellerProductCreateHandler>()
          .Append<o::SellerProductDeleteHandler>()
          .Append<o::SellerSalesHandler>()
          .Append<userver::components::Postgres>("orders-database")
          .Append<userver::components::Secdist>()
          .Append<userver::components::DefaultSecdistProvider>()
          .Append<userver::components::RabbitMQ>("rabbit")
          .Append<o::PaymentResultConsumer>()
          .Append<o::OutboxPublisher>()
          .Append<userver::components::TestsuiteSupport>()
          .Append<userver::clients::dns::Component>();
  return userver::utils::DaemonMain(argc, argv, component_list);
}
