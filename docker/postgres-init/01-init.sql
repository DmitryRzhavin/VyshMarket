CREATE DATABASE orders_db;
CREATE DATABASE payments_db;

\connect orders_db

CREATE TABLE products (
    id          SERIAL PRIMARY KEY,
    seller_id   TEXT   NOT NULL,
    name        TEXT   NOT NULL,
    description TEXT   NOT NULL DEFAULT '',
    price_cents BIGINT NOT NULL CHECK (price_cents > 0)
);

CREATE TABLE orders (
    id           UUID PRIMARY KEY,
    user_id      TEXT   NOT NULL,
    product_id   INT    NOT NULL REFERENCES products(id),
    product_name TEXT   NOT NULL,
    seller_id    TEXT   NOT NULL,
    quantity     INT    NOT NULL CHECK (quantity > 0),
    amount_cents BIGINT NOT NULL CHECK (amount_cents > 0),
    status       TEXT   NOT NULL CHECK (status IN ('NEW','PAID','CANCELLED')),
    reason       TEXT,
    created_at   TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at   TIMESTAMPTZ NOT NULL DEFAULT now()
);
CREATE INDEX orders_user_idx   ON orders(user_id, created_at DESC);
CREATE INDEX orders_seller_idx ON orders(seller_id);

CREATE TABLE outbox (
    id           BIGSERIAL PRIMARY KEY,
    message_id   UUID  NOT NULL UNIQUE,
    routing_key  TEXT  NOT NULL,
    payload      JSONB NOT NULL,
    created_at   TIMESTAMPTZ NOT NULL DEFAULT now(),
    published_at TIMESTAMPTZ
);
CREATE INDEX outbox_unpublished_idx ON outbox(id) WHERE published_at IS NULL;

CREATE TABLE inbox (
    message_id  UUID PRIMARY KEY,
    received_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

INSERT INTO products (seller_id, name, description, price_cents) VALUES
 ('seller-1', 'Ёлочный шар ВШЭ',        'Синий шар с логотипом',        49900),
 ('seller-1', 'Гирлянда «Вышка»',       'LED, 5 метров',               129900),
 ('seller-1', 'Набор мандаринов',       '2 кг к новогоднему столу',    89900),
 ('seller-2', 'Плед «Сессия»',          'Тёплый плед для зачётной недели', 249900),
 ('seller-2', 'Кружка «Дедлайн»',       'Керамика, 350 мл',            59900);

\connect payments_db

CREATE TABLE accounts (
    user_id       TEXT PRIMARY KEY,
    balance_cents BIGINT NOT NULL DEFAULT 0 CHECK (balance_cents >= 0),
    version       BIGINT NOT NULL DEFAULT 0,
    created_at    TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE payments (
    order_id     UUID PRIMARY KEY,
    user_id      TEXT   NOT NULL,
    amount_cents BIGINT NOT NULL,
    status       TEXT   NOT NULL CHECK (status IN ('SUCCEEDED','FAILED')),
    reason       TEXT,
    created_at   TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE inbox (
    message_id   UUID PRIMARY KEY,
    payload      JSONB NOT NULL,
    received_at  TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE outbox (
    id           BIGSERIAL PRIMARY KEY,
    message_id   UUID  NOT NULL UNIQUE,
    routing_key  TEXT  NOT NULL,
    payload      JSONB NOT NULL,
    created_at   TIMESTAMPTZ NOT NULL DEFAULT now(),
    published_at TIMESTAMPTZ
);
CREATE INDEX outbox_unpublished_idx ON outbox(id) WHERE published_at IS NULL;
