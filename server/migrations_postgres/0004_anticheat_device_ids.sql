CREATE TABLE IF NOT EXISTS anticheat_device_ids (
  id BIGSERIAL PRIMARY KEY,
  user_id BIGINT NOT NULL,
  device_hash TEXT NOT NULL,
  first_seen_at TEXT NOT NULL,
  last_seen_at TEXT NOT NULL,
  UNIQUE(user_id, device_hash),
  FOREIGN KEY(user_id) REFERENCES users(id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_anticheat_device_ids_hash
  ON anticheat_device_ids(device_hash, last_seen_at DESC);
