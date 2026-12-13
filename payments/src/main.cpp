#include <userver/clients/dns/component.hpp>
#include <userver/components/minimal_server_component_list.hpp>
#include <userver/storages/postgres/component.hpp>
#include <userver/storages/secdist/component.hpp>
#include <userver/storages/secdist/provider_component.hpp>
#include <userver/testsuite/testsuite_support.hpp>
#include <userver/urabbitmq/component.hpp>
#include <userver/utils/daemon_run.hpp>

#include "handlers.hpp"
#include "messaging.hpp"

int main(int argc, char* argv[]) {
  const auto component_list =
      userver::components::MinimalServerComponentList()
          .Append<vyshmarket::payments::HealthHandler>()
          .Append<vyshmarket::payments::AccountCreateHandler>()
          .Append<vyshmarket::payments::AccountTopUpHandler>()
          .Append<vyshmarket::payments::AccountBalanceHandler>()
          .Append<userver::components::Postgres>("payments-database")
          .Append<userver::components::Secdist>()
          .Append<userver::components::DefaultSecdistProvider>()
          .Append<userver::components::RabbitMQ>("rabbit")
          .Append<vyshmarket::payments::OrderCreatedConsumer>()
          .Append<vyshmarket::payments::OutboxPublisher>()
          .Append<userver::components::TestsuiteSupport>()
          .Append<userver::clients::dns::Component>();
  return userver::utils::DaemonMain(argc, argv, component_list);
}
