#!/usr/bin/env bash
# 20 одновременных сообщений order.created по 100 руб. при балансе 1000 руб.
# Ожидаем: ровно 10 SUCCEEDED, 10 FAILED, баланс 0 (не отрицательный).
cd "$(dirname "$0")/.." || exit 1
source scripts/lib.sh

U=conc-$RANDOM
TOKEN=$(new_user buyer "$U")
A="Authorization: Bearer $TOKEN"
curl -s -X POST "$GW/accounts" -H "$A" >/dev/null
curl -s -X POST "$GW/accounts/topup" -H "$A" -d '{"amount_cents": 100000}' >/dev/null
echo "пользователь $U, баланс до: $(curl -s $GW/accounts/balance -H "$A")"
for i in $(seq 1 20); do
  ./scripts/send_order_created.py "$U" 10000 >/dev/null &
done
wait
sleep 5
echo "баланс после: $(curl -s $GW/accounts/balance -H "$A")"
docker exec vm-postgres psql -U vyshmarket -d payments_db -c \
  "SELECT status, count(*) FROM payments WHERE user_id = '$U' GROUP BY status ORDER BY status;"
  