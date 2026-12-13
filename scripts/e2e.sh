#!/usr/bin/env bash
# Сквозной сценарий через API Gateway. Использование: scripts/e2e.sh [user_id]
GW=${GW:-http://localhost:8080}
U=${1:-buyer-$RANDOM}
H="X-User-Id: $U"
field() { python3 -c "import sys,json; print(json.load(sys.stdin).get('$1',''))"; }
wait_final() {
  for _ in $(seq 1 15); do
    st=$(curl -s "$GW/orders/$1" -H "$H" | field status)
    [ "$st" != "NEW" ] && break
    sleep 0.5
  done
  curl -s "$GW/orders/$1" -H "$H"; echo
}

echo "=== покупатель: $U"
echo "--- 1. создать счёт";      curl -s -X POST "$GW/accounts" -H "$H"; echo
echo "--- 2. пополнить на 300000"; curl -s -X POST "$GW/accounts/topup" -H "$H" -d '{"amount_cents": 300000}'; echo
echo "--- 3. каталог";          curl -s "$GW/catalog" | python3 -c "import sys,json; [print(p['id'], p['seller_id'], p['name'], p['price_cents']) for p in json.load(sys.stdin)['products']]"
echo "--- 4. заказ: товар 1 x2 (99800), ожидаем PAID"
OID=$(curl -s -X POST "$GW/orders" -H "$H" -d '{"product_id": 1, "quantity": 2}' | field id)
wait_final "$OID"
echo "--- 5. баланс (ожидаем 200200)"; curl -s "$GW/accounts/balance" -H "$H"; echo
echo "--- 6. заказ: товар 4 x5 (1249500), ожидаем CANCELLED insufficient_funds"
OID=$(curl -s -X POST "$GW/orders" -H "$H" -d '{"product_id": 4, "quantity": 5}' | field id)
wait_final "$OID"
echo "--- 7. баланс не изменился (200200)"; curl -s "$GW/accounts/balance" -H "$H"; echo
echo "--- 8. заказ без счёта, ожидаем CANCELLED account_not_found"
NH="X-User-Id: ghost-$RANDOM"
OID=$(curl -s -X POST "$GW/orders" -H "$NH" -d '{"product_id": 2, "quantity": 1}' | field id)
H="$NH" wait_final "$OID" >/dev/null
curl -s "$GW/orders/$OID" -H "$NH"; echo
echo "--- 9. мои заказы";       curl -s "$GW/orders" -H "$H" | python3 -m json.tool | head -30
echo "--- 10. продавец seller-1: статистика и товары"
curl -s "$GW/seller/stats" -H 'X-User-Id: seller-1'; echo
curl -s "$GW/seller/products" -H 'X-User-Id: seller-1' | python3 -m json.tool
