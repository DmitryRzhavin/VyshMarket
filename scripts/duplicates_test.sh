#!/usr/bin/env bash
# Дубли сообщений order.created: деньги списываются ровно один раз за заказ.
cd "$(dirname "$0")/.." || exit 1
source scripts/lib.sh

U=dup-$RANDOM
TOKEN=$(new_user buyer "$U")
A="Authorization: Bearer $TOKEN"
bal() { curl -s "$GW/accounts/balance" -H "$A" | field balance_cents; }
newid() { python3 -c "import uuid; print(uuid.uuid4())"; }

curl -s -X POST "$GW/accounts" -H "$A" >/dev/null
curl -s -X POST "$GW/accounts/topup" -H "$A" -d '{"amount_cents": 100000}' >/dev/null
echo "баланс до: $(bal)  (ожидаем 100000)"

MSG=$(newid); ORD=$(newid)
echo "--- 1. одно и то же сообщение 5 раз подряд"
for i in 1 2 3 4 5; do ./scripts/send_order_created.py "$U" 30000 "$MSG" "$ORD" >/dev/null; done
sleep 3
echo "баланс: $(bal)  (ожидаем 70000: одно списание)"

echo "--- 2. тот же заказ, но каждый раз новый message_id (повторная доставка с другим ключом)"
for i in 1 2 3; do ./scripts/send_order_created.py "$U" 30000 "$(newid)" "$ORD" >/dev/null; done
sleep 3
echo "баланс: $(bal)  (ожидаем 70000)"

echo "--- 3. платежей по этому заказу в базе (ожидаем 1)"
docker exec vm-postgres psql -U vyshmarket -d payments_db -t -c \
  "SELECT count(*) FROM payments WHERE order_id = '$ORD';"