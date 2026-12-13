#!/usr/bin/env bash
# Сквозной сценарий через API Gateway.
# Быстрый запуск: ORDER_PAY_DELAY_SECONDS=0 docker compose up -d --force-recreate orders
# При задержке по умолчанию (30 с) скрипт тоже работает, но ждёт оплату до ~50 с на заказ.
cd "$(dirname "$0")/.." || exit 1
source scripts/lib.sh

U=${1:-buyer-$RANDOM}
TOKEN=$(new_user buyer "$U")
A="Authorization: Bearer $TOKEN"

wait_final() {  # wait_final ORDER_ID AUTH_HEADER
  local st
  for _ in $(seq 1 100); do
    st=$(curl -s "$GW/orders/$1" -H "$2" | field status)
    [ "$st" != "NEW" ] && break
    sleep 0.5
  done
  curl -s "$GW/orders/$1" -H "$2"; echo
}

echo "=== покупатель: $U"
echo "--- 1. создать счёт";        curl -s -X POST "$GW/accounts" -H "$A"; echo
echo "--- 2. пополнить на 300000"; curl -s -X POST "$GW/accounts/topup" -H "$A" -d '{"amount_cents": 300000}'; echo
echo "--- 3. каталог"
curl -s "$GW/catalog" -H "$A" | python3 -c "import sys,json; [print(p['id'], p['seller_id'], p['name'], p['price_cents']) for p in json.load(sys.stdin)['products']]"

echo "--- 4. заказ: товар 1 x2 (99800), ожидаем PAID"
OID=$(curl -s -X POST "$GW/orders" -H "$A" -d '{"product_id": 1, "quantity": 2}' | field id)
wait_final "$OID" "$A"
echo "--- 5. баланс (ожидаем 200200)"; curl -s "$GW/accounts/balance" -H "$A"; echo

echo "--- 6. заказ: товар 4 x5 (1249500), ожидаем CANCELLED insufficient_funds"
OID=$(curl -s -X POST "$GW/orders" -H "$A" -d '{"product_id": 4, "quantity": 5}' | field id)
wait_final "$OID" "$A"
echo "--- 7. баланс не изменился (200200)"; curl -s "$GW/accounts/balance" -H "$A"; echo

echo "--- 8. заказ без счёта, ожидаем CANCELLED account_not_found"
T2=$(new_user buyer "ghost-$RANDOM")
A2="Authorization: Bearer $T2"
OID=$(curl -s -X POST "$GW/orders" -H "$A2" -d '{"product_id": 2, "quantity": 1}' | field id)
wait_final "$OID" "$A2"

echo "--- 9. мои заказы"
curl -s "$GW/orders" -H "$A" | python3 -m json.tool | head -30

echo "--- 10. продавец seller-1: статистика и продажи"
ST=$(seller_token)
curl -s "$GW/seller/stats" -H "Authorization: Bearer $ST"; echo
curl -s "$GW/seller/sales" -H "Authorization: Bearer $ST" | python3 -c "import sys,json; print(json.dumps(json.load(sys.stdin)['totals'], ensure_ascii=False))"
