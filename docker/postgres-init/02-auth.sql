\connect orders_db

CREATE TABLE IF NOT EXISTS users (
    username      TEXT PRIMARY KEY,
    role          TEXT NOT NULL CHECK (role IN ('buyer', 'seller')),
    salt          TEXT NOT NULL,
    password_hash TEXT NOT NULL,
    created_at    TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE IF NOT EXISTS sessions (
    token_hash TEXT PRIMARY KEY,
    username   TEXT NOT NULL REFERENCES users(username) ON DELETE CASCADE,
    role       TEXT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    expires_at TIMESTAMPTZ NOT NULL DEFAULT now() + interval '7 days'
);

-- Продавцы из тестовых товаров: пароль неизвестен, получить через «Забыли пароль?»
INSERT INTO users (username, role, salt, password_hash)
SELECT n, 'seller', s, encode(sha256(convert_to(s || gen_random_uuid()::text, 'UTF8')), 'hex')
FROM (SELECT n, replace(gen_random_uuid()::text, '-', '') AS s
      FROM unnest(ARRAY['seller-1', 'seller-2']) AS n) t
ON CONFLICT (username) DO NOTHING;
