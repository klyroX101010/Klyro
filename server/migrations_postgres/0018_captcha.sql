CREATE TABLE IF NOT EXISTS captcha_settings (
  id INTEGER PRIMARY KEY CHECK (id = 1),
  enabled INTEGER NOT NULL DEFAULT 1,
  mode TEXT NOT NULL DEFAULT 'checkbox',
  protect_signup INTEGER NOT NULL DEFAULT 1,
  protect_login INTEGER NOT NULL DEFAULT 1,
  difficulty INTEGER NOT NULL DEFAULT 4,
  min_age_ms INTEGER NOT NULL DEFAULT 1200,
  threshold REAL NOT NULL DEFAULT 0.5,
  site_key TEXT NOT NULL DEFAULT 'klyro-web',
  signing_secret TEXT NOT NULL DEFAULT '',
  verify_secret TEXT NOT NULL DEFAULT '',
  updated_at TEXT NOT NULL DEFAULT (CURRENT_TIMESTAMP)
);

INSERT INTO captcha_settings(id, signing_secret, verify_secret, updated_at)
VALUES (
  1,
  md5(random()::text || clock_timestamp()::text),
  substr(md5(random()::text || clock_timestamp()::text), 1, 24),
  CURRENT_TIMESTAMP
);

CREATE TABLE IF NOT EXISTS captcha_verdicts (
  id BIGSERIAL PRIMARY KEY,
  action TEXT NOT NULL DEFAULT '',
  mode TEXT NOT NULL DEFAULT 'checkbox',
  score REAL NOT NULL DEFAULT 0,
  passed INTEGER NOT NULL DEFAULT 0,
  reason TEXT NOT NULL DEFAULT '',
  reasons TEXT NOT NULL DEFAULT '[]',
  ip_hash TEXT NOT NULL DEFAULT '',
  created_at TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_captcha_verdicts_created ON captcha_verdicts(created_at DESC);

CREATE TABLE IF NOT EXISTS captcha_used_tokens (
  token_id TEXT PRIMARY KEY,
  used_at TEXT NOT NULL
);
