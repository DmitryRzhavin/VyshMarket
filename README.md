# ВышМаркет — маркетплейс (КПО, ДЗ-4)

**Автор:** <ФИО>, группа <группа>

Два микросервиса с асинхронным взаимодействием через RabbitMQ: **Orders Service** (каталог, заказы) и **Payments Service** (счета, оплата). Запросы приходят через **API Gateway** (nginx), который только маршрутизирует.

Стек: C++20, userver 3.x, PostgreSQL 16, RabbitMQ 3.13, nginx, Docker Compose.

## Быстрый старт

```bash
docker compose up -d --build
curl localhost:8080/health
./scripts/e2e.sh                    # сквозной сценарий
./scripts/concurrency_test.sh       # проверка параллельных списаний
```

Наружу открыты: gateway `8080`, RabbitMQ Management `15672` (логин и пароль `vyshmarket`), Postgres `5433`. Сервисы Orders и Payments доступны только внутри сети Docker.

Остановка: `docker compose down` (с удалением данных: `docker compose down -v`).

## Что делает система

Покупатель создаёт счёт, пополняет его, выбирает товар из каталога (5 новогодних подарков), указывает количество и создаёт заказ. Оплата запускается асинхронно. Заказ получает статус `NEW`, затем `PAID` или `CANCELLED` (причина: `insufficient_funds` или `account_not_found`). Продавец видит свои товары и статистику продаж.

## Архитектура

```mermaid
flowchart LR
    C[Клиент] --> G[API Gateway<br/>nginx]
    G -->|/accounts| P[Payments Service]
    G -->|/catalog /orders /seller| O[Orders Service]
    O --> ODB[(orders_db)]
    P --> PDB[(payments_db)]
    O -- order.created --> MQ{{RabbitMQ<br/>exchange vyshmarket}}
    MQ -- payments.order_created --> P
    P -- payment.result --> MQ
    MQ -- orders.payment_result --> O
```

- **Gateway** содержит только маршрутизацию по префиксу пути.
- **Orders** владеет таблицами `products`, `orders`, `outbox`, `inbox` в `orders_db`.
- **Payments** владеет таблицами `accounts`, `payments`, `inbox`, `outbox` в `payments_db`.
- У сервисов отдельные базы данных, общих таблиц нет.

### Создание заказа

```mermaid
sequenceDiagram
    participant U as Клиент
    participant O as Orders
    participant MQ as RabbitMQ
    participant P as Payments
    U->>O: POST /orders
    O->>O: заказ NEW + запись в Outbox (одна транзакция)
    O-->>U: 201, status NEW
    O->>MQ: order.created (фоновый публикатор Outbox)
    MQ->>P: order.created
    P->>P: Inbox + списание + payments + Outbox (одна транзакция)
    P->>MQ: payment.result
    MQ->>O: payment.result
    O->>O: Inbox + статус PAID или CANCELLED
    U->>O: GET /orders/{id}
```

## Гарантии доставки и exactly-once

Брокер доставляет сообщения **at-least-once**: сообщение подтверждается (ack) только после успешной обработки, при ошибке возвращается в очередь. Эффект «ровно один раз» достигается идемпотентной обработкой.

| Механизм | Где | Что гарантирует |
|---|---|---|
| Transactional Outbox | Orders | Заказ и событие `order.created` записываются в одной транзакции: не бывает заказа без события и события без заказа |
| Transactional Inbox | Payments | Таблица `inbox(message_id)`: повторное сообщение отбрасывается |
| Единственный платёж на заказ | Payments | `payments.order_id` — первичный ключ; если платёж уже есть (даже под другим `message_id`), вся транзакция откатывается вместе со списанием |
| Outbox | Payments | Результат оплаты пишется в той же транзакции, что и списание |
| Inbox | Orders | Повторный `payment.result` не меняет заказ; статус меняется только у заказа в `NEW` |
| Надёжная публикация | Оба | Фоновый публикатор читает непубликованные записи Outbox и публикует через publisher confirms; запись помечается отправленной только после подтверждения брокера |

Если сервис упадёт между публикацией и пометкой в Outbox, сообщение уйдёт повторно. Это безопасно, потому что получатель использует Inbox.

### Параллельные операции с балансом

Списание — одна атомарная SQL-инструкция (аналог Compare-and-Swap):

```sql
UPDATE accounts SET balance_cents = balance_cents - $2, version = version + 1
WHERE user_id = $1 AND balance_cents >= $2 RETURNING balance_cents
```

Проверка остатка и вычитание неделимы: в Postgres параллельные транзакции на одной строке выполняются по очереди, баланс не уходит в минус. Дополнительно на таблице стоит `CHECK (balance_cents >= 0)`. Пополнение выполняется тоже одной инструкцией `balance = balance + X`.

`scripts/concurrency_test.sh` отправляет 20 одновременных заказов по 100 руб. при балансе 1000 руб. Результат: ровно 10 успешных платежей, 10 отказов, итоговый баланс 0.

### Демонстрация дублей сообщений

```bash
# создайте счёт и пополните, затем отправьте событие напрямую в брокер
./scripts/send_order_created.py user-1 120000 <message_id> <order_id>
./scripts/send_order_created.py user-1 120000 <message_id> <order_id>   # дубль: списания нет
```

В логе Payments появится `duplicate message`. Если отправить тот же `order_id` с новым `message_id`, в логе будет `already processed`.

## API (через gateway, `localhost:8080`)

Во всех запросах обязателен заголовок `X-User-Id` с идентификатором пользователя. Деньги передаются в копейках (`*_cents`).

| Метод и путь | Сервис | Описание |
|---|---|---|
| `POST /accounts` | Payments | Создать счёт (409, если уже есть) |
| `POST /accounts/topup` | Payments | Пополнить: `{"amount_cents": 300000}` |
| `GET /accounts/balance` | Payments | Баланс |
| `GET /catalog` | Orders | Каталог товаров |
| `POST /orders` | Orders | Создать заказ: `{"product_id": 1, "quantity": 2}`, возвращает 201 и статус `NEW` |
| `GET /orders` | Orders | Мои заказы |
| `GET /orders/{id}` | Orders | Статус заказа (только своего) |
| `GET /seller/products` | Orders | Товары продавца с продажами |
| `GET /seller/stats` | Orders | Оплаченные, ожидающие, отменённые заказы и выручка |
| `GET /health` | Gateway | Проверка работоспособности |

Ошибки возвращаются в формате `{"error": "код", "message": "описание"}` с кодами 400, 404, 409.

## Проверка

- **Postman:** `postman/VyshMarket.postman_collection.json` (20 запросов с тестами). В Runner поставьте задержку 1000 мс между запросами, чтобы асинхронная оплата успевала завершиться.
- **Скрипты:** `scripts/e2e.sh` (сквозной сценарий), `scripts/concurrency_test.sh` (параллелизм), `scripts/send_order_created.py` (событие напрямую в брокер).
- **Данные:** `docker exec vm-postgres psql -U vyshmarket -d payments_db` и `orders_db`; очереди и сообщения: <http://localhost:15672>.

## Принятые упрощения

- **Корзины нет** (осознанное упрощение): один заказ — один товар в заданном количестве. Покупатель нажимает «купить», выбирает количество, видит сумму, дальше оплата.
- **Остатки на складе не моделируются**, как требует ТЗ: только заказ и результат оплаты.
- **Авторизации нет**: `X-User-Id` приходит от инфраструктуры. Продавцы — это пользователи `seller-1` и `seller-2` из тестовых данных (у каждого 3 и 2 товара). Покупатель — любой другой идентификатор.
- **Один счёт на пользователя**, одна валюта, деньги в копейках (целые числа).
- Каталог создаётся начальным скриптом `docker/postgres-init/01-init.sql`, API для управления товарами нет.
- Внутренние учётные данные (`vyshmarket`) лежат в репозитории, потому что это учебный проект.

## Возможные улучшения

- Отдельная таблица статистики или материализованное представление вместо агрегации «на лету».
- Dead-letter очередь и ограничение числа повторов для сообщений, которые не удаётся обработать.
- Очистка старых записей Inbox и Outbox.
- Несколько реплик сервисов (публикатор Outbox уже использует `FOR UPDATE SKIP LOCKED`, поэтому репликам не мешает).

## Структура репозитория

```text
gateway/nginx.conf      маршрутизация
orders/                 Orders Service (src, configs, Dockerfile)
payments/               Payments Service (src, configs, Dockerfile)
docker/postgres-init/   схемы БД и тестовые товары
postman/                коллекция
scripts/                e2e, concurrency, эмулятор события
docker-compose.yml
```
