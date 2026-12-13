#!/usr/bin/env bash
# Общие функции для тестовых скриптов (подключается через source).
GW=${GW:-http://localhost:8080}

field() { python3 -c "import sys,json; print(json.load(sys.stdin).get('$1',''))"; }

# new_user ROLE NAME -> печатает токен нового пользователя
new_user() {
  local role=$1 name=$2 pw
  pw=$(curl -s -X POST "$GW/auth/register" -d "{\"username\":\"$name\",\"role\":\"$role\"}" | field password)
  curl -s -X POST "$GW/auth/login" -d "{\"username\":\"$name\",\"password\":\"$pw\",\"role\":\"$role\"}" | field token
}

# seller_token -> печатает токен продавца seller-1 (пароль сбрасывается и выдаётся заново)
seller_token() {
  local pw
  pw=$(curl -s -X POST "$GW/auth/forgot" -d '{"username":"seller-1","role":"seller"}' | field password)
  curl -s -X POST "$GW/auth/login" -d "{\"username\":\"seller-1\",\"password\":\"$pw\",\"role\":\"seller\"}" | field token
}
