#!/usr/bin/env bash
# Отказоустойчивость: сообщения переживают остановку Payments и Orders.
# Запускать при ORDER_PAY_DELAY_SECONDS=0.
cd "$(dirname "$0")/.." || exit 1
source scripts/lib.sh

U=fault-$RANDOM
TOKEN=$(new_user buyer "$U")
A="Authorization: Bearer $TOKEN"
bal() { curl -s "$GW/accounts/balance" -H "$A" | field balance_cents 2>/dev/null; }
status() { curl -s "$GW/orders/$1" -H "$A" | field status 2>/dev/null; }

curl -s -X POST "$GW/accounts" -H "$A" >/dev/null
curl -s -X POST "$GW/accounts/topup" -H "$A" -d '{"amount_cents": 100000}' >/dev/null
echo "баланс до: $(bal)  (ожидаем 100000)"

echo "--- 1. останавливаем Payments и создаём заказ (товар 1, 49900)"
docker compose stop payments >/dev/null 2>&1
OID=$(curl -s -X POST "$GW/orders" -H "$A" -d '{"product_id": 1, "quantity": 1}' | field id)
sleep 5
echo "статус: $(status "$OID")  (ожидаем NEW: сообщение ждёт в очереди)"

echo "--- 2. останавливаем Orders, запускаем Payments: результат оплаты ждёт в очереди"
docker compose stop orders >/dev/null 2>&1
docker compose start payments >/dev/null 2>&1
sleep 10

echo "--- 3. запускаем Orders: он должен получить результат и обновить заказ"
docker compose start orders >/dev/null 2>&1
for _ in $(seq 1 60); do
  st=$(status "$OID")
  [ -n "$st" ] && [ "$st" != "NEW" ] && break
  sleep 1
done
echo "статус: $(status "$OID")  (ожидаем PAID)"
echo "баланс: $(bal)  (ожидаем 50100: ровно одно списание)"