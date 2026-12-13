#!/usr/bin/env bash
GW=localhost:8080
U="user$RANDOM"
c() { curl -s -w ' [HTTP %{http_code}]\n' "$@"; }
val() { python3 -c "import json,sys;print(json.load(sys.stdin)['$1'])"; }

echo "1) регистрация покупателя $U (ждём 201 и пароль)"
R=$(curl -s -X POST $GW/auth/register -d "{\"username\":\"$U\",\"role\":\"buyer\"}"); echo "$R"
PW=$(echo "$R" | val password)

echo "2) то же имя как продавец (ждём 409)"
c -X POST $GW/auth/register -d "{\"username\":\"$U\",\"role\":\"seller\"}"

echo "3) вход под другой ролью (ждём 404)"
c -X POST $GW/auth/login -d "{\"username\":\"$U\",\"password\":\"$PW\",\"role\":\"seller\"}"

echo "4) неверный пароль (ждём 401)"
c -X POST $GW/auth/login -d "{\"username\":\"$U\",\"password\":\"wrong\",\"role\":\"buyer\"}"

echo "5) вход (ждём 200 и token)"
L=$(curl -s -X POST $GW/auth/login -d "{\"username\":\"$U\",\"password\":\"$PW\",\"role\":\"buyer\"}"); echo "$L"
T=$(echo "$L" | val token)

echo "6) каталог без токена (ждём 401)"
c $GW/catalog
echo "7) каталог с токеном (ждём 200)"
c $GW/catalog -H "Authorization: Bearer $T" | head -c 160; echo
echo "8) покупатель на /seller/stats (ждём 403)"
c $GW/seller/stats -H "Authorization: Bearer $T"

echo "9) подмена X-User-Id: счёт должен создаться для $U, а не для hacker"
c -X POST $GW/accounts -H "Authorization: Bearer $T" -H "X-User-Id: hacker"
c $GW/accounts/balance -H "Authorization: Bearer $T"

echo "10) продавец: сброс пароля seller-1, вход, /seller/stats (200), /orders (403)"
F=$(curl -s -X POST $GW/auth/forgot -d '{"username":"seller-1","role":"seller"}'); PS=$(echo "$F" | val password)
S=$(curl -s -X POST $GW/auth/login -d "{\"username\":\"seller-1\",\"password\":\"$PS\",\"role\":\"seller\"}" | val token)
c $GW/seller/stats -H "Authorization: Bearer $S"
c $GW/orders -H "Authorization: Bearer $S"

echo "11) выход и повторное использование токена (ждём 401)"
c -X POST $GW/auth/logout -H "Authorization: Bearer $T"
c $GW/catalog -H "Authorization: Bearer $T"

echo "12) статика"
curl -s -o /dev/null -w "/ : HTTP %{http_code}\n" $GW/
curl -s -o /dev/null -w "/app.js : HTTP %{http_code}\n" $GW/app.js
curl -s -o /dev/null -w "/style.css : HTTP %{http_code}\n" $GW/style.css
