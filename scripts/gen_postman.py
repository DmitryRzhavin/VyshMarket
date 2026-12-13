#!/usr/bin/env python3
"""Генерирует Postman-коллекцию: postman/VyshMarket.postman_collection.json"""
import json
import os


def bearer(var):
    return {"type": "bearer",
            "bearer": [{"key": "token", "value": "{{%s}}" % var, "type": "string"}]}


def item(name, method, url, body=None, tests=(), pre=(), token="token", noauth=False, headers=()):
    req = {"method": method, "url": "{{baseUrl}}" + url,
           "auth": {"type": "noauth"} if noauth else bearer(token),
           "header": [{"key": k, "value": v} for k, v in headers]}
    if body is not None:
        raw = body if isinstance(body, str) else json.dumps(body, ensure_ascii=False)
        req["body"] = {"mode": "raw", "raw": raw, "options": {"raw": {"language": "json"}}}
    events = []
    if pre:
        events.append({"listen": "prerequest", "script": {"type": "text/javascript", "exec": list(pre)}})
    if tests:
        events.append({"listen": "test", "script": {"type": "text/javascript", "exec": list(tests)}})
    return {"name": name, "request": req, "event": events}


def st(code):
    return "pm.test('HTTP %d', () => pm.response.to.have.status(%d));" % (code, code)


def one_of(codes):
    return "pm.test('HTTP один из %s', () => pm.expect(pm.response.code).to.be.oneOf(%s));" % (codes, codes)


def check(text, expr):
    return "pm.test('%s', () => pm.expect(%s).to.be.true);" % (text, expr)


def poll(expected, reason=None):
    lines = [
        "const j = pm.response.json();",
        "const tries = +(pm.collectionVariables.get('tries') || 0);",
        "if (j.status === 'NEW' && tries < 80) {",
        "  pm.collectionVariables.set('tries', tries + 1);",
        "  postman.setNextRequest(pm.info.requestName);",
        "} else {",
        "  pm.collectionVariables.set('tries', 0);",
        "  pm.test('статус %s', () => pm.expect(j.status).to.eql('%s'));" % (expected, expected),
    ]
    if reason:
        lines.append("  pm.test('причина %s', () => pm.expect(j.reason).to.eql('%s'));" % (reason, reason))
    lines.append("}")
    return lines


WAIT = ["setTimeout(function () {}, 800);"]
JSON_ID = "pm.response.json().id"

auth = [
    item("Health", "GET", "/health", noauth=True, tests=[st(200)]),
    item("Регистрация покупателя (201, пароль выдан системой)", "POST", "/auth/register",
         {"username": "{{buyer}}", "role": "buyer"}, noauth=True,
         pre=["const r = Math.floor(Math.random() * 1e9);",
              "pm.collectionVariables.set('buyer', 'pm_buyer_' + r);",
              "pm.collectionVariables.set('seller', 'pm_seller_' + r);"],
         tests=[st(201), "pm.collectionVariables.set('buyerPw', pm.response.json().password);",
                check("пароль выдан", "typeof pm.response.json().password === 'string'")]),
    item("То же имя под другой ролью (409)", "POST", "/auth/register",
         {"username": "{{buyer}}", "role": "seller"}, noauth=True, tests=[st(409)]),
    item("Вход под чужой ролью (404)", "POST", "/auth/login",
         {"username": "{{buyer}}", "password": "{{buyerPw}}", "role": "seller"}, noauth=True, tests=[st(404)]),
    item("Вход с неверным паролем (401)", "POST", "/auth/login",
         {"username": "{{buyer}}", "password": "wrong", "role": "buyer"}, noauth=True, tests=[st(401)]),
    item("Вход покупателя", "POST", "/auth/login",
         {"username": "{{buyer}}", "password": "{{buyerPw}}", "role": "buyer"}, noauth=True,
         tests=[st(200), "pm.collectionVariables.set('token', pm.response.json().token);"]),
    item("Проверка сессии", "GET", "/auth/verify",
         tests=[st(200), check("имя совпадает", "pm.response.json().username === pm.collectionVariables.get('buyer')")]),
    item("Каталог без токена (401)", "GET", "/catalog", noauth=True, tests=[st(401)]),
    item("Регистрация продавца", "POST", "/auth/register",
         {"username": "{{seller}}", "role": "seller"}, noauth=True,
         tests=[st(201), "pm.collectionVariables.set('sellerPw', pm.response.json().password);"]),
    item("Вход продавца", "POST", "/auth/login",
         {"username": "{{seller}}", "password": "{{sellerPw}}", "role": "seller"}, noauth=True,
         tests=[st(200), "pm.collectionVariables.set('sellerToken', pm.response.json().token);"]),
]

payments = [
    item("Создать счёт", "POST", "/accounts",
         tests=[st(201), check("баланс 0", "pm.response.json().balance_cents === 0")]),
    item("Пополнить счёт на 3000 ₽", "POST", "/accounts/topup", {"amount_cents": 300000},
         tests=[st(200), check("баланс 300000", "pm.response.json().balance_cents === 300000")]),
    item("Пополнение отрицательной суммой (ошибка)", "POST", "/accounts/topup", {"amount_cents": -5},
         tests=[one_of([400, 422])]),
    item("Баланс", "GET", "/accounts/balance",
         tests=[st(200), check("баланс 300000", "pm.response.json().balance_cents === 300000")]),
    item("Продавцу счёт недоступен (403)", "GET", "/accounts/balance", token="sellerToken", tests=[st(403)]),
]

catalog = [
    item("Продавец публикует товар", "POST",
         "/seller/product?name=PostmanProduct&description=autotest&price_cents=50000", token="sellerToken",
         tests=[st(201), "pm.collectionVariables.set('productId', %s);" % JSON_ID]),
    item("Покупатель не может публиковать товар (403)", "POST",
         "/seller/product?name=Hack&price_cents=100", tests=[st(403)]),
    item("Каталог содержит новый товар", "GET", "/catalog",
         tests=[st(200), check("товар в каталоге",
                               "pm.response.json().products.some(p => p.id === +pm.collectionVariables.get('productId'))")]),
]

orders = [
    item("Создать заказ (Idempotency-Key)", "POST", "/orders",
         '{"product_id": {{productId}}, "quantity": 2}', headers=[("Idempotency-Key", "{{idemKey}}")],
         pre=["pm.collectionVariables.set('idemKey', pm.variables.replaceIn('{{$guid}}'));"],
         tests=[st(201), check("статус NEW", "pm.response.json().status === 'NEW'"),
                check("сумма 100000", "pm.response.json().amount_cents === 100000"),
                "pm.collectionVariables.set('orderId', %s);" % JSON_ID]),
    item("Повтор с тем же ключом: тот же заказ", "POST", "/orders",
         '{"product_id": {{productId}}, "quantity": 2}', headers=[("Idempotency-Key", "{{idemKey}}")],
         tests=[st(200), check("тот же id", "%s === pm.collectionVariables.get('orderId')" % JSON_ID)]),
    item("Статус заказа (ожидаем PAID)", "GET", "/orders/{{orderId}}", pre=WAIT, tests=poll("PAID")),
    item("Баланс после оплаты (200000)", "GET", "/accounts/balance",
         tests=[st(200), check("баланс 200000", "pm.response.json().balance_cents === 200000")]),
    item("Отмена оплаченного заказа (409)", "POST", "/orders/{{orderId}}/cancel", tests=[st(409)]),
    item("Заказ на сумму больше баланса", "POST", "/orders",
         '{"product_id": {{productId}}, "quantity": 100}',
         tests=[st(201), "pm.collectionVariables.set('orderId2', %s);" % JSON_ID]),
    item("Статус: CANCELLED, недостаточно средств", "GET", "/orders/{{orderId2}}", pre=WAIT,
         tests=poll("CANCELLED", "insufficient_funds")),
    item("Список заказов", "GET", "/orders",
         tests=[st(200), check("не меньше двух заказов", "pm.response.json().orders.length >= 2")]),
    item("Несуществующий заказ (404)", "GET", "/orders/00000000-0000-4000-8000-000000000000", tests=[st(404)]),
    item("Заказ для проверки отмены", "POST", "/orders", '{"product_id": {{productId}}, "quantity": 1}',
         tests=[st(201), "pm.collectionVariables.set('orderId3', %s);" % JSON_ID]),
    item("Отмена в окне ожидания (200; при нулевой задержке уже поздно: 409)", "POST",
         "/orders/{{orderId3}}/cancel", tests=[one_of([200, 409])]),
]

seller = [
    item("Продажи продавца", "GET", "/seller/sales", token="sellerToken",
         tests=[st(200), check("есть оплаченные заказы", "pm.response.json().totals.orders_paid >= 1"),
                check("заказ в списке", "pm.response.json().sales.some(s => s.id === pm.collectionVariables.get('orderId'))")]),
    item("Статистика продавца", "GET", "/seller/stats", token="sellerToken", tests=[st(200)]),
    item("Покупателю продажи недоступны (403)", "GET", "/seller/sales", tests=[st(403)]),
    item("Удалить товар", "DELETE", "/seller/product/{{productId}}", token="sellerToken", tests=[st(200)]),
    item("Повторное удаление (404)", "DELETE", "/seller/product/{{productId}}", token="sellerToken", tests=[st(404)]),
    item("Каталог без удалённого товара", "GET", "/catalog",
         tests=[st(200), check("товара нет",
                               "!pm.response.json().products.some(p => p.id === +pm.collectionVariables.get('productId'))")]),
]

logout = [
    item("Выход", "POST", "/auth/logout", tests=[st(200)]),
    item("Токен после выхода (401)", "GET", "/catalog", tests=[st(401)]),
]

collection = {
    "info": {"name": "ВышМаркет", "description": "Запускать при ORDER_PAY_DELAY_SECONDS=0 (Collection Runner / Newman).",
             "schema": "https://schema.getpostman.com/json/collection/v2.1.0/collection.json"},
    "item": [{"name": "1. Авторизация", "item": auth}, {"name": "2. Payments Service", "item": payments},
             {"name": "3. Товары продавца", "item": catalog}, {"name": "4. Orders Service", "item": orders},
             {"name": "5. Кабинет продавца", "item": seller}, {"name": "6. Выход", "item": logout}],
    "variable": [{"key": "baseUrl", "value": "http://localhost:8080"}],
}

os.makedirs("postman", exist_ok=True)
with open("postman/VyshMarket.postman_collection.json", "w", encoding="utf-8") as f:
    json.dump(collection, f, ensure_ascii=False, indent=2)
print("готово: postman/VyshMarket.postman_collection.json")