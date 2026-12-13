#!/usr/bin/env bash
GW=localhost:8080
U="buyer$RANDOM"
c() { curl -s -w ' [HTTP %{http_code}]\n' "$@"; }
val() { python3 -c "import json,sys;print(json.load(sys.stdin)['$1'])"; }

PW=$(curl -s -X POST $GW/auth/register -d "{\"username\":\"$U\",\"role\":\"buyer\"}" | val password)
T=$(curl -s -X POST $GW/auth/login -d "{\"username\":\"$U\",\"password\":\"$PW\",\"role\":\"buyer\"}" | val token)
A="Authorization: Bearer $T"
curl -s -X POST $GW/accounts -H "$A" > /dev/null
curl -s -X POST $GW/accounts/topup -H "$A" -d '{"amount_cents":1000000}' > /dev/null
K1=$(python3 -c "import uuid;print(uuid.uuid4())")

echo "1) заказ с ключом (ждём 201, NEW, seconds_left=30)"
R=$(curl -s -X POST $GW/orders -H "$A" -H "Idempotency-Key: $K1" -d '{"product_id":1,"quantity":2}'); echo "$R"
O1=$(echo "$R" | val id)
echo "2) тот же ключ ещё раз (ждём 200 и тот же id $O1)"
c -X POST $GW/orders -H "$A" -H "Idempotency-Key: $K1" -d '{"product_id":1,"quantity":2}'
echo "3) отмена (ждём 200, CANCELLED, cancelled_by_user)"
c -X POST $GW/orders/$O1/cancel -H "$A"
echo "4) повторная отмена (ждём 409)"
c -X POST $GW/orders/$O1/cancel -H "$A"

echo "5) второй заказ без ключа, ждём 35 секунд"
O2=$(curl -s -X POST $GW/orders -H "$A" -d '{"product_id":1,"quantity":1}' | val id)
sleep 4; echo "через 4 с (ждём NEW):"; c $GW/orders/$O2 -H "$A"
sleep 31; echo "через 35 с (ждём PAID):"; c $GW/orders/$O2 -H "$A"
echo "6) отмена оплаченного (ждём 409)"
c -X POST $GW/orders/$O2/cancel -H "$A"
echo "7) баланс (ждём 950100: 1000000 минус один заказ за 49900)"
c $GW/accounts/balance -H "$A"
