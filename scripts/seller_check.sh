#!/usr/bin/env bash
GW=localhost:8080
U="shop$RANDOM"
c() { curl -s -w ' [HTTP %{http_code}]\n' "$@"; }
val() { python3 -c "import json,sys;print(json.load(sys.stdin)['$1'])"; }

PW=$(curl -s -X POST $GW/auth/register -d "{\"username\":\"$U\",\"role\":\"seller\"}" | val password)
T=$(curl -s -X POST $GW/auth/login -d "{\"username\":\"$U\",\"password\":\"$PW\",\"role\":\"seller\"}" | val token)
A="Authorization: Bearer $T"

python3 - <<'PY'
import base64
open('/tmp/t.png', 'wb').write(base64.b64decode(
    'iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg=='))
open('/tmp/bad.png', 'wb').write(b'this is not an image')
PY

echo "1) товар с фото (ждём 201, id >= 100)"
R=$(curl -s -X POST "$GW/seller/product?name=%D0%A8%D0%B0%D1%80&description=test&price_cents=12300" \
    -H "$A" -H "Content-Type: image/png" --data-binary @/tmp/t.png); echo "$R"
ID=$(echo "$R" | val id)

echo "2) не картинка (ждём 400)"
c -X POST "$GW/seller/product?name=X&price_cents=100" -H "$A" -H "Content-Type: image/png" --data-binary @/tmp/bad.png
echo "3) товар без фото (ждём 201)"
R2=$(curl -s -X POST "$GW/seller/product?name=NoPhoto&price_cents=500" -H "$A"); echo "$R2"
ID2=$(echo "$R2" | val id)
echo "4) в каталоге есть id $ID:"
curl -s $GW/catalog -H "$A" | grep -o "\"id\":$ID,[^}]*"
echo "5) фото отдаётся (ждём 200 image/png)"
curl -s -o /dev/null -w "%{http_code} %{content_type}\n" $GW/media/products/$ID.png
echo "6) продажи пустого продавца (ждём нули)"
c $GW/seller/sales -H "$A"
echo "7) удаление (ждём 200), повторное (404)"
c -X DELETE $GW/seller/product/$ID -H "$A"
c -X DELETE $GW/seller/product/$ID -H "$A"
c -X DELETE $GW/seller/product/$ID2 -H "$A" > /dev/null
echo "8) фото удалено (ждём 404), в каталоге нет"
curl -s -o /dev/null -w "%{http_code}\n" $GW/media/products/$ID.png
curl -s $GW/catalog -H "$A" | grep -c "\"id\":$ID," 
