\connect orders_db

ALTER TABLE orders ADD COLUMN IF NOT EXISTS pay_at TIMESTAMPTZ NOT NULL DEFAULT now();
ALTER TABLE orders ADD COLUMN IF NOT EXISTS idempotency_key TEXT;
ALTER TABLE outbox ADD COLUMN IF NOT EXISTS available_at TIMESTAMPTZ NOT NULL DEFAULT now();

CREATE UNIQUE INDEX IF NOT EXISTS orders_idempotency_uq
    ON orders (user_id, idempotency_key)
    WHERE idempotency_key IS NOT NULL;
    